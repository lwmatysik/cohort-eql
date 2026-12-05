#!/usr/bin/env python3
"""Make the project site's help and changelog pages, and its sitemap.

The site (site/, published by .github/workflows/pages.yml) showed docs/HELP.md and CHANGELOG.md by
fetching them in the browser - an empty page to anything that doesn't run scripts, search engines
among them. This writes them out as plain pages instead: help.html and changelog.html, each with
its own title, description and address, its headings linkable (#overlays), and sitemap.xml
listing every page.

The Markdown is turned into HTML by marked, pinned in tools/site/package-lock.json:

    npm ci --prefix tools/site
    python3 tools/site_docs.py _site            # after site/ and the two .md files are in _site
"""

import html
import re
import subprocess
import sys
from datetime import date
from pathlib import Path

BASE = "https://lwmatysik.github.io/cohort-eql/"
ROOT = Path(__file__).resolve().parent.parent
MARKED = ROOT / "tools" / "site" / "node_modules" / ".bin" / "marked"
TEMPLATE = ROOT / "tools" / "site" / "doc-page.html"

PAGES = [
    {
        "source": "docs/HELP.md",
        "out": "help.html",
        "title": "Cohort help - EverQuest Legends log parser, DPS meter, overlays, quests and achievements",
        "description": "How to use Cohort, the free EverQuest Legends log parser: DPS meter, overlays, triggers, "
        "buff timers, gear kits, quests, achievements, /outputfile and maps.",
    },
    {
        "source": "CHANGELOG.md",
        "out": "changelog.html",
        "title": "What's new in Cohort - the EverQuest Legends companion",
        "description": "Every Cohort release: new features and fixes for the free EverQuest Legends log parser, "
        "DPS meter and overlays, for Linux, Windows and macOS.",
    },
]


def slug(text: str) -> str:
    text = re.sub(r"<[^>]+>", "", html.unescape(text)).lower()
    text = re.sub(r"[^a-z0-9]+", "-", text).strip("-")
    return text or "section"


def anchor_headings(body: str) -> str:
    """Give each h2-h4 an id, so a section can be linked to (help.html#overlays)."""
    seen: dict[str, int] = {}

    def add(m: re.Match) -> str:
        base = slug(m.group(3))
        n = seen.get(base, 0)
        seen[base] = n + 1
        return f'<h{m.group(1)} id="{base if n == 0 else f"{base}-{n + 1}"}"{m.group(2)}>{m.group(3)}</h{m.group(1)}>'

    return re.sub(r"<h([2-4])((?:\s[^>]*)?)>(.*?)</h\1>", add, body, flags=re.S)


def render(markdown: str) -> str:
    markdown = re.sub(r"<!--.*?-->", "", markdown, flags=re.S)  # the changelog's notes to contributors
    out = subprocess.run([str(MARKED), "--gfm"], input=markdown, capture_output=True, text=True, check=True)
    return anchor_headings(out.stdout)


def last_changed(path: Path) -> str:
    """The day the file last changed in git (a full clone), else today."""
    try:
        day = subprocess.run(["git", "log", "-1", "--format=%cs", "--", str(path)], cwd=ROOT,
                             capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        day = ""
    return day or date.today().isoformat()


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    site = Path(sys.argv[1])
    if not MARKED.exists():
        print(f"{MARKED} is missing: run  npm ci --prefix tools/site  first", file=sys.stderr)
        return 1
    template = TEMPLATE.read_text(encoding="utf-8")
    dates = {"": last_changed(ROOT / "site" / "index.html")}
    for page in PAGES:
        src = ROOT / page["source"]
        fill = {
            "title": html.escape(page["title"], quote=False).replace('"', "&quot;"),
            "description": html.escape(page["description"], quote=False).replace('"', "&quot;"),
            "url": BASE + page["out"],
            "base": BASE,
            "source": page["source"],
        }
        out = template
        for key, value in fill.items():
            out = out.replace("{{" + key + "}}", value)
        out = out.replace("{{body}}", render(src.read_text(encoding="utf-8")).strip())
        (site / page["out"]).write_text(out, encoding="utf-8")
        dates[page["out"]] = last_changed(src)
        print(f"{page['out']}: from {page['source']}")
    urls = "".join(f"  <url><loc>{BASE}{path}</loc><lastmod>{day}</lastmod></url>\n" for path, day in dates.items())
    (site / "sitemap.xml").write_text(
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n' + urls + "</urlset>\n",
        encoding="utf-8")
    print(f"sitemap.xml: {len(dates)} pages")
    return 0


if __name__ == "__main__":
    sys.exit(main())
