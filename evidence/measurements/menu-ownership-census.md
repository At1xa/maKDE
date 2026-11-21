# Menu ownership census

Undated live census, moved here from mak4-menu-ownership(7) on 2026-11-15.
It is a measurement, not a contract.

The current installed census finds seven native WindowServer `Menubar` windows and
nine original system slots: eight belonging to ControlCenter and one to
TextInputMenuAgent. The display metric reports the configured 48 pt thickness.
All six loaded app-menu runtimes report `nativeTitlesRetired=1`,
`nativeTitleWindows=0`.

ControlCenter reports seven hosted entries, including one inert clock entry;
TextInputMenuAgent reports one. SystemUIServer is running but has no responding
status runtime in the live query. Spotlight and AirPlayUIAgent are running;
that alone does not establish whether either has a separate active bar producer.

These observations do not prove coverage of all apps, extras or future items.
The current window census uses selected owner/name/level classifications. Use
producer-level registration and teardown evidence for retirement acceptance.
