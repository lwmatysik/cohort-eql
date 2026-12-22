#!/usr/bin/env python3
"""
Build data/knowledge.sqlite - item knowledge for Cohort - from the EverQuest Legends
wiki (eqlwiki.com, MediaWiki).

    python3 tools/knowledge/build_knowledge.py                 # full build (cached responses reused)
    python3 tools/knowledge/build_knowledge.py --limit 200     # first 200 items only (quick check)
    python3 tools/knowledge/build_knowledge.py --refresh       # ignore the cache, fetch everything

This is a development tool; the app never talks to the wiki. It reads the wiki's public API
politely: one request at a time, a pause between them, MediaWiki's `maxlag` so it backs off when
the wiki is busy, and exponential retry that honours Retry-After. Every response is cached under
.cache/wiki/ so a re-run only fetches what's new.

How items are found: every page that transcludes Template:Itempage is a candidate, but index and
quest pages transclude item boxes too ({{:Some Item}}), so a page only counts when its own
wikitext opens {{Itempage. Page source is fetched 50 pages per request (the API's anonymous
limit), so ~18k candidate pages is a few hundred requests, not tens of thousands.

Output (read-only SQLite, VACUUMed):
    meta(key, value)                     source, scraped_at, counts, credit
    items(id, key, name, page, icon_id, era, merchant_copper, size, weight, classes, races,
          flags, stats_text, notes)
    item_stats(item_id, key, value)      "AC" -> "10", "STR" -> "+5", ...
    item_drops(item_id, zone, mob)       from the page's dropsfrom list
    item_quests(item_id, quest)          from relatedquests
    item_crafts(item_id, tradeskill, trivial)   from playercrafted
    icons(id, png)                       40x40 item icons, optimised PNG
    spells(id, key, name, icon_id, description, classes, mana, cast_time, recast_time, duration,
           target_type, spell_type, resist, skill, range, effects, msg_you, msg_other, msg_fades)
    spell_icons(id, png)                 40x40 spell icons
    items_fts                            full-text index over item names
    aas(id, key, name, category, class_name, ranks, cost, description, requirements, refresh,
        auto_granted)                    every AA on the wiki's Alternate Advancement page
    zones(id, name, page, short_name, levels, monsters, npcs, spawn_timer, succor, zem, min_level, era)
                                         one row per zone short name (Freeport is three)
    zone_aliases(key, zone_id)           every name a zone goes by: title, redirects, short name
    zone_links(from_key, to_key, kind, source, note)   wiki adjacency (walk) and translocators
    zone_notes(zone_key, source, levels, zem, url)     EQL Source's surveyed dungeons
    named(id, name, page, zone_key, level, respawn, race, class, location, rare, notes)
    quests(id, name, page, era, text)    every page in Category:Quests, as readable text
    rules(id, title, value, unit, seal, source, date, status, notes)   TrioForge's game rules
    item_evidence(item_id, level, reasons)                              TrioForge: is the item in EQL?
    item_effects(item_id, kind, name)                                   click / proc / focus / worn
    trio_items(id, name, source)                                       the items TrioForge's kits use
    trio_kits(trio, role, tier, race, setup, score, kit, alts)          best gear per class trio; kit is
                                                                        "SLOT:item" pairs, space-separated; alts
                                                                        "SLOT:item/loss,item/loss,..." (the next
                                                                        best, and the kit score each gives up)
    named_locs(named_id, y, x, z, chance)   spawn spots in /loc order (Y, X), from mob pages

Zone maps, map exits and port spells are NOT here: the app reads them from the player's own game
install at runtime (first-party data, never redistributed).

EQL Source (eqlsource.com) publishes its data for reuse with attribution; the credit is stored in
meta and shown in the app.

Licence note: the wiki publishes no licence for its content. Using this locally is fine;
before distributing the database publicly, get the wiki admins' permission and credit them.
"""

import argparse
import hashlib
import io
import json
import os
import re
import sqlite3
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from datetime import datetime, timezone

API = "https://eqlwiki.com/api.php"
SITE = "https://eqlwiki.com/"
# Generic and identifying the tool only - no personal details go to a third-party site.
USER_AGENT = "Cohort-knowledge-builder/0.1 (MediaWiki API client)"
BATCH = 50           # pages per content request: the API's limit for anonymous clients
API_DELAY = 1.0      # seconds between API requests
IMG_DELAY = 0.5      # seconds between icon downloads
EQLS_ZONES = "https://eqlsource.com/data/zones.v1.json"
EQLS_CREDIT = "EQL Source, https://eqlsource.com"
# TrioForge (https://trioforge.pages.dev): game rules with their evidence, and whether each item is
# actually in EQL. CC BY-SA 4.0 (its client-derived files are Daybreak's and are not used). Pinned
# to a data release so a rebuild reads the same thing.
TRIOFORGE_TAG = "data-2026-12-13"
TRIOFORGE_RAW = "https://raw.githubusercontent.com/dumpstering/trioforge/" + TRIOFORGE_TAG + "/"
TRIOFORGE_RELEASE = ("https://github.com/dumpstering/trioforge/releases/download/" + TRIOFORGE_TAG + "/" +
                     TRIOFORGE_TAG + ".tar.gz")
TRIOFORGE_CREDIT = ("Game rules, item evidence and best-gear kits from TrioForge (https://trioforge.pages.dev, data release " + TRIOFORGE_TAG +
                    "), licensed CC BY-SA 4.0; adapted from eqlwiki.com by the eqlwiki contributors; changes: "
                    "reformatted, joined to wiki items by page title. TrioForge's Nektropos Castle items come from "
                    "EQ Legends Tools and are outside that licence.")
SCHEMA_VERSION = 6

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CACHE = os.path.join(ROOT, ".cache", "wiki")
OUT = os.path.join(ROOT, "data", "knowledge.sqlite")


# --- polite HTTP with a disk cache -------------------------------------------------------------

class Fetcher:
    def __init__(self, refresh=False):
        self.refresh = refresh
        self.last = 0.0
        self.requests = 0
        self.cache_hits = 0
        os.makedirs(CACHE, exist_ok=True)

    def _path(self, url, ext):
        return os.path.join(CACHE, hashlib.sha256(url.encode()).hexdigest()[:32] + ext)

    def get(self, url, binary=False, delay=API_DELAY):
        path = self._path(url, ".bin" if binary else ".json")
        if not self.refresh and os.path.exists(path):
            self.cache_hits += 1
            with open(path, "rb") as f:
                data = f.read()
            return data if binary else json.loads(data)
        for attempt in range(6):
            wait = self.last + delay - time.time()
            if wait > 0:
                time.sleep(wait)
            self.last = time.time()
            self.requests += 1
            try:
                req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
                with urllib.request.urlopen(req, timeout=60) as r:
                    data = r.read()
                if not binary:
                    doc = json.loads(data)
                    err = doc.get("error", {})
                    if err.get("code") == "maxlag":  # the wiki is busy: wait and retry
                        time.sleep(5 * (attempt + 1))
                        continue
                    if err:
                        raise RuntimeError(f"API error: {err}")
                tmp = path + ".tmp"
                with open(tmp, "wb") as f:
                    f.write(data)
                os.replace(tmp, path)  # atomic: an interrupted run never leaves a half file
                return data if binary else json.loads(data)
            except urllib.error.HTTPError as e:
                if e.code == 404 and binary:
                    return None
                if e.code in (429, 500, 502, 503, 504):
                    retry = e.headers.get("Retry-After")
                    time.sleep(float(retry) if retry and retry.isdigit() else 2 ** attempt * 2)
                    continue
                raise
            except (urllib.error.URLError, TimeoutError):
                time.sleep(2 ** attempt * 2)
        raise RuntimeError(f"giving up on {url}")

    def api(self, **params):
        params.update(format="json", formatversion="2", maxlag="5")
        return self.get(API + "?" + urllib.parse.urlencode(params))


# --- wikitext ---------------------------------------------------------------------------------

def template_body(text, name):
    """The inside of the first {{name ...}} in text, matching nested braces; None if absent."""
    m = re.search(r"\{\{\s*" + re.escape(name) + r"\s*\|", text)
    if not m:
        return None
    i, depth = m.start(), 0
    while i < len(text) - 1:
        two = text[i:i + 2]
        if two == "{{":
            depth += 1
            i += 2
            continue
        if two == "}}":
            depth -= 1
            i += 2
            if depth == 0:
                return text[m.end() - 1:i - 2]  # from the first '|' to before the closing braces
            continue
        i += 1
    return None


def split_params(body):
    """'|a = 1 |b = [[x|y]]' -> {'a': '1', 'b': '[[x|y]]'}, splitting only on top-level pipes."""
    params, cur, depth, i = {}, [], 0, 0
    parts = []
    while i < len(body):
        two = body[i:i + 2]
        if two in ("{{", "[["):
            depth += 1
            cur.append(two)
            i += 2
            continue
        if two in ("}}", "]]"):
            depth -= 1
            cur.append(two)
            i += 2
            continue
        if body[i] == "|" and depth == 0:
            parts.append("".join(cur))
            cur = []
            i += 1
            continue
        cur.append(body[i])
        i += 1
    parts.append("".join(cur))
    for p in parts:
        if "=" in p:
            k, v = p.split("=", 1)
            params[k.strip().lower()] = v.strip()
    return params


def plain(s):
    """Wiki markup -> readable text: links to their label, <br> to newlines, no bold/italic."""
    s = re.sub(r"<br\s*/?>", "\n", s, flags=re.I)
    s = re.sub(r"\[\[(?:[^\]|]*\|)?([^\]]*)\]\]", r"\1", s)      # [[page|label]] -> label
    s = re.sub(r"\[https?://[^\s\]]+\s+([^\]]+)\]", r"\1", s)     # [url label] -> label
    s = re.sub(r"\[https?://[^\]]*\]", "", s)                      # [url] -> nothing
    s = re.sub(r"'{2,}", "", s)
    s = re.sub(r"<[^>]+>", "", s)
    s = re.sub(r"[ \t]+", " ", s)
    lines = [ln.strip() for ln in s.splitlines()]
    return "\n".join(ln for ln in lines if ln)


LINK = re.compile(r"\[\[([^\]|]+)(?:\|[^\]]*)?\]\]")
LINK_LABEL = re.compile(r"\[\[([^\]|]+)(?:\|([^\]]*))?\]\]")   # target and, if any, the label shown


def strip_templates(s):
    """Drop {{templates}}, innermost first; {{:Some Item}} transclusions become the item's name."""
    s = re.sub(r"\{\{\s*:([^{}|]+)\}\}", r"\1", s)
    prev = None
    while prev != s:
        prev = s
        s = re.sub(r"\{\{[^{}]*\}\}", "", s)
    return s


def prose(text, limit=6000):
    """A page as plain text for reading: facts tables as 'Label: value' lines, headings as
    'Heading:', lists as '- item', links as their labels; templates, images and categories gone."""
    s = re.sub(r"<!--.*?-->", "", text, flags=re.S)
    s = strip_templates(s)
    s = re.sub(r"\[\[(?:Category|File|Image):[^\]]*\]\]", "", s, flags=re.I)
    s = re.sub(r"\[https?://\S+\s+([^\]]+)\]", r"\1", s)          # [url label] -> label
    out, header = [], None
    for ln in s.splitlines():
        t = ln.strip()
        if t.startswith("{|") or t.startswith("|}") or t.startswith("|-"):
            continue
        if t.startswith("!"):                                       # a facts-table label
            header = plain(t[1:]).strip()
            continue
        if t.startswith("|"):
            cell = t[1:].strip()
            out.append(f"{header.rstrip(':')}: {cell}" if header else cell)
            header = None
            continue
        m = re.match(r"^(=+)\s*(.*?)\s*\1\s*(.*)$", t)                 # == Heading == (and anything after it)
        if m:
            out.append(m.group(2) + ":")
            if m.group(3):
                out.append(m.group(3))
            continue
        t = re.sub(r"^[*#]+\s*", "- ", t)
        t = re.sub(r"^[:;]+\s*", "", t)
        out.append(t)
    s = plain("\n".join(out))
    s = re.sub(r"^(?:Checklist|Walkthrough|Reward|Notes|Rewards):\n(?=\S+:$)", "", s, flags=re.M)  # empty sections
    if len(s) > limit:
        s = s[:limit].rsplit("\n", 1)[0] + "\n..."
    return s


def parse_quest(title, text):
    m = re.search(r"\{\{\s*(\w+) Era\s*\}\}", text)
    body = prose(text)
    if len(body) < 40:
        return None
    return {"name": title, "page": SITE + title.replace(" ", "_"), "era": m.group(1) if m else None, "text": body}


def parse_drops(text):
    """'[[Zone]]' headings followed by '* [[mob]]' lines -> [(zone, mob), ...]."""
    out, zone = [], ""
    for line in text.splitlines():
        line = line.strip()
        if not line:
            continue
        m = LINK.search(line)
        if not m:
            continue
        name = m.group(1).strip()
        if line.startswith("*"):
            out.append((zone, name))
        else:
            zone = name
    return out


def parse_list(text):
    return [m.group(1).strip() for m in LINK.finditer(text)]


def parse_coin(s):
    """'1p 7g 1s 4c' -> copper."""
    total = 0
    for n, unit in re.findall(r"(\d[\d,]*)\s*([pgsc])\b", s.lower()):
        total += int(n.replace(",", "")) * {"p": 1000, "g": 100, "s": 10, "c": 1}[unit]
    return total or None


STAT = re.compile(r"\b(AC|HP|Mana|Endurance|STR|STA|AGI|DEX|WIS|INT|CHA|SV ?[A-Z][a-z]+|DMG|Dmg|Atk Delay|Range|Haste|"
                  r"Charges|Skill|Effect|Focus|Recommended level|Required level)\s*:\s*([+-]?[\w.%/+-]+)")


# The wiki's flags as it lists them since December 2026, commas between ("MAGIC ITEM, Lore Equipped,
# No Trade"). Named, so that a line of prose with a comma isn't taken for flags.
FLAG = (r"(?:MAGIC ITEM|LORE(?: ITEM| EQUIPPED)?|NO ?(?:DROP|TRADE|RENT|STORAGE|DESTROY)|QUEST(?: ITEM)?|ATTUNABLE|PLACEABLE|"
        r"TEMPORARY|HEIRLOOM|EXPENDABLE|ARTIFACT|PRESTIGE)")
FLAG_LINE = re.compile(rf"{FLAG}(?:[\s,]+{FLAG})*,?", re.I)


def parse_stats(text):
    """The stats block as text lines plus the facts worth querying."""
    lines = plain(text)
    info = {"flags": [], "stats": [], "size": None, "weight": None, "classes": None, "races": None}
    for line in lines.splitlines():
        if m := re.search(r"Size\s*:\s*([A-Z]+)", line):
            info["size"] = m.group(1)
        if m := re.search(r"WT\s*:\s*(\d*\.?\d+)", line):
            info["weight"] = float(m.group(1))
        if m := re.match(r"Class\s*:\s*(.+)", line):
            info["classes"] = m.group(1).strip()
        if m := re.match(r"Race\s*:\s*(.+)", line):
            info["races"] = m.group(1).strip()
        for k, v in STAT.findall(line):
            info["stats"].append((k, v))
        # A line of upper-case words and nothing else is flags: "MAGIC ITEM LORE ITEM NO DROP", "Quest".
        if len(line) < 60 and (re.fullmatch(r"[A-Za-z ]+", line) or FLAG_LINE.fullmatch(line.strip())):
            info["flags"].append(line)
    return lines, info


# --- the build ----------------------------------------------------------------------------------

def enumerate_item_pages(f):
    ids, cont = [], {}
    while True:
        doc = f.api(action="query", list="embeddedin", eititle="Template:Itempage", einamespace="0", eilimit="500", **cont)
        ids += [p["pageid"] for p in doc["query"]["embeddedin"]]
        if "continue" not in doc:
            return ids
        cont = {"eicontinue": doc["continue"]["eicontinue"], "continue": doc["continue"]["continue"]}
        print(f"  {len(ids)} candidate pages...", flush=True)


def enumerate_pages(f, template):
    ids, cont = [], {}
    while True:
        doc = f.api(action="query", list="embeddedin", eititle=template, einamespace="0", eilimit="500", **cont)
        ids += [p["pageid"] for p in doc["query"]["embeddedin"]]
        if "continue" not in doc:
            return ids
        cont = {"eicontinue": doc["continue"]["eicontinue"], "continue": doc["continue"]["continue"]}
        print(f"  {len(ids)} candidate pages...", flush=True)


def fetch_pages(f, ids):
    for i in range(0, len(ids), BATCH):
        chunk = ids[i:i + BATCH]
        doc = f.api(action="query", prop="revisions", rvprop="content|timestamp", rvslots="main",
                    pageids="|".join(map(str, chunk)))
        for p in doc["query"]["pages"]:
            revs = p.get("revisions")
            if revs:
                yield p["title"], revs[0]["slots"]["main"].get("content", ""), revs[0].get("timestamp", "")
        print(f"  pages {min(i + BATCH, len(ids))}/{len(ids)}", flush=True)


def parse_item(title, text):
    body = template_body(text, "Itempage")
    if body is None:  # only a transclusion of some other page's item box
        return None
    p = split_params(body)
    name = plain(p.get("itemname", "")) or title
    era = None
    if m := re.search(r"\{\{\s*([A-Z][A-Za-z ]+?) Era\s*\}\}", text):
        era = m.group(1)
    icon = p.get("lucy_img_id", "").strip()
    stats_text, info = parse_stats(p.get("statsblock", ""))
    return {
        "name": name,
        "page": title,
        "icon_id": int(icon) if icon.isdigit() else None,
        "era": era,
        "merchant_copper": parse_coin(p.get("merchant_value", "")),
        "stats_text": stats_text,
        "notes": plain(strip_templates(p.get("notes", ""))) or None,  # no {{Item Lore Missing}}
        "drops": parse_drops(p.get("dropsfrom", "")),
        "quests": parse_list(p.get("relatedquests", "")),
        "focus": plain(p.get("focus_effect", "")) or None,
        "crafts": parse_crafts(p.get("playercrafted", "")),
        "unknown": sorted(k for k in p if k not in KNOWN_PARAMS),
        **info,
    }


SLOT = re.compile(r"\{\{\s*SpellSlotRow\s*\|\s*\d+\s*\|(.*?)\}\}", re.S)


# Many spell pages name their icon by a letter (spellicon = E: File:Spellicon_E.png) rather than a
# number. Letters get ids from here up (A = 100000), clear of the numbered icons.
LETTER_ICON_BASE = 100000


def spell_icon_id(code):
    code = code.strip()
    if code.isdigit():
        return int(code)
    if re.fullmatch(r"[A-Z]", code):
        return LETTER_ICON_BASE + ord(code) - ord("A")
    return None


def icon_code(icon_id):
    """The wiki's name for an icon id: the number, or the letter."""
    return chr(ord("A") + icon_id - LETTER_ICON_BASE) if icon_id >= LETTER_ICON_BASE else str(icon_id)


def parse_spell(title, text):
    body = template_body(text, "Spellpagesmart") or template_body(text, "Spellpage")
    if body is None:
        return None
    p = split_params(body)
    name = plain(p.get("spellname", "")) or title
    icon_id = spell_icon_id(p.get("spellicon", ""))

    def num(key):
        m = re.search(r"[\d.]+", p.get(key, ""))
        return float(m.group(0)) if m else None

    classes = "; ".join(ln.lstrip("* ").strip() for ln in plain(p.get("classes", "")).splitlines() if ln.strip()) or None
    effects = "\n".join(plain(m.group(1)) for m in SLOT.finditer(p.get("slots", ""))) or None
    return {
        "name": name,
        "icon_id": icon_id,
        "description": plain(p.get("description", "")) or None,
        "classes": classes,
        "mana": num("mana"),
        "cast_time": num("casting_time"),
        "recast_time": num("recast_time"),
        "duration": plain(p.get("duration", "")) or None,
        "target_type": plain(p.get("target_type", "")) or None,
        "spell_type": plain(p.get("spell_type", "")) or None,
        "resist": plain(p.get("resist", "")) or None,
        "skill": plain(p.get("skill", "")) or None,
        "range": num("range"),
        "effects": effects,
        "msg_you": plain(p.get("msg_cast_on_you", "")) or None,
        "msg_other": plain(p.get("msg_cast_on_other", "")) or None,
        "msg_fades": plain(p.get("msg_wears_off", "")) or None,
    }


KNOWN_PARAMS = {"itemname", "lucy_img_id", "statsblock", "merchant_value", "notes", "dropsfrom", "relatedquests",
                "playercrafted", "focus_effect"}


def parse_crafts(text):
    """'* [[Smithing]] (Trivial: 120)' lines -> [(tradeskill, trivial or None), ...]."""
    out = []
    for line in text.splitlines():
        m = LINK.search(line)
        if not m or not line.strip().startswith("*"):
            continue
        t = re.search(r"Trivial\s*:\s*(\d+)", line)
        out.append((m.group(1).strip(), int(t.group(1)) if t else None))
    return out


def fetch_icons(f, icon_ids, prefix="Item_", label="icons"):
    """Icon id -> PNG bytes, via the API's imageinfo (50 per request) then one download each."""
    icons, ids = {}, sorted(icon_ids)
    stem = prefix.rstrip("_")
    for i in range(0, len(ids), BATCH):
        chunk = ids[i:i + BATCH]
        doc = f.api(action="query", prop="imageinfo", iiprop="url",
                    titles="|".join(f"File:{prefix}{icon_code(n)}.png" for n in chunk))
        for page in doc["query"].get("pages", []):
            info = page.get("imageinfo")
            m = re.search(stem + r"[ _](\d+|[A-Z])\.png$", page.get("title", ""), re.I)
            if not info or not m:
                continue
            code = m.group(1)
            data = f.get(info[0]["url"], binary=True, delay=IMG_DELAY)
            if data and data[:8] == b"\x89PNG\r\n\x1a\n":  # only keep what really is a PNG
                icons[int(code) if code.isdigit() else spell_icon_id(code.upper())] = optimise_png(data)
        print(f"  {label} {min(i + BATCH, len(ids))}/{len(ids)}", flush=True)
    return icons


def optimise_png(data):
    try:
        from PIL import Image
    except ImportError:
        return data
    try:
        im = Image.open(io.BytesIO(data))
        im.load()
        out = io.BytesIO()
        im.save(out, "PNG", optimize=True)
        return out.getvalue() if out.tell() < len(data) else data
    except Exception:
        return data


# --- alternate advancement ---------------------------------------------------------------------

def parse_aas(text):
    """The Alternate Advancement page: one sortable table per category (and per class)."""
    out, category, cls, header = [], "", "", []
    for line in text.splitlines():
        h = re.match(r"^(==+)\s*(.*?)\s*==+\s*$", line)
        if h:
            title = h.group(2)
            if len(h.group(1)) == 2:
                category = title.replace(" AAs", "").strip()
                cls = ""
            else:
                m = re.match(r"(.*?) Class AAs", title)
                cls = m.group(1) if m else ""
            header = []
            continue
        if line.startswith("!") and "!!" in line:
            header = [c.strip().lower() for c in line.lstrip("!").split("!!")]
            continue
        if not (line.startswith("|") and "||" in line) or not header:
            continue
        cells = [plain(c).strip() for c in line[1:].split("||")]
        cells += [""] * (len(header) - len(cells))
        row = dict(zip(header, cells))
        name = row.get("name", "")
        if not name:
            continue
        if "cost" in row:  # Name | Ranks | Cost | Description
            m = re.match(r"\d+", row.get("ranks", ""))
            ranks = int(m.group(0)) if m else 0
            cost, desc = row.get("cost", ""), row.get("description", "")
        else:              # Special: Name | Rank I | Rank II | Rank III | Description | hotkey ability
            rank_cols = [k for k in header if k.startswith("rank")]
            ranks = len(rank_cols)
            cost = ""
            desc = row.get("description", "")
            extra = [v for k, v in row.items() if k not in rank_cols and k not in ("name", "description") and v]
            if extra:
                desc += "\nHotkey: " + extra[0]
        refresh = ""
        m = re.match(r"Ability Activation ID:\s*\d+\s*-\s*Refresh Time:\s*([\d:]+)\s*-\s*Ability Timer\(s\):\s*\d+\.\s*", desc)
        if m:
            refresh = m.group(1)
            desc = desc[m.end():]
        req = ""
        m = re.search(r"Requirements:\s*(.*?)\.?(?:\s+Rank 1 is auto-granted\.)?\s*$", desc.split("\nHotkey:")[0])
        if m:
            req = m.group(1).strip()
        out.append({"name": name, "category": category, "class_name": cls, "ranks": ranks, "cost": cost,
                    "description": desc.strip(), "requirements": req, "refresh": refresh,
                    "auto_granted": "auto-granted" in desc})
    return out


# --- zones -------------------------------------------------------------------------------------

def zone_key(name):
    """How the app matches a zone name: 'The Ruins of Old Guk 1 (Awakened)' -> 'ruins of old guk'.
    Must stay in step with Knowledge::zoneKey in src/core/Knowledge.cpp."""
    s = re.sub(r"\s+", " ", name.replace("_", " ")).strip().lower()
    s = re.sub(r" \d+ \([^)]*\)$", "", s)             # instance number and difficulty
    s = re.sub(r" - (solo|group|raid)$", "", s)       # instance flavour
    s = re.sub(r"^the ", "", s)
    return s


def enumerate_category(f, cat):
    ids, cont = [], {}
    while True:
        doc = f.api(action="query", list="categorymembers", cmtitle=cat, cmnamespace="0", cmlimit="500", **cont)
        ids += [p["pageid"] for p in doc["query"]["categorymembers"]]
        if "continue" not in doc:
            return ids
        cont = {"cmcontinue": doc["continue"]["cmcontinue"], "continue": doc["continue"]["continue"]}


def page_ids(f, titles):
    """Page ids for titles that exist (following redirects); missing titles are skipped."""
    ids = []
    titles = list(dict.fromkeys(titles))
    for i in range(0, len(titles), BATCH):
        doc = f.api(action="query", titles="|".join(titles[i:i + BATCH]), redirects="1")
        ids += [p["pageid"] for p in doc["query"]["pages"] if "pageid" in p and not p.get("missing")]
    return ids


_PAGE_TEXT = {}


def page_text(f, title):
    """One page's wikitext by title ('' if missing), remembered for the run."""
    if title not in _PAGE_TEXT:
        doc = f.api(action="query", titles=title, redirects="1", prop="revisions", rvprop="content", rvslots="main")
        pages = doc["query"]["pages"]
        revs = pages[0].get("revisions") if pages else None
        _PAGE_TEXT[title] = revs[0]["slots"]["main"].get("content", "") if revs else ""
    return _PAGE_TEXT[title]


LSTH = re.compile(r"\{\{\s*#lsth:\s*([^|}]+?)\s*\|\s*([^}]+?)\s*\}\}")


def expand_lsth(f, text):
    """Splice in {{#lsth:Page|Heading}} transclusions: the text under that heading of that page, up
    to the next heading of the same or a higher level. The Plane of Sky class test pages are made of
    these. Headings compare without link brackets ('[[Cleric]] Tests' is 'Cleric Tests')."""
    def unlink(h):
        return re.sub(r"\[\[(?:[^|\]]*\|)?([^\]]*)\]\]", r"\1", h).strip().lower()

    def section(m):
        src = page_text(f, m.group(1).strip())
        want = unlink(m.group(2))
        out, level = [], None
        for line in src.splitlines():
            h = re.match(r"^(=+)\s*(.*?)\s*\1\s*$", line)
            if h:
                if level is not None and len(h.group(1)) <= level:
                    break
                if level is None and unlink(h.group(2)) == want:
                    level = len(h.group(1))
                    continue
            if level is not None:
                out.append(line)
        return "\n".join(out)

    return LSTH.sub(section, text) if "#lsth" in text else text


# The Plane of Sky's island bosses, as the wiki's test tables abbreviate them ("(3-Gorga)").
SKY_BOSSES = {"gorga": "Gorgalosk", "kos": "Keeper of Souls", "sl": "The Spiroc Lord", "bz": "Bazzt Zzzt",
              "sots": "Sister of the Spire", "eov": "Eye of Veeshan"}


def sky_tests(wikitext):
    """The Plane of Sky test tables (Reward | Quest | Trigger | Rune | Quest Items) as quest sections
    the app reads: '<Quest>:' then 'Reward: <item>' and an 'Item || Who || Where' table."""
    out = []
    for row in re.split(r"\n\|-", wikitext):
        cells = re.split(r"\n\|(?![-}])", "\n" + row)[1:]
        if len(cells) < 5 or "{{:" not in cells[0]:
            continue
        reward = re.search(r"\{\{:([^}|]+)\}\}", cells[0])
        quest = plain(cells[1]).strip()
        if not reward or not quest:
            continue
        lines = [f"{quest}:", f"Reward: {reward.group(1).strip()}"]
        parts = []
        for rune in re.findall(r"\[\[(Wind Rune [^\]|]+)", cells[3]):
            parts.append(f"{rune} || Trash Mobs || Any Island")
        for li in re.findall(r"<li>(.*?)</li>", cells[4], re.S):
            name = re.search(r"\[\[([^\]|]+)", li)
            if not name:
                continue
            spots = re.findall(r"\(([\d.]+)-(\w+)\)", li)
            who = ", ".join(dict.fromkeys(SKY_BOSSES.get(c.lower(), c) for _n, c in spots)) or "?"
            where = ", ".join(f"Island {n}" for n, _c in spots) or "?"
            parts.append(f"{name.group(1).strip()} || {who} || {where}")
        if parts:
            lines.append("Item || Who || Where: " + parts[0])
            lines += parts[1:]
        out.append("\n".join(lines))
    return "\n\n".join(out)


# Quest pages Category:Quests misses: each class's Plane of Sky test page.
SKY_TEST_CLASSES = ["Bard", "Beastlord", "Berserker", "Cleric", "Druid", "Enchanter", "Magician", "Monk", "Necromancer",
                    "Paladin", "Ranger", "Rogue", "Shadow Knight", "Shaman", "Warrior", "Wizard"]


def fetch_eras(f, ids):
    """page title -> 'Classic' / 'Kunark' / 'Velious' / ... from its '<X> Era' category."""
    out = {}
    for i in range(0, len(ids), BATCH):
        doc = f.api(action="query", prop="categories", cllimit="max", pageids="|".join(map(str, ids[i:i + BATCH])))
        for p in doc["query"]["pages"]:
            for c in p.get("categories", []):
                m = re.match(r"Category:(.*?) Era$", c["title"])
                if m:
                    out[p["title"]] = m.group(1)
                    break
    return out


def fetch_redirects(f, ids):
    """page title -> [titles that redirect to it]."""
    out = {}
    for i in range(0, len(ids), BATCH):
        cont = {}
        while True:
            doc = f.api(action="query", prop="redirects", rdlimit="max", rdnamespace="0",
                        pageids="|".join(map(str, ids[i:i + BATCH])), **cont)
            for p in doc["query"]["pages"]:
                out.setdefault(p["title"], []).extend(r["title"] for r in p.get("redirects", []))
            if "continue" not in doc:
                break
            cont = dict(doc["continue"])
    return out


def zone_table(text):
    """The zoneTopTable rows: 'adjacent zones' -> raw wikitext."""
    i = text.find("zoneTopTable")
    if i < 0:
        return {}
    j = text.find("\n|}", i)
    body = text[i:j if j > 0 else len(text)]
    out = {}
    for m in re.finditer(r"^!(.*?)\n\|(.*?)(?=^\|-|\Z)", body, re.M | re.S):
        label = m.group(1)
        if "|" in label.replace("[[", "").split("'''")[0]:   # 'width="150"| City Races'
            label = label.split("|", 1)[1]
        label = re.sub(r"\[\[[^\]|]*\|([^\]]*)\]\]", r"\1", label)
        label = plain(label).replace("&nbsp;", " ").strip().rstrip(":").strip().lower()
        out.setdefault(label, m.group(2).strip())
    return out


def first(row, *labels):
    for label in labels:
        if row.get(label):
            return row[label]
    return ""


DIRECTIONS = {"n": "North", "s": "South", "e": "East", "w": "West"}


def parse_zone(title, text, redirects):
    row = zone_table(text)
    if not row:
        return []
    # "@@SUCCOR@@": a new page's template placeholder, nothing filled in yet.
    unstruck = lambda raw: re.sub(r"@@[A-Z_]+@@", "", re.sub(r"<s>.*?</s>", "", raw, flags=re.S))
    clean = lambda raw: plain(unstruck(raw)).replace("\n", "; ").strip(" ;,")
    facts = {
        "page": SITE + title.replace(" ", "_"),
        "levels": clean(first(row, "level of monsters", "recommended level")),
        "monsters": clean(first(row, "types of monsters")),
        "npcs": clean(first(row, "notable npcs", "notable npc's", "rare npcs")),
        "spawn_timer": clean(first(row, "zone spawn timer", "spawn timer", "respawn timer", "respawn time", "spawntimers")),
        "succor": plain(unstruck(first(row, "succor/evacuate"))).strip(),
        "zem": clean(first(row, "zem value")),
        "min_level": clean(first(row, "minimum player level")),
    }
    m = re.search(r"must be (?:at least )?level (\d+) to (?:zone into|enter)", text, re.I)
    if m and not facts["min_level"]:
        facts["min_level"] = m.group(1)
    adjacent = [l.strip() for l in LINK.findall(first(row, "adjacent zones"))]

    # 'freporte, freportw, freportn' / 'neriaka (Foreign Quarter), neriakb (Commons)' / 'innothule'
    who = plain(first(row, "name in /who"))
    if who.strip().lower() == title.lower() and re.search(r"[\s'`]", who.strip()):
        # "Tomar's Terrorfields": the long name, no short one yet (short names have no spaces or quotes)
        who = ""
    shorts = [(m.group(1).lower(), (m.group(2) or "").strip())
              for m in re.finditer(r"([A-Za-z0-9_]+)\s*(?:\(([^)]*)\))?", who)]
    shorts = [(s, a) for s, a in shorts if s not in ("and", "or")]
    zones = []
    if len(shorts) <= 1:
        zones.append(dict(facts, name=title, short_name=shorts[0][0] if shorts else "", aliases=[title] + redirects))
    else:
        labelled = any(a for _, a in shorts)
        for i, (short, ann) in enumerate(shorts):
            if not ann and not labelled and all(s[:-1] == shorts[0][0][:-1] for s, _ in shorts):
                ann = DIRECTIONS.get(short[-1], "")  # freporte/freportw/freportn -> East/West/North
            if not ann:  # 'kithicor, kithforest', 'arena, arena2': the same zone under two names
                zones.append(dict(facts, name=title, short_name=short, aliases=[title] + (redirects if i == 0 else [])))
                continue
            # The redirect that carries the annotation names the sub-zone: 'Neriak - Foreign Quarter', 'West Freeport'.
            # A redirect naming a sibling ('Erudin Palace' while placing plain 'Erudin') isn't this one's.
            others = [a2 for s2, a2 in shorts if s2 != short and a2 and a2.lower() != ann.lower()]
            hits = [r for r in redirects if re.search(r"\b" + re.escape(ann) + r"\b", r, re.I)
                    and not any(re.search(r"\b" + re.escape(o) + r"\b", r, re.I) for o in others)]
            plain_hits = sorted((h for h in hits if not h.lower().startswith("zone")), key=len)
            if ann.lower() == title.lower():
                name = title
            elif plain_hits:
                name = plain_hits[0]
            else:
                name = f"{ann} {title}" if ann in DIRECTIONS.values() else f"{title} {ann}"
            zones.append(dict(facts, name=name, short_name=short, aliases=[name] + hits))
    for z in zones:
        z["adjacent"] = adjacent
        z["page_title"] = title
        z["shared_page"] = len(zones) > 1
    return zones


# Zones Legends renamed when it revamped them: the new name -> the one it replaced. Both have wiki
# pages; the new one is the zone you play, on the old one's map.
RENAMED = {"Tomar's Terrorfields": "Firiona Vie"}  # Rulers of Kunark, 2026-12-08


def mark_replaced(zones):
    """The wiki keeps a revamped zone's old page beside the one you play: "X" beside "X (Post-Revamp)"
    (it used to be "X (Pre-Revamp)", and the old title redirects there), or under its old name when
    Legends renamed it (RENAMED). Name the old page "X (Pre-Revamp)", which is how the app tells it
    from the zone you play. A renamed zone also takes the old one's map (its short name) and the
    names it went by, so "Firiona Vie" and "fv" find Tomar's Terrorfields."""
    by_name = {z["name"]: z for z in zones}
    for z in zones:
        new = by_name.get(f"{z['name']} (Post-Revamp)")
        renamed = [by_name[n] for n, o in RENAMED.items() if o == z["name"] and n in by_name]
        if not new and not renamed:
            continue
        for live in renamed:
            live["short_name"] = live["short_name"] or z["short_name"]
            live["aliases"] += [a for a in z["aliases"] if a not in live["aliases"]]
        z["name"] = f"{z['name']} (Pre-Revamp)"
        if z["name"] not in z["aliases"]:
            z["aliases"].append(z["name"])
    return zones


def old_pages(zones):
    """After mark_replaced: a renamed zone's old name's key -> its old page's ("firiona vie" ->
    "firiona vie (pre-revamp)"). The new zone answers to the old name too, so what the wiki files
    under it - mobs, links - is sent to the old page explicitly."""
    names = {z["name"] for z in zones}
    return {zone_key(o): zone_key(f"{o} (Pre-Revamp)") for o in RENAMED.values() if f"{o} (Pre-Revamp)" in names}


def parse_translocators(text):
    """The Translocators table -> [(from, to, npc)]."""
    out = []
    for block in text.split("\n|-")[1:]:
        cells = [c.strip().lstrip("|").strip() for c in block.strip().split("\n|") if c.strip()]
        if len(cells) < 3:
            continue
        npc = plain(cells[0])
        src = LINK.findall(cells[1])
        for dst in LINK.findall(cells[2]):
            if src:
                out.append((src[0], dst, npc))
    return out



# --- mobs with a spawn location ----------------------------------------------------------------

SPOT = re.compile(r"(?:(\d+(?:\.\d+)?)\s*%\s*)?@?\s*\(?\s*(-?\d+(?:\.\d+)?)\s*,\s*(-?\d+(?:\.\d+)?)"
                  r"(?:\s*,\s*(-?\d+(?:\.\d+)?))?\s*\)?")


def parse_mob(title, text):
    """A {{Namedmobpage}}: name, zones, level, respawn, and every '20% @ (Y, X)' spot."""
    body = template_body(text, "Namedmobpage")
    if body is None:
        return None
    p = split_params(body)
    loc = plain(p.get("location", "")).replace("\n", " ").strip()
    spots = []
    for m in SPOT.finditer(loc):
        y, x = float(m.group(2)), float(m.group(3))
        z = float(m.group(4)) if m.group(4) else None
        spots.append((y, x, z, (m.group(1) + "%") if m.group(1) else None))
    # [[Freeport|West Freeport]]: the page and the label; the label is often the real zone.
    zones = [(t.strip(), (lbl or "").strip()) for t, lbl in LINK_LABEL.findall(p.get("zone", ""))] or \
        [(z.strip(), "") for z in plain(p.get("zone", "")).split(",") if z.strip()]
    if not spots or not zones:
        return None
    name = (plain(p.get("name", "")) or title).replace("_", " ").strip()
    if name.lower() in ("npc name", "name"):  # the template's placeholder, left in by a page's author
        name = title
    return {"name": name, "page": SITE + title.replace(" ", "_"), "zones": zones,
            "level": plain(p.get("level", "")), "respawn": plain(p.get("respawn_time", "")),
            "race": plain(p.get("race", "")), "class": plain(p.get("class", "")), "location": loc, "spots": spots,
            "notes": mob_notes(p)}


def mob_notes(p):
    """What a named mob's page says beyond the numbers: its description, faction hits, quests."""
    parts = []
    desc = plain(strip_templates(p.get("description", "")))
    if desc:
        parts.append(desc)
    for key, label in (("factions", "Killing it lowers faction with"), ("opposing_factions", "and raises it with"),
                       ("related_quests", "Related quests"), ("known_loot", "Known loot")):
        items = [plain(strip_templates(re.sub(r"^\s*[*#]+\s*", "", ln))) for ln in p.get(key, "").splitlines()]
        items = [i for i in items if i and i.lower() != "none"]
        if items:
            parts.append(f"{label}: " + ", ".join(items))
    s = "\n".join(parts)
    return s[:1500] if s else None


SCHEMA = """
CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);
CREATE TABLE items(id INTEGER PRIMARY KEY, key TEXT UNIQUE NOT NULL, name TEXT NOT NULL, page TEXT, icon_id INTEGER,
  era TEXT, merchant_copper INTEGER, size TEXT, weight REAL, classes TEXT, races TEXT, flags TEXT, stats_text TEXT,
  notes TEXT, focus TEXT);
CREATE TABLE item_crafts(item_id INTEGER NOT NULL, tradeskill TEXT, trivial INTEGER);
CREATE INDEX item_crafts_item ON item_crafts(item_id);
CREATE TABLE item_stats(item_id INTEGER NOT NULL, key TEXT, value TEXT);
CREATE TABLE item_drops(item_id INTEGER NOT NULL, zone TEXT, mob TEXT);
CREATE TABLE item_quests(item_id INTEGER NOT NULL, quest TEXT);
CREATE TABLE icons(id INTEGER PRIMARY KEY, png BLOB NOT NULL);
CREATE INDEX item_stats_item ON item_stats(item_id);
CREATE INDEX item_drops_item ON item_drops(item_id);
CREATE INDEX item_drops_mob ON item_drops(mob COLLATE NOCASE);
CREATE INDEX item_quests_item ON item_quests(item_id);
CREATE VIRTUAL TABLE items_fts USING fts5(name, content='items', content_rowid='id');
CREATE TABLE spells(id INTEGER PRIMARY KEY, key TEXT UNIQUE NOT NULL, name TEXT NOT NULL, icon_id INTEGER, description TEXT,
  classes TEXT, mana REAL, cast_time REAL, recast_time REAL, duration TEXT, target_type TEXT, spell_type TEXT, resist TEXT,
  skill TEXT, range REAL, effects TEXT, msg_you TEXT, msg_other TEXT, msg_fades TEXT);
CREATE TABLE spell_icons(id INTEGER PRIMARY KEY, png BLOB NOT NULL);
CREATE TABLE aas(id INTEGER PRIMARY KEY, key TEXT NOT NULL, name TEXT NOT NULL, category TEXT, class_name TEXT,
  ranks INTEGER, cost TEXT, description TEXT, requirements TEXT, refresh TEXT, auto_granted INTEGER);
CREATE INDEX aas_key ON aas(key);
CREATE TABLE zones(id INTEGER PRIMARY KEY, name TEXT NOT NULL, page TEXT, short_name TEXT, levels TEXT, monsters TEXT,
  npcs TEXT, spawn_timer TEXT, succor TEXT, zem TEXT, min_level TEXT, era TEXT);
CREATE TABLE zone_aliases(key TEXT NOT NULL, zone_id INTEGER NOT NULL, PRIMARY KEY(key, zone_id)) WITHOUT ROWID;
CREATE TABLE zone_links(from_key TEXT NOT NULL, to_key TEXT NOT NULL, kind TEXT NOT NULL, source TEXT NOT NULL, note TEXT);
CREATE TABLE zone_notes(zone_key TEXT NOT NULL, source TEXT NOT NULL, levels TEXT, zem TEXT, url TEXT);
CREATE TABLE named(id INTEGER PRIMARY KEY, name TEXT NOT NULL, page TEXT, zone_key TEXT NOT NULL, level TEXT, respawn TEXT,
  race TEXT, class TEXT, location TEXT, rare INTEGER, notes TEXT);
CREATE INDEX named_zone ON named(zone_key);
CREATE TABLE quests(id INTEGER PRIMARY KEY, name TEXT NOT NULL, page TEXT, era TEXT, text TEXT);
CREATE TABLE rules(id TEXT PRIMARY KEY, title TEXT NOT NULL, value TEXT, unit TEXT, seal TEXT, source TEXT, date TEXT,
  status TEXT, notes TEXT);
CREATE TABLE item_evidence(item_id INTEGER PRIMARY KEY, level TEXT NOT NULL, reasons TEXT);
CREATE TABLE item_effects(item_id INTEGER NOT NULL, kind TEXT, name TEXT);
CREATE TABLE trio_items(id INTEGER PRIMARY KEY, name TEXT NOT NULL, source TEXT);
CREATE TABLE trio_kits(trio TEXT NOT NULL, role TEXT NOT NULL, tier INTEGER NOT NULL, race TEXT, setup TEXT, score REAL,
  kit TEXT NOT NULL, alts TEXT);  -- a rowid table: WITHOUT ROWID wastes ~4x the space on rows this long
CREATE UNIQUE INDEX trio_kits_key ON trio_kits(trio, role, tier);
CREATE INDEX item_effects_item ON item_effects(item_id);
CREATE TABLE named_locs(named_id INTEGER NOT NULL, y REAL, x REAL, z REAL, chance TEXT);
CREATE INDEX named_locs_named ON named_locs(named_id);
"""


def item_key(name):
    """How the app looks an item up: lower-case, single spaces (matches loot lines)."""
    return re.sub(r"\s+", " ", name).strip().lower()


def write_db(items, icons, out_path, stats, spells=(), spell_icons=None, aas=(), zones=(), links=(), notes=(), mobs=(),
             quests=(), trio=None):
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    tmp = out_path + ".tmp"
    if os.path.exists(tmp):
        os.remove(tmp)
    db = sqlite3.connect(tmp)
    db.executescript("PRAGMA journal_mode=OFF; PRAGMA synchronous=OFF; PRAGMA page_size=4096;" + SCHEMA)
    seen = set()
    for it in items:
        key = item_key(it["name"])
        if key in seen:  # two pages for one item name: keep the first
            continue
        seen.add(key)
        cur = db.execute(
            "INSERT INTO items(key, name, page, icon_id, era, merchant_copper, size, weight, classes, races, flags, "
            "stats_text, notes, focus) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
            (key, it["name"], it["page"], it["icon_id"], it["era"], it["merchant_copper"], it["size"], it["weight"],
             it["classes"], it["races"], "\n".join(it["flags"]) or None, it["stats_text"] or None, it["notes"], it["focus"]))
        iid = cur.lastrowid
        db.executemany("INSERT INTO item_stats VALUES(?,?,?)", [(iid, k, v) for k, v in it["stats"]])
        db.executemany("INSERT INTO item_drops VALUES(?,?,?)", [(iid, z, m) for z, m in it["drops"]])
        db.executemany("INSERT INTO item_quests VALUES(?,?)", [(iid, q) for q in it["quests"]])
        db.executemany("INSERT INTO item_crafts VALUES(?,?,?)", [(iid, t, n) for t, n in it["crafts"]])
    db.executemany("INSERT INTO icons VALUES(?,?)", sorted(icons.items()))
    spell_keys = set()
    for sp in spells:
        key = item_key(sp["name"])
        if key in spell_keys:
            continue
        spell_keys.add(key)
        db.execute("INSERT INTO spells(key, name, icon_id, description, classes, mana, cast_time, recast_time, duration, "
                   "target_type, spell_type, resist, skill, range, effects, msg_you, msg_other, msg_fades) "
                   "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                   (key, sp["name"], sp["icon_id"], sp["description"], sp["classes"], sp["mana"], sp["cast_time"],
                    sp["recast_time"], sp["duration"], sp["target_type"], sp["spell_type"], sp["resist"], sp["skill"],
                    sp["range"], sp["effects"], sp["msg_you"], sp["msg_other"], sp["msg_fades"]))
    db.executemany("INSERT INTO spell_icons VALUES(?,?)", sorted((spell_icons or {}).items()))
    for a in aas:
        db.execute("INSERT INTO aas(key, name, category, class_name, ranks, cost, description, requirements, refresh, "
                   "auto_granted) VALUES(?,?,?,?,?,?,?,?,?,?)",
                   (item_key(a["name"]), a["name"], a["category"], a["class_name"] or None, a["ranks"], a["cost"] or None,
                    a["description"], a["requirements"] or None, a["refresh"] or None, int(a["auto_granted"])))
    for z in zones:
        cur = db.execute("INSERT INTO zones(name, page, short_name, levels, monsters, npcs, spawn_timer, succor, zem, "
                         "min_level, era) VALUES(?,?,?,?,?,?,?,?,?,?,?)",
                         (z["name"], z["page"], z["short_name"] or None, z["levels"] or None, z["monsters"] or None,
                          z["npcs"] or None, z["spawn_timer"] or None, z["succor"] or None, z["zem"] or None,
                          z["min_level"] or None, z.get("era") or None))
        keys = {zone_key(a) for a in z["aliases"]} | {zone_key(z["page_title"])}
        if z["short_name"]:
            keys.add(z["short_name"])
        db.executemany("INSERT OR IGNORE INTO zone_aliases VALUES(?,?)", [(k, cur.lastrowid) for k in keys])
    db.executemany("INSERT INTO zone_links VALUES(?,?,?,?,?)", links)
    db.executemany("INSERT INTO zone_notes VALUES(?,?,?,?,?)", notes)
    # Named: on the zone page's notable/rare NPC list.
    rare = {}
    for z in zones:
        names = {n.strip().lower() for n in re.split(r"[;,]", z["npcs"] or "") if n.strip()}
        rare.setdefault(zone_key(z["page_title"]), set()).update(names)
    alias_keys = {k for (k,) in db.execute("SELECT key FROM zone_aliases")}
    # A renamed zone goes by its old name too (mark_replaced), so mobs filed under the old name go to
    # the old page: "Firiona Vie"'s named aren't Tomar's Terrorfields'.
    old_page = old_pages(zones)
    for m in mobs:
        for target, label in m["zones"]:
            # [[Freeport|West Freeport]]: the label names the zone when it's one we know.
            zk = zone_key(label) if label and zone_key(label) in alias_keys else zone_key(target)
            cur = db.execute("INSERT INTO named(name, page, zone_key, level, respawn, race, class, location, rare, notes) "
                             "VALUES(?,?,?,?,?,?,?,?,?,?)",
                             (m["name"], m["page"], old_page.get(zk, zk), m["level"] or None, m["respawn"] or None,
                              m["race"] or None, m["class"] or None, m["location"],
                              int(m["name"].lower() in rare.get(zk, set())), m.get("notes")))
            db.executemany("INSERT INTO named_locs VALUES(?,?,?,?,?)", [(cur.lastrowid, *sp) for sp in m["spots"]])
    db.executemany("INSERT INTO quests(name, page, era, text) VALUES(?,?,?,?)",
                   [(q["name"], q["page"], q["era"], q["text"]) for q in quests])
    if trio:
        write_trioforge(db, *trio)
    db.execute("INSERT INTO items_fts(items_fts) VALUES('rebuild')")
    meta = {
        "schema_version": str(SCHEMA_VERSION),
        "source": SITE,
        "scraped_at": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "items": str(len(seen)),
        "icons": str(len(icons)),
        "spells": str(len(spell_keys)),
        "spell_icons": str(len(spell_icons or {})),
        "aas": str(len(aas)),
        "zones": str(len(zones)),
        "zone_links": str(len(links)),
        "mobs": str(len(mobs)),
        "quests": str(len(quests)),
        "credit": "Item, spell, AA, zone and quest data and icons from the EverQuest Legends Wiki (eqlwiki.com) and its "
                  "contributors.",
        "credit_eqlsource": "Dungeon level bands and ZEM from " + EQLS_CREDIT + ", freely usable with attribution.",
        **({"credit_trioforge": TRIOFORGE_CREDIT, "trioforge_rules": str(len(trio[0])), "trioforge_trios": str(len({k[0] for k in trio[2][1]})),
            "trioforge_items": str(len(trio[1]))} if trio else {}),
        "license": "Text and data: CC BY-SA 4.0 (https://creativecommons.org/licenses/by-sa/4.0/), from the "
                   "EverQuest Legends Wiki (eqlwiki.com) and its contributors, TrioForge and EQL Source as credited. "
                   "Icons are Daybreak Game Company's game art.",
        **stats,
    }
    db.executemany("INSERT INTO meta VALUES(?,?)", meta.items())
    db.execute(f"PRAGMA user_version={SCHEMA_VERSION}")
    db.commit()
    db.execute("VACUUM")
    db.close()
    os.replace(tmp, out_path)


def rule_value(v):
    """A rule's value as text: '75', 'base + ...', '1: 2, 2: 5, 3: 10', 'ATK, DEX'."""
    if isinstance(v, bool):
        return "yes" if v else "no"
    if isinstance(v, dict):
        return ", ".join(f"{k}: {rule_value(x)}" for k, x in v.items())
    if isinstance(v, list):
        return ", ".join(rule_value(x) for x in v)
    return str(v)


def fetch_trioforge(f):
    rules = f.get(TRIOFORGE_RAW + "rules/rules.json")["rules"]
    catalog = f.get(TRIOFORGE_RAW + "derived/catalog.json")["items"]
    return rules, list(catalog.values()) if isinstance(catalog, dict) else catalog, trio_kits(f)


def trio_kits(f):
    """Each class trio's best gear, from the release's solved kits: for the trio's recommended race,
    per role (melee / castertank / caster) the best-scoring weapon setup, at tiers 0, 4 and 10.
    With each slot's runner-ups (runnerups/<role>.json: the next best items for that slot with the
    rest of the kit kept, and how much kit score each gives up).
    Returns (items: [(name, source)], kits: [(trio, role, tier, race, setup, score, kit, alts)])."""
    import io
    import tarfile
    data = f.get(TRIOFORGE_RELEASE, binary=True, delay=2.0)
    rows, item_ids = [], {}
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as tar:
        names = {m.name: m for m in tar.getmembers() if m.isfile()}
        trios = sorted({n.split("/")[0] for n in names if n.count("/") == 1 and n.endswith("/defaults.json")})
        for trio in trios:
            read = lambda n: json.load(tar.extractfile(names[f"{trio}/{n}"]))
            race = read("defaults.json").get("race")
            w = read("wiki-own.json")  # items the wiki confirms; each class's own buffs (the site's default)
            places, items = w["places"], w["items"]
            best = {}  # (role, tier) -> (score, setup, kit index)
            for sc in w["scenarios"]:
                r, role, tier, setup, kit, score = sc[0], sc[1], sc[2], sc[3], sc[4], sc[5]
                if r == race and (role, tier) not in best or (r == race and score > best[(role, tier)][0]):
                    best[(role, tier)] = (score, setup, kit)
            runnerups = {}
            for role in {r for r, _ in best}:
                n = f"{trio}/runnerups/{role}.json"
                if n in names:
                    ru = json.load(tar.extractfile(names[n]))
                    for view in ru["views"]:  # [tier, race, setup, per place: [[item index, score change], ...]]
                        runnerups[(role, view[0], view[1], view[2])] = (ru["places"], ru["items"], view[3])
            for (role, tier), (score, setup, kit) in sorted(best.items()):
                parts = []
                for slot, idx in zip(places, w["kits"][kit]):
                    if idx is None or idx < 0:
                        continue
                    it = items[idx]  # key, name, slots, tier_rule, arrival, source, evidence, deity
                    iid = item_ids.setdefault((it[1], it[5]), len(item_ids) + 1)
                    parts.append(f"{slot}:{iid}")
                alts = []
                if (role, tier, race, setup) in runnerups:
                    ru_places, ru_items, per_place = runnerups[(role, tier, race, setup)]
                    for slot, options in zip(ru_places, per_place):
                        opts = []
                        for idx, delta in options or []:
                            if idx is None or idx < 0:
                                continue
                            it = ru_items[idx]
                            iid = item_ids.setdefault((it[1], it[5]), len(item_ids) + 1)
                            opts.append(f"{iid}/{-float(delta):.2f}")
                        if opts:
                            alts.append(f"{slot}:" + ",".join(opts))
                rows.append((trio, role, tier, race, setup, round(float(score), 2), " ".join(parts), " ".join(alts) or None))
    return sorted(item_ids, key=item_ids.get), rows


def write_trioforge(db, rules, catalog, kits=((), ())):
    kit_items, kit_rows = kits
    db.executemany("INSERT INTO trio_items VALUES(?,?,?)", [(i + 1, n, src) for i, (n, src) in enumerate(kit_items)])
    db.executemany("INSERT INTO trio_kits VALUES(?,?,?,?,?,?,?,?)", kit_rows)
    db.executemany("INSERT INTO rules VALUES(?,?,?,?,?,?,?,?,?)",
                   [(r["id"], r["title"], rule_value(r.get("value")), r.get("unit"), r.get("seal"),
                     "; ".join(f'{s.get("kind")}: {s.get("ref")}' for s in r.get("source", [])), r.get("date"),
                     r.get("status"), r.get("notes")) for r in rules])
    # Join on the wiki page the item came from; both sides were built from the same pages.
    by_page = {page: iid for iid, page in db.execute("SELECT id, page FROM items WHERE page IS NOT NULL")}
    by_key = {key: iid for iid, key in db.execute("SELECT id, key FROM items")}
    matched = 0
    for it in catalog:
        title = (it.get("wiki") or {}).get("title") or it.get("name")
        iid = by_page.get(title) or by_key.get(item_key(it.get("name", "")))
        if iid is None:
            continue
        matched += 1
        ev = it.get("evidence") or {}
        reasons = "\n".join(r.get("text", "") for r in ev.get("reasons", []) if r.get("text"))
        db.execute("INSERT OR REPLACE INTO item_evidence VALUES(?,?,?)", (iid, ev.get("level", "unknown"), reasons or None))
        db.execute("DELETE FROM item_effects WHERE item_id = ?", (iid,))
        db.executemany("INSERT INTO item_effects VALUES(?,?,?)",
                       [(iid, e.get("kind"), e.get("name")) for e in it.get("effects", []) if e.get("name")])
    print(f"  TrioForge: {len(rules)} rules, {matched}/{len(catalog)} catalog items matched to wiki items, "
          f"{len({k[0] for k in kit_rows})} trios' kits ({len(kit_items)} items)", flush=True)


def page_text(f, title):
    doc = f.api(action="query", prop="revisions", rvprop="content", rvslots="main", titles=title, redirects="1")
    revs = doc["query"]["pages"][0].get("revisions")
    return revs[0]["slots"]["main"].get("content", "") if revs else ""


def build_world(f):
    print("AAs...", flush=True)
    aas = parse_aas(page_text(f, "Alternate Advancement"))
    print(f"  {len(aas)} AAs", flush=True)

    print("Zones...", flush=True)
    ids = enumerate_category(f, "Category:Zones")
    redirects = fetch_redirects(f, ids)
    eras = fetch_eras(f, ids)
    zones, links = [], []
    for title, text, _ts in fetch_pages(f, ids):
        if "cleanup" in title.lower():  # editors' drafts filed under Category:Zones
            continue
        zs = parse_zone(title, text, redirects.get(title, []))
        for z in zs:
            z["era"] = eras.get(title, "")
        zones += zs
        if zs:
            for to in zs[0]["adjacent"]:
                links.append((zone_key(title), zone_key(to), "walk", "eqlwiki", None))
    mark_replaced(zones)
    # The old page's own links ("Firiona Vie"'s adjacent zones) are the old page's, not the new
    # zone's - which goes by that name too. Links *to* the old name from pages not yet updated
    # (Lake of Ill Omen's "Firiona Vie") mean the zone you go to, so they're left to find it; the app
    # drops the ones the game's maps contradict (Timorous Deep's old boat).
    old = old_pages(zones)
    links = [(old.get(a, a), b, *rest) for a, b, *rest in links]
    for src, dst, npc in parse_translocators(page_text(f, "Translocators")):
        links.append((zone_key(src), zone_key(dst), "translocator", "eqlwiki", npc))
    print(f"  {len(zones)} zones from {len(ids)} pages, {len(links)} links", flush=True)

    notes = []
    try:
        doc = f.get(EQLS_ZONES)
        for z in doc["data"]["zones"]:
            notes.append((zone_key(z["title"]), "EQL Source", z.get("levels"), str(z.get("zem") or "") or None, z.get("url")))
        print(f"  {len(notes)} EQL Source zone notes", flush=True)
    except Exception as e:  # optional: the build still works without it
        print(f"  EQL Source unavailable: {e}", flush=True)
    return aas, zones, links, notes


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--limit", type=int, default=0, help="only the first N candidate pages (quick check)")
    ap.add_argument("--refresh", action="store_true", help="ignore cached responses")
    ap.add_argument("--no-icons", action="store_true", help="skip icon downloads")
    ap.add_argument("--no-spells", action="store_true", help="skip spells")
    ap.add_argument("--no-zones", action="store_true", help="skip AAs, zones and EQL Source")
    ap.add_argument("--no-trioforge", action="store_true", help="skip TrioForge's rules and item evidence")
    ap.add_argument("--out", default=OUT)
    a = ap.parse_args()

    f = Fetcher(refresh=a.refresh)
    print("Finding item pages...", flush=True)
    ids = enumerate_item_pages(f)
    if a.limit:
        ids = ids[:a.limit]
    print(f"{len(ids)} candidate pages. Fetching source...", flush=True)

    items, unknown = [], {}
    skipped = 0
    for title, text, _ts in fetch_pages(f, ids):
        it = parse_item(title, text)
        if it is None:
            skipped += 1
            continue
        items.append(it)
        for k in it["unknown"]:
            unknown[k] = unknown.get(k, 0) + 1
    print(f"{len(items)} item pages ({skipped} were only transclusions)", flush=True)
    if unknown:
        print("template fields not parsed yet:", ", ".join(f"{k} ({n})" for k, n in sorted(unknown.items(), key=lambda x: -x[1])))

    icons = {}
    if not a.no_icons:
        wanted = {it["icon_id"] for it in items if it["icon_id"]}
        print(f"Fetching {len(wanted)} icons...", flush=True)
        icons = fetch_icons(f, wanted)

    spells, spell_icons = [], {}
    if not a.no_spells:
        print("Finding spell pages...", flush=True)
        sids = enumerate_pages(f, "Template:Spellpage")
        if a.limit:
            sids = sids[:a.limit]
        print(f"{len(sids)} candidate spell pages. Fetching source...", flush=True)
        for title, text, _ts in fetch_pages(f, sids):
            sp = parse_spell(title, text)
            if sp:
                spells.append(sp)
        print(f"{len(spells)} spell pages", flush=True)
        if not a.no_icons:
            wanted = {sp["icon_id"] for sp in spells if sp["icon_id"]}
            print(f"Fetching {len(wanted)} spell icons...", flush=True)
            spell_icons = fetch_icons(f, wanted, prefix="Spellicon_", label="spell icons")

    aas, zones, links, notes = ([], [], [], []) if a.no_zones else build_world(f)
    mobs = []
    if not a.no_zones:
        print("Mobs with a spawn location...", flush=True)
        for title, text, _ts in fetch_pages(f, enumerate_pages(f, "Template:Namedmobpage")):
            m = parse_mob(title, text)
            if m:
                mobs.append(m)
        print(f"  {len(mobs)} mobs placed", flush=True)

    trio = None
    if not a.no_trioforge:
        print("TrioForge rules and item evidence...", flush=True)
        trio = fetch_trioforge(f)

    quests = []
    if not a.no_zones:
        print("Quests...", flush=True)
        ids = enumerate_category(f, "Category:Quests")
        # Plus pages the category misses: every class's Plane of Sky tests, and any quest TrioForge
        # names as an item's source that has a page of its own.
        extra = [f"{c} Plane of Sky Tests" for c in SKY_TEST_CLASSES]
        if trio:
            extra += [src[7:] for _name, src in trio[2][0] if src and src.startswith("quest: ")]
        seen = set(ids)
        ids += [i for i in page_ids(f, extra) if i not in seen]
        for title, text, _ts in fetch_pages(f, ids):
            text = expand_lsth(f, text)
            q = parse_quest(title, text)
            if q and title.endswith("Plane of Sky Tests"):
                if tests := sky_tests(text):  # the tables, readable: each test's reward and parts
                    q["text"] = tests + "\n\n" + q["text"]
            if q:
                quests.append(q)
        print(f"  {len(quests)} quests", flush=True)

    write_db(items, icons, a.out, {"candidate_pages": str(len(ids))}, spells, spell_icons, aas, zones, links, notes,
             mobs, quests, trio)
    size = os.path.getsize(a.out)
    print(f"\nWrote {a.out}: {len(items)} items, {len(icons)} icons, {len(spells)} spells, "
          f"{len(spell_icons)} spell icons, {len(aas)} AAs, {len(zones)} zones, {len(links)} zone links, "
          f"{size / 1024:.0f} KB")
    print(f"{f.requests} requests to the wiki, {f.cache_hits} answered from the cache")


if __name__ == "__main__":
    main()
