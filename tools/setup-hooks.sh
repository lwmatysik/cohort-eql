#!/bin/bash
# Turn on the project's git hooks for this clone (.githooks: a privacy check before each commit;
# the privacy check, build and tests before each push, and the release packages for a version tag).
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
git config core.hooksPath .githooks
echo "Hooks on (core.hooksPath = .githooks)."
for tool in python3 cmake ninja; do command -v "$tool" >/dev/null || echo "  missing: $tool (needed by the hooks)"; done
for tool in docker gh; do command -v "$tool" >/dev/null || echo "  missing: $tool (needed only to cut releases)"; done
