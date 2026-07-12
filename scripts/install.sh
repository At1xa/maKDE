#!/bin/bash
# Install prebuilt runtimes; leave user settings and restore backups intact.
set -euo pipefail
command -v luajit >/dev/null || { echo 'install: LuaJIT is required for panel lifecycle commands' >&2; exit 1; }
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
prefix=${1:-/usr/local}
destdir=${2:-}
[[ $prefix == /* && $prefix != / && $prefix != *$'\n'* ]] || { echo 'install: PREFIX must be an absolute directory' >&2; exit 1; }
destination="$destdir$prefix/libexec/mak4"
[[ $destination != "$root" ]] || { echo 'install: destination is the source tree' >&2; exit 1; }
sync="$root/build/mak4-sync"
[[ -x $sync ]] || { echo "install: $sync is missing; run make first" >&2; exit 1; }
mkdir -p "$destination" "$destdir$prefix/bin" "$destdir$prefix/share/man/man1"
# mak4-sync writes each file to a temporary and renames it into place, so loaded
# dylibs retain their old inode until panel on reloads them. tree mirrors a
# directory and drops entries the source lost; never delete backups on update.
for directory in src config themes profiles; do
  mkdir -p "$destination/$directory"
  "$sync" tree "$root/$directory" "$destination/$directory"
done
mkdir -p "$destination/assets"
"$sync" tree "$root/assets" "$destination/assets"
# Build-only inputs stay in the checkout.
rm -rf "$destination/assets/sources" "$destination/assets/build-oxygen.sh" \
  "$destination/assets/build-tray.sh" "$destination/assets/.DS_Store"
mkdir -p "$destination/build" "$destination/research"
receipt_files=(mak4)
manifest=$root/build/.production-manifest
[[ -f $manifest ]] || { echo "install: $manifest is missing; run make first" >&2; exit 1; }
for binary in "$destination/build"/*; do
  [[ -f $binary ]] || continue
  grep -Fxq "build/${binary##*/}" "$manifest" || rm -f "$binary"
done
while IFS= read -r binary; do
  [[ -n $binary ]] || continue
  [[ $binary == build/* ]] || { echo "install: unexpected manifest entry: $binary" >&2; exit 1; }
  [[ -f $root/$binary ]] || { echo "install: $root/$binary is missing; run make first" >&2; exit 1; }
  "$sync" into "$destination/build" "$root/$binary"
  receipt_files+=("$binary")
done <"$manifest"
"$sync" into "$destination/research" "$root/research/DOCK_COMPATIBILITY.md"
if [[ ! -d $destination/backups ]]; then
  mkdir -p "$destination/backups"
  if [[ -z $destdir && -d $root/backups ]]; then "$sync" tree "$root/backups" "$destination/backups"; fi
fi
"$sync" into "$destination" "$root/mak4" "$root/PANEL_CHECKLIST.md"
printf '%s\n' "$root" >"$destination/.source-root"
printf '%s\n' "$prefix" >"$destination/.installed"
(cd "$root"; build/mak4-hash -a 256 "${receipt_files[@]}" src/*.sh src/cmd/*.sh src/buttons/service.sh src/panel-process src/panel-process.lua src/status-owners src/status-owners.lua config/*.json) >"$destination/.build-receipt"
# Quote the installed path for Bash, including prefixes containing spaces.
printf '#!/bin/bash\nexec %q "$@"\n' "$prefix/libexec/mak4/mak4" >"$destdir$prefix/bin/.mak4.new"
chmod 755 "$destdir$prefix/bin/.mak4.new"
mv -f "$destdir$prefix/bin/.mak4.new" "$destdir$prefix/bin/mak4"
install -m 644 "$root/man/mak4.1" "$destdir$prefix/share/man/man1/mak4.1"
if [[ -z $destdir ]]; then printf '%s\n' "$prefix" >"$root/build/.install-prefix"; fi
printf 'Installed mak4 in %s\n' "$destdir$prefix" >&2
