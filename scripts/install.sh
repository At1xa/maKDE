#!/bin/bash
# Install prebuilt runtimes; leave user settings and restore backups intact.
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
prefix=${1:-/opt/homebrew}
destdir=${2:-}
[[ $prefix == /* && $prefix != / && $prefix != *$'\n'* ]] || { echo 'install: PREFIX must be an absolute directory' >&2; exit 1; }
destination="$destdir$prefix/libexec/mak4"
[[ $destination != "$root" ]] || { echo 'install: destination is the source tree' >&2; exit 1; }
mkdir -p "$destination" "$destdir$prefix/bin" "$destdir$prefix/share/man/man1"
# Existing runtime files are replaced by rename, so loaded dylibs retain their
# old inode until panel on reloads them. Never delete backups during an update.
for directory in src assets config themes profiles; do
  mkdir -p "$destination/$directory"
  /usr/bin/rsync -a --delay-updates --delete-after "$root/$directory/" "$destination/$directory/"
done
mkdir -p "$destination/build" "$destination/research/tools"
receipt_files=(mak4)
for binary in "$root"/build/*; do
  [[ -f $binary && ( $binary == *.dylib || -x $binary ) ]] || continue
  case $binary in *-test|*-fixture|*-export|*/transition-probe|*.o) continue;; esac
  /usr/bin/rsync -a "$binary" "$destination/build/"
  receipt_files+=("${binary#"$root/"}")
done
/usr/bin/rsync -a "$root/research/tools/admin-pass" "$destination/research/tools/"
/usr/bin/rsync -a "$root/research/DOCK_COMPATIBILITY.md" "$destination/research/"
if [[ ! -d $destination/backups ]]; then
  mkdir -p "$destination/backups"
  if [[ -z $destdir && -d $root/backups ]]; then /usr/bin/rsync -a "$root/backups/" "$destination/backups/"; fi
fi
/usr/bin/rsync -a "$root/mak4" "$root/PANEL_CHECKLIST.md" "$destination/"
printf '%s\n' "$root" >"$destination/.source-root"
printf '%s\n' "$prefix" >"$destination/.installed"
(cd "$root"; LC_ALL=C shasum -a 256 "${receipt_files[@]}" src/*.sh src/cmd/*.sh src/buttons/service.sh config/*.json) >"$destination/.build-receipt"
# Quote the installed path for Bash, including prefixes containing spaces.
printf '#!/bin/bash\nexec %q "$@"\n' "$prefix/libexec/mak4/mak4" >"$destdir$prefix/bin/.mak4.new"
chmod 755 "$destdir$prefix/bin/.mak4.new"
mv -f "$destdir$prefix/bin/.mak4.new" "$destdir$prefix/bin/mak4"
install -m 644 "$root/man/mak4.1" "$destdir$prefix/share/man/man1/mak4.1"
if [[ -z $destdir ]]; then printf '%s\n' "$prefix" >"$root/build/.install-prefix"; fi
printf 'Installed mak4 in %s\n' "$destdir$prefix" >&2
