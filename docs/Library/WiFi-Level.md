Classify CoreWLAN signal strength for the tray.

## Synopsis

`mak4_wifi_level(rssi)`

## Description

The Wi-Fi level module converts CoreWLAN RSSI to the signal quarters used by
Plasma's network icon. Nonnegative input means disconnected and returns `-1`.
Negative input returns `0`, `25`, `50`, `75` or `100`.

The transitions occur at RSSI values `-94`, `-82`, `-69` and `-57`.
Classification uses comparisons, so every value representable by `long` is
accepted without arithmetic overflow.

`mak4_wifi_icon()` selects the corresponding plasma network icon name or
`network-wireless-off` / `network-wireless-disconnected`.

## Files

- `src/menubar/wifi-level.h`: Signal classification and icon-name mapping.

## See Also

- [Tray](../Overviews/Tray.md)
- [Tests](../Tools/Tests.md)
