# One build tree for every mkd component. Outputs go to build/.
.DEFAULT_GOAL := all
JOBS ?= 8
JOBS_FLAG_0 := -j$(JOBS)
MAKEFLAGS += $(JOBS_FLAG_$(MAKELEVEL))
AUTO_INSTALL ?= 1
test test-%: AUTO_INSTALL = 0
# Injected dylibs must be arm64e (boot-args -arm64e_preview_abi).
ARCH ?= arm64e
UNLOAD_DELAY ?= 15
RSVG_CFLAGS = $$(pkg-config --cflags librsvg-2.0 cairo)
RSVG_LIBS = $$(pkg-config --libs librsvg-2.0 cairo)
FFMPEG_FLAGS = $$(pkg-config --cflags --libs libavformat libavcodec libavutil libswscale)
# Injected images are loaded by content hash and a loaded image stays mapped, so a rebuild of
# the same source must give the same bytes: clang's loop vectorizer orders some lanes
# differently from run to run, and the linked debug map names clang's temporary objects.
CACHE_LIBS := -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -lz
DEPFLAGS = -MMD -MP -MF $@.d -MT $@
C99 = $(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $(DEPFLAGS)
C99S = $(C99) -Wdeclaration-after-statement
HOST_C99 = $(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $(DEPFLAGS)
OBJC = $(C99) -fobjc-arc
OBJCS = $(C99S) -fobjc-arc
build:
	@mkdir -p $@

CORE_HELPERS := build/mkd-root build/appicon-core build/foldericon-core build/dock-call build/mkd-inject build/mkd-reclaim build/mkd-windowserver build/window-buttons build/mkd-thumbnail
CORES := build/mkd $(CORE_HELPERS)

# Media thumbnails for files Quick Look cannot open, from FFmpeg's libraries
# (the host architecture: Homebrew builds them without arm64e).
build/mkd-thumbnail: src/thumbnail.c | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $(DEPFLAGS) src/thumbnail.c $(FFMPEG_FLAGS) -framework CoreFoundation -framework CoreGraphics -framework ImageIO -o $@
DYLIBS := build/overview-wallpaper.dylib build/dock-tile.dylib build/dock-background.dylib build/menubar.dylib build/finder-preview.dylib build/window-buttons.dylib

.PHONY: all production install cores dylibs test clean release

.PHONY: test-suite test-lifetimes-run
test: production assets build/mkd-install test-suite
PREFIX ?=
PANEL_RUNTIME = build/panel-session build/panel-items build/menubar-status build/menubar-status.dylib build/top-windows
EXPORTERS = build/panel-export build/tasks-export build/buttons-export build/aurorae-export build/icon-export
# Installed artifacts only. Probes, benchmarks and test dylibs stay in build/.
PRODUCTION_ARTIFACTS = $(CORES) $(DYLIBS) $(PANEL_RUNTIME) $(EXPORTERS)
production: cores dylibs $(PANEL_RUNTIME) $(EXPORTERS)
.PHONY: manuals
manuals:
	@if command -v quire >/dev/null; then quire >/dev/null; fi
all: production build/mkd-install
	@if test -f build/.install-prefix && test "$(AUTO_INSTALL)" != 0; then if command -v quire >/dev/null; then quire >/dev/null; fi; build/mkd-install "$$(cat build/.install-prefix)"; fi
install: production build/mkd-install manuals
	prefix="$(PREFIX)"; [ -n "$$prefix" ] || prefix="$(HOMEBREW_PREFIX)"; [ -n "$$prefix" ] || prefix="$$(cat build/.install-prefix 2>/dev/null || true)"; [ -n "$$prefix" ] || prefix="/usr/local"; build/mkd-install "$$prefix" "$(DESTDIR)"
VERSION ?= 27.2.1v1
release: production manuals
	@rm -rf dist/stage && mkdir -p dist/stage/bin dist/stage/share/man
	@cp build/mkd dist/stage/bin/mkd
	@chmod 755 dist/stage/bin/mkd
	@cp LICENSE README.md dist/stage/
	@if test -d build/man; then cp -R build/man/. dist/stage/share/man/; fi
	@tar -C dist/stage -czf "dist/makde-$(VERSION)-macos-arm64e.tar.gz" .
	@rm -rf dist/stage
	@(cd dist && shasum -a 256 "makde-$(VERSION)-macos-arm64e.tar.gz" > SHA256SUMS.txt)
	@sha="$$(awk '{print $$1}' dist/SHA256SUMS.txt)"; \
	VER="$(VERSION)" SHA="$$sha" luajit -e 'local v,s=os.getenv("VER"),os.getenv("SHA"); local f=assert(io.open("Casks/makde.rb","rb")); local d=f:read("*a"); f:close(); d=d:gsub("version \"[^\"]+\"", "version \""..v.."\""):gsub("sha256 [^\n]+", "sha256 \""..s.."\""); f=assert(io.open("Casks/makde.rb","wb")); f:write(d); f:close()'
	@echo "Release ready: dist/makde-$(VERSION)-macos-arm64e.tar.gz"
	@cat dist/SHA256SUMS.txt
cores: $(CORES)
dylibs: $(DYLIBS)

# --- icon-cache cores (client binaries, admin writes happen at run time) ---
build/icon-cache.o: src/icon-cache.c | build
	$(C99S) -c src/icon-cache.c -o $@
build/appicon-core: src/appicon.c build/util.o build/icon-cache.o build/icon-bitmap.o build/kde-core.o | build
	$(C99S) src/appicon.c build/util.o build/icon-cache.o build/icon-bitmap.o build/kde-core.o $(CACHE_LIBS) -framework Accelerate -o $@
build/foldericon-core: src/foldericon.c build/util.o build/icon-cache.o build/icon-bitmap.o build/kde-core.o | build
	$(C99S) src/foldericon.c build/util.o build/icon-cache.o build/icon-bitmap.o build/kde-core.o $(CACHE_LIBS) -framework Accelerate -o $@

# --- injected dylibs (native loads; LLDB for Finder launch-time loading) ---
build/window-events-offscreen-test: tests/window-events-offscreen.c build/window-events.o build/objc-try.o | build
	$(C99S) -fblocks -fexceptions tests/window-events-offscreen.c build/window-events.o build/objc-try.o -framework AppKit -framework ApplicationServices -lobjc -o $@
.PHONY: test-window-events
test-window-events: build/window-events-offscreen-test
	MKD_PANEL_CHANNEL=notice-fixture ./build/window-events-offscreen-test
build/dock-tile.dylib: src/dock/tile.c build/calls.o | build
	$(C99) -dynamiclib -Wl,-S src/dock/tile.c build/calls.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -o $@
build/import-page.o: src/dock/import-page.c
build/calls.o: src/inject/calls.c
build/dock-retire.o: src/dock/retire.c | build
	$(C99) -fblocks -c src/dock/retire.c -o $@
build/dock-floor.o: src/dock/floor.c | build
	$(C99S) -c src/dock/floor.c -o $@
build/dock-frame.o: src/dock/frame.c
build/dock-background.o: src/dock/background.c | build
	$(C99) -fno-vectorize -fexceptions -c src/dock/background.c -o $@
DOCK_BG_OBJS = build/dock-background.o build/dock-frame.o build/server-handoff.o build/dock-floor.o build/menubar-fade.o build/fade-channel.o build/import-page.o build/minimize-target.o build/code-page.o build/image-uuid.o build/dock-retire.o build/calls.o build/objc-try.o
build/dock-background.dylib: $(DOCK_BG_OBJS) | build
	$(CC) -arch $(ARCH) -dynamiclib -fno-vectorize -Wl,-S $(DOCK_BG_OBJS) $(CACHE_LIBS) -o $@
build/dock-contracts-test: tests/dock-floor-background.c tests/dock-retire-contract.c tests/minimize-target.c src/dock/background.c src/dock/retire.c src/dock/minimize-target.c build/dock-frame.o build/dock-floor.o build/code-page.o build/image-uuid.o build/calls.o build/objc-try.o build/minimize-targets.o | build
	$(C99S) -fno-vectorize -fexceptions -fblocks tests/dock-floor-background.c tests/dock-retire-contract.c tests/minimize-target.c build/dock-frame.o build/dock-floor.o build/code-page.o build/image-uuid.o build/calls.o build/objc-try.o build/minimize-targets.o $(CACHE_LIBS) -framework Foundation -framework QuartzCore -o $@
.PHONY: test-dock-contracts
test-dock-contracts: build/dock-contracts-test build/assets/panel/pieces.tsv
	./build/dock-contracts-test
build/dock-label-redirect.dylib: tests/dock-label-redirect.c | build
	$(C99S) -dynamiclib tests/dock-label-redirect.c -o $@
build/compat-server.o: src/dock/compat-server.c | build
	$(C99S) -fblocks -c src/dock/compat-server.c -o $@
build/mkd-dockd: src/dock/compat-daemon.c build/compat-server.o build/dock-protocol.o build/dock-native-state.o | build
	$(C99S) -fblocks src/dock/compat-daemon.c build/compat-server.o build/dock-protocol.o build/dock-native-state.o -framework CoreFoundation -lbsm -o $@
build/dock-daemon-contract: tests/dock-daemon.c build/dock-protocol.o build/dock-native-state.o | build
	$(C99S) -Wno-deprecated-declarations tests/dock-daemon.c build/dock-protocol.o build/dock-native-state.o -framework AppKit -framework Foundation -framework ApplicationServices -lobjc -o $@

.PHONY: test-dock-daemon
test-dock-daemon: build/mkd-dockd build/dock-daemon-contract build/dock-label-redirect.dylib
	./build/dock-daemon-contract "$(CURDIR)/build/mkd-dockd" "$(CURDIR)/build/dock-label-redirect.dylib"
build/dock-badges.o: src/panel/dock-badges.c | build
build/dock-session.o: src/panel/dock-session.c | build
build/minimize-targets.o: src/panel/minimize-targets.c | build
DOCK_ITEMS_OBJS := build/dock-items.o build/dock-menu-icons.o build/dock-recent.o
build/finder-preview.o: src/finder/preview.c | build
	$(C99) -fno-vectorize -fexceptions -c src/finder/preview.c -o $@
build/finder-preview.dylib: build/finder-preview.o build/objc-try.o | build
	$(CC) -arch $(ARCH) -dynamiclib -fno-vectorize -Wl,-S build/finder-preview.o build/objc-try.o $(CACHE_LIBS) -framework QuickLook -framework CoreServices -o $@
build/runtime-unload-test: tests/runtime-unload.c | build
	$(C99S) tests/runtime-unload.c -framework AppKit -lobjc -o $@

.PHONY: test-runtime-unload test-runtime-unload-cf test-runtime-unload-appkit-nonres test-runtime-unload-appkit-res test-preview
test-runtime-unload-cf: build/runtime-unload-test build/menubar.dylib build/dock-tile.dylib build/dock-background.dylib
	MKD_UNLOAD_DELAY_MS=$(UNLOAD_DELAY) ./build/runtime-unload-test --batch-cf
test-runtime-unload-appkit-nonres: build/runtime-unload-test build/menubar-status.dylib build/window-buttons.dylib build/finder-preview.dylib build/assets/buttons/close_active@2x.png
	MKD_UNLOAD_DELAY_MS=$(UNLOAD_DELAY) ./build/runtime-unload-test --batch-appkit-nonres
test-runtime-unload-appkit-res: build/runtime-unload-test build/menubar-status.dylib build/window-buttons.dylib build/finder-preview.dylib build/assets/buttons/close_active@2x.png
	MKD_UNLOAD_DELAY_MS=$(UNLOAD_DELAY) ./build/runtime-unload-test --batch-appkit-res
test-runtime-unload: test-runtime-unload-cf test-runtime-unload-appkit-nonres test-runtime-unload-appkit-res
test-lifetimes-run: test-runtime-unload test-preview test-process-lifecycle
test-preview: build/preview-test build/mkd-thumbnail build/assets/icons/places/folder/256.png
	MKD_PREVIEW_FIXTURES_DIR="$(CURDIR)/build/test-fixtures/preview" ./build/preview-test
build/buttons-contract.o: src/buttons/contract.c | build
	$(C99) -c src/buttons/contract.c -o $@
build/window-buttons.dylib: src/buttons/runtime.c build/buttons-contract.o | build
	$(C99) -dynamiclib -Wl,-S src/buttons/runtime.c build/buttons-contract.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -o $@
build/window-buttons-test: tests/window-buttons.c | build
	$(C99S) tests/window-buttons.c -framework AppKit -framework QuartzCore -lobjc -o $@
build/window-buttons-old-sdk-test: tests/window-buttons.c | build
	$(C99S) -Wl,-platform_version,macos,11.0,15.5 tests/window-buttons.c -framework AppKit -framework QuartzCore -lobjc -o $@
.PHONY: test-buttons-renderers
test-buttons-renderers: build/window-buttons-test build/window-buttons-old-sdk-test build/window-buttons.dylib build/assets/buttons/close_active@2x.png
	MKD_UNLOAD_DELAY_MS=$(UNLOAD_DELAY) ./build/window-buttons-test "$(CURDIR)/build/window-buttons.dylib" "$(CURDIR)/build/assets/buttons"
	MKD_UNLOAD_DELAY_MS=$(UNLOAD_DELAY) ./build/window-buttons-old-sdk-test "$(CURDIR)/build/window-buttons.dylib" "$(CURDIR)/build/assets/buttons"

SERVER_OBJECTS := build/image-uuid.o build/code-page.o build/kawase.o build/server-channel.o build/calls.o build/server-sky.o build/server-popup.o build/server-style.o build/dock-frame.o
build/kawase.o: src/menubar/kawase.c | build
	$(C99S) -g -fno-vectorize -fblocks -c src/menubar/kawase.c -o $@
build/server-channel.o: src/menubar/server-channel.c | build
	$(C99S) -fno-vectorize -fblocks -c src/menubar/server-channel.c -o $@
build/server-sky.o: src/menubar/server-sky.c | build
	$(C99S) -fno-vectorize -fblocks -c src/menubar/server-sky.c -o $@
build/server-popup.o: src/menubar/server-popup.c | build
	$(C99S) -fno-vectorize -fblocks -c src/menubar/server-popup.c -o $@
build/server-style.o: src/menubar/server-style.c | build
	$(C99S) -fno-vectorize -fblocks -c src/menubar/server-style.c -o $@
build/menubar-contracts-test: tests/menubar-style.c tests/menubar-fade.c tests/menubar-control-port.c tests/owner-record.c tests/binary-contract.c src/dock/menubar-fade.c src/dock/fade-channel.c build/server-style.o build/server-sky.o build/server-popup.o build/code-page.o build/calls.o build/dock-frame.o build/import-page.o build/menubar-ipc.o build/owner-ctl.o build/cache-publish.o build/config.o build/task-port.o build/util.o build/image-uuid.o build/notification-owner.o build/notification-padding.o | build
	$(C99S) -fblocks -DMKD_MENUBAR_CONTRACTS_SUITE tests/menubar-style.c tests/menubar-fade.c tests/menubar-control-port.c tests/owner-record.c tests/binary-contract.c build/server-style.o build/server-sky.o build/server-popup.o build/code-page.o build/calls.o build/dock-frame.o build/import-page.o build/menubar-ipc.o build/owner-ctl.o build/cache-publish.o build/config.o build/task-port.o build/util.o build/image-uuid.o build/notification-owner.o build/notification-padding.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -framework QuartzCore -framework Foundation -framework ApplicationServices -lobjc -F/System/Library/PrivateFrameworks -framework SkyLight -o $@
.PHONY: test-menubar-contracts
test-menubar-contracts: build/menubar-contracts-test
	./build/menubar-contracts-test /System/Library/CoreServices/NotificationCenter.app/Contents/MacOS/NotificationCenter
build/menubar.dylib: $(SERVER_OBJECTS) | build
	$(CC) -arch $(ARCH) -dynamiclib -Wl,-S $(SERVER_OBJECTS) -framework CoreFoundation -framework CoreGraphics -framework ImageIO -framework IOSurface -Wl,-exported_symbol,_menubar_run -Wl,-exported_symbol,_mkd_menubar_rearm -framework Metal -framework Foundation -o $@

# Status item models.
STATUS_MODELS := build/status-lifecycle.o build/status-model.o build/status-ax.o
build/status-model.o: src/menubar/status-model.c | build
	$(C99S) -fexceptions -c src/menubar/status-model.c -o $@

# Front end, root commands after one password, and peak RSS for the run summary.
MKD_OBJS := build/theme-host.o build/config-host.o build/bundle.o build/diag.o build/mkd-style.o build/report.o build/runtime-ctl.o build/dock-call-host.o build/status-owners.o build/theme-switch.o build/kde-core.o build/cache-publish.o build/util-host.o build/process-host.o
MKD_DEPS := src/mkd.c $(MKD_OBJS)
MKD_LIBS := -framework ApplicationServices -framework CoreFoundation -framework CoreGraphics -lz -lcompression -lcurl
build/util-host.o: src/util.c | build
	$(HOST_C99) -c src/util.c -o $@
build/config-host.o: src/config.c | build
	$(HOST_C99) -c src/config.c -o $@
build/config.o: src/config.c | build
	$(C99S) -c src/config.c -o $@
build/theme-host.o: src/theme.c | build
	$(HOST_C99) -c src/theme.c -o $@
build/process-host.o: src/panel/process.c | build
	$(HOST_C99) -c src/panel/process.c -o $@
build/process.o: src/panel/process.c | build
	$(C99S) -c src/panel/process.c -o $@
build/bootstrap.o: src/inject/bootstrap.S | build
	$(CC) -arch $(ARCH) -c src/inject/bootstrap.S -o $@
build/bundle.o: src/bundle.c | build
	$(HOST_C99) -c src/bundle.c -o $@
build/diag.o: src/diag.c | build
	$(HOST_C99) -c src/diag.c -o $@
build/mkd-style.o: src/mkd-style.c | build
	$(HOST_C99) -c src/mkd-style.c -o $@
build/report.o: src/report.c | build
	$(HOST_C99) -c src/report.c -o $@
build/runtime-ctl.o: src/runtime-ctl.c | build
	$(HOST_C99) -c src/runtime-ctl.c -o $@
build/dock-call-host.o: src/dock/call.c | build
	$(HOST_C99) -c src/dock/call.c -o $@
build/status-owners.o: src/status-owners.c | build
	$(HOST_C99) -c src/status-owners.c -o $@
build/theme-switch.o: src/theme-switch.c | build
	$(HOST_C99) -c src/theme-switch.c -o $@
build/mkd: $(MKD_DEPS) build/mkd.bundle | build
	$(HOST_C99) src/mkd.c $(MKD_OBJS) -Wl,-sectcreate,__DATA,__mkdbundle,build/mkd.bundle $(MKD_LIBS) -o $@
	codesign --force --sign - $@
build/mkd-lifecycle-test: tests/mkd-lifecycle.c $(MKD_DEPS) | build
	$(HOST_C99) tests/mkd-lifecycle.c $(MKD_OBJS) $(MKD_LIBS) -o $@
build/host-unit-test: tests/host-unit.c tests/status-owners-c.c tests/runtime-ctl.c tests/windowserver-replace.c src/mkd.c src/install.c src/status-owners.c src/runtime-ctl.c src/windowserver.c $(MKD_OBJS) build/icon-bitmap.o build/icon-theme.o | build
	$(HOST_C99) tests/host-unit.c tests/status-owners-c.c tests/runtime-ctl.c tests/windowserver-replace.c $(MKD_OBJS) build/icon-bitmap.o build/icon-theme.o -framework ApplicationServices -framework CoreFoundation -framework CoreGraphics -framework Accelerate -lz -lcompression -lcurl -o $@
.PHONY: test-host-unit test-mkd-lifecycle test-standalone-binary test-theme-pipeline
test-host-unit: build/host-unit-test
	./build/host-unit-test
test-mkd-lifecycle: build/mkd-lifecycle-test
	./build/mkd-lifecycle-test
build/standalone-binary-test: tests/standalone-binary.c build/util-host.o | build
	$(HOST_C99) tests/standalone-binary.c build/util-host.o -o $@
test-standalone-binary: build/standalone-binary-test build/mkd
	./build/standalone-binary-test "$(CURDIR)/build/mkd"
build/theme-pipeline-test: tests/theme-switch-c.c tests/theme.c src/theme-switch.c src/theme.c build/config-host.o build/util-host.o build/process-host.o build/kde-core.o build/cache-publish.o | build
	$(HOST_C99) tests/theme-switch-c.c tests/theme.c build/config-host.o build/util-host.o build/process-host.o build/kde-core.o build/cache-publish.o -framework CoreServices -framework CoreFoundation -lz -lcurl -o $@
test-theme-pipeline: build/theme-pipeline-test build/foldericon-core
	./build/theme-pipeline-test
build/mkd-root: src/root.c build/util.o src/inject/entitlements.plist | build
	$(C99S) -Wl,-dead_strip src/root.c build/util.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/root-task-port-test: tests/root-task-port.c src/root.c build/task-port.o build/util.o tests/test-debugger.plist | build
	$(C99S) -Wl,-dead_strip tests/root-task-port.c build/task-port.o build/util.o -o $@
	codesign --force --sign - --entitlements tests/test-debugger.plist $@
.PHONY: test-root-task-port
test-root-task-port: build/root-task-port-test build/mkd-root
	./build/root-task-port-test "$(CURDIR)/build/mkd-root"
build/mkd-install: src/install.c build/util-host.o | build
	$(HOST_C99) src/install.c build/util-host.o -o $@
build/mkd-windowserver: src/windowserver.c build/util-host.o | build
	$(HOST_C99) src/windowserver.c build/util-host.o -o $@

# Talks to the Dock runtimes once they are loaded (no lldb).
build/dock-call.o: src/dock/call.c
build/dock-call: src/dock/call-main.c build/dock-call.o | build
	$(C99S) src/dock/call-main.c build/dock-call.o -framework CoreFoundation -o $@

# --- KDE sources and the artwork made from them ---------------------------------
# Nothing KDE ships is kept in this repo: the upstream checkouts are fetched beside
# the sources (gitignored) at the pinned commits below, and every asset drawn from
# them is generated into build/assets/ (gitignored) when missing. Needs librsvg, cairo,
# and rsvg-convert.
#   oxygen        Plasma theme, colours, look-and-feel   (panel frame)
#   oxygen-icons  the icon theme                         (tray icons, folder icon)
#   libplasma     Plasma 6.8.4 panel geometry            (panel layout)
VENDOR_DIR ?= vendor
VD_SH = vd="$(VENDOR_DIR)"; if [ "$$vd" = vendor ] && [ ! -d vendor/oxygen ]; then c=$$(git rev-parse --git-common-dir 2>/dev/null); if [ -n "$$c" ] && [ -d "$$c/../vendor/oxygen" ]; then vd="$$(cd "$$c/.." && pwd)/vendor"; fi; fi
TS_SH = $(VD_SH); ts="$(THEME_SOURCE)"; [ "$$ts" != vendor/oxygen ] || ts="$$vd/oxygen"; it="$(ICON_THEME)"; [ "$$it" != vendor/oxygen-icons ] || it="$$vd/oxygen-icons"; fb="$(FALLBACK_DIR)"; [ "$$fb" != vendor/libplasma/src/desktoptheme/breeze ] || fb="$$vd/libplasma/src/desktoptheme/breeze"; pd="$$ts/desktoptheme/$(PLASMA_THEME)"; cf="$$ts/color-schemes/$(COLOR_SCHEME).colors"; colors="$$pd/colors"; [ -f "$$colors" ] || colors="$$cf"; [ -f "$$colors" ] || colors=""
KDE_SOURCES := $(VENDOR_DIR)/oxygen=https://invent.kde.org/plasma/oxygen.git@refs/tags/v6.8.4 \
               $(VENDOR_DIR)/oxygen-icons=https://invent.kde.org/frameworks/oxygen-icons.git@refs/tags/v6.32.0 \
               $(VENDOR_DIR)/libplasma=https://invent.kde.org/plasma/libplasma.git@refs/tags/v6.8.4
.PHONY: kde-sources update-kde-sources assets
# The artwork's sources: the Plasma theme and colour scheme come from THEME_SOURCE,
# the icon theme from ICON_THEME. Changing any of them regenerates build/assets/.
THEME_SOURCE ?= $(VENDOR_DIR)/oxygen
PLASMA_THEME ?= oxygen
ICON_THEME ?= $(VENDOR_DIR)/oxygen-icons
COLOR_SCHEME ?= Oxygen
# An Aurorae decoration directory for the window buttons; empty draws Oxygen's.
DECORATION ?=
PLASMA_DIR := $(THEME_SOURCE)/desktoptheme/$(PLASMA_THEME)
COLOR_FILE := $(THEME_SOURCE)/color-schemes/$(COLOR_SCHEME).colors
THEME_KEY := $(PLASMA_DIR) $(ICON_THEME) $(COLOR_FILE) $(DECORATION)
# KSvg falls back to Breeze for artwork a theme does not ship (Breeze Light and Dark
# carry only colours), and recolours stylesheets with the theme's colours, or the
# selected colour scheme for a theme without them.
FALLBACK_DIR := $(VENDOR_DIR)/libplasma/src/desktoptheme/breeze
.PHONY: _theme-stamp
build/theme.stamp: _theme-stamp | build
	@printf '%s\n' "$(THEME_KEY)" | cmp -s - $@ 2>/dev/null || printf '%s\n' "$(THEME_KEY)" > $@
kde-sources:
	@$(VD_SH); for s in $(KDE_SOURCES); do rel=$${s#$(VENDOR_DIR)/}; dir="$$vd/$${rel%%=*}"; spec=$${s#*=}; [ -d "$$dir" ] && continue; \
	  echo "Fetching $$dir"; mkdir -p "$$(dirname "$$dir")" && git init -q "$$dir" && git -C "$$dir" remote add origin "$${spec%@*}" && \
	  git -C "$$dir" fetch -q --depth 1 origin "$${spec##*@}" && git -C "$$dir" checkout -q FETCH_HEAD || { rm -rf "$$dir"; exit 1; }; done
ASSETS := build/assets/panel/pieces.tsv build/assets/panel/solid/pieces.tsv \
          build/assets/buttons/close_active@2x.png \
          build/assets/tray/colors build/assets/icons/places/folder/256.png build/assets/tasks/pieces.tsv \
          build/assets/tabbar/pieces.tsv
assets: $(ASSETS)
BUNDLE_ARTIFACTS = $(CORE_HELPERS) $(DYLIBS) $(PANEL_RUNTIME) $(EXPORTERS)
build/mkd-pack: src/pack.c build/util-host.o | build
	$(HOST_C99) src/pack.c build/util-host.o -lcompression -o $@
CONFIG_FILES := config/icons.tsv config/menubar.json config/panel.json
build/mkd.bundle: build/mkd-pack $(BUNDLE_ARTIFACTS) $(CONFIG_FILES) | build
	./build/mkd-pack $@ $(BUNDLE_ARTIFACTS) config
# Moves every checkout to upstream's latest commit and regenerates the artwork;
# copy the printed commits into KDE_SOURCES to keep them.
update-kde-sources: kde-sources
	@for s in $(KDE_SOURCES); do dir=$${s%%=*}; git -C $$dir fetch -q --depth 1 origin HEAD && \
	  git -C $$dir checkout -q FETCH_HEAD && echo "$$dir $$(git -C $$dir rev-parse HEAD)"; done
	rm -f $(ASSETS)
	$(MAKE) assets
build/kde-core.o: src/kde-core.c | build
	$(CC) -arch arm64 -arch arm64e -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $(DEPFLAGS) -c src/kde-core.c -o $@
build/kde-svg.o: src/kde-svg.c | build
	$(HOST_C99) $(RSVG_CFLAGS) -c src/kde-svg.c -o $@
build/panel-export: src/dock/export.c build/util-host.o build/kde-svg.o build/kde-core.o | build
	$(HOST_C99) $(RSVG_CFLAGS) src/dock/export.c build/util-host.o build/kde-svg.o build/kde-core.o $(RSVG_LIBS) -lz -o $@
build/assets/panel/pieces.tsv: build/panel-export build/theme.stamp | kde-sources
	$(TS_SH); svg="$$pd/widgets/panel-background.svg"; [ -f "$$svg" ] || svg="$$fb/widgets/panel-background.svg"; ./build/panel-export "$$svg" build/assets/panel $${colors:+"$$colors"}
	$(TS_SH); rc="$$pd/plasmarc"; [ -f "$$rc" ] || rc="$$fb/plasmarc"; cp "$$rc" build/assets/panel/plasmarc
# The opaque panel pixels Plasma cross-fades in as panelOpacity rises (Panel.qml:166-180):
# solid/widgets/panel-background.svg is the same frame without the themed 70% body opacity, and
# keeps the theme's solid/ override convention inside the panel assets directory.
build/assets/panel/solid/pieces.tsv: build/panel-export build/theme.stamp | kde-sources
	$(TS_SH); svg="$$pd/solid/widgets/panel-background.svg"; [ -f "$$svg" ] || svg="$$fb/solid/widgets/panel-background.svg"; ./build/panel-export "$$svg" build/assets/panel/solid $${colors:+"$$colors"}

build/buttons-export: src/buttons/export.c build/util.o build/kde-core.o | build
	$(C99S) src/buttons/export.c build/util.o build/kde-core.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lz -o $@
build/assets/buttons/close_active@2x.png: build/buttons-export build/aurorae-export build/theme.stamp
	$(TS_SH); if [ -n "$(DECORATION)" ]; then ./build/aurorae-export "$(DECORATION)" build/assets/buttons $${colors:+"$$colors"}; elif [ "$(COLOR_SCHEME)" = Oxygen ]; then ./build/buttons-export build/assets/buttons; else ./build/buttons-export build/assets/buttons $${colors:+"$$colors"}; fi
build/aurorae-export: src/buttons/aurorae-export.c build/util-host.o build/kde-svg.o build/kde-core.o | build
	$(HOST_C99) $(RSVG_CFLAGS) src/buttons/aurorae-export.c build/util-host.o build/kde-svg.o build/kde-core.o $(RSVG_LIBS) -lz -o $@
build/icon-theme.o: src/icon-theme.c | build
	$(HOST_C99) -c src/icon-theme.c -o $@
build/icon-export: src/icon-export.c build/util-host.o build/icon-theme.o build/kde-svg.o build/kde-core.o | build
	$(HOST_C99) $(RSVG_CFLAGS) src/icon-export.c build/util-host.o build/icon-theme.o build/kde-svg.o build/kde-core.o $(RSVG_LIBS) -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lz -o $@
build/kde-svg-test: tests/kde-svg.c src/buttons/aurorae-export.c build/util-host.o build/kde-svg.o build/kde-core.o | build
	$(HOST_C99) $(RSVG_CFLAGS) tests/kde-svg.c build/util-host.o build/kde-svg.o build/kde-core.o $(RSVG_LIBS) -lz -o $@
.PHONY: test-kde-svg
test-kde-svg: build/kde-svg-test
	./build/kde-svg-test
build/assets/tray/colors: build/icon-export build/theme.stamp | kde-sources
	$(TS_SH); PLASMA_DIR="$$pd" ICON_DIR="$$it" COLOR_FILE="$$cf" MKD_VENDOR_DIR="$$vd" ./build/icon-export tray --plasma "$$pd" --fallback-plasma "$$fb" --icons "$$it" $${colors:+--colors "$$colors"} --out build/assets/tray
build/assets/icons/places/folder/256.png: build/icon-export build/theme.stamp | kde-sources
	$(TS_SH); PLASMA_DIR="$$pd" ICON_DIR="$$it" COLOR_FILE="$$cf" MKD_VENDOR_DIR="$$vd" ./build/icon-export icons --icons "$$it" --plasma "$$pd" $${colors:+--colors "$$colors"} --out build/assets/icons places/folder places/start-here-kde places/user-trash places/user-trash-full

# --- tests (no privileged writes) ---
build/surface.o: src/menubar/surface.c
	$(OBJC_CC) src/menubar/surface.c -o $@
build/spaces.o: src/menubar/spaces.c
	$(OBJC_CC) src/menubar/spaces.c -o $@
build/menubar-ipc.o: src/menubar/menubar-ipc.c
	$(OBJC_CC) src/menubar/menubar-ipc.c -o $@
MENU_PANEL_OBJECTS = build/dock-frame.o build/surface.o build/spaces.o build/popup.o build/popup-hold.o build/popup-place.o build/popup-session.o build/native-events.o build/menubar-ipc.o build/image-uuid.o
PANEL_UI_OBJS := build/clock.o build/icon-highlight.o
build/menu-panel.o: $(MENU_PANEL_OBJECTS) Makefile
	ld -arch $(ARCH) -r -keep_private_externs $(MENU_PANEL_OBJECTS) -o $@

.PHONY: test-inject test-live
test-inject: build/inject-smoke-target build/inject-smoke-runtime.dylib build/inject-smoke-loader build/mkd-inject build/mkd-reclaim build/dock-call build/dock-background.dylib build/menubar.dylib
	luajit tests/inject-smoke.lua
build/inject-smoke-target: tests/inject-smoke-target.c tests/inject-smoke-target.plist | build
	$(C99) tests/inject-smoke-target.c -framework CoreFoundation -o $@
	codesign --force --sign - --entitlements tests/inject-smoke-target.plist $@
build/inject-smoke-runtime.dylib: tests/inject-smoke-runtime.c | build
	$(C99) -dynamiclib tests/inject-smoke-runtime.c -o $@
	codesign --force --sign - $@
build/inject.o: src/inject/inject.c | build
	$(C99S) -fblocks -c src/inject/inject.c -o $@
build/inject-smoke-loader: tests/inject-smoke-loader.c build/inject.o build/bootstrap.o src/inject/entitlements.plist build/task-port.o build/util.o | build
	$(C99S) -Wl,-dead_strip -Isrc/inject tests/inject-smoke-loader.c build/inject.o build/bootstrap.o build/task-port.o build/util.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

# Read-only live verification against the running installed panel.
test-live: build/panel-installed-test build/panel-retirement-test build/menubar-status
	pgrep -fl 'panel-items panel'
	mkd -v -p -s
	./build/panel-installed-test
	./build/panel-retirement-test "$(CURDIR)"

# Live, with the installed panel on: Apple's menu bar produces no window.
.PHONY: test-panel-retirement
build/panel-retirement-test: tests/panel-retirement.c | build
	$(CC) -std=c99 -O2 -Wall -Wextra $(DEPFLAGS) tests/panel-retirement.c -framework ApplicationServices -o $@
test-panel-retirement: build/panel-retirement-test build/menubar-status
	./build/panel-retirement-test "$(CURDIR)"

.PHONY: test-panel-retirement-complete
test-panel-retirement-complete: build/panel-retirement-test build/menubar-status
	./build/panel-retirement-test "$(CURDIR)" --complete
clean:
	rm -rf build

# arm64e enables Apple's authenticated thread-state setters and pthread pointers.
build/task-port.o: src/inject/task-port.c
build/mkd-inject: src/inject/cli.c build/inject.o build/bootstrap.o build/task-port.o build/util.o src/inject/entitlements.plist | build
	$(C99S) -Wl,-dead_strip src/inject/cli.c build/inject.o build/bootstrap.o build/task-port.o build/util.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/mkd-reclaim: src/inject/reclaim-main.c build/inject.o build/bootstrap.o build/task-port.o build/util.o src/inject/entitlements.plist | build
	$(C99S) -Wl,-dead_strip src/inject/reclaim-main.c build/inject.o build/bootstrap.o build/task-port.o build/util.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/mkd-inject build/window-buttons build/menubar-status: build/inject.o build/task-port.o build/mkd-reclaim
build/util.o: src/util.c | build
	$(C99S) -c src/util.c -o $@
build/window-buttons: src/buttons/controller.c build/inject.o build/bootstrap.o src/inject/entitlements.plist build/owner-ctl.o build/cache-publish.o build/config.o build/util.o build/panel-ready.o | build
	$(C99S) -fblocks -Wl,-dead_strip src/buttons/controller.c build/inject.o build/bootstrap.o build/task-port.o build/owner-ctl.o build/cache-publish.o build/config.o build/util.o build/panel-ready.o -framework CoreFoundation -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/preview-test: tests/preview.c src/finder/preview.c build/objc-try.o | build
	$(C99) -fexceptions tests/preview.c build/objc-try.o $(CACHE_LIBS) -framework Foundation -framework QuickLook -framework CoreServices -o $@

# System applets and expander the panel draws from state (src/panel/tray-applets.c).
TRAY_APPLETS := build/tray-applets.o build/tray-art.o
TRAY_APPLET_LIBS := -framework Carbon -framework CoreAudio -framework CoreText -framework CoreWLAN -framework Foundation -framework ImageIO -framework IOBluetooth -framework IOKit -framework QuartzCore -lobjc
PANEL_TRAY := $(TRAY_APPLETS) build/status-launch.o build/tray-grid.o build/tray-layout.o build/tray-accessibility.o build/update-schedule.o build/window-events.o
PANEL_TRAY += build/space-state.o build/dock-call.o build/dock-badges.o build/dock-session.o build/minimize-targets.o build/native-overview.o build/global-menu-widget.o build/tray-item-view.o build/fade-sources.o build/source-layout.o build/tray-highlight.o
PANEL_TRAY += build/notification-owner.o build/status-discovery.o build/compat-server.o build/dock-protocol.o build/dock-native-state.o
build/space-state.o: src/panel/space-state.c
	$(OBJC_CC) src/panel/space-state.c -o $@
build/window-events.o: src/panel/window-events.c
build/update-schedule.o: src/panel/update-schedule.c
build/window-query.o: src/panel/window-query.c
build/status-ax.o: src/menubar/status-ax.c
	$(OBJC_CC) src/menubar/status-ax.c -o $@
build/tray-accessibility.o: src/panel/tray-accessibility.c
	$(OBJC_CC) src/panel/tray-accessibility.c -o $@
build/tray-grid.o: src/panel/tray-grid.c
build/tray-layout.o: src/panel/tray-layout.c

# Separate, configurable surface; opt-in preview until geometry/status parity is verified.
build/native-overview.o: src/menubar/native-overview.c
build/panel-pure-test: tests/panel-pure.c tests/status-discovery.c src/panel/window-events.c src/menubar/native-overview.c src/panel/status-discovery.c build/tray-grid.o build/tray-layout.o build/tiling-reserve.o build/image-uuid.o build/import-page.o build/code-page.o build/calls.o build/notification-owner.o | build
	$(C99S) -fblocks tests/panel-pure.c tests/status-discovery.c build/tray-grid.o build/tray-layout.o build/tiling-reserve.o build/image-uuid.o build/import-page.o build/code-page.o build/calls.o build/notification-owner.o -framework ApplicationServices -framework CoreFoundation -framework Foundation -lobjc -o $@
.PHONY: test-panel-pure
test-panel-pure: build/panel-pure-test
	./build/panel-pure-test

MENU_PANEL_DEPS := src/menubar/popup-place.h src/menubar/popup-session.h src/menubar/remote.h src/panel/status-notice.h src/menubar/popup-anchor.h src/menubar/panel-geometry.h src/menubar/panel-background.h src/menubar/surface.h src/menubar/spaces.h src/menubar/skylight-build.h src/menubar/native-overview.h src/dock/frame.h src/image.h build/menu-panel.o build/native-overview.o build/panel-background.o
build/panel-background.o: src/menubar/panel-background.c
	$(OBJC_CC) src/menubar/panel-background.c -o $@
build/global-menu-widget.o: src/panel/global-menu-widget.c
	$(OBJC_CC) src/panel/global-menu-widget.c -o $@
build/tray-item-view.o: src/panel/tray-item-view.c
	$(OBJC_CC) src/panel/tray-item-view.c -o $@
build/tray-highlight.o: src/panel/tray-highlight.c
	$(OBJC_CC) src/panel/tray-highlight.c -o $@
build/fade-sources.o: src/panel/fade-sources.c
	$(OBJC_CC) src/panel/fade-sources.c -o $@
build/source-layout.o: src/panel/source-layout.c
	$(OBJC_CC) src/panel/source-layout.c -o $@
build/panel-items: build/global-menu-widget.o build/tray-item-view.o build/fade-sources.o build/source-layout.o
build/popup.o: src/menubar/popup.c
	$(OBJC_CC) src/menubar/popup.c -o $@
build/popup-hold.o: src/menubar/popup-hold.c
	$(OBJC_CC) src/menubar/popup-hold.c -o $@
build/popup-place.o: src/menubar/popup-place.c
	$(OBJC_CC) src/menubar/popup-place.c -o $@
build/popup-session.o: src/menubar/popup-session.c | build
	$(C99S) -fexceptions -c src/menubar/popup-session.c -o $@
build/work-area.o: src/menubar/work-area.c
	$(OBJC_CC) src/menubar/work-area.c -o $@
build/notification-padding.o: tests/notification-padding.S | build
	$(CC) -arch $(ARCH) -c tests/notification-padding.S -o $@
build/icon-highlight.o: src/panel/icon-highlight.c
	$(OBJC_CC) src/panel/icon-highlight.c -o $@
build/cache-publish.o: src/cache-publish.c Makefile | build
	$(CC) -arch arm64 -arch arm64e -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $(DEPFLAGS) -c src/cache-publish.c -o $@

build/menubar-status: build/menubar-ipc.o build/owner-ctl.o build/cache-publish.o build/config.o build/util.o
build/owner-ctl.o: src/menubar/owner-ctl.c

# The status runtime: C only, so its image can unload from the owner. Each
# build names its button proxies after its own content.
STATUS_OBJECTS := build/menu-panel.o build/code-page.o \
    build/work-area.o \
    build/status-transport.o \
    build/tray-grid.o build/status-render.o \
    build/status-windows.o build/status-events.o \
    build/status-menus.o \
    build/status-replay.o build/status-cc.o \
    $(STATUS_MODELS) \
    build/calls.o build/window-query.o build/objc-try.o
STATUS_SOURCES := src/menubar/status.c src/menubar/status-internal.h \
    src/menubar/status-replay.c src/menubar/status-cc.c \
    src/menubar/status-menus.c src/menubar/status-menus.h \
    src/menubar/status-lifecycle.c src/menubar/status-lifecycle.h \
    src/menubar/status-model.c src/menubar/status-model.h \
    src/menubar/status-ax.c src/menubar/status-ax.h \
    src/menubar/status-events.c src/menubar/status-events.h \
    src/menubar/status-windows.c src/menubar/status-windows.h \
    src/menubar/status-render.c src/menubar/status-render.h \
    src/menubar/status-transport.c src/menubar/status-transport.h \
    src/menubar/status-pixels.h src/menubar/status-order.h src/menubar/image-uuid.h \
    src/menubar/popup.c src/menubar/popup-anchor.h src/menubar/popup-place.h \
    src/menubar/popup-session.c src/menubar/popup-session.h \
    src/menubar/menubar-ipc.c src/menubar/remote.h src/menubar/menu-control.h \
    src/menubar/work-area.h src/objc.h src/objc-hook.h \
    src/inject/calls.h src/inject/unload.h src/menubar/surface.h src/menubar/spaces.h
build/status-events.o: src/menubar/status-events.c
	$(OBJC_CC) src/menubar/status-events.c -o $@
build/status-menus.o: src/menubar/status-menus.c
	$(OBJC_CC) src/menubar/status-menus.c -o $@
build/status-replay.o: src/menubar/status-replay.c
	$(OBJC_CC) src/menubar/status-replay.c -o $@
build/status-cc.o: src/menubar/status-cc.c
	$(OBJC_CC) src/menubar/status-cc.c -o $@
build/status.o: $(STATUS_SOURCES) | build
	$(C99) -fexceptions -fblocks \
	    -DMKD_STATUS_CLASS=$$(luajit scripts/status-class.lua MKDStatusView $(STATUS_SOURCES)) \
	    -c src/menubar/status.c -o $@
build/status-test.o: $(STATUS_SOURCES) | build
	$(C99) -fexceptions -fblocks \
	    -DMKD_STATUS_CLASS=$$(luajit scripts/status-class.lua MKDStatusTest $(STATUS_SOURCES)) \
	    -c src/menubar/status.c -o $@
build/menubar-status.dylib: build/status.o $(STATUS_OBJECTS) | build
	$(CC) -arch $(ARCH) -dynamiclib -Wl,-S -Wl,-dead_strip -Wl,-dead_strip_dylibs build/status.o $(STATUS_OBJECTS) $(CACHE_LIBS) -framework AppKit -framework QuartzCore -framework IOSurface -framework ColorSync -lbsm -o $@
build/menubar-status-test.dylib: build/status-test.o $(STATUS_OBJECTS) | build
	$(CC) -arch $(ARCH) -dynamiclib -Wl,-S -Wl,-dead_strip -Wl,-dead_strip_dylibs build/status-test.o $(STATUS_OBJECTS) $(CACHE_LIBS) -framework AppKit -framework QuartzCore -framework IOSurface -framework ColorSync -lbsm -o $@
build/menubar-status: src/menubar/title-controller.c build/owner-ctl.o build/cache-publish.o build/config.o build/util.o build/inject.o build/bootstrap.o src/inject/entitlements.plist | build
	$(C99S) -fblocks -Wl,-dead_strip src/menubar/title-controller.c build/inject.o build/bootstrap.o build/task-port.o build/cache-publish.o build/config.o build/util.o build/menubar-ipc.o build/owner-ctl.o -framework CoreFoundation -framework ApplicationServices -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/status-transport.o: src/menubar/status-transport.c
build/status-transport-test: tests/status-transport.c build/status-transport.o build/owner-ctl.o build/cache-publish.o build/config.o build/util.o build/task-port.o tests/test-debugger.plist | build
	$(C99S) -fblocks tests/status-transport.c build/status-transport.o build/owner-ctl.o build/cache-publish.o build/config.o build/util.o build/task-port.o -framework IOSurface -framework CoreGraphics -framework CoreFoundation -framework ApplicationServices -framework Foundation -lobjc -lbsm -o $@
	codesign --force --sign - --entitlements tests/test-debugger.plist $@
build/status-transport-app-test: tests/status-transport-app.m build/status-transport.o build/owner-ctl.o build/cache-publish.o build/config.o build/util.o build/task-port.o tests/test-debugger.plist | build
	$(OBJC) -fblocks tests/status-transport-app.m build/status-transport.o build/owner-ctl.o build/cache-publish.o build/config.o build/util.o build/task-port.o -framework AppKit -framework ApplicationServices -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lbsm -o $@
	codesign --force --sign - --entitlements tests/test-debugger.plist $@

.PHONY: test-status-transport test-status-transport-app
test-status-transport: build/status-transport-test
	MKD_ROOT_SOCKET=/nonexistent ./build/status-transport-test
test-status-transport-app: build/status-transport-app-test build/menubar-status-test.dylib build/menubar-status build/menubar-status.dylib
	./build/status-transport-app-test "$(CURDIR)/build/menubar-status-test.dylib"
build/panel-items: build/status-transport.o
build/status-launch.o: src/panel/status-launch.c
PANEL_TRAY += build/util.o
build/panel-items: $(PANEL_TRAY)
build/status-lifecycle.o: src/menubar/status-lifecycle.c
	$(OBJC_CC) src/menubar/status-lifecycle.c -o $@
build/status-lifecycle-unit.o: tests/status-lifecycle.m | build
	$(OBJC) -fobjc-arc-exceptions -DMKD_STATUS_UNIT_SUITE -c tests/status-lifecycle.m -o $@
build/status-bitmap-unit.o: tests/status-bitmap.m | build
	$(OBJC) -DMKD_STATUS_UNIT_SUITE -c tests/status-bitmap.m -o $@
build/status-menus-unit.o: tests/status-menus.m src/menubar/status-menus.c | build
	$(C99S) -fblocks -DMKD_STATUS_UNIT_SUITE -c tests/status-menus.m -o $@
build/status-unit-test: build/status-lifecycle-unit.o build/status-bitmap-unit.o build/status-menus-unit.o $(STATUS_MODELS) build/image-uuid.o build/status-render.o build/status-transport.o build/status-windows.o build/code-page.o build/popup.o build/popup-hold.o build/popup-place.o build/menubar-ipc.o build/calls.o build/objc-try.o | build
	$(CC) -arch $(ARCH) -fobjc-arc build/status-lifecycle-unit.o build/status-bitmap-unit.o build/status-menus-unit.o $(STATUS_MODELS) build/image-uuid.o build/status-render.o build/status-transport.o build/status-windows.o build/code-page.o build/popup.o build/popup-hold.o build/popup-place.o build/menubar-ipc.o build/calls.o build/objc-try.o -framework AppKit -framework QuartzCore -framework IOSurface -lbsm -o $@

.PHONY: test-status-unit
test-status-unit: build/status-unit-test
	./build/status-unit-test
build/tray-applets.o: src/panel/tray-applets.c
	$(OBJC_CC) src/panel/tray-applets.c -o $@
build/tray-art.o: src/panel/tray-art.c
	$(OBJC_CC) src/panel/tray-art.c -o $@
build/status-render.o: src/menubar/status-render.c
	$(OBJC_CC) src/menubar/status-render.c -o $@
build/status-windows.o: src/menubar/status-windows.c

.PHONY: test-status-runtime test-status-runtime-core test-status-runtime-popups test-status-order-runtime
test-status-runtime-core: build/menubar-status-test build/menubar-status-test.dylib
	MKD_PANEL_CHANNEL=test-status-core ./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --suite-core
test-status-runtime-popups: build/menubar-status-test build/menubar-status-test.dylib
	MKD_PANEL_CHANNEL=test-status-popups ./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --suite-popups
test-status-runtime: test-status-runtime-core test-status-runtime-popups
test-status-order-runtime: build/menubar-status-test build/menubar-status.dylib
	MKD_PANEL_CHANNEL=order-fixture ./build/menubar-status-test "$(CURDIR)/build/menubar-status.dylib" --order

build/menubar-status-test: tests/menubar-status.m build/menubar-ipc.o build/status-transport.o build/tray-accessibility.o | build
	$(OBJC) tests/menubar-status.m build/status-transport.o build/menubar-ipc.o build/tray-accessibility.o -framework AppKit -framework IOSurface -framework QuartzCore -lbsm -o $@

# Independent panel task model: public LaunchServices/Workspace, no native Dock host.
ICON_TASK_MANAGER_OBJECTS := build/window-query.o build/app-menu.o build/task-port.o
ICON_TASK_MANAGER_DEPS := src/menubar/popup-anchor.h src/menubar/popup-place.h src/dock/app-menu.h src/panel/dock-options.h src/panel/app-windows.h src/panel/clock-renderer.h src/panel/row-geometry.h build/icon-task-manager.o src/panel/icon-task-manager.h src/panel/icon-highlight.h src/dock/frame.h $(ICON_TASK_MANAGER_OBJECTS)
build/dock-menu-icons.o: src/panel/dock-menu-icons.c
	$(OBJC_CC) src/panel/dock-menu-icons.c -o $@
build/dock-recent.o: src/panel/dock-recent.c
	$(OBJC_CC) src/panel/dock-recent.c -o $@
build/dock-items.o: src/panel/dock-items.c
	$(OBJC_CC) src/panel/dock-items.c -o $@
build/icon-task-manager.o: src/panel/icon-task-manager.c
	$(OBJC_CC) src/panel/icon-task-manager.c -o $@
build/panel-preview.o: src/panel/preview.c
	$(OBJC_CC) src/panel/preview.c -o $@

# Signed for task ports of apps, which hold their Dock client ports (src/dock/app-menu.h).
build/server-settings.o: src/panel/server-settings.c
build/items-cli-test.o: src/panel/items-cli.c | build
	$(C99S) -fblocks -Dmain=mkd_items_cli_main -c src/panel/items-cli.c -o $@

.PHONY: test-language-policy
test-language-policy:
	luajit tests/language-policy.lua
build/host-state.o: src/panel/host-state.c
build/panel-popup.o: src/panel/panel-popup.c
	$(OBJC_CC) src/panel/panel-popup.c -o $@
build/panel-host.o: src/panel/panel-host.c
	$(OBJC_CC) src/panel/panel-host.c -o $@
build/panel-items: src/panel/items-cli.c build/config.o build/server-settings.o build/panel-host.o build/panel-popup.o build/host-state.o build/panel-preview.o $(DOCK_ITEMS_OBJS) $(PANEL_UI_OBJS) build/fade-channel.o $(ICON_TASK_MANAGER_DEPS) $(MENU_PANEL_DEPS) build/objc-try.o | build
	$(C99S) -fblocks -fexceptions -Wl,-dead_strip src/panel/items-cli.c build/config.o build/server-settings.o build/panel-host.o build/panel-popup.o build/host-state.o build/panel-background.o build/panel-preview.o $(DOCK_ITEMS_OBJS) $(PANEL_UI_OBJS) build/fade-channel.o build/icon-task-manager.o build/menu-panel.o -framework AppKit -framework ApplicationServices -framework QuartzCore -framework UniformTypeIdentifiers $(CACHE_LIBS) build/status-transport.o $(PANEL_TRAY) build/panel-ready.o -framework IOSurface $(TRAY_APPLET_LIBS) -lbsm $(ICON_TASK_MANAGER_OBJECTS) build/objc-try.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

.PHONY: test-panel-host
test-panel-host: test-panel-integrated test-panel-retirement

build/process-lifecycle-fixture: tests/process-lifecycle-child.c build/panel-ready.o | build
	$(C99S) tests/process-lifecycle-child.c build/panel-ready.o -o $@
build/process-lifecycle-test: tests/process-lifecycle.c src/panel/session.c build/status-launch.o build/process.o build/util.o | build
	$(C99S) -fblocks -Wl,-dead_strip tests/process-lifecycle.c build/status-launch.o build/process.o build/util.o -framework Foundation -lobjc -o $@
.PHONY: test-process-lifecycle
test-process-lifecycle: build/process-lifecycle-test build/process-lifecycle-fixture build/panel-session
	./build/process-lifecycle-test
build/window-buttons: build/panel-ready.o
build/panel-items: build/panel-ready.o
build/panel-ready.o: src/panel/ready.c

# Plasma Task.qml uses widgets/tasks FrameSvg, independently of the panel frame.
build/tasks-export: src/panel/tasks-export.c build/util-host.o build/kde-svg.o build/kde-core.o | build
	$(HOST_C99) $(RSVG_CFLAGS) src/panel/tasks-export.c build/util-host.o build/kde-svg.o build/kde-core.o $(RSVG_LIBS) -lz -o $@
build/assets/tasks/pieces.tsv: build/tasks-export build/theme.stamp | kde-sources
	$(TS_SH); src="$$pd/widgets/tasks.svg"; [ -f "$$src" ] || src="$$fb/widgets/tasks.svg"; ./build/tasks-export "$$src" build/assets/tasks $${colors:+"$$colors"}
build/assets/tabbar/pieces.tsv: build/tasks-export build/theme.stamp | kde-sources
	$(TS_SH); src="$$pd/widgets/tabbar.svg"; [ -f "$$src" ] || src="$$fb/widgets/tabbar.svg"; ./build/tasks-export --tabbar "$$src" build/assets/tabbar $${colors:+"$$colors"}
build/panel-session: src/panel/session.c | build
	$(CC) -std=c11 -O2 -Wall -Wextra $(DEPFLAGS) src/panel/session.c -o $@

.PHONY: test-panel-ui
build/panel-ui-test: tests/panel-gpu.c tests/panel-background.c tests/fullscreen-invariants.c tests/tray-applets.c tests/server-settings.c tests/dock-menu.c src/menubar/panel-background.c src/panel/server-settings.c build/panel-host.o build/panel-popup.o build/host-state.o build/panel-preview.o $(DOCK_ITEMS_OBJS) $(PANEL_UI_OBJS) build/fade-channel.o build/icon-task-manager.o build/menu-panel.o build/status-transport.o $(PANEL_TRAY) build/panel-ready.o $(ICON_TASK_MANAGER_DEPS) build/items-cli-test.o build/config.o build/objc-try.o | build
	$(C99S) -fexceptions -fblocks -Wl,-dead_strip tests/panel-gpu.c tests/panel-background.c tests/fullscreen-invariants.c tests/tray-applets.c tests/server-settings.c tests/dock-menu.c build/panel-host.o build/panel-popup.o build/host-state.o build/panel-preview.o $(DOCK_ITEMS_OBJS) $(PANEL_UI_OBJS) build/fade-channel.o build/icon-task-manager.o build/menu-panel.o build/status-transport.o $(PANEL_TRAY) build/panel-ready.o $(ICON_TASK_MANAGER_OBJECTS) build/items-cli-test.o build/config.o build/objc-try.o -framework AppKit -framework ApplicationServices -framework CoreServices -framework QuartzCore -framework UniformTypeIdentifiers -framework IOSurface $(CACHE_LIBS) $(TRAY_APPLET_LIBS) -lbsm -o $@
test-panel-ui: build/panel-ui-test assets
	MKD_DATA_DIR=/nonexistent ./build/panel-ui-test "$(CURDIR)"
build/status-discovery.o: src/panel/status-discovery.c
build/top-windows: src/top-windows.c build/status-discovery.o build/notification-owner.o | build
	$(C99S) src/top-windows.c build/status-discovery.o build/notification-owner.o -framework ApplicationServices -framework CoreGraphics -framework CoreFoundation -o $@

# Integrated panel, live: host + Global Menu runtime with an existing fullscreen app or TextEdit.
build/panel-installed-test: tests/panel-installed.c build/fade-channel.o build/dock-native-state.o | build
	$(C99S) tests/panel-installed.c build/fade-channel.o build/dock-native-state.o -framework ApplicationServices -o $@
.PHONY: test-panel-integrated
test-panel-integrated: build/panel-installed-test
	./build/panel-installed-test
build/minimize-target.o: src/dock/minimize-target.c
# Runtime modules moved from Objective-C to C: Cocoa may throw through them,
# linking build/objc-try.o once at final dylib/binary link time.
OBJC_CC = $(C99) -fexceptions -fblocks -c
OBJC_C := build/status-render.o build/status-ax.o build/status-lifecycle.o build/dock-items.o build/dock-recent.o build/tray-item-view.o build/icon-task-manager.o build/panel-host.o build/panel-popup.o build/space-state.o build/native-events.o build/popup.o build/popup-hold.o build/popup-place.o build/surface.o build/spaces.o build/menubar-ipc.o build/work-area.o build/icon-highlight.o build/tray-applets.o build/tray-art.o build/tray-accessibility.o build/panel-background.o build/panel-preview.o build/dock-menu-icons.o build/global-menu-widget.o build/fade-sources.o build/source-layout.o build/tray-highlight.o build/status-events.o build/status-menus.o build/status-replay.o build/status-cc.o
$(OBJC_C): | build
build/objc-try.o: src/objc-try.S | build
	$(CC) -arch $(ARCH) -c src/objc-try.S -o $@
build/clock.o: src/panel/clock.c
build/popup-place-test: tests/popup-place.c build/popup.o build/popup-hold.o build/popup-place.o build/popup-session.o build/native-events.o | build
	$(C99S) -fexceptions tests/popup-place.c build/popup.o build/popup-hold.o build/popup-place.o build/popup-session.o build/native-events.o -framework AppKit -lobjc -o $@
.PHONY: test-popup
test-popup: build/popup-place-test
	./build/popup-place-test
build/native-events.o: src/menubar/native-events.c
	$(OBJC_CC) src/menubar/native-events.c -o $@
build/code-page.o: src/menubar/code-page.c
build/image-uuid.o: src/menubar/image-uuid.c

test-status-order-window-events: build/menubar-status-test build/menubar-status.dylib build/window-events-offscreen-test
	+luajit tests/time-budget.lua 2 "test-status-order-runtime test-window-events" -- $(MAKE) test-status-order-runtime test-window-events AUTO_INSTALL=0

# Runtime objects converted to C. dyld never unloads an image with Objective-C
# metadata, so these must stay free of it (optimization: per-app stale images).
OBJC_FREE := build/image-uuid.o build/code-page.o \
    build/status-model.o \
    build/status-windows.o \
    build/status-transport.o build/owner-ctl.o \
    build/tray-grid.o \
    build/kawase.o build/calls.o \
    build/server-sky.o build/server-style.o build/server-popup.o build/server-channel.o build/import-page.o build/util.o build/tiling-reserve.o \
    build/dock-retire.o build/dock-background.o build/dock-frame.o build/compat-server.o build/native-overview.o build/finder-preview.o build/dock-floor.o build/minimize-target.o \
    $(OBJC_C) build/objc-try.o build/popup-session.o build/status.o build/status-test.o \
    build/server-settings.o build/status-discovery.o build/tray-layout.o build/status-launch.o build/dock-badges.o build/dock-session.o build/minimize-targets.o build/window-query.o build/window-events.o \
    build/clock.o build/host-state.o build/panel-ready.o build/process.o build/update-schedule.o build/dock-call.o build/dock-native-state.o build/dock-protocol.o build/app-menu.o build/buttons-contract.o build/fade-channel.o build/menubar-fade.o build/notification-owner.o build/task-port.o
.PHONY: test-objc-free
test-objc-free: $(OBJC_FREE)
	luajit tests/objc-free.lua $(OBJC_FREE)

.PHONY: test-performance test-status-order-window-events
test-performance: production assets build/runtime-unload-test build/preview-test build/process-lifecycle-test build/process-lifecycle-fixture build/menubar-status-test build/window-events-offscreen-test build/inject-smoke-target build/inject-smoke-runtime.dylib build/inject-smoke-loader
	+luajit tests/time-budget.lua 10 test-lifetimes -- $(MAKE) test-lifetimes-run AUTO_INSTALL=0
	+luajit tests/time-budget.lua 2 "test-status-order-runtime test-window-events" -- $(MAKE) test-status-order-runtime test-window-events AUTO_INSTALL=0
	luajit tests/time-budget.lua 0.50 test-process-lifecycle -- ./build/process-lifecycle-test
	luajit tests/time-budget.lua 2 test-inject -- luajit tests/inject-smoke.lua
build/dock-native-state.o: src/dock/native-state.c | build
	$(C99S) -c src/dock/native-state.c -o $@
build/dock-protocol.o: src/dock/protocol.c | build
	$(C99S) -c src/dock/protocol.c -o $@
build/app-menu.o: src/dock/app-menu.c
build/fade-channel.o: src/dock/fade-channel.c
build/menubar-fade.o: src/dock/menubar-fade.c
build/icon-bitmap.o: src/icon-bitmap.c | build
	$(CC) -arch arm64 -arch arm64e -std=c99 -O2 -Wall -Wextra $(DEPFLAGS) -c src/icon-bitmap.c -o $@
build/appicon-core build/foldericon-core: build/icon-bitmap.o
build/native-abi-contracts-test: tests/native-abi-contracts.c build/buttons-contract.o build/finder-preview.o build/icon-bitmap.o build/notification-padding.o build/work-area.o build/image-uuid.o build/objc-try.o | build
	$(C99S) tests/native-abi-contracts.c build/buttons-contract.o build/finder-preview.o build/icon-bitmap.o build/notification-padding.o build/work-area.o build/image-uuid.o build/objc-try.o $(CACHE_LIBS) -framework AppKit -framework Accelerate -framework Foundation -framework QuickLook -framework CoreServices -o $@
.PHONY: test-native-abi-contracts
test-native-abi-contracts: build/native-abi-contracts-test build/window-buttons.dylib build/assets/buttons/close_active@2x.png
	./build/native-abi-contracts-test
build/tiling-reserve.o: src/overview/tiling-reserve.c | build
	$(C99S) -fno-vectorize -c src/overview/tiling-reserve.c -o $@
build/overview-wallpaper.dylib: src/overview/overview-wallpaper.c build/tiling-reserve.o build/image-uuid.o build/menubar-fade.o build/fade-channel.o build/import-page.o build/code-page.o build/calls.o
	$(C99) -dynamiclib -fno-vectorize -Wl,-S src/overview/overview-wallpaper.c build/tiling-reserve.o build/image-uuid.o build/menubar-fade.o build/fade-channel.o build/import-page.o build/code-page.o build/calls.o -framework QuartzCore -framework Foundation -framework CoreGraphics -framework CoreFoundation -lobjc -o $@
build/notification-owner.o: src/menubar/notification-owner.c
build/server-handoff.o: src/dock/server-handoff.c

# --- Grouped compilation rules ---

C99_OBJS := build/app-menu.o build/calls.o build/fade-channel.o build/import-page.o build/menubar-fade.o build/minimize-target.o build/notification-owner.o build/tray-grid.o
$(C99_OBJS): | build
build/app-menu.o:
	$(C99) -c src/dock/app-menu.c -o $@
build/calls.o:
	$(C99) -c src/inject/calls.c -o $@
build/fade-channel.o:
	$(C99) -c src/dock/fade-channel.c -o $@
build/import-page.o:
	$(C99) -c src/dock/import-page.c -o $@
build/menubar-fade.o:
	$(C99) -c src/dock/menubar-fade.c -o $@
build/minimize-target.o:
	$(C99) -c src/dock/minimize-target.c -o $@
build/notification-owner.o:
	$(C99) -c src/menubar/notification-owner.c -o $@
build/tray-grid.o:
	$(C99) -c src/panel/tray-grid.c -o $@
C99S_OBJS := build/clock.o build/code-page.o build/dock-call.o build/host-state.o build/image-uuid.o build/minimize-targets.o build/server-settings.o build/status-discovery.o build/task-port.o build/tray-layout.o build/update-schedule.o build/window-query.o
$(C99S_OBJS): | build
C99S_BLOCKS_OBJS := build/dock-badges.o build/dock-session.o build/native-overview.o build/owner-ctl.o build/panel-ready.o build/server-handoff.o build/status-windows.o build/status-launch.o build/status-transport.o build/window-events.o
$(C99S_BLOCKS_OBJS): | build
C99_NOVEC_VIS_OBJS := build/dock-frame.o
$(C99_NOVEC_VIS_OBJS): | build
build/clock.o:
	$(C99S) -c src/panel/clock.c -o $@
build/code-page.o:
	$(C99S) -c src/menubar/code-page.c -o $@
build/dock-call.o:
	$(C99S) -c src/dock/call.c -o $@
build/host-state.o:
	$(C99S) -c src/panel/host-state.c -o $@
build/image-uuid.o:
	$(C99S) -c src/menubar/image-uuid.c -o $@
build/server-settings.o:
	$(C99S) -c src/panel/server-settings.c -o $@
build/status-discovery.o:
	$(C99S) -c src/panel/status-discovery.c -o $@
build/task-port.o:
	$(C99S) -c src/inject/task-port.c -o $@
build/tray-layout.o:
	$(C99S) -c src/panel/tray-layout.c -o $@
build/update-schedule.o:
	$(C99S) -c src/panel/update-schedule.c -o $@
build/window-query.o:
	$(C99S) -c src/panel/window-query.c -o $@
build/minimize-targets.o:
	$(C99S) -c src/panel/minimize-targets.c -o $@
build/dock-badges.o:
	$(C99S) -fblocks -c src/panel/dock-badges.c -o $@
build/dock-session.o:
	$(C99S) -Wno-deprecated-declarations -fblocks -c src/panel/dock-session.c -o $@
build/native-overview.o:
	$(C99S) -fblocks -c src/menubar/native-overview.c -o $@
build/owner-ctl.o:
	$(C99S) -fblocks -c src/menubar/owner-ctl.c -o $@
build/panel-ready.o:
	$(C99S) -fblocks -c src/panel/ready.c -o $@
build/server-handoff.o:
	$(C99S) -fblocks -c src/dock/server-handoff.c -o $@
build/status-windows.o:
	$(C99S) -fblocks -c src/menubar/status-windows.c -o $@
build/status-launch.o:
	$(C99S) -fblocks -c src/panel/status-launch.c -o $@
build/status-transport.o:
	$(C99S) -fblocks -c src/menubar/status-transport.c -o $@
build/window-events.o:
	$(C99S) -fblocks -c src/panel/window-events.c -o $@
build/dock-frame.o:
	$(C99) -fno-vectorize -fvisibility=hidden -c src/dock/frame.c -o $@

build/menu-panel.o build/overview-wallpaper.dylib: | build

test-suite: production assets build/mkd-install \
	test-status-runtime-popups test-status-transport-app test-language-policy test-status-runtime-core \
	test-objc-free test-status-transport test-host-unit test-panel-ui \
	test-runtime-unload-appkit-nonres test-mkd-lifecycle test-runtime-unload-appkit-res test-standalone-binary \
	test-buttons-renderers test-root-task-port test-inject test-theme-pipeline \
	test-runtime-unload-cf test-kde-svg test-dock-daemon test-menubar-contracts \
	test-process-lifecycle test-dock-contracts test-panel-pure test-status-unit \
	test-native-abi-contracts test-preview test-popup test-window-events

.PHONY: test-smoke
test-smoke: test-live

-include $(wildcard build/*.d)
