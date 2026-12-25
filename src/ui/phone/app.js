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
  // All that's yours goes through here, encrypted both ways with keys made from the code, which itself
  // is never sent (see PhoneServer.h).
  const random = n => Array.from(crypto.getRandomValues(new Uint8Array(n)), b => b.toString(16).padStart(2, "0")).join("");
  const bytes = text => new TextEncoder().encode(text), words = b => new TextDecoder().decode(b);
  let visit = null;
  async function hello() {
    const r = await fetch("/api/hello", { cache: "no-store" });
    if (!r.ok) throw r.status;
    const { nonce } = await r.json(), mine = random(16);
    const key = way => Uint8Array.from(hmac(code, ["cohort phone 1", way, nonce, mine].join("\n")).match(/../g), x => parseInt(x, 16));
    return { id: `${nonce}.${mine}`, count: 0, out: key("to computer"), in: key("to phone") };
  }
  // The answer, and what opens each part of it in turn.
  async function ask(path, { body, signal } = {}) {
    for (let again = false; ; again = true) {
      const v = await (visit ??= hello().catch(e => { visit = null; throw e; })), n = ++v.count;
      const r = await fetch("/api/ask", { method: "POST", signal, cache: "no-store", body: seal.close(v.out, n, 0, bytes(JSON.stringify({ path, body }))),
        headers: { Authorization: `Cohort ${v.id}.${n}` } });
      let part = 0;
      const open = shut => { const o = seal.open(v.in, n, part++, shut); if (!o) throw "changed on the way"; return words(o); };
      if (r.ok) return { r, open };
      if (r.status !== 401 || again || (await r.json()).error !== "nonce") throw r.status;
      visit = null;  // Cohort's restarted: another, once
    }
  }
  async function whole({ r, open }) {
    const shut = new Uint8Array(await r.arrayBuffer()), text = open(shut), status = +text.slice(0, 3);
    if (status !== 200) throw status;
    return { text: text.slice(4), size: shut.length };
  }
  const get = async (path, how) => whole(await ask(path, how));
  let device = load("device", "");
  if (!device) save("device", device = random(12));

  // Pages of widgets: [{name, widgets: [{type, rows, mode, ..., half}]}]. `layout` is the shown one's.
  let pages = load("pages", null), at = load("page", 0);
  if (!pages && load("layout", null)) pages = [{ name: "Main", widgets: load("layout", null) }];  // from before there were pages
  if (!pages?.[at]) at = 0;
  let layout = pages?.[at].widgets ?? null;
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

  // A zone's lines are fetched once; after that only your spot is sent.
  const maps = new Map();  // key -> its paths, or a promise of them
  function lines(key) {
    if (!maps.has(key)) {
      if (maps.size > 3) maps.delete(maps.keys().next().value);
      maps.set(key, (async () => {
        const { text, size } = await get("map/" + key);
        got(size);
        const m = JSON.parse(text);
        for (const g of m.groups) {
          g.path = new Path2D();
          for (let i = 0; i < g.l.length; i += 4) { g.path.moveTo(g.l[i], g.l[i + 1]); g.path.lineTo(g.l[i + 2], g.l[i + 3]); }
          delete g.l;
        }
        return m;
      })());
      maps.get(key).catch(() => maps.delete(key));
    }
    return maps.get(key);
  }
  function chart(tile, d) {
    const c = el("canvas");
    c.setAttribute("role", "img");
    c.setAttribute("aria-label", `Map with ${d.spots.length} places marked`);
    const paint = async () => {
      let m;
      try { m = await lines(d.key); } catch { return; }
      const W = c.clientWidth, H = c.clientHeight, dpr = devicePixelRatio || 1;
      if (!W) return;
      c.width = W * dpr; c.height = H * dpr;
      const g = c.getContext("2d"), [x0, y0, x1, y1] = m.box;
      let k = Math.min((W - 12) / Math.max(1, x1 - x0), (H - 12) / Math.max(1, y1 - y0)), cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
      if (d.you && tile.w.mode !== "zone") { k = Math.max(k, W / m.near); [cx, cy] = d.you; }
      const band = d.band ?? -1, here = b => band < 0 || b === band;
      for (const mine of [false, true]) for (const s of m.groups) if (here(s.b) === mine) {  // your floor over the others
        g.setTransform(k * dpr, 0, 0, k * dpr, (W / 2 - cx * k) * dpr, (H / 2 - cy * k) * dpr);
        g.lineWidth = 1 / k; g.strokeStyle = s.c; g.globalAlpha = mine ? .9 : .35;
        g.stroke(s.path);
      }
      g.setTransform(dpr, 0, 0, dpr, 0, 0);
      g.font = "12px system-ui, sans-serif"; g.textBaseline = "middle";
      const taken = [];
      for (const [x, y, exit, name, b] of d.spots) {
        const px = W / 2 + (x - cx) * k, py = H / 2 + (y - cy) * k, on = exit || here(b);
        if (px < 0 || py < 0 || px > W || py > H) continue;
        g.globalAlpha = on ? 1 : .4; g.fillStyle = exit ? "#78bef0" : "#ffce54";
        g.beginPath(); g.arc(px, py, 3.5, 0, 7); g.fill();
        if (!on) continue;
        const w = g.measureText(name).width, left = px + 7 + w > W ? Math.max(2, px - 7 - w) : px + 7;
        if (taken.some(t => left < t[0] + t[2] && left + w > t[0] && Math.abs(py - t[1]) < 14)) continue;  // its dot still shows
        taken.push([left, py, w]);
        g.fillText(name, left, py);
      }
      g.globalAlpha = 1;
      if (d.you) {
        g.beginPath(); g.arc(W / 2 + (d.you[0] - cx) * k, H / 2 + (d.you[1] - cy) * k, 6, 0, 7);
        g.fillStyle = "#e0605e"; g.fill(); g.strokeStyle = "#fff"; g.lineWidth = 2; g.stroke();
      }
    };
    new ResizeObserver(paint).observe(c);  // (once now, and when it's turned)
    c.onclick = () => { tile.w.mode = tile.w.mode === "zone" ? "near" : "zone"; save("pages", pages); paint(); };
    return c;
  }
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
      if (d.map) out.push(chart(tile, d.map));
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
  const seen = new WeakMap();  // widget -> what it last showed: there at once when you come back to its page
  const typeOf = w => catalog?.types.find(t => t.id === w.type);
  const named = w => {
    const t = typeOf(w), m = t?.modes.find(x => x[0] === w.mode);
    return (t?.name ?? w.type) + (m && m !== t.modes[0] ? ` · ${m[1]}` : "");
  };
  function build() {
    tiles = layout.map(w => {
      const box = el("section", "tile" + (w.half ? " half" : "")), bar = el("div", "bar"), grip = el("div", "grip");
      const tile = { w, box, body: el("div"), data: seen.get(w), moving: [] };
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
  function tabs() {
    $("pages").hidden = !pages || pages.length < 2 && !editing;
    $("pages").replaceChildren(...(pages ?? []).map((p, i) => {
      const b = el("button", "", p.name);
      b.type = "button"; b.onclick = () => go(i);
      if (i === at) b.setAttribute("aria-current", "page");
      return b;
    }));
    if (!editing || !pages) return;
    const more = el("button", "", "+ Page");
    more.type = "button"; more.onclick = addPage;
    $("pages").append(more);
  }
  function go(i) {
    if (!pages?.[i]) return;
    at = i; layout = pages[at].widgets;
    save("page", at); keep(true); scrollTo(0, 0);
    $("pages").children[at]?.scrollIntoView({ block: "nearest", inline: "nearest" });
  }
  function addPage() {
    if (!catalog) return;
    sheet("Add a page", body => {
      if (pages.length >= 8) return body.append(el("p", "", "That's the most there can be (8): remove one first."));
      const add = (name, widgets) => { pages.push({ name, widgets: structuredClone(widgets).filter(typeOf) }); go(pages.length - 1); };
      choice(body, "Empty", "Add the widgets yourself.", () => add("Page " + (pages.length + 1), []));
      layouts(body, o => add(o.name, o.widgets));
    });
  }
  $("page").onclick = () => sheet("This page", body => {
    const l = el("label", "field", "Name"), i = el("input");
    i.maxLength = 24; i.value = pages[at].name; l.append(i); body.append(l);
    i.oninput = () => { pages[at].name = i.value.trim() || "Page " + (at + 1); save("pages", pages); tabs(); };
    const shift = to => { pages.splice(to, 0, ...pages.splice(at, 1)); go(to); };
    if (at > 0) choice(body, "Move left", "Before " + pages[at - 1].name, () => shift(at - 1));
    if (at < pages.length - 1) choice(body, "Move right", "After " + pages[at + 1].name, () => shift(at + 1));
    if (pages.length > 1) choice(body, "Remove this page", "Its widgets go with it.", () => { pages.splice(at, 1); go(Math.min(at, pages.length - 1)); });
  });
  // Swipe left or right for the next page. (Not from the very edge: that's the browser's own swipe.)
  // Pointer events, on the document: a tile redrawn under your finger would lose touch events.
  let from = null;
  addEventListener("pointerdown", e => {
    from = !editing && e.isPrimary && e.pointerType === "touch" && $("board").contains(e.target) && e.clientX > 24 && e.clientX < innerWidth - 24
      ? [e.clientX, e.clientY, performance.now()] : null;
  });
  addEventListener("pointercancel", () => { from = null; });  // it's a scroll
  addEventListener("pointerup", e => {
    if (!from || !e.isPrimary) return;
    const dx = e.clientX - from[0], dy = e.clientY - from[1];
    if (Math.abs(dx) > 60 && Math.abs(dx) > 2 * Math.abs(dy) && performance.now() - from[2] < 800) go(at + (dx < 0 ? 1 : -1));
    from = null;
  });
  function keep(reconnect) { pages[at].widgets = layout; save("pages", pages); tabs(); build(); if (reconnect) connect(); }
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
    tabs();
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
    body.append(el("p", "sub", "This replaces what's on this page. Your overlays on the computer don't change."));
    layouts(body, o => { layout = structuredClone(o.widgets).filter(typeOf); keep(true); });
  });
  function layouts(body, use) {
    const list = (title, all, use) => {
      if (!all.length) return;
      body.append(el("h3", "", title));
      for (const o of all) choice(body, o.name, o.widgets.map(named).join(", "), () => use(o));
    };
    // Yours come as outlines: the words in the notes are only fetched with the one you pick.
    const whole = async o => { try { use(JSON.parse((await get("layout/" + o.id)).text)); } catch { banner("Couldn't load that layout: try again."); } };
    list("Your overlays", catalog.yours, whole);
    list("Ready-made", catalog.starters, use);
  }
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
    if (!linked) state(retry ? "Reconnecting" : "Connecting", "");  // (another page's widgets: no fuss)
    try {
      if (!catalog) {
        const { text, size } = await get("catalog", { signal: mine.signal });
        got(size); catalog = JSON.parse(text);
        if (!pages) {  // a new device: a page each for the fight, the zone and the week
          pages = ["meter", "map", "raids"].map(t => catalog.starters.find(o => o.widgets.some(w => w.type === t))).filter(Boolean)
            .map(o => ({ name: o.name, widgets: structuredClone(o.widgets) }));
          at = 0; layout = pages[0].widgets;
        }
        tabs(); build();
      }
      const body = { device, touch: navigator.maxTouchPoints > 1, widgets: layout.map(({ half, ...w }) => w) };
      const { r, open } = await ask("stream", { body, signal: mine.signal });
      if (!r.headers.get("Content-Type").startsWith("text/event-stream")) { await whole({ r, open }); throw 0; }  // (why not)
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
          const m = JSON.parse(open(Uint8Array.from(atob(buf.slice(6, end)), c => c.charCodeAt(0))));
          skew = m.now - Date.now();
          if (m.alert) alarm(m.alert);
          for (const { i, d } of m.w ?? []) if (tiles[i]) { seen.set(tiles[i].w, tiles[i].data = d); draw(tiles[i]); }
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
    try { await get("ping"); if (linked) $("ping").textContent = `${Math.max(1, Math.round(performance.now() - t))} ms`; } catch { /* the stream says so */ }
  }
  setInterval(ping, 5000);
  setInterval(() => {
    const t = performance.now();
    windowBytes = windowBytes.filter(x => t - x[0] < 5000);
    $("rate").textContent = `↓ ${size(windowBytes.reduce((n, x) => n + x[1], 0) / 5)}/s`;
    $("total").textContent = `${size(total)} in all`;
    if (linked && t - heard > 25000 && !document.hidden) { state("Reconnecting", ""); connect(); }  // two heartbeats missed
  }, 1000);

  // ---- keeping the screen on ----
  // Phones only offer pages a wake lock over HTTPS, which an address on a home network can't have;
  // but none dims while a video plays, so this plays a silent black one. It takes a tap to start.
  // Safari only counts a video that has sound, isn't muted and doesn't loop (WebKit's
  // HTMLMediaElement::shouldDisableSleep): so no `loop`, but a jump back before the end.
  // Each tap adds five minutes, so a phone left on a desk doesn't run flat; holding the button
  // offers longer. The end is kept, so a reload carries on where it was (from the first tap).
  const video = $("video"), silent = "/awake.mp4", step = 5 * 60000;
  let lock = null, until = load("until", 0), on = false, ringing = false, heardTap = false;
  const forever = 8640000000000000;  // "until I turn it off"
  function label() {
    const left = Math.ceil((until - Date.now()) / 60000);
    $("awake").setAttribute("aria-pressed", on);
    $("awake").textContent = !on ? "Keep screen on" : until === forever ? "Screen on" : left >= 60 ? `Screen on ${Math.floor(left / 60)}h${left % 60 ? ` ${left % 60}m` : ""}` : `Screen on ${left}m`;
  }
  async function awake(end) {
    until = end; save("until", until);
    on = until > Date.now();
    try {
      if (on && "wakeLock" in navigator) { if (!lock || lock.released) lock = await navigator.wakeLock.request("screen"); }
      else if (on) { if (!ringing) await video.play(); }
      else { if (!ringing) video.pause(); await lock?.release(); lock = null; }
    } catch { on = false; }
    label();
  }
  setInterval(() => { if (on && Date.now() >= until) awake(0); else if (on) label(); }, 5000);
  let holding = 0, held = false;
  const choose = () => sheet("Keep the screen on", body => {
    for (const [m, name] of [[15, "15 minutes"], [30, "30 minutes"], [60, "1 hour"], [120, "2 hours"], [240, "4 hours"]])
      choice(body, name, "From now.", () => awake(Date.now() + m * 60000));
    choice(body, "Until I turn it off", "Best on a charger.", () => awake(forever));
    if (on) choice(body, "Turn it off", "The screen goes dark by itself again.", () => awake(0));
  });
  $("awake").addEventListener("pointerdown", () => { held = false; clearTimeout(holding); holding = setTimeout(() => { held = true; choose(); }, 550); });
  for (const e of ["pointerup", "pointerleave", "pointercancel"]) $("awake").addEventListener(e, () => clearTimeout(holding));
  $("awake").addEventListener("contextmenu", e => { e.preventDefault(); clearTimeout(holding); if (!held) { held = true; choose(); } });
  $("awake").onclick = () => {
    if (held) { held = false; return; }
    awake(until === forever && on ? until : (on ? until : Date.now()) + step);
  };

  // ---- alerts: a flash, and a sound ----
  // A phone only plays what a tap started - but that player may then be given something else, as
  // an ad break does. So the sound plays in the silent video's place, and then that goes on.
  const want = load("alerts", { flash: true, sound: false });
  const bell = () => { $("alerts").textContent = want.sound && !heardTap ? "Tap for sound" : "Alerts"; $("alerts").setAttribute("aria-pressed", want.sound); };
  async function ring(url) {
    ringing = true;
    video.src = url;
    try { await video.play(); heardTap = true; } catch { heardTap = false; quiet(); }
    bell();
  }
  function quiet() {  // the sound is over: back to the silent video
    ringing = false;
    video.src = silent;
    if (on && !lock) video.play().catch(() => { on = false; label(); });
  }
  let toasted = 0;
  function alarm(a) {
    if (want.flash) {
      $("flash").hidden = true; void $("flash").offsetWidth; $("flash").hidden = false;
      $("toast").textContent = a.text; $("toast").hidden = false;
      clearTimeout(toasted);
      toasted = setTimeout(() => { $("flash").hidden = $("toast").hidden = true; }, 5000);
    }
    if (want.sound && a.sound) ring(a.sound);
  }
  $("alerts").onclick = () => sheet("Alerts on this device", body => {
    body.append(el("p", "sub", "What Cohort alerts you to on the computer - your triggers, a mez about to break, a buff ending, a named back up - while this page is showing."));
    const tick = (name, key, also) => {
      const l = el("label", "tick"), c = el("input");
      c.type = "checkbox"; c.checked = want[key];
      c.onchange = () => { want[key] = c.checked; save("alerts", want); also?.(c.checked); bell(); };
      l.append(c, el("span", "", name)); body.append(l);
    };
    tick("Flash the screen and say what it is", "flash");
    tick("Play its sound", "sound", yes => { if (yes && catalog) ring(catalog.test); });
    const b = el("button", "", "Try it");
    b.type = "button"; b.onclick = () => { $("sheet").close(); alarm({ text: "This is what an alert looks like", sound: catalog?.test }); };
    body.append(b);
  });

  video.addEventListener("timeupdate", () => { if (!ringing && video.currentTime > video.duration - 3) video.currentTime = 0; });
  video.addEventListener("ended", () => { if (ringing) quiet(); else if (on) video.play().catch(() => { on = false; label(); }); });
  video.addEventListener("error", () => { if (ringing) quiet(); });
  video.addEventListener("pause", () => {  // stopped by something else (a call, another app's sound): say so
    if (!ringing && video.paused && !video.ended && !document.hidden && on && !lock) { on = false; label(); }
  });
  // After a reload the first tap anywhere picks both up again: the time that was left, and the sound.
  document.addEventListener("click", e => {
    if (e.target === $("awake")) return;
    if (until > Date.now() && !ringing && (lock ? lock.released : video.paused)) awake(until);
    else if (want.sound && !heardTap && !ringing && video.paused) video.play().then(() => { if (!on && !ringing) video.pause(); }).catch(() => {});
    if (want.sound && !heardTap) { heardTap = true; bell(); }
  });
  document.addEventListener("visibilitychange", () => { if (!document.hidden && until > Date.now() && !ringing && (lock ? lock.released : video.paused)) awake(until); });
  label(); bell();

  if (layout) { tabs(); build(); }
  connect();
})();
