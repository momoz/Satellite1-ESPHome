#!/bin/sh
# Publish one Olsen build to the Sat1 update feed (orphan branch olsen/update-feed on momoz).
# The Sat1 update entity reads manifest.json from that branch (config/satellite1.yaml), so after
# this runs each Sat1 shows the build as an update in Home Assistant within 6 h or on its next boot.
#
# Usage (on a machine that can push to momoz, e.g. Mike's Mac with gh logged in):
#   scripts/olsen-publish-feed.sh <version> <path/to/firmware.ota.bin> ["summary text"]
#   e.g. scripts/olsen-publish-feed.sh moDev-2026.12.4-8 ~/sat1-flash/sat1-olsen-training-moDev-2026.12.4-8.ota.bin
# Push only to momoz. Keeps the newest KEEP bins (default 3) in firmware/; older ones are removed
# from the branch tip (still in history).
set -eu
VERSION="$1"; BIN="$2"; SUMMARY="${3:-Olsen Satellite1 build ${VERSION}}"
KEEP="${KEEP:-3}"
REPO="https://github.com/momoz/Satellite1-ESPHome"
BRANCH="olsen/update-feed"
[ -f "$BIN" ] || { echo "no such file: $BIN" >&2; exit 1; }
case "$VERSION" in moDev-*) ;; *) echo "version must look like moDev-YYYY.MM.D-N" >&2; exit 1;; esac
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
cd "$WORK"
git init -q . && git remote add origin "$REPO"
if git fetch -q origin "$BRANCH" 2>/dev/null; then git checkout -q -b "$BRANCH" FETCH_HEAD; else git checkout -q --orphan "$BRANCH"; fi
mkdir -p firmware
NAME="sat1-olsen-training-${VERSION}.ota.bin"
cp "$BIN" "firmware/$NAME"
if command -v md5sum >/dev/null 2>&1; then MD5="$(md5sum "firmware/$NAME" | cut -d' ' -f1)"; else MD5="$(md5 -q "firmware/$NAME")"; fi
if command -v sha256sum >/dev/null 2>&1; then SHA="$(sha256sum "firmware/$NAME" | cut -d' ' -f1)"; else SHA="$(shasum -a 256 "firmware/$NAME" | cut -d' ' -f1)"; fi
# keep the newest KEEP bins
ls -1t firmware/*.ota.bin | tail -n +"$((KEEP + 1))" | while read -r old; do git rm -q --cached "$old" 2>/dev/null || true; rm -f "$old"; done
for M in manifest.json manifest-beta.json; do
python3 - "$M" "$VERSION" "firmware/$NAME" "$MD5" "$SHA" "$SUMMARY" <<'PY'
import json, sys
m, ver, path, md5, sha, summary = sys.argv[1:]
json.dump({
  "name": "Olsen Satellite1 firmware (momoz fork)",
  "version": ver,
  "builds": [{"chipFamily": "ESP32-S3",
              "ota": {"path": path, "md5": md5, "sha256": sha, "summary": summary,
                      "release_url": "https://github.com/momoz/Satellite1-ESPHome/tree/olsen/integration"}}],
}, open(m, "w"), indent=2)
open(m, "a").write("\n")
PY
done
cat > README.md <<RD
# Olsen Sat1 update feed

Read by each Sat1's firmware update entity (config/satellite1.yaml on olsen/integration).
Current: ${VERSION} (sha256 ${SHA}). Publish with scripts/olsen-publish-feed.sh on olsen/integration.
RD
git add -A
git -c user.name="${GIT_AUTHOR_NAME:-momoz}" -c user.email="${GIT_AUTHOR_EMAIL:-momoz@users.noreply.github.com}" commit -q -m "feed: ${VERSION}"
git push -q origin "HEAD:refs/heads/$BRANCH"
echo "published ${VERSION} md5 ${MD5} sha256 ${SHA}"
