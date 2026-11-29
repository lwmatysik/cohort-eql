# Changelog

All notable changes to EQ Legends Buddy. Versions follow [Semantic Versioning](https://semver.org).

## Unreleased

<!-- Contributors: add a line here for each user-visible change. -->

## 0.1.0 - 2026-11-29

The first release.

### Combat and your log
- Reads your EverQuest Legends log as it's written - on a worker thread, from a stored checkpoint,
  so history is parsed once (a 150 MB log imports in about two seconds). Understands about 99% of
  a log: combat, loot, progress, chat, the game's own messages, what's done to you, tasks, and
  which spell just landed on whom.
- **Combat**: per-fight and session meters, a fight browser, timelines, per-ability breakdowns,
  procs (with damage per firing and share of your damage), stances and invocations; a floating
  meter that stays over the game (layer-shell on Wayland).
- **Overview** dashboard: pace (XP, AA, kills and coin per hour, time to level), your target, last
  death recap. **Kills** with every death of yours and what hit you; **History** by day; **Live
  feed** with type filters and search (Ctrl+F); **Unparsed** lines.
- **Loot** and item pages: wiki facts, stats at the item's upgrade tier (TrioForge's measured tier
  rules), where it drops and how fast for you.
- **Maps**: every zone map from your game folder in 2D and 3D, your /loc, named spawns.
- **Dungeon Crawl** checklist of rares, live, with an overlay.
- **AAs** from the wiki beside what you've trained.

### Gear
- **Kits**: TrioForge's solved best gear for your class trio (guessed from your spells), per role
  and item tier, with the next three options per slot. With `/outputfile inventory` it shows what
  you're wearing, which kit you're dressed for, and items you already own that the kit ranks
  higher - with the stat trade at both items' real tiers.
- **Treasure Hunt**: a shopping list of gear with every source (drops, quests with the parts to
  hand in, crafting), your kills of what drops it and when it's back, and the zones to go to.

### Alerts and timers
- **Triggers** on any log line: overlay text, sounds, voice, desktop notifications, countdowns with
  a warning; import, export and one-line share codes; make one from an Unparsed line.
- Built-in alerts: kit upgrades and hunt items looted, hunt items that drop where you zoned, named
  mobs down (with respawn), spell and ability timers.
- **Alerts overlay** and **Buffs overlay** (an icon grid of the spells on you, yours or anyone's,
  with time left; detrimental in red; ability cooldowns).
- **Timers**: countdowns, named respawns from the wiki, and your tasks (weekly ones marked).
- **Factions**: every change, per session and all time.
- Six sound packs: Day shift, Night shift, Starship day watch, Starship night watch, Faire,
  Crystal overdrive.

### Assistant
- Ask about the game in plain words; answers come from the wiki, TrioForge and your own log
  (your trio, kit, hunt, factions, tasks), using a local model (Ollama, llama.cpp, LM Studio, vLLM)
  or a hosted one (Claude, OpenAI, Llama API).
