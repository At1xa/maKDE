Classify CoreWLAN signal strength for the tray.

## Synopsis

`mak4_wifi_level(rssi)`

## Description

The Wi-Fi level module converts CoreWLAN RSSI to the signal quarters used by
Plasma's network icon. Nonnegative input means disconnected and returns `-1`.
Negative input returns `0`, `25`, `50`, `75` or `100`.

The transitions occur at RSSI values `-93`, `-81`, `-68` and `-56`.
Classification uses comparisons, so every value representable by `long` is
accepted without arithmetic overflow.

The [event channel](WiFi-Channel.md) separately coalesces reports and
rejects stale sessions.

## Files

- `src/menubar/wifi-level.c`: Signal classification.

- `src/menubar/wifi-channel.h`: Event-channel interface.

## See Also

- [Tray](../Overviews/Tray.md)
- [Tests](../Tools/Tests.md)
