# Third-party notices

Cohort's own code is under the BSD 3-Clause License (see LICENSE). It uses, bundles or
reads the following, each under its own terms.

## Libraries

- **Qt 6** (Core, Gui, Widgets, Network; optionally Multimedia, TextToSpeech, DBus) -
  The Qt Company Ltd and contributors, used under the GNU Lesser General Public License v3
  (LGPL-3.0), linked dynamically. You may replace the Qt libraries the app uses with your own
  build of them. Qt's source: https://download.qt.io/ - see also Help > About Qt.
- **LayerShellQt** (Linux, optional) - KDE, LGPL-3.0-or-later, linked dynamically.
- **SQLite** - public domain (https://sqlite.org/copyright.html).

## Game knowledge (knowledge.sqlite)

Built by tools/knowledge/build_knowledge.py; the app shows each source's credit in Help > About.

- **The EverQuest Legends Wiki** (https://eqlwiki.com) - items, spells, AAs, zones, named mobs and
  quests, licensed under Creative Commons Attribution-ShareAlike 4.0 (CC BY-SA 4.0). The knowledge
  file, as a derived database of that content, is shared under the same licence.
- **TrioForge** (https://trioforge.pages.dev) - game rules, item evidence and solved best-gear
  kits, CC BY-SA 4.0.
- **EQL Source** (https://eqlsource.com) - zone notes, used with attribution as the site asks.

## Alert sounds (data/sounds)

The Day shift, Night shift, Faire and Crystal overdrive packs play instrument samples from the
**FluidR3 GM soundfont**, Copyright (c) 2000-2002, 2008 Frank Wen, under the MIT licence; the full
notice is in data/sounds/NOTICE.txt. The phrases are original. The Starship packs are synthesized
from scratch.

## Code of Conduct

CODE_OF_CONDUCT.md is The Short & Sweet Code of Conduct
(https://github.com/xseadgdc/Short-and-Sweet-Code-of-Conduct):

```
MIT License

Copyright (c) 2025 xseagdc (Daniel the Big D)

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## SortableJS

The phone view's page drags its widgets with SortableJS 1.15.7 (https://github.com/SortableJS/Sortable),
built into the app unchanged:

```
MIT License

Copyright (c) 2019 All contributors to Sortable

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## xdg-toplevel-icon

On Linux, Cohort's windows send their icon with code made from the xdg-toplevel-icon-v1 description
in wayland-protocols (https://gitlab.freedesktop.org/wayland/wayland-protocols), unchanged:

```
Copyright © 2023-2024 Matthias Klumpp
Copyright ©      2024 David Edmundson

Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice (including the next
paragraph) shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.
```

## EverQuest

EverQuest is a registered trademark of Daybreak Game Company LLC. Item, spell and map art shown
by the app comes from the game's own files and the wiki, and belongs to Daybreak. Cohort
is an unofficial fan tool, not affiliated with or endorsed by Game Jawn (https://www.gamejawn.com/),
the developers of EverQuest Legends, Daybreak Game Company, its publisher, or Darkpaw Games. (Game
Jawn say "Go Birds". We say Go Pack Go.) It only reads the log and data files the game writes; it doesn't
touch the game's memory or network traffic.
