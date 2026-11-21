run a command under a temporary display mode

## SYNOPSIS

**build/display-mode-probe** [**--scale**] *seconds command* [*argument ...*]

**build/display-mode-probe --check**

**build/display-mode-probe --modes**

## DESCRIPTION

The probe switches the main display to the nearest usable mode with a different
point width and the same refresh rate. The probe waits *seconds*, runs *command* and
restores the original session mode. The delay is 0 through 30 seconds.
The probe does not change saved display preferences.

Before switching, the probe saves application window frames through public
accessibility APIs. The snapshot includes accessible off-screen windows and refuses to
switch if a visible, nontransparent layer-zero window cannot be preserved.
Windows must support position and size restoration.

After the command exits, the probe restores the original display mode and
verifies its native mode identifier. The probe restores changed window frames and
checks every saved frame. Any restoration failure makes the command fail.

SIGINT, SIGTERM and SIGHUP request cleanup through normal execution. An
interrupted child receives SIGTERM, then SIGKILL if the child fails to exit within
three seconds. The probe restores display and window state before exiting.

## OPTIONS

**--scale**
: Select a mode with a different pixel-to-point ratio. The nearest point width
  wins among usable modes with the original refresh rate. No suitable mode
  means failure before any display or window changes.

**--modes**
: List usable main-display modes with point size, pixel size, backing scale
  and refresh rate, without changing state.

**--check**
: Capture and release the window-frame snapshot without switching modes,
  moving windows or running a command.

## EXIT STATUS

The command's exit status is returned when state restoration succeeds.
One means preparation, switching or restoration failed; two means invalid
arguments. An interrupted run returns 128 plus the signal number.

## EXAMPLES

Build and check accessibility coverage before a live transition:

```sh
make build/display-mode-probe AUTO_INSTALL=0
build/display-mode-probe --check
```

Keep the retired SwiftUI fixture alive across a display-mode round trip:

```sh
make probe-status-swiftui-display AUTO_INSTALL=0
```

## SEE ALSO

status-swiftui-probe(8)

## CAVEATS

Accessibility access must already be granted. The probe requests no prompt.
The probe does not preserve inaccessible off-screen helper windows or windows created
by the command. Physical display connection changes are outside its scope.
