# Contributing to EQ Legends Buddy

Thanks for helping. EQ Legends Buddy is a small, fast companion for EverQuest Legends that only
reads the log the game writes. These rules keep it that way.

## The ground rules

These aren't up for debate in a pull request - they're what the project is.

- **Log and game files only.** The app reads the log file, the inventory dump (`/outputfile`) and
  the game's own data files. It never reads or writes game memory, injects anything, watches
  network traffic, sends keystrokes or automates play. Changes that do any of that, or that would
  break the game's terms of service, won't be accepted.
- **Your data stays yours.** No telemetry, analytics or update pings. Nothing leaves the computer
  unless the player asks for it (the assistant talking to a hosted model, and it says so).
- **Lean.** Idle, the app uses about 86 MB and well under 1% CPU; a 150 MB log imports in about two
  seconds. A change that costs noticeably more needs a good reason, and the numbers to show it.
- **Honest.** When the app is guessing (a trio from your spells, a buff's duration, a respawn
  time), it says so. Don't present a guess as a fact.

## Before you start

- **Small fixes** (a typo, a crash, a parser rule for one line): open a pull request straight away.
- Changes to workflows, hooks, packaging, tools or the build need the maintainer's review
  (`.github/CODEOWNERS`) - they run code on people's machines.
- **Anything bigger** (a new tab, a new data source, a change to how something works): open an
  issue first so we can agree on the approach before you spend the time.
- Bugs and ideas go in [the issue tracker](../../issues), using its forms.

## Building and testing

See the README for dependencies. In short:

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build          # or ./build/eqb_tests
```

- The build must stay **warning-free** with the project's flags (`-Wall -Wextra -Wpedantic
  -Wshadow`, `/W4` on MSVC).
- **All tests pass.** New behaviour comes with tests; fixed bugs come with a test that failed before.
- **Hooks**: run `tools/setup-hooks.sh` once. Before each commit they run the privacy check
  (`tools/check_privacy.py`: no keys, emails, home paths, logs, databases or game files - and not
  your character's name or real email, read from your own config); before each push, the privacy
  check, a build and the tests. Commit with your GitHub noreply email
  (`git config user.email <id>+<user>@users.noreply.github.com`).
- **Memory safety**: before a bigger change, run the tests once under the sanitizers - a debug
  build with `-DCMAKE_CXX_FLAGS="-fsanitize=address,undefined"` (add `-DEQB_BUILD_GUI=OFF` to
  build just the core and tests). The parser's events point into the line they came from, so a
  line that doesn't outlive its event is an easy mistake to make; the sanitizers catch it.
- **Your character in tests**: test lines write the logging player as `{me}` ("You healed {me}
  for 40 hit points"). They play as "Brannock" unless you put `CHARACTER=<name>` in
  `.eqb-test.env` at the repository root (git-ignored) or set `EQB_TEST_CHARACTER`, so you can run
  the suite as your own character without committing its name.
- `data/knowledge.sqlite` isn't in the repository: build it with `python3
  tools/knowledge/build_knowledge.py` (cached, polite to the wiki) if your change needs it.

### Parser changes

The parser is the heart of the app and the fastest-moving part. For a new line family:

1. Add **real log lines** to `tests/test_parser.cpp`: replace other players' names with made-up
   ones, and your own character's with `{me}`.
2. Run `./build/eqb-scan <your log>` before and after, and put both "classified" percentages and
   speeds in the pull request. Speed shouldn't drop.
3. No regular expressions in the parser's hot path - anchors (a prefix, a suffix, an infix) and
   splits, like the rest of `src/core/Parser.cpp`.

## Code

- **C++20, Qt 6 Widgets, SQLite.** `src/core` has no Qt (or any GUI) dependency and stays that way;
  the UI lives in `src/ui`.
- **Match the code around you**: 4-space indents, lines up to about 120 columns, the same naming.
  `.editorconfig` covers the basics.
- **Comments say why, in plain words.** Not what the next line does - why it does it, what it
  guards against, where a number comes from.
- **User-facing text** goes through `tr()`, in plain, friendly English. Say what happened and what
  to do, not error codes.
- **User-visible changes** also update `docs/HELP.md` (the in-app help) and add a line under
  **Unreleased** in `CHANGELOG.md`. Don't bump the version - that happens at release.

## Data, licences and other people's work

- **The project is BSD 3-Clause.** By sending a contribution you agree it's released under that
  licence, and you confirm you have the right to contribute it.
- **Code from elsewhere** only if its licence is compatible (MIT, BSD, Apache-2.0, zlib, public
  domain), with its notice added to `THIRD_PARTY_NOTICES.md`. No code from source-available or
  non-commercial licences (FSL, BSL, "personal use only") or from projects with no licence -
  read them for ideas, then write your own.
- **Data** must come from a source whose terms allow it, credited where the app shows credits:
  the EverQuest Legends Wiki and TrioForge (CC BY-SA 4.0), EQL Source (attribution). Don't add
  data copied from tools or sites that don't license it, and don't add TrioForge's client-derived
  data.
- **No game assets in the repository.** Icons, maps and models are Daybreak's: the app reads them
  from the player's own install or the knowledge file at run time.
- **Sounds** are generated by `tools/sounds/make_sounds.py`; change the script, not just the `.wav`.
- **AI-assisted contributions** are welcome. You're responsible for them like any other code: read
  it, understand it, test it, and check it doesn't copy anything it shouldn't.

## Commits and pull requests

- **One topic per pull request.** Refactors separate from behaviour changes.
- **Commit messages**: a short summary line, prefixed with the area when it helps
  (`Parser: read ability cooldown lines`, `Kits: show the trade at real tiers`), then a body
  explaining what and why.
- **Describe how you tested it.** For UI changes, add a screenshot.
- Keep pull requests reviewable - if it's over a few hundred lines, consider splitting it.
- Be patient and kind in review; see the [Code of Conduct](CODE_OF_CONDUCT.md).

## Reporting bugs

Use the bug report form. The version is under **Help > About** (or `eqlegendsbuddy --version`).
If you paste log lines, **remove other players' names and anything private** - tells and guild
chat especially. Security issues go through [SECURITY.md](SECURITY.md), not public issues.
