<!-- Logo: [![mak4 logo](.github/readme/logo.png)](#) -->

# mak4

KDE Plasma for macOS, drawn by macOS itself.

[Install](#install) · [Usage](#usage) · [Documentation](#documentation) ·
[Uninstall](#uninstall)

<!-- Hero: [![mak4 panel on macOS](.github/readme/hero.webp)](#) -->

mak4 replaces Apple's menu bar and Dock with a KDE Plasma panel and themes
Finder, window buttons and icons. It does not draw a fake bar on top of the
real one: the native menu bar and Dock stop producing frames, and the panel
takes their place.

## What you get

- **A real Plasma panel:** Global Menu, System Tray, task manager and clock in
  one bar, in place of both the menu bar and the Dock.
- **Overview:** Mission Control fades the wallpaper like KDE Overview.
- **KDE window buttons:** close, minimize and maximize in every app.
- **Dolphin-style Finder:** live picture previews on folder icons and KDE
  defaults for Finder preferences.
- **Icon themes:** application and folder icons themed in IconServices, kept
  across restarts.
- **Any Plasma theme:** KDE SVG and icon themes rendered as-is (Oxygen by
  default).
- **Pick what you want:** every module turns on and off on its own.
- **Lightweight:** no Electron, no overlay windows, no relaying data out of
  macOS processes.

## Install

mak4 targets macOS 27.2.1 (build `26B131`) on Apple silicon. Check with
`sw_vers -buildVersion` before installing. There are no prebuilt releases yet,
so build from source:

```sh
xcode-select --install
brew install luajit librsvg cairo pkg-config ffmpeg
git clone https://github.com/At1xa/mak4.git
cd mak4
make install
```

### Turn off SIP

The panel, overview, menu bar, Dock, window buttons and folder previews run
inside system processes. They need SIP off, arm64e code enabled and library
validation disabled. The icon theme, single-icon commands and Finder
preferences work with SIP on.

1. Shut down, then hold the power button until **Loading startup options**
   appears.
2. Select **Options**, then open **Utilities → Startup Security Utility** and
   set **Reduced Security**.
3. Open **Utilities → Terminal** and run:
   ```sh
   csrutil clear
   csrutil disable
   nvram boot-args="-arm64e_preview_abi amfi_get_out_of_my_way=1"
   ```
4. Restart.

After restarting, `csrutil status` should print `disabled` and
`nvram boot-args` should print both arguments.

### Grant Accessibility

Allow `mak4` in **System Settings → Privacy & Security → Accessibility**. It is
used for the Global Menu fallback, window tracking and tray discovery.

Then run `mak4 on`.

## Usage

```sh
mak4 on                 # panel, overview, Finder and window buttons
mak4 off                # back to native macOS
mak4 status             # check modules and native surfaces
mak4 icon-theme on      # theme app and folder icons
mak4 app-icon set APP IMAGE
mak4 folder-icon set IMAGE
```

Every module (`panel`, `overview`, `menu-bar`, `dock`, `finder`,
`window-buttons`, `icon-theme`) takes `on`, `off` and `status`.

## Troubleshooting

- `nvram: ... (iokit/common) not permitted`: SIP is only partly off. Run
  `csrutil clear` and `csrutil disable` again from Recovery.
- `runtime unavailable: ...dylib`: the dylib was rejected at load time.
  `amfi_get_out_of_my_way=1` is missing from `nvram boot-args`, or the Mac has
  not restarted since it was set.

## Documentation

The docs are Markdown that also installs as man pages, so you can read them
here or with `man`.

- [mak4(1)](.quire/docs/mak4.1.md): every command (`man mak4`)
- [research-index(7)](.quire/docs/research-index.7.md): how mak4 works
- [All pages](.quire/docs)

## Uninstall

```sh
mak4 off
mak4 icon-theme off
P=$(brew --prefix)      # or the PREFIX you installed to
rm -rf "$P/bin/mak4" "$P/libexec/mak4" "$P/share/mak4" "$P"/share/man/man*/mak4*
```

First restore any icons you changed with `app-icon` or `folder-icon` from the
backup directories they printed. To turn SIP back on, run `nvram -d boot-args` and
`csrutil enable` from the Recovery Terminal, then restart.

## License

[AGPL-3.0](LICENSE)
