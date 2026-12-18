Oxygen close, minimize and zoom buttons in AppKit windows.

**mkd -b 1** draws the KDE 4 Oxygen window buttons in running apps.
**mkd -b 0** restores the macOS buttons.
See [Mkd](../Commands/Mkd.md).

### Artwork

`src/buttons/export.c` follows the Oxygen window decoration of KDE 4.11.
The program renders each button at 22 points in five states, light and dark, at two scales.
The images are exported into `~/.local/share/makde/assets/buttons/`;
offline tests render the images into `build/assets/buttons/`.

### Controller

`src/buttons/controller.c` loads the runtime into each eligible app.

- Eligible app: A regular app, or an accessory `.app` outside the system directories.

- Sandboxed app: Receives sandbox read extensions for the runtime and the artwork.

- Command port: `org.makde.NAME.PID` takes `set`, `restore` and `verify`.

The controller observes the running applications, so a new app receives the buttons at launch.

### Runtime

`src/buttons/runtime.c` replaces `updateLayerWithFrame:inView:` of `_NSThemeWidgetCell`
and the layout and update methods of `NSThemeWidgetAquaduckVisualProvider`
and `NSThemeWidgetAppearanceBasedVisualProvider`.
All paths remain hooked because AppKit selects a renderer using the application's linked SDK.
Applications linked against SDK 15.5 use the appearance provider on macOS 27.
The replacement sets the Oxygen image for the state of the button as the layer contents.
The visual-provider path removes its native hosted subviews before drawing.

AppKit lights all three buttons when the pointer enters the group.
Oxygen highlights only the button under the pointer.
A tracking area on each button redraws that button on entry and exit.

Restore removes those areas, clears replacement contents and restores both sets of methods.
The tracker class survives image unloading; a reloaded runtime reuses the class
and binds its current callbacks before adding tracking areas.

### Verification

`tests/window-buttons.c` (**make test-buttons-renderers**, in **make test-suite**) checks actions, frames, tracking areas, rendering and restoration across eight cycles and four image reloads.
The target builds against both the current SDK and SDK 15.5 to exercise both providers.
`tests/native-abi-contracts.c` checks method encodings and contract admission offline.

### Appearance catalogs

AppKit reads the macOS button artwork from the catalogs in `SystemAppearance.bundle`.
That bundle is on the sealed system volume.
No user setting or environment variable redirects the bundle path.

Replacing the catalogs needs authenticated root turned off, and a macOS update restores the originals.
A redirect inside each app needs the same loading as the runtime.
AppKit would then also light all three buttons together.
mkd therefore keeps the runtime and does not patch catalogs.

## Files

- `~/.local/share/makde/assets/buttons/`: The button images, named `KIND_STATE[_dark]@SCALEx.png`.

- `build/window-buttons.dylib`: The runtime.

## See Also

- [Getting Started](Getting-Started.md)
- [Implementation](Implementation.md)
- [Mkd](../Commands/Mkd.md)
- [Research Index](Research-Index.md)
