# mak4

KWin userspace for macOS.

[Install](#install) · [Usage](#usage) · [Documentation](#documentation) ·
[Uninstall](#uninstall)

mak4 replaces Apple's menu bar and Dock with a KDE Plasma panel and themes
Finder, window buttons and icons. Native menu bar and Dock stop producing frames.

## Features

- **Plasma panel:** Global Menu, System Tray, task manager and clock.
- **KDE window buttons:** traffic light buttons can be replaced with KDE buttons.
- **Dolphin-style Finder:** live picture previews on folder icons and KDE
  defaults for Finder preferences.
- **Any Plasma theme:** Oxygen is picked as the default as it aligns with liquid glass.
- **Pick what you want:** each module is togglable.
- **Blazingly Fast:** written in suckless style C and LuaJIT for non-runtime config.

## Install

mak4 is tested on macOS 27.2.1 (build `26B131`) Apple silicon.

```sh
xcode-select --install
brew install luajit librsvg cairo pkg-config ffmpeg
git clone <repository-url> mak4
cd mak4
make install
```

### System setup

The `panel`, `menu bar`, `dock`, `window buttons` and `folder previews` run
inside system processes. They need SIP off, arm64e code enabled and library
validation disabled.

1. Hold the power button until **Loading startup options**
   appears.
2. Select **Options**, then open **Utilities → Startup Security Utility** and
   set **Reduced Security**.
3. Open **Utilities → Terminal** and run:
   ```sh
   csrutil clear
   csrutil disable
   nvram boot-args="-arm64e_preview_abi"
   reboot
   ```
4. After restarting into macOS, disable Library Validation (keeps AMFI enabled)
   and reboot once:
   ```sh
   sudo defaults write /Library/Preferences/com.apple.security.libraryvalidation.plist DisableLibraryValidation -bool true
   reboot
   ```

After rebooting, `csrutil status` prints `disabled`, `nvram boot-args` prints
`-arm64e_preview_abi`, and `defaults read /Library/Preferences/com.apple.security.libraryvalidation.plist DisableLibraryValidation`
prints `1`.

## Usage

```sh
mak4 1                      # panel, Finder and window buttons
mak4 0                      # back to native macOS
mak4 -s                     # check modules and native surfaces
mak4 -t NAME                # switch theme, or search and install from KDE sources
mak4 -t --icons 1           # theme app and folder icons
mak4 -t --folder set IMAGE
```

Every module (`-p`, `-m`, `-d`, `-f`, `-b`, `-t --icons`) takes `1`, `0` and `-s`.
`mak4 -t NAME` switches to an installed theme, or searches KDE sources when not
installed locally, automatically installing an exact or unique match or listing
similar matches if ambiguous.

## Documentation

- [docs/Home.md](docs/Home.md): full documentation
- [docs/Commands/Mak4.md](docs/Commands/Mak4.md): every command (`man mak4`)
- [docs/Overviews/Research-Index.md](docs/Overviews/Research-Index.md): how mak4 works

## Uninstall

```sh
mak4 0
mak4 -t --icons 0
P=$(brew --prefix)      # or the PREFIX you installed to
rm -rf "$P/bin/mak4" "$P/libexec/mak4" "$P/share/mak4" "$P"/share/man/man*/mak4*
```

To restore Library Validation and turn SIP back on, run:

```sh
sudo defaults delete /Library/Preferences/com.apple.security.libraryvalidation.plist DisableLibraryValidation
```

Then run `nvram -d boot-args` and `csrutil enable` from the Recovery Terminal and
restart.

## License

[AGPL-3.0](LICENSE)
