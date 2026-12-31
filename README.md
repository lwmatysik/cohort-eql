# Cohort - a companion for EverQuest Legends

A lightweight, free and open-source companion for **EverQuest Legends** on Linux, Windows and
macOS, written in C++20 with Qt 6 and SQLite. It reads the log file the game already writes and
turns it into a DPS meter, floating overlays, widgets for your phone or tablet, a leveling tracker,
loot and kill history, alerts, buff timers, session stats and a live feed. Runs natively on Linux,
with the game under Wine. No telemetry.

Called EQ Legends Buddy up to 0.1.1.

It works from your log. Nothing is injected into the game and nothing is automated. The only game
files it ever changes are ones you ask it to: your log when you merge or archive it, and your settings
when you restore a backup of them.

## Download

Get the latest release from the project's GitHub **Releases** page (or its site): an AppImage for
any Linux (make it executable and run it), a .deb for Debian 13 (Trixie) and for Ubuntu 26.04
(`sudo apt install ./Cohort-<version>-<distro>-amd64.deb`, which brings in Qt from your
distribution), a portable zip for Windows, and a dmg for macOS (not notarized yet - right-click
the app and choose Open the first time). Then turn on `/log` in game.

## Why another one

EQ Legends Companion and EQ Zera are Electron apps. This does the same core job, and a good deal
more, in a ~10 MB native binary (sound packs and help included). It takes about 0.1% of one CPU core
when idle and 1% in a fight (up to 2% with every overlay open), in about 90 MB of memory of its own
at start and nearer 170 MB after an hour or so of play, drawing with the GPU. (System tools show more: they also count the
toolkit and graphics driver libraries it shares with other programs.) Measured in December 2026 on
Linux, on a Ryzen 9 9950X3D; a slower processor takes a larger share.

Two design choices make that possible:

- **History is parsed once.** The byte offset of the last complete line is stored in SQLite in the
  same transaction as the data parsed from it. A relaunch resumes from that offset, so only new
  bytes are ever read. A 240 MB / 2.9M-line log imports in under a second, the first time only.
- **No regex in the hot path.** Each line family is recognised by cheap anchors (a prefix, a suffix,
  a distinctive infix) and split with `string_view::find`, about 280 MB/s with the SQLite writes,
  understanding ~99% of a real log.

The database holds *results* (encounters with per-actor/per-skill totals, kills, loot, coin, XP),
not raw combat lines, so it stays small (about 26 MB for a 240 MB log). Every save is one
transaction with the log offset in it, and the database is checked and backed up daily, so a
crash or power cut can't cost anything the log doesn't still have.

## Features

- **Search everything** (Ctrl+Shift+F): one box for items, mobs, zones, quests, exaltations, spells
  and AAs - suggestions as you type, Enter for a results page laid out like a web search, each
  result linking to where it lives in the app.
- **Player breakdown**: click a player in a fight for their DPS, total, biggest hit, hit and crit
  rates, how their damage splits across abilities, and their own DPS line. Abilities show their
  spell icons; click one for the spell's card (wiki description, mana, cast/recast, duration,
  resist, classes, effects, messages) with that ability's numbers from the fight.
- **Fight browser**: every fight in the log, newest first, grouped by day; older fights page in
  from SQLite as you scroll, so there's no cap. Search by mob, zone, date or a mix of them:
  `xicotl nov 21`, `yesterday`, `saturday`, `last week`, `since nov 20`, `11/21`, `2026-11-21`.
  A calendar button picks a day (days with fights are bold).
- **Combat**: one fight or the whole session ("Overall"). Outgoing / incoming / healing, everyone
  or just you; per-actor DPS, share, melee hit rate, crit rate and resists; per-ability breakdown;
  DPS over time (you, your group, incoming); damage by mob; enemy healing. Pets fold into their
  owner (toggle), detected from `My leader is ...` / `Attacking ... Master` lines; right-click a
  name to mark or unmark it as your pet.
- **Procs**: item effects, plus your spells that landed with no cast of your own in the 12 seconds
  before (weapon, buff and invocation procs) - fired, per minute, damage per firing, total and share
  of your damage. Spell procs are an inference from the log and are labelled as one.
- **Stances and invocations**: the current pair in the Combat header; each fight records what was
  in effect and every change.
- **Timeline**: one lane per player across a fight - damage (or healing) each second, cast and proc
  markers, kills and deaths, stance and invocation changes. Hover reads a second across every lane;
  click jumps the combat log there.
- **Sharing**: copy a fight (or the session) as one line for EQ chat, as a table for Discord, or as
  an infographic - a picture with your DPS, share and biggest hit, everyone's damage, your abilities
  and the fight over time - or save it as a file. Nothing is uploaded anywhere.
- **Infographic builder** (Combat > Share > Customize Infographic): drag blocks into place, widen
  them, add numbers, lists and your own words, pick the colours, hide other players' names - and put
  a screenshot of the battle in it. The one the game took during the fight goes in by itself, or
  paste, drop or choose any, and zoom in on the part to show.
- **Combat log**: the selected fight's own lines, read back from the game log by byte range when
  you open it - nothing raw is stored.
- **Floating meter**: frameless, always on top, draggable, resizable, adjustable opacity
  (View > Floating Meter, Ctrl+M).
- **Overview**: a dashboard - the current fight's DPS, leveling pace over the last hour (XP per
  10 minutes, time to next level, time per level), your target's history and drops, DPS over
  time, recent drops and kills (with XP per kill), this and last session, and a recap of your
  last death (who and what hit you in the final 15 seconds).
- **Loot, Kills, History**: searchable loot log with item icons, kills per mob, per-day totals.
  Kills also lists every death of yours, with who and what hit you in the last 15 seconds.
- **Item pages**: double-click any loot (Loot tab or the Overview's recent drops) for the item's
  wiki card - stats, class/race, era, merchant value, focus, what it's for, what drops it - beside
  your own history with it: how many, from which mobs, drops per hour of fighting in each zone,
  and looted over time. Upgraded items ("+4") fall back to the base item's page.
  An upgraded item ("Fine Steel Rapier +4") shows its stats at that tier by TrioForge's measured
  rules - a stat gains the larger of a point and a tenth of its base each tier, weapon damage 10%
  a tier, weight 9% less, negatives shrink toward zero; attack and delay stay put - with the
  wiki's base values in brackets, and which sockets are open. Its **exaltation** - the focus,
  click, worn effect or proc it can give up - shows on the page, the card and the Loot tab, green
  when it's new to you or better than yours.
- **Maps**: every Legends zone map in your own game folder, drawn top-down (pan, zoom, map layers,
  height slices for dungeons with stacked floors, labels, clickable zone exits, the wiki's succor
  point, named mobs or every NPC with a spawn point on the wiki - level, respawn, spawn chance and
  how many you've killed on hover, click for the wiki page - and every `/loc` you've typed in that zone) or as a **3D wireframe** in glowing vector
  lines - orbit it, or walk it first-person with W A S D. Map lines rise into wireframe walls that
  can be solid (hidden-line, like early-80s dungeon crawlers) and that you can't walk through
  (ramps and stairs are followed), with a minimap inset, fly-to for named mobs and exits, a slow
  idle orbit, and green, amber, white or red phosphor. Drawn in device pixels, so it stays sharp at
  fractional display scaling. A **World** view shows every Legends zone as a floating miniature
  of its own map, joined by zone-line and translocator arcs, brighter where you've spent time,
  with the route to the picked zone lit up and spelled out in its corner: each zone on the way with
  how far across it to the next zone line (straight lines between the game's own zone-line marks,
  from your `/loc`) and the total on foot. **Go there** makes it your journey, kept as you zone
  along it until you arrive. Beside the map: the zone's levels, ZEM, respawn and notable NPCs
  (wiki), EQL Source's survey for the dungeons it covers, your visits and kills there, every
  connection with **where it's known from** (the game's own map exits, the wiki, or both),
  translocators, druid and wizard ports that land there (from the game's spell file, with class
  and level), and a route from where you are. Right-click any spot, mob or exit to copy a
  `/waypoint` for the game.
- **Dungeon Crawl checklist**: the rares to kill in the dungeon you're in, ticked off live as they
  die (yours or anyone's kill), with level, who got it and when, time left on the three-hour
  instance (or time in, past that), and every crawl you've completed. A run starts with the log's
  "creating instance" line (or your first zone-in), lasts as long as you're in it, survives leaving
  and coming back, and ends at "You have completed the Dungeon Crawl"; "Start over" resets it. The
  rare list is the wiki's plus every named mob your own completed crawls of that dungeon killed,
  and a wiki rare you've completed without is greyed out (a crawl only completes once every rare is
  dead). Double-click a rare to see its spawn on the map. **Ctrl+L** floats the checklist over
  the game, like the meter. Each completed crawl shows the motes it gave, and **Motes by dungeon**
  compares dungeons and difficulties by motes a crawl and an hour.
- **Raids**: this week's raids by difficulty - done, open, or ready for one more piece of loot - the
  Voidling's weekly tasks, Void-Touched Potentials out of three, and the time to the weekly reset.
- **AAs**: every AA on the wiki with ranks, cost per rank, requirements and refresh, next to the
  ones your log shows you training (rank reached, points spent, when).
- **Assistant**: knows your trio, kit, treasure hunt, faction swings, tasks and last death; ask
  "what's my best primary?" and it answers for your trio. Ask about the game in plain words - *where does an evil eye spawn in Lower Guk?*,
  *what drops a Fine Steel Rapier?*, *which crawl rares am I still missing?*, *WIZ/ROG/ENC best
  primary, and the next best?* (a class trio in any spelling brings TrioForge's solved kits for it;
  name a slot too and you get that slot's pick per role and the three runner-ups with how much each
  gives up). Each question looks
  up the most relevant wiki notes on items, spells, AAs, zones, named mobs and quests in a local search
  index (built from the item knowledge in well under a second, no embedding model needed), adds
  a short summary of your own character from the log if you allow it (level, zone, last fight,
  the crawl you're in, your own checklist corrections), and sends both to the model you choose:
  - **local, free**: Ollama, or anything OpenAI-compatible - llama.cpp's `llama-server`,
    LM Studio, vLLM - on your machine or network;
  - **paid APIs**: Anthropic Claude (Messages API), OpenAI, Meta's Llama API, or any other
    OpenAI-compatible service (OpenRouter, Groq...).

  Answers stream in with the notes they drew on (linked to the wiki), tokens in and out, and
  speed. The footer always says where questions go and whether that's billed. API keys can come
  from the environment (`ANTHROPIC_API_KEY`, `OPENAI_API_KEY`, `LLAMA_API_KEY`), be typed for the
  session, or be remembered in the settings file (unencrypted - the dialog says so). A cap on
  answer length keeps paid answers' cost bounded; reasoning models' thinking is kept out of the
  answer (and can be shown). Local reasoning models (Qwen3, DeepSeek-R1) are asked to answer
  without thinking first unless you turn it on - often several times faster; with it on, thinking
  gets its own room, and a model that still thinks itself out of room is asked again without.
- **Kits**: your trio's best gear, solved by [TrioForge](https://trioforge.pages.dev/): for each
  slot the pick and the next three, each with how much of the kit's value it gives up, for any
  role (caster, melee, tank...) and item tier (+0, +4, +10). Your trio is guessed from the spells
  you've been hitting things with (change it if it's wrong). Items you've looted are ticked with
  the best tier you've had, counting combines ("...to create a Fine Steel Scimitar +4"). Type
  `/outputfile inventory` in game and the app reads the file it writes (and again whenever you
  do): a **Wearing** column shows what's in each slot now - green if it's the pick, amber with its
  rank if it's a runner-up, its exaltations in the tooltip - plus which role's kit your gear is
  closest to, and the items you already own (bags, bank, or equipment storage - Inventory >
  Storage > Equipment, where loadouts park gear) that the kit ranks above what you wear, each
  with the stat-by-stat trade at both items' actual tiers ("AC +6; STR, INT, WIS, CHA -15"):
  the kit compares items at one tier, so a lower-tier pick can still lose to what you have on.
- **Quests**: every quest on the wiki, with the way there and which of its items you have. The steps
  you've done tick themselves from the log - NPCs hailed or asked, items handed in, loot, kills - and a
  click on a tick says what you did and when.
- **Treasure Hunt**: a shopping list of gear. Add from Kits (one item, or every missing pick) or
  by name. Each item shows where it comes from (drops, quests with their wiki text, crafting),
  how often you've killed what drops it and when that's back up; "Where to go" ranks zones by how
  many of your items drop there. Quest rewards list what you hand in, each part ticked have/need
  with who drops it and where (every class's Plane of Sky tests included), and "Hunt the parts"
  puts the missing ones on the list. Looting one ticks it off with a fanfare. **Exaltations** too:
  **Find Exaltations** searches every focus, click, worn effect and proc the wiki knows, by effect
  or item, narrowed to what your trio can use and what's new to you or better than yours
  (exaltation storage from the inventory file included), and hunts the item for it.
- **Triggers and alerts**: watch the log for any line (plain text or a regular expression) and
  show text on the alerts overlay, play a sound, say something, pop a desktop notification and/or
  start a countdown (with a warning before it ends). Starter triggers cover tells, deaths, charm
  breaks, summons, invisibility fading, pet buffs and level-ups; build your own from any line on
  the Unparsed tab. Six sound packs: Day shift, Night shift, Starship day watch, Starship night watch, Faire,
  Crystal overdrive. Share triggers as a one-line code (`COH1:...`) or a file, or
  import GINA packages (`.gtp`). A bell in the status bar is do not disturb: one click silences
  them all, here and on your phone, and lists what you missed. Built in, each
  switchable: kit upgrades and hunt items looted, "your hunt items drop here" when you zone in,
  named mobs going down (with their respawn), mez timers (yours and your group's, numbered per mob),
  buffs that didn't take hold ("Blocked by ..."), the buffs you keep up (a warning before they end,
  and when they drop), and spell and ability timers - your spells with a duration count down from
  the moment they land until they wear off, and an ability on cooldown ("You can use the ability
  Harm Touch again in 19 minute(s)...") counts down to ready. Only live lines fire; history never
  does. Your classes changing - a reincarnation, or a class swapped without one - is noticed from
  the log, and you're asked for a `/who`.
- **Alerts overlay**: like the meter, floating over the game: what just fired (fading after a
  while) and every countdown, draining, spell timers with their icons.
- **Buffs overlay** (View > Buffs Overlay, Ctrl+B): every spell on you as an icon tile with the time
  it has left - yours or anyone's, read from each spell's landing and fade messages, durations from
  the item knowledge. Beneficial first (soonest to run out leading), detrimental in red, then your
  abilities' cooldowns. A shade draws down over each tile as its time goes, amber to red over the
  last minute; an ended one lingers a moment. Your own buffs last as long as they do for you (focus
  effects and AAs), learned from when they fade - one that runs longer than expected shows "?" and
  teaches the longer time. When several spells land with the same message ("You feel stronger."),
  the one you just cast is it, else the likeliest your classes cast at your level; right-click >
  **Which spell is this?** settles it for good. **Keep it up** marks a buff you keep up (greyed
  while it's off you, warned before it ends); **Show your buffs on others** adds your buffs on your
  group and pets; a new rank replaces the old one's tile. Tile size, names and cooldowns on the
  right-click menu.
- **Custom overlays** (View > Custom Overlays): your own, put together from widgets - numbers
  (DPS, kills or experience an hour, time to level, coin...), a damage meter, the experience bar,
  countdowns, buffs, the fight, a DPS graph, a clock, your location, a line counter, recent loot,
  plat and Motes of Potential, notes, and **your target's drops** (how often for you, the wiki's
  list, your hunt items and upgrades marked), abilities, procs, recent fights, the zone's map and
  named mobs, your crawl, raid week, to-dos and factions. Start from a ready-made one (grinding,
  group fight, combat detail, camping a named, caster, currency, session, loot hunting, exploring,
  raids and crawls) and share yours as one line of text.
  **View > Overlays Click Through to the Game** lets the mouse through every overlay.
  **View > Show Overlays** can put them all away while the game is minimized, or whenever it isn't the
  window in front, and bring them back with it.
- **Phone or tablet** (View > Phone or Tablet): the same widgets, live in the browser of a device
  beside the keyboard. Scan a code to pair; nothing to install. Swipe between pages, drag widgets
  about on the device, and have your alerts flash and sound there. Off until you turn it on. It's a
  small web server of Cohort's own, listening on one address, for up to four devices on a network
  you've said you trust; view-only and encrypted both ways (ChaCha20-Poly1305) with a key
  from the QR code that's never sent. Chat, raw log lines, settings and inventory files are never
  served. The page itself comes over plain HTTP (no certificate can be had for a home address), so
  it's still not for public Wi-Fi.
- **Timers**: those countdowns, plus every named mob you've seen die with when the wiki says it's
  back up (generic names like "a skeleton" only match their own zone's entry), and the tasks the
  game assigned you, weekly ones with how far into the week they are.
- **Achievements**: from `/outputfile achievements` - what's done and what's left in each category,
  every step and how far along its count is (race, class and deity unlocks included). A short list
  over the game reminds you to export your inventory, spellbook and achievements and type `/who`
  when Cohort's copy is missing or out of date, and ticks each off as you do it.
- **To-do**: your adventurer's to-do list, as a tab and an overlay over the game (Ctrl+T). "Kill",
  "Loot" and "Go to" items tick themselves off when the log says you (or your pet) did it - type
  "kill a greater kobold" and it knows; the rest you tick with a click.
- **Stopwatch** (Ctrl+Shift+T): an overlay with start, pause, laps and reset; it keeps counting
  while Cohort is closed.
- **Log backup** (File > Back Up Log): a copy of the log in a zip, about a twelfth of its size. The log
  is only read, so it's safe while you play.
- **Log archive** (File > Archive Old Log Lines): a log that's grown too big gets its older lines moved
  into zips, each read back and compared before anything leaves the log. Your history stays whole: old
  fights still show their combat log, and a re-import reads the zips too.
- **Game settings backup** (File > Back Up / Restore Game Settings): the game's own options, each
  character's hot buttons and window layout, the login screen, address book and your UI skins in
  one zip - restored on another computer keeping that one's screen settings, or onto another
  character.
- **Factions**: every faction change the log reported, summed per faction for the session and
  all time, with each hit. The game prints changes, not standings, and the tab says so.
- **Title bar**: who's playing - "Cohort - Brannock 50 [SHD/SHM/NEC]", the classes from `/who` (one,
  two or three) or your chosen trio, "?" while they're guessed or may have changed.
- **Status bar**: log size, lines a minute, time since the last log line (it keeps climbing if
  `/log` is off), how much of the log the parser understood, database size, the app's own
  CPU and memory, and what phone sharing sends - each on or off under Settings > Status Bar.
- **Live feed**: every parsed line, filterable by type, with a search box (Ctrl+F). The parser
  reads about 99% of a log: besides combat, loot and progress it knows the game's own messages,
  what's done to you (stunned, rooted, summoned...), tasks, and which spell just landed on whom
  from each spell's own landing and fade messages.
- **Unparsed**: lines the parser doesn't recognise yet, grouped by shape, to drive parser work.
  Double-click one to make a trigger from it.
- Finds logs automatically: Windows install, plus Wine / Lutris / Steam Proton / Bottles prefixes
  on Linux and CrossOver on macOS. Follows whichever character you're playing.

## Help, version and licence

- **Help > Help Documentation** (F1) is the user guide ([docs/HELP.md](docs/HELP.md)), searchable
  (Ctrl+F) with a list of its sections; **What's New** shows [CHANGELOG.md](CHANGELOG.md); **License** shows the licence and every third-party
  notice; **About** gives the version, Qt and display details and the data credits. All of it is
  built into the app, so it works offline. `cohort-eql --version` prints the version.
- One version number for everything: `project(Cohort VERSION x.y.z)` in CMakeLists.txt.
  To release, bump it, add the new section to CHANGELOG.md, and tag the commit `vx.y.z`.
- Contributions are welcome - see [CONTRIBUTING.md](CONTRIBUTING.md) and the
  [Code of Conduct](CODE_OF_CONDUCT.md); security problems go through [SECURITY.md](SECURITY.md).
- Cohort is released under the [BSD 3-Clause License](LICENSE). The data and libraries
  it uses keep their own terms - the wiki and TrioForge data (CC BY-SA 4.0), the sound samples
  (MIT), Qt (LGPL-3.0) - listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Building

### Linux

```sh
# Arch:   sudo pacman -S cmake ninja qt6-base qt6-wayland sqlite layer-shell-qt qt6-multimedia qt6-speech
# Debian: sudo apt install cmake ninja-build qt6-base-dev qt6-wayland libsqlite3-dev liblayershellqtinterface-dev
cmake -S . -B build -G Ninja
ninja -C build
./build/cohort-eql
```

Runs natively on both Xorg and Wayland. The only difference is the floating meter, because
Wayland doesn't let ordinary windows place themselves or stay on top:

| Session | Floating meter |
|---|---|
| Xorg | Always on top, drag anywhere, position remembered |
| Wayland + layer-shell (KDE Plasma, Sway, Hyprland, ...) | An overlay-layer surface, like an OSD: always on top (fullscreen games too), never takes focus, drag to move, position remembered |
| Wayland without layer-shell (GNOME), or built without LayerShellQt | An ordinary window the compositor places; not kept on top |

Optional Qt modules: Multimedia (alert sounds; without it alerts beep), TextToSpeech (spoken
alerts; also needs a voice such as speech-dispatcher), DBus (desktop notifications on Linux;
elsewhere the tray icon shows them).

LayerShellQt is optional at build time (CMake says whether it found it; KDE Plasma already ships
it). The meter's background is per-pixel translucent, so its opacity setting works on Wayland
too. On a desktop
without layer-shell, `EQB_FORCE_X11=1 ./build/cohort-eql` runs through XWayland so the
meter can stay on top. `EQB_VERBOSE=1` prints which display mode is in use.

### Windows / macOS

Install Qt 6.5 or newer (6.8 LTS recommended) with the Multimedia and Speech modules - from the
[Qt online installer](https://www.qt.io/download-qt-installer-oss) or
[aqtinstall](https://github.com/miurahr/aqtinstall) - plus CMake and Ninja (and Visual Studio's C++
tools on Windows). SQLite needs nothing: on these systems CMake downloads its official amalgamation
(hash-checked) and builds it in, with full-text search on.

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=<Qt>/6.8.x/<compiler>   # e.g. msvc2022_64, macos
cmake --build build
```

### Packages and releases

Releases are built locally, by the git hooks, from exactly what's committed:

- **Linux**: an AppImage, built in an Ubuntu 22.04 container (Docker) so it runs on any Linux with
  glibc 2.35 or newer, not just the machine that built it. And a .deb each for Debian 13 and
  Ubuntu 26.04, built in that distribution's container against its own Qt and layer-shell-qt
  (`packaging/linux/deb.Dockerfile`, `cpack`), its tests run there, then installed with apt into a
  fresh container of it and started (`packaging/linux/test-deb.sh`).
- **Windows**: a portable zip (unzip and run), built over SSH on a Windows machine or VM with
  MSVC (`WIN_HOST` / `WIN_PORT` in `.eqb-release.env`; one-time setup in
  `packaging/windows/setup.ps1`).
- **macOS**: a universal dmg, built over SSH on a Mac (`MAC_HOST=you@your-mac` in the git-ignored
  `.eqb-release.env`; the Mac needs only Xcode's command line tools and python3).

Turn the hooks on once per clone with `tools/setup-hooks.sh`. Then, to release:

1. Bump `project(Cohort VERSION ...)` in CMakeLists.txt, move the changelog's
   **Unreleased** notes under the new version, and commit on `main`.
2. Run `tools/release.sh`: it tags `v<version>` and pushes; the pre-push hook checks, builds and
   tests, and builds the packages into `dist/`; then the script makes the GitHub release (notes
   from the changelog, the packages attached) and publishes it. If it stops part way, run it
   again. `packaging/build-release.sh` builds the packages on their own.

The packages carry `data/knowledge.sqlite` (build it with `tools/knowledge/build_knowledge.py`).

GitHub Actions only checks: contributors' pull requests are built and tested on Linux (plus a
sanitizer pass); CodeQL scans the C++, Python and workflows; the privacy check
(`tools/check_privacy.py`, also run by the hooks) keeps keys, emails, home paths, logs and game
files out; dependency review and zizmor guard against risky dependencies and workflow changes.
`pages.yml` publishes the site in `site/` (with the help and changelog) to GitHub Pages.

## Layout

```
src/core/   no GUI dependency: Parser, Tailer, Tracker (encounters/session), Store (SQLite), Engine (worker thread),
            Knowledge (knowledge.sqlite), GameData (maps and spells from the game folder), World (zone graph, routes),
            Rag (the assistant's search index), Raster (the 3D view's software renderer), Kits (TrioForge
            kits: trios, slots, picks and runner-ups), Respawn (the wiki's respawn and duration texts), Seal
            (ChaCha20-Poly1305, for the phone view)
src/ui/     Qt 6 Widgets UI: MainWindow, MeterPanel, OverlayWindow, Pages (tabs), BarList (custom meter
            control), Platform (X11 / Wayland / layer-shell differences), AssistantPage + LlmClient +
            LlmWire (the chat APIs: OpenAI-compatible, Ollama, Claude), Gear (trio, kits, looted
            tiers, treasure hunt), Alerts + AlertOverlay (triggers, sounds, countdowns), KitsPage,
            HuntPage, TimersPage, FactionsPage, TriggersPage; WidgetSpec, WidgetData + CustomOverlay (the
            widgets), PhoneServer (HTTP, pairing, encryption), PhoneView (what each widget sends), HomeNetwork (which
            network this is) and phone/ (the page itself)
tools/      eqb-scan: run a whole log through the pipeline and report speed and coverage
            eqb-rag: build the assistant's index from knowledge.sqlite and try questions against it
            sounds/make_sounds.py: renders the alert sounds (data/sounds), six packs: "day" warm dashboard
            chimes, "night" (the same tunes after hours), "faire" (lute, harp, recorder, horn, bagpipe
            drone, in the old modes) and "overdrive" (rotary organ, overdriven guitar, square lead, brass),
            played with FluidSynth on the FluidR3 GM soundfont (MIT);
            "starship-day" (additive) and "starship-night" (subtractive), synthesized in
            numpy; `--lab DIR` renders every synth voice (additive, subtractive, wavetable) for both
            watches to compare. ZAM plugins (ZaMaximX2, ZamAutoSat) or LSP Plugins finish them.
            The soundfont's licence notice is in data/sounds/NOTICE.txt and installs with the app
tests/      unit tests over real log lines (ctest, or ./build/eqb_tests)
docs/       the user guide the app shows under Help (and the site renders)
packaging/  release builds (AppImage in Docker, macOS dmg over SSH), the app icon, desktop entry,
            Windows version resources
site/       the GitHub Pages site
.github/    checks (CI on pull requests, CodeQL, privacy, workflow review), Pages, issue forms, CODEOWNERS
.githooks/  pre-commit (privacy) and pre-push (privacy, build, tests, release packages) - tools/setup-hooks.sh
```

`eqb-scan <log> [--db out.sqlite] [--unknown N]` is the tool for parser work: it prints lines/s,
how many lines each family claimed, and the most common unrecognised line shapes.

## Item knowledge (`data/knowledge.sqlite`)

Item and spell facts the log can't tell you - item stats, class/race, size and weight, what drops
it, what quests use it, how it's crafted, spell descriptions, mana, cast times, effects, quests,
named mobs, and the icons - come from the
[EverQuest Legends Wiki](https://eqlwiki.com) and its contributors.

```sh
python3 tools/knowledge/build_knowledge.py               # full build (~15 min the first time)
python3 tools/knowledge/build_knowledge.py --limit 200   # quick check
```

The app looks for the file beside its executable, in `share/cohort-eql/` (Linux installs),
in the app bundle's `Resources/` (macOS), in the source tree's `data/` (development builds), or
wherever `EQB_KNOWLEDGE` points; `cmake --install` puts it in the right place. Without it the app
works as before, just without item facts and icons.

The builder is a development tool: the app never contacts the wiki. It reads the wiki's public
API politely (one request at a time with pauses, `maxlag`, backoff) and caches every response
in `.cache/wiki/`, so a rebuild only fetches what changed.

Format choices, measured on the real icon set (787 icons, 40x40):

| icons as | total | |
|---|---|---|
| original PNG | 1,294 KB | |
| **optimised PNG** | **1,010 KB** | **used: Qt decodes it with no plugins** |
| lossless WebP | 558 KB | smallest, but needs Qt's image-formats plugin |
| lossless AVIF | 736 KB | |
| lossy AVIF q80 | 767 KB | larger *and* blurs pixel art |

The output is one read-only SQLite file (items, stats, drops, quests, crafting, icons as blobs,
and a full-text index on names) rather than JSON: it's queried in place, so it costs no memory
until something is looked up, and updating the knowledge is replacing one file.

It also holds the wiki's quest pages (as readable text) and two things from
[TrioForge](https://trioforge.pages.dev)'s data releases, pinned to one release: its **game rules**
(level and stat caps, haste, AC softcap, resists, how item tiers scale - each with how far it can
be trusted and why) and its verdict on **whether each item is in EverQuest Legends** at all (the
wiki also documents Kunark and Velious items the server doesn't have yet). TrioForge's files read
from Daybreak's client (`derived/client/`, `rules/races.json`) are not used.

**Licence:** the wiki's text is CC BY-SA 4.0 ("Unless otherwise noted, all content on EQL Wiki is
licensed under ... CC BY-SA 4.0", per its General disclaimer and About pages), and so is TrioForge's
data; EQL Source's is free to use with credit. So `knowledge.sqlite` can be shared under
**CC BY-SA 4.0**, with the credits it carries in its `meta` table (shown under Help > About). The
icons are Daybreak's game art, outside that licence.

## Zones and maps: where each piece comes from

| | source | shipped? |
|---|---|---|
| Map lines, labels, zone exits (`maps/*.txt`) | **your game folder**, read at runtime | no |
| Port spells, who casts them and at what level (`spells_us.txt`) | **your game folder**, read at runtime | no |
| Zone facts, adjacent zones, translocators, short names, era | EverQuest Legends Wiki, via the builder | in knowledge.sqlite |
| Dungeon level bands and ZEM | [EQL Source](https://eqlsource.com) open data (free to use with credit) | in knowledge.sqlite |
| AA list | EverQuest Legends Wiki | in knowledge.sqlite |
| Where Kunark's raids start (Voidlings, the Chardok door, the Veeshan's Peak wall) | [Garlaanx's "Raid Voidling Locations" video](https://www.youtube.com/watch?v=XPb8cGRVqys), checked against the game's maps | in the code (`src/core/RaidEntrances.h`) |
| Mob spawn points (5,116 mobs; "named" = on the zone's rare/notable list) | EverQuest Legends Wiki mob pages | in knowledge.sqlite |
| Quests (920 pages: giver, start zone, rewards, walkthrough) and mob page notes (faction hits, related quests) | EverQuest Legends Wiki, Category:Quests and mob pages | in knowledge.sqlite; read by the Assistant |
| Game rules (91: caps, formulas, tiering), whether each item is in EQL, and each of the 560 class trios' solved best-gear kits per role and tier with three runner-ups per slot | [TrioForge](https://trioforge.pages.dev) data release (CC BY-SA 4.0; its Nektropos Castle items come from EQ Legends Tools) | in knowledge.sqlite; read by the Assistant |

The game folder is found from the log's location (`.../EverQuest Legends/Logs/` → its parent).
A `/loc` of `Y, X, Z` is drawn at map point `(-X, -Y)`. Connections found by both the game's maps
and the wiki are marked as such; one-source connections are flagged, which is also how the map
files' own gaps (and the wiki's) show up. Kunark and Velious zones (per the wiki's era category)
are greyed and routes go around them.

## Data

- Linux: `~/.local/share/cohort-eql/cohort.sqlite` (and `rag.sqlite`, the assistant's index,
  rebuilt by itself whenever the item knowledge changes), settings in `~/.config/cohort-eql/settings.ini`,
  triggers in `~/.config/cohort-eql/triggers.json`. Your treasure hunt lives in the database
  and survives a re-import.
- Crash safety: WAL, every commit one transaction with the log's offset in it (a failed write
  rolls the whole batch back; the engine retries it before anything newer), the hand-entered
  tables on a `synchronous=FULL` connection. At startup `Store::protect` runs SQLite's
  `quick_check`; a healthy database is backed up daily with `VACUUM INTO` (`.backup-1`, `-2`), a
  damaged one is moved aside and the newest good backup restored, the hunt list salvaged from
  the damaged file, and the log re-read from the backup's offset. Triggers save via `QSaveFile`.
- Archived log lines: zips in `log-archives` beside the database. Positions in a log count from its first
  line ever, archived or not, so archiving changes nothing already stored. The shortened log replaces
  the old one in a single rename, noted in the database beforehand, so a crash leaves one or the other.
- Windows: `%APPDATA%\cohort-eql\`
- macOS: `~/Library/Application Support/cohort-eql/`

After an update that improves the parser, File > Re-import This Log re-reads it from the start.

## Not affiliated

An unofficial fan tool, not affiliated with or endorsed by [Game Jawn](https://www.gamejawn.com/),
the developers of EverQuest Legends, or Daybreak Game Company, its publisher. EverQuest is a
registered trademark of Daybreak Game Company LLC. They say "Go Birds". We say Go Pack Go.
