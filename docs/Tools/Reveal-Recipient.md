Check fullscreen reveal delivery outside a tile.

## Synopsis

**make test-panel-new-space AUTO_INSTALL=0**

**build/reveal-recipient-probe** *command* [*argument ...*]

## Description

The C recipient registers for `org.mak4.panel.reveal`, starts the command
and waits for the command to exit. The recipient creates no AppKit windows
or fullscreen tile connection. A successful run requires a successful command,
at least one reveal wake-up and no native menu-bar output before or afterward.

**test-panel-new-space** runs the live panel reveal driver through this
recipient. The driver opens a temporary document in TextEdit and enters a new
fullscreen Space via Accessibility, letting the installed Global Menu watcher
serve TextEdit natively. The installed panel belongs to a separate process.
The driver checks the panel window at reveal, during a three-second toolbar
hold and after hiding. Native menu height must stay unchanged and title source
publication must stay retired.

The driver exits fullscreen, closes only the temporary TextEdit document and
restores its foreground and pointer state.

The WindowServer companion-placement hook posts the process-independent
wake-up after canonical reveal changes. The panel subscribes to that wake-up
and reads the current reveal through the admitted server request.
Apple's coordinated fullscreen notifications still target tile connections;
the bridge supplies the non-tile recipient path.

## Exit Status

Zero means the command succeeded, reveal notifications arrived and outputs
stayed retired at the two censuses. Command failure, no notification,
registration failure or a native output returns nonzero.

## Caveats

The two output censuses do not continuously observe native output creation.
The recipient counts wake-ups, not rendered animation frames.
The panel fixture checks the rendered window separately.
Other display and tiled-Space transitions remain separate requirements.

## See Also

- [Menu Companions](../Internals/Menu-Companions.md)
- [Menu Outputs](../Internals/Menu-Outputs.md)
- [Spaces](../Overviews/Spaces.md)
