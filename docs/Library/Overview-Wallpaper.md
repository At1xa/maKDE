WindowManager panel fade runtime lifecycle.

`src/overview/overview-wallpaper.c` installs the panel fade hooks in WindowManager.
The runtime leaves native Mission Control wallpaper filters, tint, layer
production and appearance unchanged. Replacement of that native appearance
producer remains unfinished.

### Host contract

On macOS 27.2.1, build 26B131, WindowManager owns Mission Control's menu-bar
alpha override. The executable SHA-256 is
`35f57fc7fb20241747fba5271aec0bccc2fd3ea981a418ce3596d63cec40418b`.

WindowManager imports `SLSTransactionSetMenuBarSystemOverrideAlpha` and
`SLSTransactionClearMenuBarSystemOverrideAlphas` through
`__DATA_CONST,__auth_got` and `__TEXT,__auth_stubs`, passing
`-1.0f` for Swift `Optional<Double>.none` clears.
The panel host publishes window IDs through a per-user file and libnotify.
WindowManager's sandbox denies the panel fade Mach service names.

After retiring menu outputs, the privileged WindowServer helper stages
`overview-wallpaper.dylib` under `/Library/Apple/usr/lib/mak4` and loads the
runtime into WindowManager. The imported sandbox profile permits executable
mappings under `/Library/Apple/usr/lib`. The helper's overview-load command
accepts only the wallpaper runtime and performs that load alone.

### Fade channel

The panel and WindowManager share
`Library/Application Support/com.apple.windowmanager/mak4/panel-fade.txt`
under the current account home directory resolved by `getpwuid_r()`.
WindowManager's sandbox grants read and write access to that service directory.
The runtime writes `panel-fade.status` beside the registry, including
installation errors, registered window count and applied fade count.

### Lifecycle

A rebuilt runtime calls the preceding owner's retirement callback before
installing the new fade hooks. That callback also removes appearance layers
owned by a preceding runtime version. The replacement itself creates no
wallpaper layers, filters, notification listener or Dock-owner process watch.
Retirement restores the owned fade hooks and unloads after callbacks drain.

**make test-overview-wallpaper AUTO_INSTALL=0** checks previous-owner
retirement and verifies native wallpaper filters and sublayers stay unchanged.
The fixture uses an isolated fade channel and only its own QuartzCore objects.

### Context probe

`scripts/overview-context-probe.c` builds a read-only injected probe.
The probe records twelve main-queue snapshots at one-second intervals.
Each snapshot includes context IDs, layer classes and names, geometry, opacity,
background alpha and filter lists. Hosted context IDs link wallpaper hosts
to their remote producers.

The probe never changes layer properties.
The image must remain loaded until all snapshots finish.

`MAK4_OVERVIEW_PROBE_FILE` selects an exact output path when set.
Otherwise the probe creates a unique `overview-context-PID-TIME.txt` file in
the process temporary directory. Existing files are refused.
Copy live captures to `build/probe/` for analysis.

## Files

- `src/overview/overview-wallpaper.c`: Fade owner registration and runtime retirement.

- `src/windowserver.c`: Privileged staging and loading.

## See Also

- [Blur rendering](../Overviews/Blur.md)
- [native analysis](../Overviews/Research.md)
