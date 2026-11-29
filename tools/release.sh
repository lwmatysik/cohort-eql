#!/bin/bash
# Cut a release of the version in CMakeLists.txt:
#   1. bump project(EQLegendsBuddy VERSION ...) and give it a "## <version>" section in CHANGELOG.md,
#      commit, and run this from main;
#   2. it tags v<version> and pushes main and the tag - the pre-push hook checks everything, builds
#      the packages and uploads them to a draft release;
#   3. then it publishes the draft.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
version=$(sed -nE 's/^project\(EQLegendsBuddy VERSION ([0-9.]+).*/\1/p' CMakeLists.txt)
tag="v$version"
remote="${1:-origin}"
[ "$(git config core.hooksPath)" = ".githooks" ] || { echo "Run tools/setup-hooks.sh first: the push hook builds the packages." >&2; exit 1; }
[ "$(git branch --show-current)" = "main" ] || { echo "Release from main." >&2; exit 1; }
[ -z "$(git status --porcelain --untracked-files=no)" ] || { echo "Commit your changes first." >&2; exit 1; }
grep -qE "^## $version( |$)" CHANGELOG.md || { echo "CHANGELOG.md has no \"## $version\" section." >&2; exit 1; }
git rev-parse -q --verify "refs/tags/$tag" >/dev/null && { echo "$tag already exists." >&2; exit 1; }
git tag -a "$tag" -m "EQ Legends Buddy $version"
git push "$remote" main "$tag"
gh release edit "$tag" --draft=false --latest
echo "Released: $(gh release view "$tag" --json url --jq .url)"
