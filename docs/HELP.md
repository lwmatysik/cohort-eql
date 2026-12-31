# Cohort - Help

Cohort, a companion for EverQuest Legends (called EQ Legends Buddy up to 0.1.1), reads the log
file the game writes and turns it into meters, checklists, alerts and answers. It never touches the game itself: nothing is injected, nothing is automated.

Search this help with the box at the top (**Ctrl+F**; Enter and Shift+Enter step through the
matches), or jump to a section from the list beside it.

## Getting started

1. **Install it.** From the Releases page (or the website): the AppImage runs on any Linux, the
   .deb installs on Debian 13 or Ubuntu 26.04 (`sudo apt install ./Cohort-<version>-<distro>-amd64.deb`
   brings in what it needs), the zip runs on Windows as it is, and the dmg is for macOS.
2. **Turn logging on in game**: type `/log on` (it stays on between sessions).
3. **Start the app.** It finds your logs by itself - a Windows install, or Wine, Lutris, Steam
   Proton and Bottles prefixes on Linux, CrossOver on macOS - and follows whichever character
   you're playing. If it can't find yours, use **File > Open Log File**.
4. The first time it reads a log it imports the whole history (a large log takes a few seconds).
   After that it reads what's new. If Cohort stopped unexpectedly during a fight, it also reads
   that fight again to recover it, without repeating loot or alerts.
5. Optional but worth it: type `/outputfile inventory` in game now and then. The app picks the
   file up by itself and the **Kits** tab then knows what you're wearing and what you own.
   `/outputfile spellbook` tells it which spells you have, so the buffs overlay can name the buffs
   Quick Buff casts (it reads every class's you've exported). `/outputfile achievements` fills the
   **Achievements** tab, and `/who` tells it your level, classes and race. When you switch characters,
   Cohort checks the new character's inventory and spellbooks right away.

   A short list over the game - **Bring Cohort up to date** - shows which of these are missing or
   out of date: the inventory once you've looted something your kit ranks above what you wear (the
   log has every drop, but not what you put on), achievements until you've exported them once, and the
   spellbook and `/who` once each, then only when your classes may have changed (a reincarnation,
   or spells of a class not in your trio). Levelling up doesn't need either: the log says your new
   level, and every spell you scribe ("You have finished scribing...") counts as soon as you do.
   Click a command to copy it, then paste it into the game's chat. Each line goes as soon as the
   game says the file's written (or the `/who` comes back), and the list when it's empty. Right-click > Hide
   puts it away until your next login, the × on a line skips that one for good, and Never Show
   This turns it off (**Settings > Export Reminders** brings it back, every line with it).

The window's title says who's playing: **Cohort - Brannock 50 [SHD/SHM/NEC]** - your level from
the log, your classes from your last `/who` (one, two or three) or the trio you picked on the Kits
tab. A **?** after them means they're guessed, or may have changed since: type `/who`.

**Your classes changing** - a reincarnation, or swapping a class without one - is noticed from the
log: the game's "Class Reincarnation" lines, or spells of a class that isn't in your trio. The
alerts overlay then asks you to type `/who`, and the reminder list asks for a new
`/outputfile spellbook`; the `/who` sets your trio.

The status bar shows the log being read, how many lines a minute are arriving, how long since the
last one (it keeps climbing if `/log` is off), how much of the log the app understood, the
app's own CPU and memory, plus the network use of phone sharing (*Net off* while it's off). Choose what it shows under **Settings > Status Bar**.
Right-click the log's name there to show the file in your file manager or copy its path.

Cohort follows your system's light or dark theme. **Settings > Appearance** picks light or dark
for Cohort alone instead - on Windows 10, whose Windows look is light only, Dark switches to a
dark look of Cohort's own.

**Settings > GPU Drawing > Draw with the GPU** has your graphics card draw the maps - 3D, 2D and the world map -
and the charts' lines, through Vulkan on Linux (Wayland or X11), Metal on a Mac and Direct3D on
Windows, instead of the CPU: they turn, walk and pan more smoothly and leave the CPU free for the
game. It's off unless you turn it on, and switches over at once. If the graphics driver won't
start, or it's a software one (what a virtual machine or a computer without a working graphics
driver has, slower than Cohort's own drawing), Cohort draws on the CPU for the rest of that run,
and the menu says why. Text is always drawn on the CPU either way.

The same menu has three choices for how the GPU draws, each its own toggle:

- **Smooth Edges** (on): the maps multisampled everywhere - the 3D view's edges, and the 2D map
  zoomed in, which the CPU drawing leaves crisp.
- **Smooth Lines** (on): map and chart lines drawn with soft edges and round ends and joins, the
  same on every graphics card. Off, they're the card's own one-pixel lines.
- **Phosphor Glow** (off): a soft glow around the maps' lines, like an old phosphor screen - at its
  best with the 3D view's green, amber or red look.

## Searching everything

The box at the top right of the window (**Ctrl+Shift+F**, or **View > Search Everything**) searches
the whole app at once: items (yours and the wiki's), mobs, zones, quests, exaltations, spells and
AAs. Suggestions drop down as you type - pick one to go straight to it, or press Enter for the
**Search** page, laid out like a web search, with a line or two about each result and links to
where it lives: an item's page, a mob's kills, a zone on the map, a quest, an AA. Click into the
empty box for the searches you ran lately.

## The tabs

- **Overview** - a dashboard: the current fight, your pace over the last hour (XP, AA, kills and
  coin per hour, time to the next level), your target's history and drops, recent drops and kills,
  and what killed you last.
- **Combat** - one fight or the whole session ("Overall"): damage, healing and damage taken per
  person and per ability, DPS over time, procs, stances. Click a fight in the browser for its
  details and its own log lines; share a fight to chat or Discord, or as a picture (see
  [Fight infographics](#fight-infographics)).
  Your pets are recognised by what they say to you, by your pet spells landing on them, and by turning
  up in your fight after you summon - all of them, if you have several (the Summoner Arte). In a group,
  or with other players in the fight, a new pet waits for the first two: cast a pet buff or give an
  order. Right-click a name to mark it as your pet.
  A mob you charm is your pet until the charm ends, by a spell or a weapon's proc: "a rock golem" that
  hits your target is yours, one that hits you isn't. (When two of a kind fight each other the log
  can't tell them apart, so it's all put down as yours.) A fight is yours once you or your pet hits, is hit or
  heals in it - another player's fight going on near you isn't counted.
- **Loot** - everything you looted, searchable. Double-click an item for its page: wiki stats (at
  the item's upgrade tier - "+4" - with the base in brackets), who drops it, where it drops fastest
  for you, and what it's for. An item's page opened by its name alone (from Search, say) counts
  every tier of it you've looted; opened at a tier, that tier. The **Exaltation** column (and the item's page and card) shows the
  effect the item can give up as an exaltation - its focus, click, worn effect or proc - green
  when it's new to you or better than yours. Your **Auction House** sales are in the list too
  (From: *Auction House*, with what reached you after the commission - and which of your
  characters it went to, if another one listed it), and an item's page says how many you've sold
  there and for how much. They don't count as coin looted, so they don't skew your platinum an hour.
- **Kills** - kills per mob, and **Your deaths**: each one with who and what hit you in the last
  15 seconds. Pick a mob for **what it drops for you, and how often**: each item with the kills it
  dropped in ("8 of 175"), the rate (5%), and the range the real rate most likely lies in (3% - 8%,
  90% sure) - few kills give a wide range, more narrow it. Every upgrade tier of an item counts as
  that item. The wiki's drops it's never given you are listed too, greyed, with how unlikely that
  makes them ("never in 14 kills: under 16%"). Double-click an item for its page.
- **History** - experience, kills, fights, loot and coin per day.
- **Maps** - every Legends zone's map from your game folder, in 2D or 3D, with your /loc and named spawns.
  (The folder also holds retail EverQuest's maps - Luclin, the rebuilt Freeport, guild halls - which
  aren't listed, nor are zones Legends hasn't opened yet: search for one by name to see it.)
  Kunark's raids are marked where they start - the Voidling to hail (a purple square), or the
  Chardok door - with the zone's notes naming the raid.
  Pick a zone to look at it: the way there from where you are is listed and drawn on the world map.
  Zone along that way and it becomes your journey (or make it one at once with **Go there**): the
  route stays locked on it as you zone through the ones between ("To Plane of Hate · clear"), and
  clears itself when you arrive. Zone anywhere else and the way you'd only looked at goes. Changed
  your mind? Pick another zone mid-journey and its way is drawn instead; take it (or **Go there**)
  and it's your journey from then. A zone you pick along the way leaves the journey as it is. The
  **[X]** on the route's box drops it. Picking a zone anywhere also moves the world map over it. The
  world map's corner spells the route out - **Your journey
  to ...** - a line per zone with how far across it to the next zone line, and the total on foot:
  straight lines between zone lines on the game's own maps, in game units, from your last `/loc`
  in the zone you're in. A **?** is a stretch the maps can't tell: a zone line they don't mark, or
  a translocator or port (shown as such).
  Click a zone line's label to go to that zone's map; **Ctrl+click** (or Shift+click) a named
  mob's label for its wiki page - a plain click there just moves the map.
  **Display > Breadcrumbs** (off until you turn it on) draws your /loc trail, and the 3D floor
  trusts the places you stood; bind /loc to a key you press often for a good trail.
  - **Copy a waypoint**: right-click a mob, an exit or any spot on the 2D map - or a row in the lists
    of connections and named mobs beside it - and pick **Copy /waypoint ...**. Paste it into the
    game's chat in that zone: it draws a path there and marks your map.
  - **Spawn points** (Display > Spawn points): a kill right after one of your /locs happened about
    where you stood, so those kills, gathered by place, show as rings - red for a named. Hover one for
    what died there and when. Right-click to **confirm** it (pinned, a dot in the middle) or
    **remove** it (until something dies there again). They only come from /locs: make an in-game
    social with `/loc` and an ability you press anyway, and every press drops one.
  - **Copy spawn points** puts a zone's points on the clipboard as one line (`COHZ1:...`) for a
    friend; **Add shared points...** takes theirs, shows what it adds first, and adds them confirmed.
  - **Loot** (beside **Zone**, over the zone's facts): what drops there - the wiki's drop lists and
    what your log has learned there, instances included - with who drops it, how often you've had it,
    and where it stands in your kit (the role you're looking at in Kits; another role's in brackets).
    From your log it learns who drops what (drops the wiki doesn't list too) and **how often**: your
    loot against the kills it saw of that mob there ("Alexa Everling (1 in 3)"; the hover says "4 of
    14 kills"). What you sell on the spot counts as a drop too, greyed and last.
    Your hunt (⚑) and your kit come first. Hover an item for its card at its tier and your history
    with it; right-click to **add it to your treasure hunt** (or take it off), open its **item
    page**, **show its mob on the map**, copy its name or open its wiki page. Filter by name or mob,
    or show only your kit, your hunt, what you've never looted, what you've looted here, or the
    exaltations new to you.
- **Crawl** - the Dungeon Crawl checklist: rares to kill in the dungeon you're in, ticked off as
  they die. Correct the list yourself (right-click) and the app remembers. Below it, every crawl
  you've completed with the motes it gave, and **Motes by dungeon**: for each dungeon and difficulty,
  your average and quickest time, and the motes and fragments a crawl and an hour. It counts what you
  looted during the crawl and from its Reward Chest. Times include any breaks you took.
- **Raids** - this week's raids: which you've done at which difficulty, when each pays one more piece
  a boss (18 hours after the last kill), the Voidling's weekly tasks with your Void-Touched Potentials
  out of three, and how long until the reset (Tuesday, 8 in the morning Pacific). A raid with several
  bosses shows how many are down; hover it for which are still up. It's read from your log, so a raid
  done on another computer isn't here until you merge that log (see *Two computers*).
- **Leveling** - how you level, from your log. The top line compares this run with an earlier one
  on the levels both finished. Then: where you are now (into the level, experience an hour, time
  and kills to the next level, this level against your usual); every run's climb by hours played,
  or the minutes each level took; your best zones for each ten levels (or for AA at the level cap, 55) by
  experience per played hour; levels per day; and each run with its classes and race.
  - Played time counts the gaps between things happening in your log up to ten minutes each, so
    being logged out, AFK or away doesn't count.
  - At level 55, the cap, the log gives no percent, so the time to your next AA is an estimate from how
    long your last few points took.
  - **AA points an hour** is the exception: it's the whole time since you logged in, waits included.
  - A **run** is levels gained one after another. Your level dropping (a reincarnation, or switching
    to a lower class) starts a new one. Jumping up more than a level - play this log didn't see,
    on another computer, say - carries on the same run with those levels missing. Switching back to
    a higher class carries on the run you'd left.
  - Classes and race come from your `/who` lines: type `/who` now and then and each run's known.
  - "With a bonus" is the experience the game said came with a bonus, from an event like the Black
    Friday weekend. It isn't compared against experience without one: the bonus came on whatever
    run you were on then, so the difference would be the run, not the bonus.
- **AAs** - every AA with ranks, costs and requirements, next to what you've trained.
- **Kits** - your class trio's best gear, solved by TrioForge, for each role and item tier, with
  the next three options for every slot (and how much of the kit's value each gives up).
  - Your trio is guessed from the spells you use; change it with the three class boxes.
  - With an inventory file, the **Wearing** column shows what's in each slot (green = the pick,
    amber = a runner-up and its rank), the role your gear is closest to, and the items you already
    own that the kit ranks higher - with the actual stat trade at both items' tiers, because the
    kit compares every item at one tier. The game doesn't log putting gear on, so this is as
    of your last `/outputfile inventory`: the line above the table says when that was, in amber
    once it's three days old.
  - ✓ means you have it (looted, worn, in your bags, bank or equipment storage), ⌖ that it's on
    your treasure hunt.
  - Double-click an item for its page; right-click to add it to your treasure hunt.
- **Treasure Hunt** - your shopping list of gear. For each item: where it comes from (drops,
  quests, crafting), how often you've killed what drops it and when that's back up, and for quest
  rewards the parts you hand in (ticked have/need) with **Hunt the parts**. **Where to go** ranks
  zones by how many of your items drop there. Looting a hunted item plays a fanfare.
  - **Exaltations**: an item's focus, click, worn effect or proc can be taken out and set into
    another item (one at +1 takes a focus, +2 a click, +3 a worn effect, +4 a proc; the effect
    keeps its item's classes). **Find Exaltations...** searches every one the wiki knows, by effect
    or item, narrowed to what your trio can use and what's new to you or better than yours
    (from `/outputfile inventory`, exaltation storage included). **Hunt it** puts its item on your
    hunt, for that exaltation; the **Exaltation** column shows it.
- **Quests** - every quest on the wiki. Search names, items (ones you need or want), quest givers
  and zones; show only your classes' (from your trio) or any class's; sorted by how many zones away
  each starts, with the way there by the wiki's zone connections (walking and translocators).
  - **Items** counts the quest's items you've looted or have in your inventory file
    (`/outputfile inventory`); a quest with all of them is **ready**. Some are steps along the way
    rather than drops.
  - **Track** the ones you're doing (they lead the list); **I turned it in** when you're done with the
    whole quest. **Hunt what's missing** puts the rest on your treasure hunt.
  - A quest's page lays out the wiki's walkthrough: a heading for each part, numbered steps, optional
    steps greyed, warnings in a highlighted box, dialogue as a conversation, and the quest's items
    linked where the steps name them, with ✓ on the ones you have.
  - **Steps tick themselves** when the log shows you did them: hailing or asking an NPC, handing items
    in (not if they're given back, or some are missing), looting what a step wants, a kill. Click a
    step's ✓ to see what you did and when, the past included. An empty ○ means it wasn't seen: click
    it once you've done it, and again to take that back. The log can't show some steps, such as paying
    platinum or going somewhere.
  - Show **Plane of Sky** or **Epics** on their own.
- **Achievements** - from `/outputfile achievements`: by category, how many are done, each one's
  steps, and the counts ("2,167 / 10,000"). The race, class and deity unlocks are under *Untapped
  Potential*. Show the open ones, all, or the done ones, and filter by name or step. One you
  complete after the export ticks itself off from the log ("done (log)"), so there's no need to
  export again for it; type the command again now and then to bring the counts on the rest up to
  date.
- **To-do** - your adventurer's to-do list. Pick what kind of thing it is: **Kill** a mob, **Loot** an
  item or **Go to** a zone tick themselves off when your log says you (or your pet) did it - part of a
  name will do ("Golden Efreeti Boots" is done by looting the +4 ones); **Do** is anything else, for
  you to tick. Double-click to rename, drag to reorder, right-click to change its kind. **Untick
  all** starts a routine again. The to-do overlay (Ctrl+T) shows the list over the game; click an
  item there to tick it.
- **Timers** - countdowns (your triggers, spell, mez and ability timers), named mobs you've seen die
  with when they're back, and your tasks (weekly ones marked with how far into the week they are).
  - A named's respawn is **your time** if you set one (**Set my respawn time...**), else what **your
    kills** show when that's shorter than the wiki says, else **the wiki's**. Your kills count when
    you stayed in the zone between them (a new instance spawns everything fresh), the shortest gap
    once a second one agrees with it; a mob killed twice within a minute has several of itself, so
    it's never learned.
  - Killing a named's **placeholder** (the wiki's word: "orc pawn" for Ambassador Dvinn) starts the
    named's countdown, as its spawn point is cycling again.
  - **Start a timer...** starts a named's countdown by hand - "it died 5 minutes ago" - for a camp
    you arrived at late.
- **Factions** - every faction change the log reported, for this session and all time. The game
  prints changes, not standings, so these are sums of what your log saw.
- **Triggers** - what the app watches for and how it tells you (see below).
- **Assistant** - ask questions about the game (see below).
- **Live feed** - every line as the app understood it. Filter by type, search with **Ctrl+F**
  (Esc clears).
- **Unparsed** - the lines the app doesn't understand yet, grouped by shape. Double-click one to
  make a trigger from it.

## Fight infographics

**Combat > Share** can copy or save the fight as a picture: who did what, your abilities, and DPS
over time, to paste anywhere. Nothing is uploaded. **Share > Customize Infographic** opens a
builder to lay it out your way. Your layout is kept for every fight.

- **Add a block**: drag it from the list onto the picture, or double-click it. There's a title,
  single numbers (DPS, share, biggest hit and more), players, abilities, the graph, a screenshot,
  your own text, and Cohort's line.
- **Move, widen, remove**: drag a block to move it, pull its right edge to widen it, press Delete to
  remove it. Or use the keyboard: arrows pick a block, Alt+arrows move it. Undo takes it back, and
  **Standard Layout** starts over (names you've hidden stay hidden).
- **Options** for the block you click are on the right. Lists show the top few; **Include everyone**
  or **Include all** lifts that. For the whole picture: its background, your colour, and
  **Hide other players' names**.
- Then **Copy Picture** to paste it, or **Save Picture**. The numbers are the fight's as they were
  when you opened the builder, so for a fight still going on, open it again once it's over.

### A screenshot of the battle

Add the **Screenshot** block, then take one in game: look for "Take a screenshot" in the game's own
key settings. One this character took during the fight, or up to a minute after, goes in by itself, even while
the builder is open. **Choose a Screenshot** lists the game's latest ones too, or paste any picture
(Ctrl+V), drop one in, or pick a file.

**Zoom**, **Across** and **Down** choose the part to show. Check it for chat and other players' names
before you share it; zooming in leaves them out. A screenshot belongs to that one fight: the next
starts without, and it's never put in a picture before you've seen it in the builder, nor more of it
than you saw there.

## Overlays

Small always-on-top panels to park over the game. Drag to move, drag the corner to resize,
right-click for opacity, lock and their own options. On Wayland desktops with
layer-shell (KDE Plasma, Sway, Hyprland) they stay above fullscreen games too.

**View > Overlays Click Through to the Game** lets the mouse pass through every overlay to the game
beneath - turn it off again to move one or use its menu.

**View > Show Overlays** chooses when they're up:

- **Always** - as they've always been, unless you choose another.
- **Unless the Game Is Minimized or Closed** - they stay while you use another window, on a second
  screen say.
- **Only While the Game Is in Front** - they go when you switch to another window, and come back with
  the game.

They're always up while you're in Cohort itself, so you can arrange them. Put away like this they keep
counting, and alerts still sound (the bell in the status bar silences those). The menu's last line
says what Cohort sees. Until it has seen the game, or where it can't, the overlays stay up: that's so
on Linux if you run Wine in its native Wayland mode rather than through XWayland, its usual way.

| Overlay | Opens with | Shows |
|---|---|---|
| Floating meter | View > Floating Meter (Ctrl+M) | the current fight's damage |
| Crawl checklist | View > Crawl Checklist (Ctrl+L) | rares still to kill |
| Alerts | View > Alerts Overlay (Ctrl+J) | what just fired, and countdowns |
| Buffs | View > Buffs Overlay (Ctrl+B) | the spells on you, with time left |
| Leveling | View > Leveling Overlay (Ctrl+E) | how far into the level (or the next AA), experience an hour, time and kills to go |
| To-do | View > To-do Overlay (Ctrl+T) | your to-do list: click an item to tick it off |
| Stopwatch | View > Stopwatch (Ctrl+Shift+T) | start, pause, laps and reset - it keeps running while Cohort is closed |
| Your own | View > Custom Overlays | the widgets you pick, stacked |

**Custom overlays** are yours to put together. **View > Custom Overlays > New Overlay** starts from
a ready-made one - *Grinding*, *Group fight*, *Combat detail*, *Camping a named*, *Caster*, *Currency*, *Session*,
*Loot hunting*, *Exploring*, *Raids and crawls* - or an empty
one, and **Edit Overlays** (or right-click an overlay > **Edit This Overlay**) adds, orders and sets
up its widgets. Changes show on the overlay as you make them. The widgets:

| Widget | Shows |
|---|---|
| Numbers | up to four side by side: your DPS or the group's, the fight's length, your damage and share of it, healing and damage taken a second, how often you hit, crit and avoid, your biggest hit, spells resisted, kills (and kills an hour), experience an hour, time to the next level, AA an hour, level, deaths, items looted, coin (and coin an hour), Motes of Potential, damage, time played |
| Damage meter | the fight's damage done, damage taken or healing, by player |
| Abilities | your damage or healing by ability (pets' included), or which mobs are hurting you |
| Procs | what went off by itself this fight: how often, and the damage or healing it did |
| Recent fights | your last fights: your DPS and how long each took |
| Experience bar | how far into the level (or the next AA), the pace, the time and kills to go |
| Countdowns | running timers - all, or only your spells, mezzes, abilities coming back, or respawns and triggers |
| Buffs on you | the spells on you, soonest to end first (all, good or bad) |
| Fight | who you're fighting, for how long, and your share of the damage |
| DPS graph | the fight's damage per second: yours, yours and the group's, or what you took |
| Clock | the time, how long you've played this session, or both |
| Location | the zone and your last `/loc` |
| Line counter | how often a line containing your text has shown up since you started counting ("You have been slain", a named's emote) |
| Recent loot | what you looted last |
| Target's drops | what the mob you're fighting (or last `/con`sidered) drops: how often it has for you, and what the wiki lists - your hunt items marked ⚑, upgrades ▲ |
| Plat and motes | the platinum you've made this session or today - looted, sold on the spot, from items - with plat an hour, and the Motes of Potential (and fragments) you've looted, by tier |
| Map | the zone's map with your last `/loc`, the named mobs and the ways out: around you, or the whole zone. Bind `/loc` to a key you press often and it follows you |
| Named in this zone | the zone's named mobs: counting down to when each is back up, how often you've killed it, and whether it drops something on your hunt ⚑ or an upgrade ▲ |
| Treasure hunt | the items you're still after and who drops them, the ones in this zone first |
| Crawl checklist | the dungeon's named mobs still to kill this crawl, then the ones that are down |
| Raid week | this week's raids by difficulty - done (✓), part done, open, or ready for one more piece of loot - or the Voidling's tasks |
| Last death | what killed you, and the damage in the final seconds by mob or by ability |
| To-do list | your to-do list, what's left first |
| Faction changes | the factions that moved this session, the most first |
| Note | your own text: a reminder, a list, a camp's rotation |

Lists take the room of what's in them; **Fit to Its Widgets** on the right-click menu sizes the
overlay for every list at its longest. **Copy Share Code** puts an overlay on the clipboard as one
line (`COHO1:...`) to paste to a friend; **New Overlay > From a Share Code** adds theirs. A code
only holds widgets and their settings - a counter looks for plain text, never a pattern or script -
and anything this version doesn't know is left out.

The **Buffs overlay** shows every spell on you - yours or anyone's - as an icon with the time it
has left: beneficial first, then detrimental in red. (Your abilities' cooldowns are on the alerts
overlay.) Your own buffs last as long as they do for you - focus effects stretch them - which the
app learns from how long each lasts before it wears off; others' use the wiki's time. When several
spells say the same thing as they land ("You feel stronger.") and you didn't just cast one - Quick
Buff casts without a word - the tile shows the likeliest: one your classes cast at your level,
memorized or in your spellbook (`/outputfile spellbook`). Starting the app brings back what's on
you from the log; time logged out or zoning doesn't count, as in game.

- **The tiles**: a shade draws down over each icon as its time runs out, and the time turns amber
  then red over its last minute. One that just ended lingers greyed for a moment. A **?** means
  one of yours has run longer than Cohort expected - it keeps it until the fade message, and
  learns the longer time.
- **Which spell is this?** - right-click a tile Cohort had to guess and say which it was; it
  remembers for that character, so the same landing message is that spell from then on.
- **Keep it up** - right-click a buff > **Keep ... up**. While it's off you, it waits greyed on the
  overlay; with **Warn before a kept buff ends** (and the built-in alert on) you hear about it
  before it ends and when it drops.
- **Show your buffs on others** - your buffs on your group and pets, a small row per person.
- A new rank of a buff replaces the old rank's tile.
- A buff that **didn't take hold** ("Blocked by ...") never shows, and the built-in alert says so.

## Triggers and alerts

A trigger watches for a line - text it contains, or a regular expression - and can show text on
the alerts overlay, play a sound, speak, pop a desktop notification and start a countdown (with an
optional warning before it ends). In the text, `{1}`, `{2}`... are what the expression's groups
caught and `{line}` is the whole line. "Quiet for" stops a trigger repeating too often.

The starter triggers cover tells, deaths, charm breaks, being summoned, invisibility fading, pet
buffs and level-ups; **Add defaults** brings back any you deleted. Share triggers with **Copy
share code** (one line starting `COH1:`; older `EQB1:` codes still work) or **Export**, and add
someone else's with **Paste share code** or **Import**.

**Import** also takes **GINA** packages (`.gtp`, or their XML): the trigger packs guilds pass around
for GINA, an older EverQuest alert program. Text, speech and countdowns come over, sorted by GINA's
folders. Its sound files don't (those triggers play Cohort's Alert), nor do timers that repeat, count
up or end early; it tells you how many of each. A trigger that names your character is set to the one
you're playing when you import it.


**Do not disturb:** click the **bell** in the status bar (or **Settings > Do Not Disturb**) to silence
every alert and trigger at once: no sounds, speech, desktop notifications or alert text, here or on
your phone. The bell is crossed out while it's on, with how many have stayed quiet since. Nothing is
lost: they're listed under **Recent alerts** on the Triggers tab, and countdowns and buff timers carry
on. It stays on, after a restart too, until you click the bell again. A trigger's **Test** button is
always heard.

Built-in alerts, each with its own switch: kit upgrades looted, treasure hunt items looted, hunt
items that drop in the zone you just entered, named mobs going down (with when they're back),
spell & ability timers, mez timers, buffs that were blocked, and the buffs you keep up (before they
end, and when they drop). Your classes changing - or a `/who` that changes your trio - is always
said on the alerts overlay.

**Mez timers** count down every mez on a mob until it wakes - yours, and the ones you see your group
cast ("Mez: Dazzle (Gameogre)") - numbering mobs of the same name, "a gnoll (2)". Yours ding a tick
before they end, to mez again. The log never says how long a mez lasts, so yours are learned from
when they wear off (a focus can stretch them); others' use the wiki's time. A mob woken early ("...
has been awakened by ...") rings at once and says who woke it. Pick a **sound pack** and the volume at the top of the Triggers tab. Only
new lines fire alerts - history being imported never does.

## The assistant

Ask in plain words: *where does an evil eye spawn in Lower Guk?*, *what drops Blood's Unity?*,
*what's my best primary?* Answers come from the wiki and TrioForge notes the app finds for the
question, plus (if you allow it) a summary of your character from your log: level, zone, trio,
kit, treasure hunt, faction changes, tasks, last death. Sources are listed under each answer.

Choose who answers with the box at the top and **Connection...**:

- **On your own machine or network, free**: Ollama, or any OpenAI-compatible server (llama.cpp,
  LM Studio, vLLM). Point it at the server's address and pick a model (⟳ lists them).
- **Hosted, paid per use**: Claude (Anthropic), OpenAI, Meta's Llama API, or any OpenAI-compatible
  service. Paste an API key; you can keep it for this run only.

Reasoning models answer much faster with thinking off (the default); turn it on under Connection
for hard questions.

## On your phone or tablet

**View > Phone or Tablet** puts Cohort's widgets on a phone or tablet beside the keyboard. Tick
**Share with my phone now**, scan the code with the device's camera, and they're live in its browser.
There's nothing to install. The device has to be on the same network as the computer.

> **Only share on a network you trust, like your home's.** Don't on public Wi-Fi - a hotel, coffee
> shop, pub, restaurant or airport. Your widgets are encrypted, but someone there could still send
> your phone a fake page.

- **Arrange it on the device**: tap **Edit**, then drag a widget by its handle. The buttons on each
  move it up, make it narrow or wide, open its options, or remove it. **Add widget** has everything
  the custom overlays do except the line counter; **Load a layout** fills the
  page from one of your overlays or a ready-made one. Each device keeps its own layout.
- **It pauses when out of sight** (another app in front, or the screen locked) and picks up again when
  you come back.
- **The clock** shows only how long you've played, since the device has the time already. The widget's
  options can add it.
- **Pages**: swipe left or right, or tap a page's name. A new device starts with one for the fight,
  one for the zone and one for raids and crawls. While you're editing, **+ Page** adds one and **This
  page** renames, moves or removes the one you're on.
- **Tap the map** to switch between what's around you and the whole zone.
- **Keep screen on** stops the device dimming for a while: each tap adds 5 minutes. Hold it for
  longer times, *Until I turn it off*, or to turn it off. Browsers only let HTTPS pages ask for
  this, so it plays a silent black video instead (which can pause other apps' music). If yours dims
  anyway, raise its auto-lock time.
- **Alerts**: when Cohort alerts you on the computer - a trigger, a mez breaking, a buff ending, a
  named back up - the device flashes and says what it is, and plays the sound too if you tick that.
  Only while the page is showing. After reloading it, tap anywhere once for the sound: browsers
  don't let a page make noise before that. An alert set off by a line of chat shows only its trigger's
  name, not what was said.
- **The bar at the bottom** always shows the connection: live or lost, the round trip, how much data
  is arriving, and how much has in all. While sharing is on, Cohort's own status bar says so too, and
  the pairing window lists what's connected: the kind of device, its browser and its address.
- **If the device can't open it**, the computer's firewall is the likeliest reason. Windows asks
  about Cohort the first time: allow it on private networks. If the computer has several addresses,
  try another one under the code: Cohort listens on the one you pick and only answers devices on that
  network.
- **On another network** - a laptop taken along, or a new router - sharing pauses until you say you
  trust that one, and carries on by itself back on the one you chose. Networks are told apart by
  their router.
- **Turn it off by itself** stops sharing 1 to 8 hours after you turn it on.

It's off until you turn it on, and then only answers devices on your own network (up to four). It
starts by itself with Cohort only if you tick that. The code is the key: **Unpair All Phones** makes a
new one and shuts out every device that had the old.

**What others on your network can see.** Your widgets, layouts, maps and alerts are encrypted on the
way, and so is what the device asks for (ChaCha20-Poly1305, with keys made from the code for each
visit). The code itself is never sent, so nobody can pick it up by listening in, and anything changed
on the way is refused. They can tell that a device is connected, what kind it is, how much is sent, and
which alert sound it fetched. What this can't stop is someone who tampers with the network itself: the
page comes over plain HTTP (no certificate can be had for a home address), so they could swap it for a
fake one that gives the code away. That's why it's still only for a network you trust. If you ever
shared on one you didn't, use **Unpair All Phones** and scan the new code at home.

Chat is never sent, nor are lines from your log, your settings and
API keys, or your inventory files: there's no way to ask for them. A phone can't change anything in
Cohort.

## Two computers

Play on a laptop and a desktop? Each keeps its own log, so each half of your history is in a
different place. Copy the other computer's log over (a USB stick, a shared folder), then use
**File > Merge Logs**: the two become one log, in time order, and anything both have - one began
as a copy of the other - is kept once. Your log is kept as it was beside it
(`...txt.before-merge-<date>`), and the app reads the merged log again.

**Close the game completely first**: it keeps the log open while it runs, and would go on writing to
the old one. Or choose **Save a merged copy** to leave your log alone.

### Backing up your log

**File > Back Up Log** saves a copy of the log you're reading into a zip, a fraction of its size.
You can do it while you play: the log itself is only read, and what the game writes afterwards goes
in your next backup. To use one, unzip it and open it with **File > Open Log File**, or bring it into
your current log with **File > Merge Logs**.

If you've archived older lines (below), they're not in this copy: they're already in zips of their own.

### When your log gets too big

The game never trims its log, so it only grows. **File > Archive Old Log Lines** moves the older part
into zips, about a twelfth of the size, and leaves the log shorter. Choose how much stays in it: the
last 30 days, 90 days, 6 months or a year. The window says how much that takes out before you do it.

- **Close the game completely first.** Cohort won't start while it's running.
- **You keep your whole history.** Fights, loot, kills and the rest stay as they are, old fights
  still show their Combat Log lines, and **Re-import This Log** reads the zips as well as the log.
- **Nothing leaves the log until its zip has been read back and compared.** If anything goes wrong, the
  log stays as it was.
- **It cuts only where the log was quiet**, never in the middle of a fight, so it may take a little less
  than you asked for.
- **Keep the zips.** They're in `log-archives` in Cohort's data folder (see *Your data*). Without them,
  re-importing loses that part of your history, and those fights lose their Combat Log lines. Cohort
  warns you before a re-import if one is missing. Don't rename, move or re-zip them; copying them
  somewhere else as well is fine.
- **If Cohort's database is ever lost**, it finds the zips in that folder by itself and reads your
  whole history from them and the log again.
- Other programs that read your log only see what's left in it. To give them the older lines, unzip
  the archives: they're plain text.
- A log that goes back further than yours can't be merged into it once yours is archived.
- When picking a screenshot for an infographic, Cohort finds the game's own for you only for fights
  still in the log.

### Your game settings

**File > Back Up Game Settings** saves the game's own settings into one zip: its options
(`eqclient.ini`), each character's hot buttons, window layout, chat windows and socials, the login
screen, your address book and ignore list, and any UI skin of your own in `uifiles`. Logs and the
game's own files stay out of it.

On the other computer (or after a reinstall), **File > Restore Game Settings** puts them back.
You pick what to restore, and:

- **Keep this computer's screen and graphics settings** - on by default: resolution, full screen,
  window position, graphics quality, frame rate caps and UI scale stay as they are on this
  computer, even if the backup omits some of them. The rest comes from the backup. Window layouts
  adjust to the screen size by themselves.
- **as** - a character can be restored as another one of yours: an alt takes on your main's
  hot bars and layout.

The settings there before are saved first, in a "before restore" zip in Cohort's data folder (see
[Your data](#your-data)) - restore that one to go back. **Camp to the desktop first**: the game saves
its settings when you camp, over anything restored while it runs.

The zip holds the files as they sit in the game folder, so you can also unpack it there by hand.

## Keyboard shortcuts

| Keys | Does |
|---|---|
| F1 | this help |
| Ctrl+K | choose character |
| Ctrl+O | open a log file |
| Ctrl+M / Ctrl+L / Ctrl+J / Ctrl+B / Ctrl+E | floating meter / crawl checklist / alerts / buffs / leveling overlay |
| Ctrl+T / Ctrl+Shift+T | to-do overlay / stopwatch |
| Ctrl+Shift+F | search everything |
| Ctrl+F | search the live feed (on that tab), or this help (in it) |
| Enter / Shift+Enter | send / new line, in the assistant |
| Ctrl+Q | quit |

## Your data

Everything stays on your computer. The app keeps its own database of what it read from your logs,
your treasure hunt and your corrections:

- Linux: `~/.local/share/cohort-eql/` (settings and triggers in `~/.config/cohort-eql/`)
- Windows: `%APPDATA%\cohort-eql\`
- macOS: `~/Library/Application Support/cohort-eql/`

A crash or power cut can't leave it half-written: each save is all or nothing, and one that
fails (a full disk) is tried again rather than skipped. Once a day, when Cohort starts, it
checks the database and keeps a copy beside it (`cohort.sqlite.backup-1`, and the day before's
as `-2`). If it ever finds the database damaged, it moves it aside (`cohort.sqlite.damaged-...`),
puts the last good copy back, copies your treasure hunt list over from the damaged one if it
still reads, and reads your log from there to catch up - and tells you it did. Your triggers
and settings are saved the same way: a new file written in full, then put in place of the old.

Log lines you've archived are in `log-archives` in the same folder.

Nothing leaves your computer unless you ask:

- **The assistant**, with a hosted model: the question, the game notes it found and (if allowed)
  your character summary go to that provider. Local models keep it on your machine or network.
- **Help > Check for Updates** asks every time before it connects. Then it makes one encrypted
  request to GitHub for the list of Cohort's releases (nothing about you is sent; the certificate
  is checked and a bad one stops it), closes the connection, and shows what's changed since your
  version, with your download's SHA-256. Cohort never downloads or installs anything itself:
  **Open the Release Page** takes you there, and you check the file's SHA-256 before running it
  (`sha256sum` on Linux, `Get-FileHash` on Windows, `shasum -a 256` on macOS). Installed from a
  .deb, it points you at the same distribution's new .deb, to install over this one with
  `sudo apt install ./<file>`.

One Cohort runs at a time - any version, however it's installed; starting a second says the first
is already running (two would read your log into the same database twice). On Linux, a new
AppImage offers to move older Cohort AppImages to the trash - the one your applications menu ran,
and older ones in the same folder - and the menu entry stays with the newest. Your data and
settings aren't in the AppImage, so they carry over.

## Troubleshooting

- **Nothing updates** - make sure `/log on` is set in game, and that the status bar names the
  right log. **File > Choose Character** switches between characters.
- **Numbers look wrong after an update** - **File > Re-import This Log** replaces the history for
  that log, including `/who` entries, with what the file contains now. If you've rotated the log,
  keep in mind that older entries may only be in the previous file. (Lines archived with **File >
  Archive Old Log Lines** are read again too.)
- **No icon on Cohort's windows, or no menu entry (the Linux AppImage)** - an AppImage installs
  nothing. On KDE Plasma 6.3 and newer the windows have their icon anyway; on other Wayland desktops
  it may come only from the app's menu entry. Cohort offers to add one the
  first time it runs from an AppImage; **Settings > Applications Menu Entry** adds or removes it
  (`~/.local/share/applications/cohort-eql.desktop` and its icon), and it follows the AppImage if
  you move it or run a newer one.
- **Hard-to-read colours, or light when you wanted dark** - pick **Settings > Appearance > Light**
  or **Dark**: Cohort then draws that whatever the system's theme does.
- **The floating overlays aren't on top (Linux)** - on GNOME, which doesn't offer layer-shell,
  start the app with `EQB_FORCE_X11=1` so they can stay on top through XWayland.
- **No sounds** - check the volume on the Triggers tab and that the trigger has a sound. Builds
  without Qt Multimedia can only beep.
- **"Say" is greyed out** - no text-to-speech voice is installed (on Linux: speech-dispatcher).
- **The Kits tab doesn't know what you wear** - type `/outputfile inventory` in game; Cohort reads
  the file as soon as the game says it's written.
- **The overlays won't move, or their menus don't open** - **View > Overlays Click Through to the
  Game** is on: turn it off.
- **The maps or charts are blank or flicker with Draw with the GPU on** - turn **Settings > GPU
  Drawing > Draw with the GPU** off; the CPU draws the same pictures. On Linux, a missing or broken Vulkan driver is the usual
  cause (`vulkaninfo` tells you). Starting Cohort with `EQB_GPU=0` keeps it off for that run.
- **Cohort feels slow** - start it with `EQB_PROFILE=1` (from a terminal) and it prints, every 30
  seconds, what each part of its work costs, and once, how long each tab takes to refresh. Those
  lines are what to send with a bug report.

## About the data

Item, spell, zone, quest and mob facts come from the EverQuest Legends Wiki, and best-gear kits and
tier rules from TrioForge, both under CC BY-SA 4.0; zone notes from EQL Source; where Kunark's
raids start from Garlaanx's "Raid Voidling Locations" video on YouTube. See **Help >
License** for every notice. Cohort is an unofficial fan tool, not affiliated with or
endorsed by [Game Jawn](https://www.gamejawn.com/), the developers of EverQuest Legends, or Daybreak
Game Company, its publisher. They say "Go Birds". We say Go Pack Go.
