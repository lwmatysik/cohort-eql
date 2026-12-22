// Cohort's phone view. Everything shown goes in as text, never as HTML.
"use strict";
(() => {
  const $ = id => document.getElementById(id);
  const el = (tag, cls, text) => {
    const e = document.createElement(tag);
    if (cls) e.className = cls;
    if (text !== undefined) e.textContent = text;
    return e;
  };
  const load = (k, or) => { try { return JSON.parse(localStorage.getItem(k)) ?? or; } catch { return or; } };
  const save = (k, v) => { try { localStorage.setItem(k, JSON.stringify(v)); } catch { /* private browsing */ } };

  // The code stays in the address (the part after # is never sent), so a home screen shortcut keeps it.
  if (location.hash.length > 1) save("code", location.hash.slice(1));
  const code = load("code", "");
  addEventListener("hashchange", () => location.reload());  // scanned again with the page still open
  const auth = { Authorization: "Bearer " + code };
  let device = load("device", "");
  if (!device) save("device", device = Array.from(crypto.getRandomValues(new Uint8Array(12)), b => b.toString(16).padStart(2, "0")).join(""));

  let layout = load("layout", null);  // [{type, rows, mode, ..., half}]
  let catalog = null, editing = false, skew = 0;
  const now = () => Date.now() + skew;  // the computer's clock

  // ---- drawing ----
  const clock = s => {
    s = Math.max(0, s);
    const h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60, two = n => String(n).padStart(2, "0");
    return h ? `${h}:${two(m)}:${two(s % 60)}` : `${m}:${two(s % 60)}`;
  };
  const ago = ms => {
    const m = Math.floor(ms / 60000);
    return m < 1 ? "now" : m < 60 ? `${m}m` : m < 1440 ? `${Math.floor(m / 60)}h ${m % 60}m` : `${Math.floor(m / 1440)}d`;
  };
  const pair = (l, r, cls) => {
    const p = el("div", "pair" + (cls ? " " + cls : ""));
    p.append(el("span", "", l), el("span", "", r ?? ""));
    return p;
  };
  function graph(g) {
    const ns = "http://www.w3.org/2000/svg", svg = document.createElementNS(ns, "svg");
    svg.setAttribute("viewBox", "0 0 100 40");
    svg.setAttribute("preserveAspectRatio", "none");
    const line = (v, colour, fill) => {
      if (!v.length) return;
      const pts = v.map((y, i) => `${(i * 100 / Math.max(1, g.n - 1)).toFixed(2)},${(39 - 38 * y / g.peak).toFixed(2)}`);
      const p = document.createElementNS(ns, "path");
      p.setAttribute("d", "M" + pts.join("L") + (fill ? `L${((v.length - 1) * 100 / Math.max(1, g.n - 1)).toFixed(2)},40L0,40Z` : ""));
      p.setAttribute("fill", fill ? colour : "none");
      if (fill) p.setAttribute("fill-opacity", ".2");
      else { p.setAttribute("stroke", colour); p.setAttribute("stroke-width", "2"); p.setAttribute("vector-effect", "non-scaling-stroke"); }
      svg.append(p);
    };
    line(g.b, g.c2, false); line(g.a, g.c, true); line(g.a, g.c, false);
    return svg;
  }
  let moving = [];  // [function(now)]: what changes with the clock alone
  function draw(tile) {
    const d = tile.data, out = [];
    tile.moving = [];
    if (!d) out.push(el("div", "empty", "…"));
    else {
      if (d.rows && !d.head && !d.nums || d.empty) out.push(el("div", "cap", named(tile.w)));  // which list is this?
      if (d.bar !== undefined) {
        const b = el("div", "xp"), i = el("i");
        i.style.width = d.bar * 100 + "%";
        b.append(i); out.push(b);
      }
      if (d.head) { const h = pair(d.head.l, d.head.r, "head"); if (d.head.live) h.firstChild.className = "live"; out.push(h); }
      if (d.nums) {
        const n = el("div", "nums");
        for (const [v, l] of d.nums) { const c = el("div"); c.append(el("b", "", v), el("small", "", l)); n.append(c); }
        out.push(n);
      }
      if (d.clock) {
        const c = el("div", "clock", d.clock === "played" ? d.played ?? "—" : "");
        if (d.clock !== "played") tile.moving.push(() => { c.textContent = new Date().toLocaleTimeString([], { hour: "numeric", minute: "2-digit" }); });
        out.push(c);
        if (d.clock !== "local") out.push(el("div", "sub", d.clock === "played" ? "played" : `Played ${d.played ?? "—"} this session`));
      }
      if (d.sub) {
        const s = el("div", "sub", d.sub);
        if (d.since) tile.moving.push(t => { s.textContent = `${d.sub} · ${ago(t - d.since)}`; });
        out.push(s);
      }
      if (d.graph) out.push(graph(d.graph));
      if (d.text) out.push(el("div", "text", d.text));
      for (const r of d.rows ?? []) {
        const row = el("div", "row " + [r.t, r.bad && "bad", r.done && "done", r.f !== undefined && "fill"].filter(Boolean).join(" "));
        const p = pair(r.l, r.r);
        if (r.f !== undefined) { const i = el("i"); i.style.width = Math.max(1.5, r.f * 100) + "%"; i.style.background = r.c; row.append(i); }
        if (r.start) {
          const i = el("i", "thin");
          row.append(i);
          tile.moving.push(t => { i.style.width = Math.min(1, Math.max(0, (r.end - t) / Math.max(1, r.end - r.start))) * 100 + "%"; });
        }
        if (r.end) tile.moving.push(t => {
          p.lastChild.textContent = r.done || (r.start && t >= r.end) ? "up!" : clock(Math.ceil((r.end - t) / 1000));
          p.classList.toggle("soon", !!r.soon && r.end - t < r.soon);
        });
        if (r.since) tile.moving.push(t => { p.lastChild.textContent = ago(t - r.since); });
        row.append(p); out.push(row);
      }
      if (d.empty) out.push(el("div", "empty", d.empty));
    }
    tile.body.replaceChildren(...out);
    tile.moving.forEach(f => f(now()));
  }
  setInterval(() => { if (!document.hidden) for (const t of tiles) t.moving.forEach(f => f(now())); }, 250);

  // ---- the board ----
  let tiles = [];
  const typeOf = w => catalog?.types.find(t => t.id === w.type);
  const named = w => {
    const t = typeOf(w), m = t?.modes.find(x => x[0] === w.mode);
    return (t?.name ?? w.type) + (m && m !== t.modes[0] ? ` · ${m[1]}` : "");
  };
  function build() {
    const old = new Map(tiles.map(t => [t.w, t.data]));
    tiles = layout.map(w => {
      const box = el("section", "tile" + (w.half ? " half" : "")), bar = el("div", "bar"), grip = el("div", "grip");
      const tile = { w, box, body: el("div"), data: old.get(w), moving: [] };
      grip.append(el("b", "", "⠿"), el("span", "", named(w)));
      const button = (text, label, f) => { const b = el("button", "", text); b.type = "button"; b.title = label; b.setAttribute("aria-label", `${label}: ${named(w)}`); b.onclick = f; bar.append(b); };
      bar.append(grip);
      const at = layout.indexOf(w);
      button("↑", "Move up", () => move(at, at - 1));
      button(w.half ? "½" : "1", w.half ? "Make it wide" : "Make it narrow", () => { w.half = !w.half; keep(false); });
      button("⚙", "Options", () => options(w));
      button("✕", "Remove", () => { layout.splice(layout.indexOf(w), 1); keep(true); });
      box.append(bar, tile.body);
      box.tile = tile;
      draw(tile);
      return tile;
    });
    $("board").replaceChildren(...tiles.map(t => t.box));
    if (!layout.length) $("board").append(el("p", "empty", "Nothing here yet: tap Edit, then Add widget."));
  }
  function keep(reconnect) { save("layout", layout); build(); if (reconnect) connect(); }
  function move(from, to) {
    if (to < 0) return;
    layout.splice(to, 0, ...layout.splice(from, 1));
    keep(true);
  }
  const sort = new Sortable($("board"), {
    handle: ".grip", draggable: ".tile", ghostClass: "ghost", animation: 150, disabled: true, forceFallback: true, fallbackTolerance: 4, scrollSensitivity: 80,
    onEnd: () => { layout = [...$("board").children].filter(b => b.tile).map(b => b.tile.w); keep(true); },
  });
  $("edit").onclick = () => {
    editing = !editing;
    document.body.classList.toggle("editing", editing);
    $("edit").textContent = editing ? "Done" : "Edit";
    $("edit").setAttribute("aria-pressed", editing);
    $("tools").hidden = !editing;
    sort.option("disabled", !editing);
  };

  // ---- the sheet: adding, options, layouts ----
  function sheet(title, fill) {
    $("sheet").querySelector("h2").textContent = title;
    const body = $("sheet-body");
    body.replaceChildren();
    fill(body);
    if (!$("sheet").open) $("sheet").showModal();
  }
  const choice = (into, name, help, f) => {
    const b = el("button", "choice", name);
    b.type = "button";
    b.append(el("small", "", help));
    b.onclick = () => { $("sheet").close(); f(); };
    into.append(b);
  };
  $("add").onclick = () => catalog && sheet("Add a widget", body => {
    if (layout.length >= catalog.max) return body.append(el("p", "", `That's the most there can be (${catalog.max}): remove one first.`));
    for (const t of catalog.types) choice(body, t.name, t.help, () => { layout.push(structuredClone(t.start)); keep(true); tiles.at(-1).box.scrollIntoView({ block: "center" }); });
  });
  $("load").onclick = () => catalog && sheet("Load a layout", body => {
    body.append(el("p", "sub", "This replaces what's on this device. Your overlays on the computer don't change."));
    const list = (title, all) => {
      if (!all.length) return;
      body.append(el("h3", "", title));
      for (const o of all) choice(body, o.name, o.widgets.map(named).join(", "), () => { layout = structuredClone(o.widgets).filter(typeOf); keep(true); });
    };
    list("Your overlays", catalog.yours);
    list("Ready-made", catalog.starters);
  });
  function options(w) {
    const t = typeOf(w);
    if (!t) return;
    let changed = false;
    sheet(t.name, body => {
      const field = (name, input) => { const l = el("label", "field", name); l.append(input); body.append(l); input.onchange = () => { changed = true; input.apply(); }; return input; };
      body.append(el("p", "sub", t.help));
      if (t.modes.length) {
        const s = el("select");
        for (const [id, name] of t.modes) s.add(new Option(name, id, false, id === w.mode));
        s.apply = () => { w.mode = s.value; };
        field("Show", s);
      }
      if (w.rows !== undefined) {
        const s = el("select");
        for (let i = 1; i <= 10; ++i) s.add(new Option(i, i, false, i === w.rows));
        s.apply = () => { w.rows = Number(s.value); };
        field("Rows at most", s);
      }
      if (w.metrics) {
        body.append(el("h3", "", "Up to four numbers"));
        for (const [id, name] of catalog.metrics) {
          const l = el("label", "tick"), c = el("input");
          c.type = "checkbox"; c.checked = w.metrics.includes(id);
          c.onchange = () => {
            if (c.checked && w.metrics.length >= 4 || !c.checked && w.metrics.length <= 1) { c.checked = !c.checked; return; }
            w.metrics = c.checked ? [...w.metrics, id] : w.metrics.filter(m => m !== id);
            changed = true;
          };
          l.append(c, el("span", "", name)); body.append(l);
        }
      }
      if (w.type === "note") {
        const i = el("input"); i.maxLength = 40; i.value = w.label ?? ""; i.apply = () => { w.label = i.value; }; field("Title", i);
        const a = el("textarea"); a.rows = 5; a.maxLength = 400; a.value = w.text ?? ""; a.apply = () => { w.text = a.value; }; field("Text", a);
      }
    });
    $("sheet").addEventListener("close", () => { if (changed) keep(true); }, { once: true });
  }

  // ---- the connection ----
  let ctl = null, retry = 0, retryTimer = 0, heard = 0, linked = false, total = 0, windowBytes = [];
  function state(text, cls) {
    $("state").textContent = text; $("dot").className = cls;
    linked = cls === "on";
    document.body.classList.toggle("lost", !linked);
    if (!linked) $("ping").textContent = "";
  }
  function banner(text) { $("banner").hidden = !text; $("banner").textContent = text ?? ""; }
  const refused = { 401: "This device isn't paired. In Cohort on the computer, open View > Phone or Tablet and scan the code again.",
                    503: "Four devices are connected already, which is the most there can be. Close one and this will connect." };
  function got(bytes) { total += bytes; windowBytes.push([performance.now(), bytes]); }
  async function connect() {
    clearTimeout(retryTimer);
    if (document.hidden) return;
    ctl?.abort();
    const mine = ctl = new AbortController();
    if (!code) { state("Not paired", "off"); banner(refused[401]); return; }
    state(retry ? "Reconnecting" : "Connecting", "");
    try {
      if (!catalog) {
        const r = await fetch("/api/catalog", { headers: auth, signal: mine.signal });
        if (!r.ok) throw r.status;
        const text = await r.text();
        got(text.length); catalog = JSON.parse(text);
        if (!layout) layout = structuredClone((catalog.starters.find(o => o.widgets.some(w => w.type === "meter")) ?? catalog.starters[0]).widgets);
        build();
      }
      const body = JSON.stringify({ device, widgets: layout.map(({ half, ...w }) => w) });
      const r = await fetch("/api/stream", { method: "POST", headers: auth, body, signal: mine.signal });
      if (!r.ok) throw r.status;
      const reader = r.body.getReader(), text = new TextDecoder();
      let buf = "";
      for (;;) {
        const { done, value } = await reader.read();
        if (done) throw 0;
        if (mine !== ctl) return;
        heard = performance.now(); got(value.length);
        if (!linked) { retry = 0; banner(); state("Live", "on"); ping(); }
        buf += text.decode(value, { stream: true });
        for (let end; (end = buf.indexOf("\n\n")) >= 0; buf = buf.slice(end + 2)) {
          const m = JSON.parse(buf.slice(6, end));
          skew = m.now - Date.now();
          for (const { i, d } of m.w ?? []) if (tiles[i]) { tiles[i].data = d; draw(tiles[i]); }
        }
      }
    } catch (e) {
      if (mine !== ctl) return;  // replaced by a newer one
      const why = refused[e];
      state(why ? "Refused" : "Lost: retrying", "off");
      if (why) banner(why);
      else if (retry > 2) banner("Can't reach Cohort. Is it running, with sharing on, and is this device on the same Wi-Fi?");
      retryTimer = setTimeout(connect, why ? 15000 : Math.min(10000, 500 * 2 ** retry++));
    }
  }
  document.addEventListener("visibilitychange", () => {
    if (!document.hidden) { retry = 0; connect(); return; }
    // Out of sight: nothing to send, or to keep the radio awake for, until it's back.
    clearTimeout(retryTimer);
    ctl?.abort();
    ctl = null;
    if (code) state("Paused", "");
  });

  // ---- the footer, always there ----
  const size = b => b < 1000 ? `${Math.round(b)} B` : b < 1e6 ? `${(b / 1000).toFixed(1)} KB` : `${(b / 1e6).toFixed(1)} MB`;
  async function ping() {
    if (document.hidden || !linked) return;
    const t = performance.now();
    try { await (await fetch("/api/ping", { headers: auth, cache: "no-store" })).text(); if (linked) $("ping").textContent = `${Math.max(1, Math.round(performance.now() - t))} ms`; } catch { /* the stream says so */ }
  }
  setInterval(ping, 5000);
  setInterval(() => {
    const t = performance.now();
    windowBytes = windowBytes.filter(x => t - x[0] < 5000);
    $("rate").textContent = `↓ ${size(windowBytes.reduce((n, x) => n + x[1], 0) / 5)}/s`;
    $("total").textContent = `${size(total)} in all`;
    if (linked && t - heard > 25000 && !document.hidden) connect();  // two heartbeats missed
  }, 1000);

  // ---- keeping the screen on ----
  // Phones only offer pages a wake lock over HTTPS, which an address on a home network can't have;
  // but none dims while a video plays, so this plays a silent black one. It takes a tap to start.
  // Safari only counts a video that has sound, isn't muted and doesn't loop (WebKit's
  // HTMLMediaElement::shouldDisableSleep): so no `loop`, but a jump back before the end.
  let lock = null;
  async function awake(on) {
    const video = $("video");
    try {
      if (on && "wakeLock" in navigator) lock = await navigator.wakeLock.request("screen");
      else if (on) await video.play();
      else { video.pause(); await lock?.release(); lock = null; }
    } catch { on = false; }
    $("awake").setAttribute("aria-pressed", on);
    $("awake").textContent = on ? "Screen stays on" : "Keep screen on";
    return on;
  }
  $("video").addEventListener("timeupdate", e => { const v = e.target; if (v.currentTime > v.duration - 3) v.currentTime = 0; });
  $("video").addEventListener("ended", e => { e.target.play().catch(() => awake(false)); });
  $("video").addEventListener("pause", e => {  // stopped by something else (a call, another app's sound): say so
    if (!e.target.ended && !document.hidden && $("awake").getAttribute("aria-pressed") === "true") awake(false);
  });
  $("awake").onclick = async () => { const want = $("awake").getAttribute("aria-pressed") !== "true"; save("awake", await awake(want) && want); };
  const again = () => { if (load("awake", false) && (lock ? lock.released : $("video").paused)) awake(true); };
  document.addEventListener("click", e => { if (e.target !== $("awake")) again(); });
  document.addEventListener("visibilitychange", () => { if (!document.hidden) again(); });

  if (layout) build();
  connect();
})();
