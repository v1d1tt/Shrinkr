#!/usr/bin/env bash
# Compare shrinkr-cli (fast mode) with `gzip -6` on the Canterbury Corpus.
# Downloads the corpus once into .cache/canterbury (not in git). Fails if
# our total is more than 1 % larger than gzip's, or if a file does not
# round-trip through the system gunzip.
#   scripts/canterbury.sh [path/to/shrinkr-cli]
set -euo pipefail
cli=${1:-build/shrinkr-cli}
dir=.cache/canterbury
url=https://corpus.canterbury.ac.nz/resources/cantrbry.tar.gz
if [ ! -f "$dir/alice29.txt" ]; then
  mkdir -p "$dir"
  curl -fsSL "$url" -o "$dir/cantrbry.tar.gz"
  tar -xzf "$dir/cantrbry.tar.gz" -C "$dir"
  rm "$dir/cantrbry.tar.gz"
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
ours_total=0; gzip_total=0; orig_total=0
printf '%-14s %10s %10s %10s %8s\n' file original "gzip -6" shrinkr diff
for f in alice29.txt asyoulik.txt cp.html fields.c grammar.lsp kennedy.xls lcet10.txt plrabn12.txt ptt5 sum xargs.1; do
  "$cli" gzip "$dir/$f" "$work/$f.gz"
  gunzip -c "$work/$f.gz" | cmp -s - "$dir/$f" || { echo "round trip failed: $f"; exit 1; }
  o=$(wc -c < "$dir/$f"); s=$(wc -c < "$work/$f.gz"); g=$(gzip -6 -c "$dir/$f" | wc -c)
  o=${o// /}; s=${s// /}; g=${g// /}
  orig_total=$((orig_total + o)); ours_total=$((ours_total + s)); gzip_total=$((gzip_total + g))
  printf '%-14s %10d %10d %10d %7.2f%%\n' "$f" "$o" "$g" "$s" "$(awk "BEGIN { print ($s - $g) * 100 / $g }")"
done
pct=$(awk "BEGIN { print ($ours_total - $gzip_total) * 100 / $gzip_total }")
printf '%-14s %10d %10d %10d %7.2f%%\n' TOTAL "$orig_total" "$gzip_total" "$ours_total" "$pct"
awk "BEGIN { exit !($pct <= 1) }" || { echo "FAIL: more than 1 % larger than gzip -6"; exit 1; }
echo "OK: within 1 % of gzip -6"
