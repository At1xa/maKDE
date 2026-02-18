#!/bin/bash
set -euo pipefail
export LC_ALL=C
ROOT="$(cd -- "$(dirname -- "$0")/.." && pwd)"
CORE="$ROOT/build/appicon-core"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/appicon-tests.XXXXXX")"
# Test artifacts are disposable and only our own temporary directory is removed.
trap '/usr/bin/find "$TMP" -type f -delete; /usr/bin/find "$TMP" -depth -type d -empty -delete' EXIT
expect_failure() {
  if "$@" >"$TMP/error.txt" 2>&1; then
    echo "Unexpected success: $*" >&2; exit 1
  fi
}
"$ROOT/mak4" appicon --help >"$TMP/help.txt"
expect_failure "$CORE" prepare /missing.app "$ROOT/assets/sources/IOS_6_Settings_icon_iPad.webp" "$TMP/missing"
expect_failure "$ROOT/mak4" appicon set --size invalid com.apple.systempreferences "$ROOT/assets/sources/IOS_6_Settings_icon_iPad.webp"
expect_failure "$ROOT/mak4" appicon set --size
printf 'invalid image\n' >"$TMP/bad.webp"
expect_failure "$CORE" prepare '/System/Applications/System Settings.app' "$TMP/bad.webp" "$TMP/bad"
[[ ! -e "$TMP/bad" ]]
"$CORE" prepare com.apple.systempreferences "$ROOT/assets/sources/IOS_6_Settings_icon_iPad.webp" "$TMP/plan"
expect_failure "$CORE" prepare com.apple.systempreferences "$ROOT/assets/sources/IOS_6_Settings_icon_iPad.webp" "$TMP/plan"
"$CORE" prepare com.apple.systempreferences "$ROOT/assets/sources/IOS_6_Settings_icon_iPad.webp" "$TMP/small" small "$ROOT/profiles/macos14-settings.tsv"
cmp "$TMP/small/reference-profile.tsv" "$ROOT/profiles/macos14-settings.tsv"
expect_failure "$CORE" prepare com.apple.systempreferences "$ROOT/assets/sources/IOS_6_Settings_icon_iPad.webp" "$TMP/no-profile" small
[[ ! -e "$TMP/no-profile" ]]
[[ -s "$TMP/plan/manifest.tsv" ]]
# The strict body-size audit is only meaningful with a measured small-mode profile.
expect_failure "$CORE" verify-size "$TMP/plan"
expect_failure "$ROOT/mak4" appicon verify-size
while IFS=$'\t' read -r name before after; do
  [[ "$(gzip -dc "$TMP/plan/original/$name.gz" | shasum -a 256 | cut -d ' ' -f1)" == "$before" ]]
  [[ "$(gzip -dc "$TMP/plan/replacement/$name.gz" | shasum -a 256 | cut -d ' ' -f1)" == "$after" ]]
  gzip -dc "$TMP/plan/original/$name.gz" | cmp -s - "/Library/Caches/com.apple.iconservices.store/$name"
done <"$TMP/plan/manifest.tsv"
if [[ $EUID -ne 0 ]]; then expect_failure "$CORE" apply "$TMP/plan"; fi
"$CORE" render com.apple.systempreferences "$TMP/render.png"
[[ -s "$TMP/render.png" ]]
echo 'Smoke tests passed; no cache replacements made by this test.'
