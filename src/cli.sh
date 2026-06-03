# Shared by the front ends. Expects ROOT; when CORE is set it is built if its
# sources changed and is what elevate runs.
if [[ -n "${CORE:-}" && ! -f $ROOT/.installed ]]; then
  make -s -q -C "$ROOT" "${CORE#"$ROOT/"}" 2>/dev/null || make -s -C "$ROOT" "${CORE#"$ROOT/"}" >&2
fi
# Root commands go through mak4-root (src/root.c): one password lasts until 30 minutes
# without use, and covers only mak4. sudo's own ticket follows the terminal, or its
# parent process without one, so agents and background jobs were asked every time.
# A rebuilt mak4-root gets its own server; the old one exits once unused.
ROOT_SOCKET=/var/run/mak4/$UID-$(/sbin/md5 -qs "$ROOT-$(/usr/bin/stat -f %m "$ROOT/build/mak4-root" 2>/dev/null)").sock
# The administrator password, asked in a macOS dialog (src/askpass.sh) when mak4-root
# is not already running.
elevate_once() {
  [[ $EUID -eq 0 || -n ${MAK4_ADMIN_PASS:-} ]] && return 0
  [[ -z ${MAK4_ADMIN_REFUSED:-} ]] || return 1 # cancelled once this run: do not ask again
  [[ -f $ROOT/.installed ]] || make -s -C "$ROOT" build/mak4-root >&2
  "$ROOT/build/mak4-root" run "$ROOT_SOCKET" 2>/dev/null && return 0
  local serve=("$ROOT/build/mak4-root" serve "$ROOT_SOCKET" "$UID" "$ROOT")
  /usr/bin/sudo -n "${serve[@]}" 2>/dev/null && return 0
  SUDO_ASKPASS="$ROOT/src/askpass.sh" /usr/bin/sudo -A "${serve[@]}" 2>/dev/null && return 0
  export MAK4_ADMIN_REFUSED=1
  echo 'mak4: administrator password not given.' >&2; return 1
}
# Runs a command as root.
elevate_run() {
  if [[ $EUID -eq 0 ]]; then "$@"
  elif [[ -n ${MAK4_ADMIN_PASS:-} ]]; then "$ROOT/research/tools/admin-pass" run "$@"
  else elevate_once && "$ROOT/build/mak4-root" run "$ROOT_SOCKET" "$@"
  fi
}
elevate() { elevate_run "$CORE" "$@"; }
