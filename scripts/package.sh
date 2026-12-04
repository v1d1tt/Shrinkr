#!/usr/bin/env bash
# Zip each browser build for a release:
#   dist/<browser>/ -> dist/shrinkr-<browser>.zip (manifest.json at the top of the ZIP)
#   the committed source -> dist/shrinkr-source.zip (Firefox Add-ons reviewers rebuild from it)
# Usage: scripts/package.sh [tag]
# With a tag (for example v0.2.0), the script stops if the tag is not
# "v" + the version in web/manifests/base.json.
set -euo pipefail
cd "$(dirname "$0")/.."

version=$(node -p 'JSON.parse(require("fs").readFileSync("web/manifests/base.json","utf8")).version')
if [[ $# -gt 0 && "$1" != "v$version" ]]; then
  echo "Tag $1 does not match the manifest version $version (expected v$version)." >&2
  exit 1
fi

for browser in chrome edge firefox safari; do
  [[ -f "dist/$browser/manifest.json" ]] || { echo "Missing dist/$browser. Run npm run build first." >&2; exit 1; }
  rm -f "dist/shrinkr-$browser.zip"
  # -X: no extra file attributes, -r: whole folder, -q: quiet.
  (cd "dist/$browser" && zip -X -r -q "../shrinkr-$browser.zip" .)
  echo "dist/shrinkr-$browser.zip ($(wc -c < "dist/shrinkr-$browser.zip" | tr -d ' ') bytes)"
done

git archive --format=zip --prefix=shrinkr-source/ -o dist/shrinkr-source.zip HEAD
echo "dist/shrinkr-source.zip (git HEAD)"
