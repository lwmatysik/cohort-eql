#!/bin/bash
# In a fresh container of the distribution: install the .deb the way a player would (apt, which
# fetches its dependencies), then start Cohort offscreen and check it runs, found its knowledge,
# and has the plugins it needs. Run by packaging/build-release.sh.
set -euo pipefail
deb="$1"
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y -qq "/out/$deb" >/dev/null
cohort-eql --version
plugins=$(find /usr/lib -type d -path '*/qt6/plugins' | head -1)
# (Wayland's platform plugin is libqwayland-generic.so up to Qt 6.9, libqwayland.so from 6.10.)
for p in "platforms/libqwayland-generic.so|platforms/libqwayland.so" platforms/libqxcb.so \
         wayland-shell-integration/liblayer-shell.so imageformats/libqsvg.so tls/libqopensslbackend.so \
         multimedia/libffmpegmediaplugin.so; do
  found=""
  IFS='|' read -ra names <<<"$p"
  for n in "${names[@]}"; do [ -f "$plugins/$n" ] && found=1; done
  [ -n "$found" ] || { echo "test-deb: missing Qt plugin $p" >&2; exit 1; }
done
# Start it with a fresh home: it should still be running after a few seconds (timeout's 124),
# having found the installed knowledge.
export HOME=/tmp/home XDG_RUNTIME_DIR=/tmp/run QT_QPA_PLATFORM=offscreen EQB_VERBOSE=1
mkdir -p "$HOME" "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
set +e
timeout 8 cohort-eql >/tmp/out.txt 2>&1
rc=$?
set -e
cat /tmp/out.txt
[ "$rc" = 124 ] || { echo "test-deb: Cohort exited ($rc) instead of running" >&2; exit 1; }
grep -q 'knowledge /usr/share/cohort-eql/knowledge.sqlite' /tmp/out.txt \
  || { echo "test-deb: Cohort didn't find its installed knowledge" >&2; exit 1; }
echo "test-deb: $deb installs and runs"
