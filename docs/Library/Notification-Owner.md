Discover the native notification padding owner.

## Synopsis

`mak4_notification_owners(owners)`

`mak4_notification_owner_image(path)`

## Description

`mak4_notification_owners()` adds same-user processes whose executable owns
native notification padding to the mutable Core Foundation PID set *owners*.
The discovery runs beside status-item discovery because the notification
service does not need a status item.

`mak4_notification_owner_image()` returns one when *path* contains the revealed
menu-height selector and a unique notification-padding calculation in an arm64
text section. The detector checks each architecture of a fat image separately.
No process or application name selects the owner.
Results are cached by device, inode, size and modification time.
The detector reads selectors before scanning instructions to avoid reading the
text of unrelated executables.

The status runtime supplies the configured top panel thickness to the matched
padding caller. A bottom panel reserves zero at the top. Unrelated screen and
status-bar queries retain native values.
The service shares status-owner startup records and restoration, so stopping
the panel restores native notification placement.

## Files

- `src/menubar/notification-owner.c`: Executable contract and same-user process discovery.

- `src/menubar/notification-padding.h`: Unique padding calculation matcher.

- `src/menubar/work-area.c`: Caller-specific screen and status-bar query replacement.

## See Also

- [Status Items](../Overviews/Status-Items.md)
- [Panel](../Overviews/Panel.md)
- [native analysis](../Overviews/Research.md)
