# Login-user launch agent: one event-driven watcher, no periodic app scans.
buttons_service() {
  local build_id previous verb=$1 label=org.mak4.windowbuttons plist="$HOME/Library/LaunchAgents/org.mak4.windowbuttons.plist"
  case $verb in
    start)
      build_id="$(/sbin/md5 -q "$ROOT/build/window-buttons")-$(/sbin/md5 -q "$ROOT/build/window-buttons.dylib")"
      if /bin/launchctl print "gui/$UID/$label" >/dev/null 2>&1; then
        previous=$(/usr/bin/plutil -extract EnvironmentVariables.MAK4_BUTTON_BUILD raw "$plist" 2>/dev/null || true)
        if [[ $previous == "$build_id" ]]; then return; fi
        # A running watcher owns the old executable and runtime hash even after
        # make replaces the files. Restart it so commands reach the new build.
        /bin/launchctl bootout "gui/$UID/$label"
      fi
      mkdir -p "$HOME/Library/LaunchAgents" "$HOME/Library/Logs/mak4"
      /usr/bin/plutil -create xml1 "$plist"
      /usr/bin/plutil -insert Label -string "$label" "$plist"
      /usr/bin/plutil -insert EnvironmentVariables -json '{}' "$plist"
      /usr/bin/plutil -insert EnvironmentVariables.MAK4_BUTTON_BUILD -string "$build_id" "$plist"
      /usr/bin/plutil -insert ProgramArguments -json '["placeholder"]' "$plist"
      /usr/bin/plutil -replace ProgramArguments.0 -string "$ROOT/build/window-buttons" "$plist"
      /usr/bin/plutil -insert ProgramArguments.1 -string "$ROOT" "$plist"
      /usr/bin/plutil -insert ProgramArguments.2 -string watch "$plist"
      /usr/bin/plutil -insert RunAtLoad -bool true "$plist"
      /usr/bin/plutil -insert KeepAlive -bool true "$plist"
      /usr/bin/plutil -insert StandardOutPath -string "$HOME/Library/Logs/mak4/windowbuttons.log" "$plist"
      /usr/bin/plutil -insert StandardErrorPath -string "$HOME/Library/Logs/mak4/windowbuttons.log" "$plist"
      /bin/launchctl bootout "gui/$UID/$label" 2>/dev/null || true
      /bin/launchctl bootstrap "gui/$UID" "$plist"
      # Commands go to the watcher once it listens; until then they would race its first pass.
      local i; for ((i = 0; i < 100; i++)); do "$DOCK_CALL" "org.mak4.windowbuttons.$UID" ping >/dev/null 2>&1 && break; sleep 0.05; done
      echo 'Window buttons will also apply to future GUI app launches and at login.' ;;
    stop)
      /bin/launchctl bootout "gui/$UID/$label" 2>/dev/null || true
      [[ ! -f $plist ]] || rm -f "$plist" ;;
    status)
      if /bin/launchctl print "gui/$UID/$label" >/dev/null 2>&1; then echo 'Launch watcher: running.'
      else echo 'ERROR: launch watcher stopped (new apps get no Oxygen buttons).'; return 1; fi ;;
  esac
}
