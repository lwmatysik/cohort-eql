#!/bin/bash
# Build the release packages for the version in CMakeLists.txt into dist/v<version>/:
#   Linux  EQ_Legends_Buddy-<version>-x86_64.AppImage  in a Docker container (packaging/linux)
#   macOS  EQ_Legends_Buddy-<version>-macos.dmg        on a Mac over SSH (packaging/macos)
#   Windows EQ_Legends_Buddy-<version>-windows-x64.zip on Windows over SSH (packaging/windows)
# The packages carry data/knowledge.sqlite (build it first with tools/knowledge/build_knowledge.py).
#
# Machine-specific settings go in .eqb-release.env at the repository root (git-ignored):
#   MAC_HOST=you@your-mac      # SSH host for the macOS build (key login); leave out to skip macOS
#   MAC_DIR=eqb-release        # working folder on the Mac (default eqb-release, under its home)
#   WIN_HOST=you@windows-box   # SSH host for the Windows build (OpenSSH Server, key login); leave out to skip
#   WIN_PORT=22                # its SSH port (a VM's forwarded port, e.g. 2222)
#   WIN_DIR=eqb-release        # working folder on Windows (under the user's profile)
# Builds only from a clean checkout, from exactly what's committed (git archive of HEAD).
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
[ -f .eqb-release.env ] && . ./.eqb-release.env
version=$(sed -nE 's/^project\(EQLegendsBuddy VERSION ([0-9.]+).*/\1/p' CMakeLists.txt)
out="dist/v$version"
mkdir -p "$out"
# One build at a time: two would share dist/ and the Mac's and Windows' working folders.
exec 9>dist/.build.lock
flock -n 9 || { echo "build-release: another build is already running." >&2; exit 1; }
if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
  echo "build-release: commit your changes first - packages are built from what's committed." >&2
  exit 1
fi
[ -f data/knowledge.sqlite ] || echo "build-release: warning: no data/knowledge.sqlite - packages will have no game knowledge." >&2

# A copy of exactly what's committed, plus the game knowledge (which isn't in git).
src=$(mktemp -d)
trap 'rm -rf "$src"' EXIT
git archive HEAD | tar -x -C "$src"
[ -f data/knowledge.sqlite ] && cp data/knowledge.sqlite "$src/data/"

echo "== Linux AppImage (Docker, Ubuntu 22.04)"
# The host's network rather than Docker's bridge: no per-container interface is needed, so it
# works even when the bridge can't be set up (e.g. a kernel updated without a reboot yet).
docker build -q --network=host -t eqb-appimage packaging/linux >/dev/null
# A low CPU weight: the build yields to whatever else is busy (a game, say), and is no slower when idle.
docker run --rm --network=host --cpu-shares=256 --user "$(id -u):$(id -g)" -v "$src:/src:ro" -v "$PWD/$out:/out" eqb-appimage \
  bash /src/packaging/linux/build-appimage.sh "$version"

if [ -n "${MAC_HOST:-}" ]; then
  echo "== macOS dmg (on $MAC_HOST)"
  dir="${MAC_DIR:-eqb-release}"
  ssh -o BatchMode=yes "$MAC_HOST" "rm -rf '$dir' && mkdir -p '$dir'"
  tar -C "$src" -cz . | ssh -o BatchMode=yes "$MAC_HOST" "tar -xz -C '$dir'"
  ssh -o BatchMode=yes "$MAC_HOST" "cd '$dir' && bash packaging/macos/build-dmg.sh '$version'"
  scp -q -o BatchMode=yes "$MAC_HOST:$dir/EQ_Legends_Buddy-${version}-macos.dmg" "$out/"
else
  echo "== macOS: skipped (set MAC_HOST in .eqb-release.env)"
fi

if [ -n "${WIN_HOST:-}" ]; then
  echo "== Windows zip (on $WIN_HOST)"
  wdir="${WIN_DIR:-eqb-release}"
  wssh=(ssh -o BatchMode=yes -p "${WIN_PORT:-22}" "$WIN_HOST")
  # Windows' OpenSSH runs commands in cmd; tar.exe comes with Windows 10 and 11.
  # (In cmd everything after "if exist X" on the line is the if's: bracket it, or mkdir only runs when X exists.)
  "${wssh[@]}" "(if exist $wdir rmdir /s /q $wdir) & mkdir $wdir"
  tar -C "$src" -cz . | "${wssh[@]}" "tar -xzf - -C $wdir"
  "${wssh[@]}" "cd $wdir && powershell -NoProfile -ExecutionPolicy Bypass -File packaging\\windows\\build-zip.ps1 -Version $version"
  scp -q -o BatchMode=yes -P "${WIN_PORT:-22}" "$WIN_HOST:$wdir/EQ_Legends_Buddy-${version}-windows-x64.zip" "$out/"
else
  echo "== Windows: skipped (set WIN_HOST in .eqb-release.env)"
fi

git rev-parse HEAD > "$out/.commit"
echo "== packages in $out:"
ls -l "$out"
