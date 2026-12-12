#!/bin/bash
# Cut a release of the version in CMakeLists.txt:
#   1. bump project(Cohort VERSION ...) and give it a "## <version>" section in CHANGELOG.md,
#      commit on main, and run this;
#   2. it tags v<version>, builds the packages into dist/v<version>/ (packaging/build-release.sh),
#      then pushes main and the tag - the pre-push hook checks everything, and finds them built;
#   3. then it makes the GitHub release: a draft with the changelog section as its notes and the
#      packages attached, published once they're all up.
# Stopped part way (a failed upload, a closed terminal)? Run it again: it picks up where it was.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
version=$(sed -nE 's/^project\(Cohort VERSION ([0-9.]+).*/\1/p' CMakeLists.txt)
tag="v$version"
remote="${1:-origin}"
out="dist/$tag"
[ "$(git config core.hooksPath)" = ".githooks" ] || { echo "Run tools/setup-hooks.sh first: the push hook builds the packages." >&2; exit 1; }
[ "$(git branch --show-current)" = "main" ] || { echo "Release from main." >&2; exit 1; }
[ -z "$(git status --porcelain --untracked-files=no)" ] || { echo "Commit your changes first." >&2; exit 1; }
grep -qE "^## $version( |$)" CHANGELOG.md || { echo "CHANGELOG.md has no \"## $version\" section." >&2; exit 1; }

if ! git rev-parse -q --verify "refs/tags/$tag" >/dev/null; then
  git tag -a "$tag" -m "Cohort $version"
fi
commit=$(git rev-parse "$tag^{commit}")
[ "$commit" = "$(git rev-parse HEAD)" ] || { echo "$tag isn't the commit you're on: check it out first." >&2; exit 1; }

# The packages first, then the push. git connects to GitHub before it runs the pre-push hook, and
# GitHub drops a connection left idle that long: building them in the hook (~9 minutes) lost the
# 0.8.0 push ("Connection to github.com closed by remote host").
if [ "$(cat "$out/.commit" 2>/dev/null)" != "$commit" ]; then
  packaging/build-release.sh
fi
# The push: the hook checks and tests.
git push "$remote" main "$tag"
[ "$(cat "$out/.commit" 2>/dev/null)" = "$commit" ] || { echo "No packages built from $tag in $out." >&2; exit 1; }
files=("$out"/Cohort-"$version"-*)

# The release: notes from the changelog, a draft until every package is up.
notes=$(mktemp)
trap 'rm -f "$notes"' EXIT
git show "$commit:CHANGELOG.md" | awk -v v="$version" '$0 ~ "^## "v"( |$)" {on=1; next} on && /^## / {exit} on' > "$notes"
printf '\n---\nDownloads: the AppImage for any Linux (make it executable and run it); the .deb for Debian 13 or Ubuntu 26.04 (sudo apt install ./Cohort-%s-<distro>-amd64.deb); the zip for Windows (unzip it and run cohort-eql.exe); the dmg for macOS (not notarized yet: right-click the app and choose Open the first time).\n' "$version" >> "$notes"
if gh release view "$tag" >/dev/null 2>&1; then
  gh release upload "$tag" "${files[@]}" --clobber
  gh release edit "$tag" --notes-file "$notes"
else
  gh release create "$tag" "${files[@]}" --draft --verify-tag --title "Cohort $tag" --notes-file "$notes"
fi
gh release edit "$tag" --draft=false --latest
echo "Released: $(gh release view "$tag" --json url --jq .url)"
