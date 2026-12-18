Discover the native notification padding owner.

## Synopsis

`mkd_status_image_owners(owners)`

`mkd_notification_owner_image(path)`

`mkd_status_client_image(path)`

## Description

`mkd_status_image_owners()` adds same-user processes whose executable matches
either `mkd_notification_owner_image()` or `mkd_status_client_image()` to the
mutable Core Foundation PID set *owners*.
The scan runs beside layer-25 and accessibility status-item discovery so the
notification service and scene-backed status clients are found even without a
status-item window.

`mkd_notification_owner_image()` returns one when *path* contains the revealed
menu-height selector and a unique notification-padding calculation in an arm64
text section.
`mkd_status_client_image()` returns one when an arm64 executable slice of *path*
links `MenuBarClient.framework`.
The detector checks each arm64 slice of a fat image separately and uses no
process or application name to select an owner.

Results are cached by device, inode, size and modification time, and persisted
to `$TMPDIR/makde/image-flags.cache`.
The detector reads selectors before scanning instructions to avoid reading the
text of unrelated executables.

The status runtime supplies the configured top panel thickness to the matched
padding caller. A bottom panel reserves zero at the top. Unrelated screen and
status-bar queries retain native values.
The service shares status-owner startup records and restoration, so stopping
the panel restores native notification placement.

## Files

- `src/menubar/notification-owner.h`: Image detector and same-user owner scan declarations.

- `src/menubar/notification-owner.c`: Executable contract, flag cache and same-user process discovery.

- `src/menubar/notification-padding.h`: Unique padding calculation matcher.

- `src/menubar/work-area.c`: Caller-specific screen and status-bar query replacement.

## See Also

- [Status Items](../Overviews/Status-Items.md)
- [Panel](../Overviews/Panel.md)
- [native analysis](../Overviews/Research.md)
