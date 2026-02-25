# Shared by the front ends. Expects ROOT; when CORE is set it is built if its
# sources changed and is what elevate runs.
if [[ -n "${CORE:-}" ]]; then
  make -s -q -C "$ROOT" "${CORE#"$ROOT/"}" 2>/dev/null || make -s -C "$ROOT" "${CORE#"$ROOT/"}" >&2
fi
# Runs a command as root: sudo in an interactive terminal, otherwise the macOS dialog.
elevate_run() {
  if [[ $EUID -eq 0 ]]; then "$@"
  elif [[ -n ${MAK4_ADMIN_PASS:-} ]]; then "$ROOT/research/tools/admin-pass" run "$@"
  # MAK4_SUDO: run_all already got sudo credentials in the terminal for its background jobs.
  elif [[ -n ${MAK4_SUDO:-} || ( -t 0 && -t 1 ) ]]; then /usr/bin/sudo -- "$@"
  else
    /usr/bin/osascript - "$@" <<'APPLESCRIPT'
on run arguments
  set shellCommand to ""
  repeat with arg in arguments
    set shellCommand to shellCommand & quoted form of (contents of arg) & " "
  end repeat
  do shell script shellCommand with administrator privileges
end run
APPLESCRIPT
  fi
}
elevate() { elevate_run "$CORE" "$@"; }
