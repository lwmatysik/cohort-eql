# Changelog

All notable changes to Cohort (called EQ Legends Buddy up to 0.1.1). Versions follow [Semantic Versioning](https://semver.org).

## Unreleased

<!-- Contributors: add a line here for each user-visible change. -->

## 0.17.0 - 2026-12-31

- **The overlays can follow the game.** View > Show Overlays: always (as before), unless the game is
  minimized or closed, or only while it's the window in front. They come back when you do, and keep
  counting meanwhile.
- **Quest steps tick themselves.** On the Quests tab, a step you've done has a ✓: an NPC hailed or
  asked, items handed in, something looted, a kill. Click it to see what you did and when. Click a
  step's ○ to tick it yourself, for what the log doesn't show. Your log is read again once after
  updating, so what you did before counts too.
- **Quest pages that list their steps without bullets**, as the wiki's Shadow Knight epic now does,
  are laid out as numbered steps again.

## 0.16.0 - 2026-12-28

- **Do not disturb:** a bell in the status bar silences every alert and trigger with one click, here
  and on your phone. Countdowns carry on, and what fired meanwhile is under Recent alerts on the
  Triggers tab.
- **Cohort's icon on its windows (Linux AppImage)** without adding a menu entry first, on Wayland
  desktops that take one from the app, such as KDE Plasma 6.3 and newer.
- **Veeshan's Peak on the Raids tab has Legends' seven bosses**, Venril Sathir and his forces among
  them. It listed three dragons that aren't there, so the raid could never show as done.
- **All your pets count, with Kunark's Summoner Arte too.** A pet you hadn't buffed or given an order
  often wasn't recognised, and its damage was missing from yours. Now a new pet fighting beside you
  after you summon is yours, up to three at once. A beastlord's warder counts for its owner, and a
  buff that lands on all your pets has a timer for each. Your log is read again once after updating,
  so past fights are put right too.
- **Charmed mobs count as your pet while the charm lasts**, from a spell or a weapon's proc, and are
  enemies again when it ends. Before, one that called you Master stayed your pet by name for good, and
  so did every other mob called that.
- **Leveling carries on past 50, to Kunark's cap of 55.** From 50 it showed your progress to the next
  level as progress to an AA point. At 55, where the log gives no percent, the time to your next AA is
  worked out from how long your last few took, and zones are ranked by the AA points gained there.
- **Item, spell, AA and quest data refreshed** from the wiki on December 28: 56 more items, 10 more
  spells, the beastlord and berserker epic quests, and translocators between Timorous Deep and Oasis.

## 0.15.0 - 2026-12-25

- **Phone or tablet: encrypted.** Your widgets, layouts, maps and alerts can't be read or changed by
  others on your network, nor can what the device asks for. The key comes from the code you scanned,
  which is never sent. Paired devices stay paired; reload the page if it's open. It's still only
  for a network you trust: the page itself can't be HTTPS at a home address.

## 0.14.0 - 2026-12-25

- Buffs you cast on your pet or a friend count down the time they really last, with your focus
  items and AAs, as those on you already did. Spirit of the Puma ran out at 1:00 instead of 3:00.
- Your own buff wearing off no longer ends the countdown of the same buff on your pet or a friend.
- Short buffs' learned lengths were up to six seconds short.
- Right-click the log's name in the status bar to show the file in your file manager (Explorer,
  Finder, Dolphin...) or copy its path.
- **File > Back Up Log** saves a copy of your log in a zip, a fraction of its size. It's safe to do
  while you play.
- **File > Archive Old Log Lines** is for a log that's grown too big: it moves the older lines into zips,
  about a twelfth of the size, and leaves the log shorter. Your history stays whole, old fights still
  show their combat log, and re-importing reads the zips too.
- Going back to 0.13.0 or earlier after archiving isn't a good idea: it doesn't know about the zips, and
  counts what's left in the log twice.
- Spells that last longer as you level (slows like Turgur's Insects, and many buffs) are timed at your
  level, not the highest one the wiki lists. The boost from your focus effects goes by the DoTs you've
  cast lately, so old gear doesn't hold it back.
- The Kits tab says how old your inventory export is, since what you're **wearing** is only as new as that.
- Game data refreshed from the wiki (2026-12-24): about 130 more items, 21 more AAs, more Kunark drops
  and named mobs, and corrected stats on 10 items (Jarsath Trident, Sebilite Scale Mask...).

## 0.13.0 - 2026-12-23

- **Make the fight infographic your own** (Combat > Share > Customize Infographic): drag its blocks
  into the order you like, pull their edges to widen them, and add or remove numbers, lists, the
  graph and your own words. Pick your colour and background, or hide other players' names.
- **Put a screenshot of the battle in it**: Cohort offers the ones the game took during that fight,
  or paste, drop or choose any picture, then zoom in on the part to show. It's only for that fight,
  and only goes into a picture once you've seen it there.
- The infographic counted a pet with a row of its own as another player ("#1 of 2" when it was just
  you and your pet). Pets now count with their owner.
- Settings > Appearance > Light had no effect on some dark desktops, KDE's included. It does now.
- Links from one section of the help to another work in the app, not only on the website.
- Less writing to disk: Cohort saved its place in the log up to four times a second, even with nothing
  new in it. Now it writes nothing while the log is quiet, and about a fifth as much in a fight.

## 0.12.0 - 2026-12-22

- **Phone or tablet as a second screen** (View > Phone or Tablet): turn it on, scan the code, and
  Cohort's widgets - the meter, countdowns, buffs, experience, loot and the rest - are live in the
  device's browser, with nothing to install. Drag them into the order you like; each device keeps
  its own layout, and can start from one of your overlays.
- **Sharing with a phone is private by design**: off until you turn it on, only for your own network,
  and view-only. It asks before sharing on a network it hasn't before, pauses on any other, can turn
  itself off after a few hours, and says which devices are connected. The pairing code, chat, your
  log, settings and API keys are never sent. The connection isn't encrypted, though, so it's for
  networks you trust, not public Wi-Fi.
- The phone page has **pages**: swipe left or right between, say, the fight, the zone and the raid
  week. And **alerts**: when Cohort alerts you on the computer, the phone flashes and says why, and
  plays the sound if you want. An alert set off by chat only shows its trigger's name.
- Keeping a phone's screen on is by the minute, to spare its battery: each tap adds five, and
  holding the button offers longer.
- Eight more widgets, for overlays and phones: **Map** (your last `/loc`, the named mobs and the
  ways out), **Named in this zone** (when each is back up), **Treasure hunt**, **Crawl checklist**,
  **Raid week**, **Last death**, **To-do list** and **Faction changes**. Two ready-made layouts,
  *Exploring* and *Raids and crawls*, put them together.
- Maps: clicking a named mob or an exit while walking in 3D now ends looking at it. If you'd been
  looking down you'd arrive facing the floor, often with a wall in between; now the view levels out
  on the way and stops where the mob can be seen.
- More combat widgets, for overlays and phones: **Abilities** (your damage or healing by
  ability, or which mobs are hurting you), **Procs** and **Recent fights**. *Numbers* can show how
  often you hit, crit and avoid, your biggest hit, share of the damage, healing and damage taken a
  second, and spells resisted. A ready-made *Combat detail* layout has them together.
- Dragging the dividers between panes takes far less CPU, above all with a gaming mouse: everything
  was laid out and drawn again on each of its moves, up to a thousand a second.
- **AA an hour** is now over your whole session, waits between kills included, and to a tenth. It
  counted only the busy minutes of the last hour, so one point at a slow camp could read 9 an hour.
- The *Camping a named* layout's note no longer looks like a live alert ("Placeholders up"): it's a
  spot for your own notes, and now says so.

## 0.11.0 - 2026-12-21

- **Raids**, a new tab: this week's raids by difficulty - done, still open, or ready for one more
  piece of loot - with the Voidling's weekly tasks, your Void-Touched Potentials out of three, and
  the time to the reset. All from your log, for the Classic and Kunark raids.
- **Copy a waypoint** from the maps: right-click a mob, an exit or any spot (or a row in the lists
  beside the map) for a `/waypoint` command to paste into the game.
- **GINA triggers**: Triggers > Import takes GINA packages (`.gtp`), with their text, speech and
  countdowns.
- Crawl: every completed crawl shows the motes it gave, and **Motes by dungeon** compares dungeons
  and difficulties by motes a crawl and an hour.
- Game data refreshed from the wiki (2026-12-21): 57 more items, 9 more AAs, the Triumvirate and
  Unyielding Arte quests, the druid and wizard ports to Skyfire and the Emerald Jungle, and more
  Kunark mobs with where they stand. Items show their flags (Lore, No Trade...) in the wiki's new
  wording, about 970 of them for the first time.
- Maps: the zone list leaves out zones there's nothing to see of - the Velious ones Legends hasn't
  opened yet, the old Firiona Vie, and places without a map of their own (Kelethin). Search for one
  by name and it's still there, greyed, with the reason.
- Lighter during fights: the Combat tab uses less than half the CPU it did, with or without the GPU.
  Every update was repainting the whole tab three times over because a label had changed width; now
  only what changed is drawn. The Live feed no longer rebuilds its list behind another tab.
- Maps: walking in 3D costs a quarter of the CPU a frame with the GPU on. The minimap is drawn once
  and slides along with you, and labels off the screen aren't tested for walls in the way.
- GPU drawing takes less memory: about half the video memory for the 2D map (no multisampling where
  Smooth Lines already smooths, no depth buffer where nothing's hidden), and about 20 MB less RAM in
  a big 3D zone, whose walls were kept in memory after the graphics card had them.

## 0.10.0 - 2026-12-17

- **Draw with the GPU** (Settings > GPU Drawing, off unless you turn it on): the maps - 3D, 2D and
  the world map - and the charts' lines drawn by your graphics card through Vulkan on Linux, Metal
  on a Mac and Direct3D on Windows, at a fraction of the CPU (a busy 3D zone: about half a
  millisecond a frame instead of 6-8; the charts gain less, a few percent of the Combat tab's CPU in
  a fight). Floors overhead now hide what stands on them, as in game. The rest of Cohort costs the
  same either way, and the graphics driver is let go half a minute after the last GPU-drawn view is
  put away. If the driver won't start, or
  it's a software one (a virtual machine, a computer without a working graphics driver), Cohort
  draws on the CPU instead, and Settings says why. Three more toggles there choose how it draws:
  **Smooth Edges** (the maps multisampled everywhere, on), **Smooth Lines** (soft-edged lines with
  round ends and joins, the same on every card, on) and **Phosphor Glow** (a soft glow around the
  maps' lines, off).
- The overlays, the dashboard cards and the Leveling chart redraw for less: the overlays' frame and
  header are drawn once rather than ten times a second while something fades, a card under a chart
  or a number that changes no longer redraws its whole rounded frame, and moving the pointer over
  the Leveling chart only redraws its crosshair, not every level's line.

- Quests: the wiki's walkthrough is laid out instead of shown as one block of small text. Each part
  of a quest gets a heading and its steps a numbered list, optional steps are greyed, warnings
  ("MAKE 100% CERTAIN you are indifferent...") sit in a highlighted box, dialogue reads as a
  conversation, and the quest's items are linked where the steps name them, with ✓ on the ones you
  have. The page's own rewards list no longer repeats the Rewards line, and long pages aren't cut off.

- Maps: the zone list shows **Legends' zones only**. The game folder's maps are retail EverQuest's -
  Luclin, the rebuilt Freeport, guild halls and the like - and those aren't listed any more (one is,
  while you're standing in it).

- Lighter during fights: about a quarter less CPU in a busy fight. The Combat tab's log reads only a
  live fight's new lines instead of the whole fight again on every update (up to 20,000 lines in a
  long raid), its time and type columns no longer measure every line, and the damage chart is drawn
  once per new second instead of on every update and every mouse move over it.
- Maps: the 3D view builds its walls and floors only when it's showing, so changing zones or taking a
  /loc on the 2D map no longer costs up to 70 ms of building a 3D floor nobody sees.
- Assistant: building its search index no longer leaves the index database open behind it (about
  2 MB each time it's rebuilt). That could also stop the new index from replacing the old one on
  Windows.
- Game data refreshed on Dec 17 from the wiki: 20 new items (Katana of Enduring Stone, Orchid Bloom
  Katana, Coif of Wrath, Demi Lich Skullcap, Spell: Bristlebane's Bundle...) and named mobs updated in
  12 zones, among them Emerald Jungle, Field of Bone, Frontier Mountains and Trakanon's Teeth.

- Linux: Cohort's menu entry is listed under Games only, not Games and Utilities, so menus that
  show both no longer list it twice. The AppImage's entry is updated the next time a new version
  starts.
- Item pages: an upgradable item looked up by name (from Search or a link) counts every tier you
  looted - "Handmaiden's Wristwrap" includes the +1 to +4 drops and the ones combined on looting.
  It showed nothing, since your loot carries the tier.

## 0.9.0 - 2026-12-15

- Maps: **where Kunark's raids start** - the Voidling for Faydedar (Lake of Ill Omen), the three
  Skyfire dragons, Drusella Sathir (in the Dreadlands, outside Karnor's Castle) and Trakanon (at
  Juggs in Old Sebilis), and the Chardok Royals' door - a purple square on the map, and a Raid line in
  the zone's notes (with Veeshan's Peak's wall). From Garlaanx's video on YouTube.
- **Game knowledge refreshed** a week into Rulers of Kunark: 57 more items, more named mobs across
  15 Kunark zones (Packleader Tomar in Tomar's Terrorfields), and TrioForge's December 13 kits.
  Cabilis is one zone, as in game: Cabilis East and West find it, with the named of both.
- Maps: **Tomar's Terrorfields** is Legends' Firiona Vie. It's on the Firiona Vie map, on the world
  map and in routes, and "Firiona Vie" or "fv" finds it. The wiki's old Firiona Vie page is greyed out,
  and its named mobs stay with it.
- Maps: **routes no longer take the old boats** through Timorous Deep (The Overthere to Tomar's
  Terrorfields went that way). A wiki link between two zones whose maps both mark their zone lines,
  neither to the other, isn't a way through: The Overthere goes by Frontier Mountains and Dreadlands.
- **Loot**: merging two of an item into the next tier ("You have successfully merged two items
  together to create a new item: Sarnak Battle Shield +5") shows on the Loot tab, noted "merged",
  and the item's best tier goes up with it. It isn't counted as a drop.
- **Classes changed?** no longer asks for `/who` and a spellbook export each time you memorize a
  spell the wiki gives other classes (a Shaman's Levitation: the wiki lists Druids and Wizards).
  A spell in the spellbook you exported as one of your classes is yours.
- After a crash, Cohort recovers the unfinished fight from the log without repeating loot or alerts.
  Replacing a log while Cohort is running no longer counts the replacement's drops twice on restart.
- Switching characters immediately loads the new character's equipment and spellbooks. Re-importing
  a log clears its old `/who` history before reading it again.
- **Restore Game Settings** keeps this computer's graphics options even when the backup leaves
  some of them out.

## 0.8.0 - 2026-12-11

- Rulers of Kunark: **Maps** - Kunark is open. Its zones are on the world map, joined on through
  Timorous Deep, and routes go through them (North Freeport to Cabilis East by Butcherblock and
  Timorous Deep). They were greyed out as "not open in Legends yet"; Velious still is.
- Rulers of Kunark: **game knowledge refreshed** from the wiki after the patch - 87 more items and 89
  more spells, Kunark's new drops and the revamped Chardok's named mobs (Overking Bathezid, Korocust),
  the new Tomar's Terrorfields zone, and TrioForge's best-gear kits on the post-patch item list.
- Maps: **Chardok** is the revamped Chardok you play, not the wiki's page for the old one - both
  have the same map, and the old one is greyed out in the list and left off the world map.
- Rulers of Kunark: **Auction House** sales show on the Loot tab - the item, how many, and the
  platinum that reached you after the commission (or which of your characters it went to) - and
  on the item's page. They're kept apart from coin you loot, so your platinum an hour stays honest.
- Rulers of Kunark: collection pages, chapters and books you complete are kept with your
  achievements and tasks (searchable), not dropped as unknown lines.
- Timers: a buff of yours that's **overwritten** by someone else's ("Your Alacrity spell on Gabann
  has been overwritten") ends its timer on them, instead of counting down a buff that's gone.
- Achievements: one you complete ticks itself off on the Achievements tab straight from the log
  ("done (log)"), so **Bring Cohort up to date** no longer asks for `/outputfile achievements` after
  every one you earn. Type it now and then for the counts on the rest.

- **To-do** tab and overlay (Ctrl+T): your adventurer's to-do list over the game. "Kill", "Loot" and
  "Go to" items tick themselves off when the log says you (or your pet) did it - type "kill a greater
  kobold" and it knows; tick the rest with a click.
- **Stopwatch** overlay (Ctrl+Shift+T): start, pause, laps and reset, right over the game - and it
  keeps counting while Cohort is closed.
- Combat: **Share > Copy as infographic** (or Save) - the fight as a picture to paste into Discord:
  your DPS, share and biggest hit, everyone's damage, your abilities and the fight over time. It
  works for healing, damage taken and a whole session too.
- **File > Back Up Game Settings** and **Restore Game Settings**: the game's own settings - options,
  each character's hot buttons and window layout, the login screen, address book, ignore list and
  your UI skins - in one zip, to move to another computer or keep safe. A restore can keep that
  computer's screen and graphics settings, put one character's layout on another, and saves what
  was there first.
- Fights: another player fighting near you no longer counts as your fight. It took over the Combat
  tab, the meters and the Overview (with nothing under **Just me**) - after a Dungeon Crawl drops you
  into a busy zone, say. Your logs are read again once, to clear such fights out of your history.
- Maps: dragging or zooming the 3D map and the world map draws at most 60 frames a second, not one
  per mouse movement - it took a whole CPU core with a fast mouse, and now takes about a third.
- Maps: the 3D map's slow idle spin pauses while Cohort isn't the window you're using - behind the
  game it kept drawing 25 frames a second for nobody. It picks up again when you come back.
- Timers: a spell that "did not take hold" (blocked by a stronger one) takes its timer back again -
  the blocked message leaves off the rank you cast it at ("Shifting Shield" for Shifting Shield III),
  so the timer stayed. Since the Kunark patch the message names the rank, and says who it was on
  when you buff someone else ("did not take hold on Karn"): both work.
- Maps: a named mob's wiki page opens with **Ctrl+click** (or Shift+click) on its label, in 2D and
  3D - a plain click there no longer throws you out to the browser mid-drag.

## 0.7.1 - 2026-12-04

- Maps: a zone you picked becomes your journey as soon as you zone along the way there - the route
  no longer vanishes at the first zone line unless you'd pressed Go there.
- Maps: you can change your mind mid-journey - pick a zone off its way and that way is drawn instead,
  and becomes your journey when you take it (or press Go there). Picking one along the way keeps it.
- Maps: an **[X]** on the world map's route box drops the journey (or the way you're looking at).
- Maps: picking a zone - in the list, by search, from a map exit - glides the world map over it. Picking
  one in the list now draws its way there too (only picks on the world map did).
- Maps: **Red phosphor** for the 3D and world maps - red lines, white words.
- Overlays you leave on stay on next time. Quitting (or logging out of the desktop) could save one
  or two of them as off - which ones depended on the order they were closed in.
- Maps: routes through a dock that names an ocean ("Butcherblock/Ocean of Tears/Qeynos" in East
  Freeport) go into the ocean and on by its translocators, instead of straight to Butcherblock or
  Qeynos - East Freeport to Butcherblock is now via Ocean of Tears, as in game.

## 0.7.0 - 2026-12-02

- **Search everything** (Ctrl+Shift+F, at the end of the tab row): items, mobs, zones, quests,
  exaltations, spells and AAs at once. Suggestions drop down as you type; Enter opens a results
  page laid out like a web search, each result linking to where it lives in the app. Click into
  the empty box for your recent searches.
- **Exaltations**: an item's page, its card and the Loot, Treasure Hunt and zone Loot lists show
  the effect it can give up - its focus, click, worn effect or proc - green when it's new to you or
  better than yours (exaltation storage from `/outputfile inventory` counts). **Find
  Exaltations...** on the Treasure Hunt tab searches every one the wiki knows, narrowed to what your
  trio can use and what you don't have, and **Hunt it** puts its item on your hunt.
- **Buffs overlay**:
  - Clearer tiles: a shade draws down as the time goes, amber to red over the last minute, and an
    ended buff lingers a moment.
  - Your own buffs last as long as they do for you. They stay until they fade, even past the time
    Cohort expected (a "?"), and it learns the longer time - more ranks of Spell Casting
    Reinforcement are picked up as you buy them.
  - **Which spell is this?** settles a landing message several spells share, remembered per
    character.
  - **Keep it up**: a buff you keep up waits greyed while it's off you, with a warning before it
    ends and when it drops.
  - **Show your buffs on others**: yours on your group and pets.
  - A new rank replaces the old rank's tile, and a buff that was blocked ("did not take hold")
    never shows - a built-in alert says so.
- **Target's drops**, a custom overlay widget: what the mob you're fighting (or last
  considered) drops - how often for you, the wiki's list, your hunt items and upgrades marked -
  and a *Loot hunting* starter overlay with it.
- **View > Overlays Click Through to the Game**: the mouse passes through every overlay.
- **Maps**: the world map spells your route out in its corner - each zone on the way with how far
  across it to the next zone line (from your /loc in the first) and the total on foot. A zone you
  pick has its way there drawn until you next zone; **Go there** makes it your journey, kept as you
  zone along it until you arrive.
- **Your classes**: a reincarnation, or a class swapped without one, is noticed from the log - you're
  asked for a `/who`, and the `/who` sets your trio. The window's title says who's playing: "Cohort -
  Brannock 50 [SHD/SHM/NEC]" - your level, and your classes from /who (one, two or three) or the
  trio you chose, with a "?" while they're guessed or may have changed.
- Bring Cohort up to date no longer asks for `/who` and `/outputfile spellbook` after every level:
  the log says your level, and spells you scribe count as you scribe them. It still asks once, and
  again when your classes may have changed. An `/outputfile` shows up in Cohort at once (the game
  says when it's written), not up to 10 seconds later.
- **A .deb for Debian 13 (Trixie) and Ubuntu 26.04 LTS**, built against each one's own Qt:
  `sudo apt install ./Cohort-<version>-<distro>-amd64.deb` brings in what it needs and puts Cohort
  in your applications menu. Check for Updates then points at the same distribution's next .deb.
- **Your database is protected from crashes and power cuts**: every save is all or nothing, a save
  that fails (a full disk) is tried again instead of lost, and Cohort keeps a daily backup. If it
  ever finds the database damaged, it puts the backup back, keeps your treasure hunt list, and
  catches up from your log - and says so. Your triggers file can't be half-written by a crash
  either.
- **Lighter and smoother**: the first alert sound no longer loads hardware video decoding (~60 MB
  of graphics driver and LLVM for a beep); the Maps tab no longer stalls ~40 ms on every save while
  you fight; tabs you aren't looking at wait until you are to rebuild; what you own and the
  respawns your kills teach are worked out from what's new, not the whole log; and the buff replay
  at startup is faster. `EQB_PROFILE=1` prints what each part costs.
- **Help** has a search (Ctrl+F: every match marked, Enter / Shift+Enter to step through) and a list
  of its sections, narrowed while you search to the ones that match - the changelog and licence
  windows too - and covers everything above.
- The website shows a picture when its link is shared (Teams, Discord, Messenger, Slack...).

## 0.6.0 - 2026-12-01

- The inventory reminder only asks when a drop beats what you wear in its slot: Cohort already
  knows everything you loot (from the log); the export only tells it what you've put on.

- Lighter: starting up peaks around 95 MB instead of 150 (the last week of your log is replayed a
  line at a time, not held whole), runs in about 95 MB instead of 110, and replays that week three
  times as fast (spell lookups are remembered). The export files are found by name instead of
  listing the game folder's thousands of files every few seconds; tabs don't redraw while the window
  is minimized; the alerts overlay redraws twice a second for countdowns (ten only while an alert
  fades), and not at all while it's put away.

- Dragging the divider beside the 3D map is smooth: the view stretches its last picture while you
  drag and draws the zone again when you stop, and dividers save their place once a drag ends
  instead of rewriting the settings file on every pixel of it.

- Your pet's damage is on the meter even when it never says "My leader is ...": a pet-only spell of
  yours landing on it (Augment Death: "Jober's eyes gleam with madness.") makes it yours, and what
  it's done in the fight so far counts too. Logs are read again once to find the pets you've had.

- Maps: a **Loot** tab beside the zone's facts - what drops there (the wiki's lists and what you've
  looted there), who drops it, how often you've had it, and where it stands in your kit and hunt.
  Hover for the item's card; right-click to hunt it, open its page, or find its mob on the map.
  It learns from your log: who drops what there (drops the wiki doesn't list too, and what you sell
  on the spot), and how often - your loot against the kills it saw ("Alexa Everling (1 in 3)").

- Kills: pick a mob for what it drops for you and how often - an estimate from your kills with the
  range the real rate most likely lies in ("8 of 175: 5%, likely 3% - 8%"), every tier of an item
  as one, and the wiki's drops it's never given you ("under 16%" after 14 kills). The Loot tab's
  rates count kills the same way, with the range on hover.

- An item's page goes back to where you opened it from: its arrow says "← Maps", "← Treasure Hunt"
  (or whichever tab it was), and takes you there.

## 0.5.0 - 2026-11-30

- An **Achievements** tab, from `/outputfile achievements`: what's done and what's left in each
  category, every step, and how far along the counts are - race, class and deity unlocks included.
- **Bring Cohort up to date**: a short list over the game of what to type - `/outputfile inventory`,
  `spellbook` and `achievements`, and `/who` - only when Cohort's copy is missing or out of date
  (kit gear looted since the inventory, a level since the spellbook or /who, an achievement since
  the last export). Click a command to copy it; lines tick themselves off; hide it until next login, skip a line for good, or
  turn it off (Settings > Export Reminders).
- The AppImage's overlays stay above the game on Wayland again: it carries KDE's layer-shell
  support now (the AppImage was built without it, so on Wayland its overlays were ordinary windows
  the game covered).
- The AppImage asks about the applications menu before its window opens, and tells KDE about the
  entry at once, so on Wayland the window has its icon from the first run (it used to stay generic
  until the next start).
- Dying takes your pet's spell timers away too: the game doesn't say your pet died with you, so a
  countdown on it (Augment Death on the old pet) kept running after you'd summoned a new one.
- One Cohort at a time: starting a second (any version) says the first is already running, instead
  of both reading your log into the same database.
- A new AppImage offers to move older Cohort AppImages to the trash (the one the applications menu
  ran, and older ones beside it), and an older copy run by mistake no longer takes the menu entry.
- A DoT or debuff cast that never lands (at a mob that just died, say) no longer leaves a countdown
  with nobody's name on it: with no landing and no tick on anyone, it goes after a few seconds.
- DoT countdowns learn their real length right: the longest run that repeats, not the most common
  one - kills and recasts cut most runs short, so Ignite Blood VI had learned 30 s where your focus
  makes it 54 (and Dooming Darkness 18 s of its 90). Never under the book's length.
- Your focus's stretch on DoTs is learned from the ones it shows on (about a third longer) and
  carried to your other harmful spells whose own runs haven't shown it yet: Bond of Death VI
  counts 1:12, as the game says, not the book's 0:54.
- Every class's spellbook export is read (`...-SHD-Spellbook.txt` and the rest), not only the newest.

## 0.4.0 - 2026-11-30

- Custom overlays (View > Custom Overlays): put together your own floating overlay from widgets -
  numbers (DPS, kills or experience an hour, time to level, coin and more), a damage meter, the
  experience bar, countdowns (all, or only spells, mezzes, abilities or respawns), buffs, the fight,
  a DPS graph, a clock, your location, a line counter, recent loot and notes. Six ready-made ones
  to start from; edit them live; share one as a line of text (`COHO1:...`).
- Currency: a *Plat and motes* widget for custom overlays (platinum made this session or today, by
  where it came from, and Motes of Potential looted by tier), a *Currency* starter overlay, and coin
  an hour and motes for the Numbers widget.
- Coin counts loot sold on the spot ("...and sold it for 4 platinum"); it was left out before, and
  for most players it's a large share of what they make. Logs are read again once to pick it up.
- Settings > Appearance: follow the system's light or dark theme, or pick Light or Dark for Cohort
  alone. Where the system's look can't be dark (Windows 10), Dark uses one of Cohort's own; and
  Windows 10 set to dark now gets it when following the system.
- Map lines in strong colours (pure blue) are lifted on dark backgrounds, like the black ones.
- 3D maps: no more floor laid over a zone at the height of its rim. The Plane of Hate's rim, drawn
  at 200, roofed the whole city over and hid it; its streets, lower level and buildings show now.
  Other zones lose the stray sheets that hung over their ground too (Greater Faydark, Oasis...).
- Trigger share codes start `COH1:` now; `EQB1:` codes from before still paste in.

## 0.3.0 - 2026-11-30

- Mez timers: every mez on a mob counts down on the alerts overlay - yours and your group's -
  until it wakes, with a ding a tick before yours end and an alert the moment a mob is woken early
  (and by whom). Your mezzes' length is learned from their wear-offs.
- Spawn timers learn: a named re-killed sooner than the wiki says (staying in the zone, seen twice)
  counts down with your time instead. Set your own respawn time for any named, start a timer by
  hand for a camp you arrived at late, and killing a named's placeholder starts the named's timer.
- A Quests tab: every quest on the wiki, searchable by name, item, reward, giver or zone, filtered
  to your classes, sorted by how many zones away it starts (with the way there), and with the
  quest's items you already have ticked. Track quests, mark them turned in, hunt what's missing;
  Plane of Sky and Epics on their own.
- Spawn points on the maps: kills right after one of your /locs, gathered by place, as rings
  (named ones red). Confirm or remove them with a right-click; copy a zone's points as one line
  for a friend, and add theirs after seeing what they add.
- Help > Check for Updates: asks first, every time, then reads GitHub's list of releases over a
  checked HTTPS connection and shows what's changed since your version, with the download's SHA-256
  to check. It never downloads or installs anything; you do that from the release page.
- The Linux AppImage offers (once) to add Cohort to your applications menu, which also gives its
  windows their icon on Wayland; Settings > Applications Menu Entry adds or removes it.
- Grey text (labels, notes) is readable on dark themes where the AppImage's Qt took the light
  theme's near-black for it.
- A spell worn off one mob ("Your X spell has worn off of Y.") ends only that mob's timer.

## 0.2.0 - 2026-11-30

- EQ Legends Buddy is now Cohort. The program is `cohort-eql`, and your database, settings and
  triggers move from the EQLegendsBuddy folders to cohort-eql ones the first time it starts.
- File > Merge Logs: play on two computers? Merge the other one's log into this one - one log, in
  time order, with what both have kept once; yours is kept as a backup beside it. Or save a merged
  copy. (`eqb-merge` does the same from the command line.)
- Spell timers on your pet end when you send it away (/pet leave), as they do when it dies.
- Right-click a countdown on the alerts overlay to clear it (a cooldown the game shortened
  without saying so, a timer on something gone).
- A Leveling tab: this run against your earlier ones on the levels both finished, your pace now,
  every run's climb by hours played (or minutes per level), your best zones for each ten levels and
  for AA at 50, levels per day, and your runs with their classes and race (from `/who`). Played time
  leaves out being logged out and AFK. Reincarnating or switching class starts a new run, and
  switching back carries on the old one.
- A Leveling overlay (View > Leveling Overlay, Ctrl+E): how far into the level or the next AA,
  experience an hour, and the time and kills to go.
- Experience "with a bonus" (event weekends) is recorded, and your `/who` lines too. The log is
  re-imported once to pick these up.

## 0.1.1 - 2026-11-29

The first published release: everything 0.1.0 had (see the changelog under Help > Changelog),
and these fixes and additions from playing it.

- Spell timers on a mob (damage over time, snares, debuffs) end when that mob dies or you leave
  the zone, instead of counting down on a corpse.
- Spell timers show which mob they're on, and the same spell on two mobs is two timers (recasting
  on the same mob refreshes its timer). Mobs with the same name can't be told apart in the log.
- Ability timers start when you use the ability and follow what the game says ("You can use the
  ability ... again in ..."), including when something shortens a cooldown part way; you can set
  a reuse time of your own on the Timers tab (Ability reuse).
- The buffs overlay shows only what's on you; ability cooldowns are on the alerts overlay.
- Buffs that share a landing message ("You feel stronger.") with no cast to go by - Quick Buff
  casts your whole set without a word - show the likeliest spell and its time instead of "?": one
  your classes cast at your level, preferring spells you've cast or memorized, then ones in your
  spellbook. Type `/outputfile spellbook` in game and the app reads the file by itself.
- Your buffs show your real duration, not the wiki's: focus effects and AAs stretch them (54
  minutes can be 81), so the app learns each buff's length from how long it lasts before it
  fades, and applies it to your own buffs (other players' keep the wiki's time). Buff timers
  stop while you zone, as in game.
- Starting the app brings back what's running: your buffs (with time left, logouts not counting,
  as in game), ability cooldowns and spell timers, worked out from the log's last week - which
  also teaches the app your buff extension and reuse times straight away.
- Spell timers count from the moment the spell landed (the log's own time), not from when the
  app read the line or from the book's cast time - no more seconds left on a spell that's gone.
- DoT timers last as long as your DoTs really do: focus effects stretch some (Odium VII's 30 s is
  42 for you), so each spell's length is learned from how long after landing it keeps ticking.
- Your own lifetap DoT's ticks ("You feel your blood being drained away.") no longer show as a
  curse on you.
- Breadcrumbs (Maps > Display, off by default): your /loc trail on the 2D and 3D maps, and the
  3D floor takes the places you stood as floor where its guess from the walls had none. Bind
  /loc to a key you press often.
- The Maps list shows each zone once (the Plane of Hate was listed twice).
- 3D map floors are built a new way, as a height grid: no more black wedges across open floor
  (Neriak, the Plane of Hate's streets), floors where the old way left holes (Lavastorm, Qeynos
  Hills), and none in the open air (the Plane of Sky between islands, outside a city's walls);
  floors stop at the walls instead of poking out past them.
- Short spell landing lines are recognised too ("A Knight of Innoruuk pales." is Vampiric Curse).
- Spell icons for the spells the wiki marks by letter (Asystole, Ignite Bones, Chilling Embrace,
  Vampiric Curse and about 1,100 more) instead of their initials.

## 0.1.0 - 2026-11-29

Tagged but never published; 0.1.1 is the first release.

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
