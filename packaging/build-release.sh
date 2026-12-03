#!/bin/bash
# Build the release packages for the version in CMakeLists.txt into dist/v<version>/:
#   Linux  Cohort-<version>-x86_64.AppImage  in a Docker container (packaging/linux)
#          Cohort-<version>-debian13-amd64.deb, Cohort-<version>-ubuntu26.04-amd64.deb  in each one's container
#   macOS  Cohort-<version>-macos.dmg        on a Mac over SSH (packaging/macos)
#   Windows Cohort-<version>-windows-x64.zip on Windows over SSH (packaging/windows)
# The packages carry data/knowledge.sqlite (build it first with tools/knowledge/build_knowledge.py).
#
# Machine-specific settings go in .eqb-release.env at the repository root (git-ignored):
#   MAC_HOST=you@your-mac      # SSH host for the macOS build (key login); leave out to skip macOS
#   MAC_DIR=eqb-release        # working folder on the Mac (default eqb-release, under its home)
#   WIN_HOST=you@windows-box   # SSH host for the Windows build (OpenSSH Server, key login); leave out to skip
#   WIN_PORT=22                # its SSH port (a VM's forwarded port, e.g. 2222)
#   WIN_DIR=eqb-release        # working folder on Windows (under the user's profile)
#   WIN_VM_START=~/VMs/x/start.sh  # a VM's launcher: run (detached) when Windows doesn't answer SSH,
#                              # and the VM shut down again after a good build; on a failed one it's
#                              # left running for the next try
#   WIN_VM_WAIT=600            # seconds to wait for a VM it started to answer SSH
# Builds only from a clean checkout, from exactly what's committed (git archive of HEAD).
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
[ -f .eqb-release.env ] && . ./.eqb-release.env
version=$(sed -nE 's/^project\(Cohort VERSION ([0-9.]+).*/\1/p' CMakeLists.txt)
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

# A .deb for each distribution, built against its own Qt, then installed with apt into a fresh
# container of it and started, to show it installs and runs.
for d in "debian:trixie debian13" "ubuntu:26.04 ubuntu26.04"; do
  read -r base distro <<<"$d"
  echo "== Linux .deb for $distro (Docker, $base)"
  docker build -q --network=host --build-arg BASE="$base" -t "eqb-deb-$distro" -f packaging/linux/deb.Dockerfile packaging/linux >/dev/null
  docker run --rm --network=host --cpu-shares=256 --user "$(id -u):$(id -g)" -v "$src:/src:ro" -v "$PWD/$out:/out" "eqb-deb-$distro" \
    bash /src/packaging/linux/build-deb.sh "$distro"
  docker run --rm --network=host -v "$src:/src:ro" -v "$PWD/$out:/out:ro" "$base" \
    bash /src/packaging/linux/test-deb.sh "Cohort-${version}-${distro}-amd64.deb"
done

if [ -n "${MAC_HOST:-}" ]; then
  echo "== macOS dmg (on $MAC_HOST)"
  dir="${MAC_DIR:-eqb-release}"
  ssh -o BatchMode=yes "$MAC_HOST" "rm -rf '$dir' && mkdir -p '$dir'"
  tar -C "$src" -cz . | ssh -o BatchMode=yes "$MAC_HOST" "tar -xz -C '$dir'"
  ssh -o BatchMode=yes "$MAC_HOST" "cd '$dir' && bash packaging/macos/build-dmg.sh '$version'"
  scp -q -o BatchMode=yes "$MAC_HOST:$dir/Cohort-${version}-macos.dmg" "$out/"
else
  echo "== macOS: skipped (set MAC_HOST in .eqb-release.env)"
fi

if [ -n "${WIN_HOST:-}" ]; then
  echo "== Windows zip (on $WIN_HOST)"
  wdir="${WIN_DIR:-eqb-release}"
  wssh=(ssh -o BatchMode=yes -p "${WIN_PORT:-22}" "$WIN_HOST")
  # Answering SSH? (A VM's forwarded port takes the connection while Windows is still booting and
  # only answers later, so the whole try has a time limit, not just the connect.)
  win_up() { timeout 20 "${wssh[@]}" -o ConnectTimeout=10 -o ConnectionAttempts=1 exit >/dev/null 2>&1; }
  started_vm=""
  if ! win_up; then
    [ -n "${WIN_VM_START:-}" ] || { echo "build-release: $WIN_HOST (port ${WIN_PORT:-22}) doesn't answer SSH; set WIN_VM_START in .eqb-release.env to start its VM." >&2; exit 1; }
    vm_start="${WIN_VM_START/#\~/$HOME}"
    [ -x "$vm_start" ] || { echo "build-release: WIN_VM_START ($vm_start) isn't an executable file." >&2; exit 1; }
    vm_log="$PWD/dist/.win-vm.log"
    echo "-- Windows doesn't answer: starting its VM ($vm_start; its output in $vm_log)"
    # Its own session, so it outlives this script; a launcher already running just says so and quits.
    setsid -f "$vm_start" >"$vm_log" 2>&1 </dev/null
    started_vm=1
    wait_for="${WIN_VM_WAIT:-600}"
    deadline=$((SECONDS + wait_for))
    until win_up; do
      if (( SECONDS >= deadline )); then
        echo "build-release: the VM didn't answer SSH within ${wait_for}s; its launcher said:" >&2
        tail -n 20 "$vm_log" >&2 || true
        exit 1
      fi
      sleep 10
    done
    echo "-- Windows answers SSH"
  fi
  # Windows' OpenSSH runs commands in cmd; tar.exe comes with Windows 10 and 11.
  # (In cmd everything after "if exist X" on the line is the if's: bracket it, or mkdir only runs when X exists.)
  "${wssh[@]}" "(if exist $wdir rmdir /s /q $wdir) & mkdir $wdir"
  tar -C "$src" -cz . | "${wssh[@]}" "tar -xzf - -C $wdir"
  "${wssh[@]}" "cd $wdir && powershell -NoProfile -ExecutionPolicy Bypass -File packaging\\windows\\build-zip.ps1 -Version $version"
  scp -q -o BatchMode=yes -P "${WIN_PORT:-22}" "$WIN_HOST:$wdir/Cohort-${version}-windows-x64.zip" "$out/"
  if [ -n "$started_vm" ]; then
    echo "-- shutting the VM down again"
    "${wssh[@]}" "shutdown /s /t 0" || echo "build-release: warning: couldn't shut the VM down; it's still running." >&2
  fi
else
  echo "== Windows: skipped (set WIN_HOST in .eqb-release.env)"
fi

git rev-parse HEAD > "$out/.commit"
echo "== packages in $out:"
ls -l "$out"
