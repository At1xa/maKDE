# Shared by the front ends. Expects ROOT; when CORE is set it is built if its
# sources changed and is what elevate runs.
if [[ -n "${CORE:-}" && ! -f $ROOT/.installed ]]; then
  make -s -q -C "$ROOT" "${CORE#"$ROOT/"}" 2>/dev/null || make -s -C "$ROOT" "${CORE#"$ROOT/"}" >&2
fi
# The administrator password, asked once in a macOS dialog (src/askpass.sh); every later
# elevated step in this run, including background jobs, reuses sudo's ticket.
elevate_once() {
  [[ $EUID -eq 0 || -n ${MAK4_ADMIN_PASS:-} ]] && return 0
  [[ -z ${MAK4_ADMIN_REFUSED:-} ]] || return 1 # cancelled once this run: do not ask again
  /usr/bin/sudo -n -v 2>/dev/null && return 0
  SUDO_ASKPASS="$ROOT/src/askpass.sh" /usr/bin/sudo -A -v 2>/dev/null && return 0
  export MAK4_ADMIN_REFUSED=1
  echo 'mak4: administrator password not given.' >&2; return 1
}
# Runs a command as root.
elevate_run() {
  if [[ $EUID -eq 0 ]]; then "$@"
  elif [[ -n ${MAK4_ADMIN_PASS:-} ]]; then "$ROOT/research/tools/admin-pass" run "$@"
  else elevate_once && /usr/bin/sudo -n -- "$@"
  fi
}
elevate() { elevate_run "$CORE" "$@"; }
