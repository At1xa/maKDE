classify CoreWLAN signal strength for the tray

## SYNOPSIS

`mak4_wifi_level(rssi)`

## DESCRIPTION

The Wi-Fi level module converts CoreWLAN RSSI to the signal quarters used by
Plasma's network icon. Nonnegative input means disconnected and returns `-1`.
Negative input returns `0`, `25`, `50`, `75` or `100`.

The transitions occur at RSSI values `-93`, `-81`, `-68` and `-56`.
Classification uses comparisons, so every value representable by `long` is
accepted without arithmetic overflow.

The [event channel](wifi-channel.3.md) separately coalesces reports and
rejects stale sessions.

## FILES

`src/menubar/wifi-level.c`
: Signal classification.

`src/menubar/wifi-events.hpp`
: Remaining event-channel adapter.

## SEE ALSO

tray(7), tests(8)
