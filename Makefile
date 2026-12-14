# One build tree for every mkd component. Outputs go to build/.
.DEFAULT_GOAL := all
JOBS ?= 8
JOBS_FLAG_0 := -j$(JOBS)
MAKEFLAGS += $(JOBS_FLAG_$(MAKELEVEL))
AUTO_INSTALL ?= 1
test test-%: AUTO_INSTALL = 0
# Injected dylibs must be arm64e (boot-args -arm64e_preview_abi).
ARCH ?= arm64e
UNLOAD_DELAY ?= 10
PREFIX ?=
VERSION ?= 27.2.1v1

RSVG_CFLAGS = $$(pkg-config --cflags librsvg-2.0 cairo)
RSVG_LIBS = $$(pkg-config --libs librsvg-2.0 cairo)
FFMPEG_FLAGS = $$(pkg-config --cflags --libs libavformat libavcodec libavutil libswscale)
# Injected images are loaded by content hash and a loaded image stays mapped, so a rebuild of
# the same source must give the same bytes: clang's loop vectorizer orders some lanes
# differently from run to run, and the linked debug map names clang's temporary objects.
CACHE_LIBS := -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -lz
C99 = $(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra
C99S = $(C99) -Wdeclaration-after-statement
HOST_C99 = $(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement
OBJC = $(C99) -fobjc-arc
OBJC_CC = $(C99) -fexceptions -fblocks -c
DYLIB_LD = $(CC) -arch $(ARCH) -dynamiclib -Wl,-S -Wl,-dead_strip -Wl,-dead_strip_dylibs
SIGN_ENT = codesign --force --sign - --entitlements src/inject/entitlements.plist $@

build:
	@mkdir -p $@

CORE_HELPERS := build/mkd-root build/appicon-core build/foldericon-core build/dock-call \
	build/mkd-inject build/mkd-reclaim build/mkd-windowserver build/window-buttons build/mkd-thumbnail
CORES := build/mkd $(CORE_HELPERS)
DYLIBS := build/overview-wallpaper.dylib build/dock-tile.dylib build/dock-background.dylib \
	build/menubar.dylib build/finder-preview.dylib build/window-buttons.dylib
PANEL_RUNTIME := build/panel-session build/panel-items build/menubar-status \
	build/menubar-status.dylib build/top-windows
EXPORTERS := build/panel-export build/tasks-export build/buttons-export \
	build/aurorae-export build/icon-export

.PHONY: all production install cores dylibs manuals clean release assets kde-sources update-kde-sources _theme-stamp \
	test test-suite test-lifetimes-run test-performance test-panel-performance test-smoke test-live test-objc-free test-language-policy \
	test-window-events test-dock-contracts test-runtime-unload test-runtime-unload-cf \
	test-runtime-unload-appkit-nonres test-runtime-unload-appkit-res test-preview test-buttons-renderers \
	test-menubar-contracts test-host-unit test-mkd-lifecycle test-standalone-binary test-theme-pipeline \
	test-root-task-port test-kde-svg test-inject test-panel-retirement test-panel-retirement-complete \
	test-panel-pure test-status-transport test-status-transport-app test-status-unit \
	test-status-runtime test-status-runtime-core test-status-runtime-popups test-status-order-runtime \
	test-process-lifecycle test-panel-ui test-panel-integrated test-popup test-native-abi-contracts

all: production build/mkd-install
	@if test -f build/.install-prefix && test "$(AUTO_INSTALL)" != 0; then if command -v quire >/dev/null; then quire >/dev/null; fi; build/mkd-install "$$(cat build/.install-prefix)"; fi
production: cores dylibs $(PANEL_RUNTIME) $(EXPORTERS)
cores: $(CORES)
dylibs: $(DYLIBS)
manuals:
	@if command -v quire >/dev/null; then quire >/dev/null; fi
install: production build/mkd-install manuals
	prefix="$(PREFIX)"; [ -n "$$prefix" ] || prefix="$(HOMEBREW_PREFIX)"; [ -n "$$prefix" ] || prefix="$$(cat build/.install-prefix 2>/dev/null || true)"; [ -n "$$prefix" ] || prefix="/usr/local"; build/mkd-install "$$prefix" "$(DESTDIR)"
clean:
	rm -rf build
release: production manuals
	@rm -rf dist/stage && mkdir -p dist/stage/bin dist/stage/share/man
	@cp build/mkd dist/stage/bin/mkd && chmod 755 dist/stage/bin/mkd
	@cp LICENSE README.md dist/stage/
	@if test -d build/man; then cp -R build/man/. dist/stage/share/man/; fi
	@tar -C dist/stage -czf "dist/makde-$(VERSION)-macos-arm64e.tar.gz" .
	@rm -rf dist/stage
	@(cd dist && shasum -a 256 "makde-$(VERSION)-macos-arm64e.tar.gz" > SHA256SUMS.txt)
	@sha="$$(awk '{print $$1}' dist/SHA256SUMS.txt)"; \
	VER="$(VERSION)" SHA="$$sha" luajit -e 'local v,s=os.getenv("VER"),os.getenv("SHA"); local f=assert(io.open("Casks/makde.rb","rb")); local d=f:read("*a"); f:close(); d=d:gsub("version \"[^\"]+\"", "version \""..v.."\""):gsub("sha256 [^\n]+", "sha256 \""..s.."\""); f=assert(io.open("Casks/makde.rb","wb")); f:write(d); f:close()'
	@echo "Release ready: dist/makde-$(VERSION)-macos-arm64e.tar.gz"
	@cat dist/SHA256SUMS.txt

# --- Core binaries and helpers ---
MKD_OBJS := build/theme-host.o build/config-host.o build/bundle.o build/diag.o build/mkd-style.o \
	build/report.o build/runtime-ctl.o build/dock-call-host.o build/status-owners.o \
	build/theme-switch.o build/kde-core.o build/cache-publish.o build/util-host.o build/process-host.o
MKD_LIBS := -framework ApplicationServices -framework CoreFoundation -framework CoreGraphics -lz -lcompression -lcurl
INJECT_OBJS := build/inject.o build/bootstrap.o build/task-port.o build/util.o
ICON_CACHE_OBJS := build/util.o build/icon-cache.o build/icon-bitmap.o

build/mkd: src/mkd.c $(MKD_OBJS) build/mkd.bundle | build
	$(HOST_C99) src/mkd.c $(MKD_OBJS) -Wl,-sectcreate,__DATA,__mkdbundle,build/mkd.bundle $(MKD_LIBS) -o $@
	codesign --force --sign - $@
build/mkd-install: src/install.c build/util-host.o | build
	$(HOST_C99) src/install.c build/util-host.o -o $@
build/mkd-windowserver: src/windowserver.c build/util-host.o | build
	$(HOST_C99) src/windowserver.c build/util-host.o -o $@
build/mkd-pack: src/pack.c build/util-host.o | build
	$(HOST_C99) src/pack.c build/util-host.o -lcompression -o $@
build/mkd-thumbnail: src/thumbnail.c | build
	$(HOST_C99) src/thumbnail.c $(FFMPEG_FLAGS) -framework CoreFoundation -framework CoreGraphics -framework ImageIO -o $@
build/appicon-core: src/appicon.c $(ICON_CACHE_OBJS) | build
	$(C99S) src/appicon.c $(ICON_CACHE_OBJS) $(CACHE_LIBS) -framework Accelerate -o $@
build/foldericon-core: src/foldericon.c $(ICON_CACHE_OBJS) | build
	$(C99S) src/foldericon.c $(ICON_CACHE_OBJS) $(CACHE_LIBS) -framework Accelerate -o $@
build/dock-call: src/dock/call-main.c build/dock-call.o | build
	$(C99S) src/dock/call-main.c build/dock-call.o -framework CoreFoundation -o $@
build/mkd-root: src/root.c build/util.o src/inject/entitlements.plist | build
	$(C99S) -Wl,-dead_strip src/root.c build/util.o -o $@
	$(SIGN_ENT)
build/mkd-inject: src/inject/cli.c $(INJECT_OBJS) src/inject/entitlements.plist | build
	$(C99S) -Wl,-dead_strip src/inject/cli.c $(INJECT_OBJS) -o $@
	$(SIGN_ENT)
build/mkd-reclaim: src/inject/reclaim-main.c $(INJECT_OBJS) src/inject/entitlements.plist | build
	$(C99S) -Wl,-dead_strip src/inject/reclaim-main.c $(INJECT_OBJS) -o $@
	$(SIGN_ENT)
build/window-buttons: src/buttons/controller.c $(INJECT_OBJS) build/dock-call.o build/owner-ctl.o build/config.o build/panel-ready.o src/inject/entitlements.plist | build
	$(C99S) -fblocks -Wl,-dead_strip src/buttons/controller.c $(INJECT_OBJS) build/dock-call.o build/owner-ctl.o build/config.o build/panel-ready.o -framework CoreFoundation -o $@
	$(SIGN_ENT)
build/menubar-status: src/menubar/title-controller.c $(INJECT_OBJS) build/config.o build/menubar-ipc.o build/owner-ctl.o src/inject/entitlements.plist | build
	$(C99S) -fblocks -Wl,-dead_strip src/menubar/title-controller.c $(INJECT_OBJS) build/config.o build/menubar-ipc.o build/owner-ctl.o -framework CoreFoundation -framework ApplicationServices -o $@
	$(SIGN_ENT)
build/top-windows: src/top-windows.c build/status-discovery.o build/notification-owner.o | build
	$(C99S) src/top-windows.c build/status-discovery.o build/notification-owner.o -framework ApplicationServices -framework CoreGraphics -framework CoreFoundation -o $@
build/panel-session: src/panel/session.c | build
	$(CC) -std=c11 -O2 -Wall -Wextra src/panel/session.c -o $@

# --- Injected dylibs ---
DOCK_BG_OBJS := build/dock-background.o build/dock-frame.o build/dock-floor.o build/import-page.o \
	build/minimize-target.o build/code-page.o build/image-uuid.o build/dock-retire.o build/calls.o build/objc-try.o
SERVER_NOVEC_OBJS := build/kawase.o build/server-channel.o build/server-sky.o build/server-popup.o build/server-style.o
SERVER_OBJECTS := build/image-uuid.o build/code-page.o $(SERVER_NOVEC_OBJS) build/calls.o build/dock-frame.o build/raster-cache.o
MENU_PANEL_OBJECTS := build/dock-frame.o build/raster-cache.o build/surface.o build/spaces.o build/popup.o build/popup-hold.o \
	build/popup-place.o build/popup-session.o build/native-events.o build/menubar-ipc.o build/image-uuid.o

build/menu-panel.o: $(MENU_PANEL_OBJECTS) | build
	ld -arch $(ARCH) -r -keep_private_externs $(MENU_PANEL_OBJECTS) -o $@
build/dock-tile.dylib: src/dock/tile.c build/calls.o | build
	$(C99) -dynamiclib -Wl,-S -Wl,-dead_strip -Wl,-dead_strip_dylibs src/dock/tile.c build/calls.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -o $@
build/dock-background.dylib: $(DOCK_BG_OBJS) | build
	$(DYLIB_LD) -fno-vectorize $(DOCK_BG_OBJS) $(CACHE_LIBS) -o $@
build/finder-preview.dylib: build/finder-preview.o build/objc-try.o | build
	$(DYLIB_LD) -fno-vectorize build/finder-preview.o build/objc-try.o $(CACHE_LIBS) -framework QuickLook -framework CoreServices -o $@
build/window-buttons.dylib: src/buttons/runtime.c build/buttons-contract.o build/calls.o | build
	$(C99) -dynamiclib -Wl,-S -Wl,-dead_strip -Wl,-dead_strip_dylibs -Wl,-exported_symbol,_mkd_buttons_call src/buttons/runtime.c build/buttons-contract.o build/calls.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -o $@
build/menubar.dylib: $(SERVER_OBJECTS) | build
	$(DYLIB_LD) $(SERVER_OBJECTS) -framework CoreFoundation -framework CoreGraphics -framework ImageIO -framework IOSurface -Wl,-exported_symbol,_menubar_run -Wl,-exported_symbol,_mkd_menubar_rearm -framework Metal -framework Foundation -o $@
build/overview-wallpaper.dylib: src/overview/overview-wallpaper.c build/tiling-reserve.o build/image-uuid.o build/menubar-fade.o build/fade-channel.o build/import-page.o build/code-page.o build/calls.o | build
	$(C99) -dynamiclib -fno-vectorize -Wl,-S -Wl,-dead_strip -Wl,-dead_strip_dylibs -Wl,-exported_symbol,_mkd_overview_call src/overview/overview-wallpaper.c build/tiling-reserve.o build/image-uuid.o build/menubar-fade.o build/fade-channel.o build/import-page.o build/code-page.o build/calls.o -framework QuartzCore -framework Foundation -framework CoreGraphics -framework CoreFoundation -lobjc -o $@

# The status runtime: C only, so its image can unload from the owner. Each
# build names its button proxies after its own content.
STATUS_MODELS := build/status-lifecycle.o build/status-model.o build/status-ax.o
STATUS_OBJECTS := build/menu-panel.o build/code-page.o build/work-area.o build/menubar-items.o \
	build/status-transport.o build/tray-grid.o build/status-render.o build/status-windows.o \
	build/status-events.o build/status-menus.o build/status-replay.o build/status-cc.o \
	$(STATUS_MODELS) build/calls.o build/window-query.o build/objc-try.o
STATUS_SOURCES := src/menubar/status.c src/menubar/status-internal.h \
	src/menubar/menubar-items.c src/menubar/menubar-items.h \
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
	src/menubar/menubar-ipc.c src/menubar/remote.h \
	src/menubar/work-area.h src/objc.h src/objc-hook.h \
	src/inject/calls.h src/inject/unload.h src/menubar/surface.h src/menubar/spaces.h
build/status.o: $(STATUS_SOURCES) | build
	$(C99) -fexceptions -fblocks -DMKD_STATUS_CLASS=$$(luajit scripts/status-class.lua MKDStatusView $(STATUS_SOURCES)) -c src/menubar/status.c -o $@
build/status-test.o: $(STATUS_SOURCES) | build
	$(C99) -fexceptions -fblocks -DMKD_STATUS_CLASS=$$(luajit scripts/status-class.lua MKDStatusTest $(STATUS_SOURCES)) -c src/menubar/status.c -o $@
build/menubar-status.dylib: build/status.o $(STATUS_OBJECTS) | build
	$(DYLIB_LD) -Wl,-exported_symbol,_mkd_menubar_status_call build/status.o $(STATUS_OBJECTS) $(CACHE_LIBS) -framework AppKit -framework QuartzCore -framework IOSurface -framework ColorSync -lbsm -o $@
build/menubar-status-test.dylib: build/status-test.o $(STATUS_OBJECTS) | build
	$(DYLIB_LD) build/status-test.o $(STATUS_OBJECTS) $(CACHE_LIBS) -framework AppKit -framework QuartzCore -framework IOSurface -framework ColorSync -lbsm -o $@

# --- Panel host binary ---
TRAY_APPLETS := build/tray-applets.o build/tray-art.o build/applet-audio.o build/applet-power.o \
	build/applet-keyboard.o build/applet-radios.o
TRAY_APPLET_LIBS := -framework Carbon -framework CoreAudio -framework CoreText -framework CoreWLAN \
	-framework Foundation -framework ImageIO -framework IOBluetooth -framework IOKit -framework QuartzCore -lobjc
DOCK_ITEMS_OBJS := build/dock-items.o build/dock-windows.o build/dock-menu.o \
	build/dock-menu-icons.o build/dock-recent.o
PANEL_UI_OBJS := build/clock.o build/icon-highlight.o
ICON_TASK_MANAGER_OBJECTS := build/window-query.o build/app-menu.o build/task-port.o
PANEL_TRAY := $(TRAY_APPLETS) build/menubar-items.o build/status-launch.o build/tray-grid.o \
	build/tray-layout.o build/tray-accessibility.o build/window-events.o build/space-state.o \
	build/dock-call.o build/dock-session.o build/minimize-targets.o build/native-overview.o \
	build/global-menu-widget.o build/tray-item-view.o build/fade-sources.o build/source-layout.o \
	build/tray-highlight.o build/notification-owner.o build/status-discovery.o build/util.o
PANEL_HOST_OBJS := build/panel-host.o build/panel-bootstrap.o build/panel-status.o \
	build/panel-motion.o build/panel-mirrors.o build/panel-report.o
PANEL_COMMON_OBJS := build/config.o $(PANEL_HOST_OBJS) build/panel-popup.o build/host-state.o \
	build/panel-preview.o build/clock-view.o $(DOCK_ITEMS_OBJS) $(PANEL_UI_OBJS) \
	build/fade-channel.o build/icon-task-manager.o build/task-artwork.o build/menu-panel.o build/status-transport.o \
	$(PANEL_TRAY) build/panel-ready.o $(ICON_TASK_MANAGER_OBJECTS) build/objc-try.o
PANEL_COMMON_LIBS := -framework AppKit -framework ApplicationServices -framework QuartzCore \
	-framework UniformTypeIdentifiers -framework IOSurface $(CACHE_LIBS) $(TRAY_APPLET_LIBS) -lbsm

build/panel-items: src/panel/items-cli.c build/server-settings.o build/panel-background.o $(PANEL_COMMON_OBJS) src/inject/entitlements.plist | build
	$(C99S) -fblocks -fexceptions -Wl,-dead_strip src/panel/items-cli.c build/server-settings.o build/panel-background.o $(PANEL_COMMON_OBJS) $(PANEL_COMMON_LIBS) -o $@
	$(SIGN_ENT)

# --- KDE sources and artwork exporters ---
VENDOR_DIR ?= vendor
VD_SH = vd="$(VENDOR_DIR)"; if [ "$$vd" = vendor ] && [ ! -d vendor/oxygen ]; then c=$$(git rev-parse --git-common-dir 2>/dev/null); if [ -n "$$c" ] && [ -d "$$c/../vendor/oxygen" ]; then vd="$$(cd "$$c/.." && pwd)/vendor"; fi; fi
TS_SH = $(VD_SH); ts="$(THEME_SOURCE)"; [ "$$ts" != vendor/oxygen ] || ts="$$vd/oxygen"; it="$(ICON_THEME)"; [ "$$it" != vendor/oxygen-icons ] || it="$$vd/oxygen-icons"; fb="$(FALLBACK_DIR)"; [ "$$fb" != vendor/libplasma/src/desktoptheme/breeze ] || fb="$$vd/libplasma/src/desktoptheme/breeze"; pd="$$ts/desktoptheme/$(PLASMA_THEME)"; cf="$$ts/color-schemes/$(COLOR_SCHEME).colors"; colors="$$pd/colors"; [ -f "$$colors" ] || colors="$$cf"; [ -f "$$colors" ] || colors=""
KDE_SOURCES := $(VENDOR_DIR)/oxygen=https://invent.kde.org/plasma/oxygen.git@refs/tags/v6.8.4 \
	$(VENDOR_DIR)/oxygen-icons=https://invent.kde.org/frameworks/oxygen-icons.git@refs/tags/v6.32.0 \
	$(VENDOR_DIR)/libplasma=https://invent.kde.org/plasma/libplasma.git@refs/tags/v6.8.4
THEME_SOURCE ?= $(VENDOR_DIR)/oxygen
PLASMA_THEME ?= oxygen
ICON_THEME ?= $(VENDOR_DIR)/oxygen-icons
COLOR_SCHEME ?= Oxygen
DECORATION ?=
PLASMA_DIR := $(THEME_SOURCE)/desktoptheme/$(PLASMA_THEME)
COLOR_FILE := $(THEME_SOURCE)/color-schemes/$(COLOR_SCHEME).colors
THEME_KEY := $(PLASMA_DIR) $(ICON_THEME) $(COLOR_FILE) $(DECORATION)
FALLBACK_DIR := $(VENDOR_DIR)/libplasma/src/desktoptheme/breeze
ASSETS := build/assets/panel/pieces.tsv build/assets/panel/solid/pieces.tsv \
	build/assets/buttons/close_active@2x.png build/assets/tray/colors \
	build/assets/icons/places/folder/256.png build/assets/tasks/pieces.tsv build/assets/tabbar/pieces.tsv
CONFIG_FILES := config/icons.tsv config/menubar.json config/panel.json
BUNDLE_ARTIFACTS := $(CORE_HELPERS) $(DYLIBS) $(PANEL_RUNTIME) $(EXPORTERS)

build/theme.stamp: _theme-stamp | build
	@printf '%s\n' "$(THEME_KEY)" | cmp -s - $@ 2>/dev/null || printf '%s\n' "$(THEME_KEY)" > $@
kde-sources:
	@$(VD_SH); for s in $(KDE_SOURCES); do rel=$${s#$(VENDOR_DIR)/}; dir="$$vd/$${rel%%=*}"; spec=$${s#*=}; [ -d "$$dir" ] && continue; \
	  echo "Fetching $$dir"; mkdir -p "$$(dirname "$$dir")" && git init -q "$$dir" && git -C "$$dir" remote add origin "$${spec%@*}" && \
	  git -C "$$dir" fetch -q --depth 1 origin "$${spec##*@}" && git -C "$$dir" checkout -q FETCH_HEAD || { rm -rf "$$dir"; exit 1; }; done
update-kde-sources: kde-sources
	@$(VD_SH); for s in $(KDE_SOURCES); do rel=$${s#$(VENDOR_DIR)/}; dir="$$vd/$${rel%%=*}"; git -C "$$dir" fetch -q --depth 1 origin HEAD && \
	  git -C "$$dir" checkout -q FETCH_HEAD && echo "$$dir $$(git -C "$$dir" rev-parse HEAD)"; done
	rm -f $(ASSETS)
	$(MAKE) assets
assets: $(ASSETS)
build/mkd.bundle: build/mkd-pack $(BUNDLE_ARTIFACTS) $(CONFIG_FILES) | build
	./build/mkd-pack $@ $(BUNDLE_ARTIFACTS) config

EXPORT_SVG_OBJS := build/util-host.o build/kde-svg.o build/kde-core.o
build/panel-export: src/dock/export.c $(EXPORT_SVG_OBJS) | build
	$(HOST_C99) $(RSVG_CFLAGS) src/dock/export.c $(EXPORT_SVG_OBJS) $(RSVG_LIBS) -lz -o $@
build/tasks-export: src/panel/tasks-export.c $(EXPORT_SVG_OBJS) | build
	$(HOST_C99) $(RSVG_CFLAGS) src/panel/tasks-export.c $(EXPORT_SVG_OBJS) $(RSVG_LIBS) -lz -o $@
build/aurorae-export: src/buttons/aurorae-export.c $(EXPORT_SVG_OBJS) | build
	$(HOST_C99) $(RSVG_CFLAGS) src/buttons/aurorae-export.c $(EXPORT_SVG_OBJS) $(RSVG_LIBS) -lz -o $@
build/buttons-export: src/buttons/export.c build/util.o build/kde-core.o | build
	$(C99S) src/buttons/export.c build/util.o build/kde-core.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lz -o $@
build/icon-export: src/icon-export.c build/icon-theme.o build/menubar-items-host.o $(EXPORT_SVG_OBJS) | build
	$(HOST_C99) $(RSVG_CFLAGS) src/icon-export.c build/icon-theme.o build/menubar-items-host.o $(EXPORT_SVG_OBJS) $(RSVG_LIBS) -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lz -o $@

build/assets/panel/pieces.tsv: build/panel-export build/theme.stamp | kde-sources
	$(TS_SH); svg="$$pd/widgets/panel-background.svg"; [ -f "$$svg" ] || svg="$$fb/widgets/panel-background.svg"; ./build/panel-export "$$svg" build/assets/panel $${colors:+"$$colors"}
	$(TS_SH); rc="$$pd/plasmarc"; [ -f "$$rc" ] || rc="$$fb/plasmarc"; cp "$$rc" build/assets/panel/plasmarc
build/assets/panel/solid/pieces.tsv: build/panel-export build/theme.stamp | kde-sources
	$(TS_SH); svg="$$pd/solid/widgets/panel-background.svg"; [ -f "$$svg" ] || svg="$$fb/solid/widgets/panel-background.svg"; ./build/panel-export "$$svg" build/assets/panel/solid $${colors:+"$$colors"}
build/assets/tasks/pieces.tsv: build/tasks-export build/theme.stamp | kde-sources
	$(TS_SH); src="$$pd/widgets/tasks.svg"; [ -f "$$src" ] || src="$$fb/widgets/tasks.svg"; ./build/tasks-export "$$src" build/assets/tasks $${colors:+"$$colors"}
build/assets/tabbar/pieces.tsv: build/tasks-export build/theme.stamp | kde-sources
	$(TS_SH); src="$$pd/widgets/tabbar.svg"; [ -f "$$src" ] || src="$$fb/widgets/tabbar.svg"; ./build/tasks-export --tabbar "$$src" build/assets/tabbar $${colors:+"$$colors"}
build/assets/buttons/close_active@2x.png: build/buttons-export build/aurorae-export build/theme.stamp
	$(TS_SH); if [ -n "$(DECORATION)" ]; then ./build/aurorae-export "$(DECORATION)" build/assets/buttons $${colors:+"$$colors"}; elif [ "$(COLOR_SCHEME)" = Oxygen ]; then ./build/buttons-export build/assets/buttons; else ./build/buttons-export build/assets/buttons $${colors:+"$$colors"}; fi
build/assets/tray/colors: build/icon-export build/theme.stamp | kde-sources
	$(TS_SH); PLASMA_DIR="$$pd" ICON_DIR="$$it" COLOR_FILE="$$cf" MKD_VENDOR_DIR="$$vd" ./build/icon-export tray --plasma "$$pd" --fallback-plasma "$$fb" --icons "$$it" $${colors:+--colors "$$colors"} --out build/assets/tray
build/assets/icons/places/folder/256.png: build/icon-export build/theme.stamp | kde-sources
	$(TS_SH); PLASMA_DIR="$$pd" ICON_DIR="$$it" COLOR_FILE="$$cf" MKD_VENDOR_DIR="$$vd" ./build/icon-export icons --icons "$$it" --plasma "$$pd" $${colors:+--colors "$$colors"} --out build/assets/icons places/folder places/start-here-kde places/user-trash places/user-trash-full

# --- Tests (no privileged writes) ---
test: production assets build/mkd-install test-suite

build/window-events-offscreen-test: tests/window-events-offscreen.c build/window-events.o build/objc-try.o | build
	$(C99S) -fblocks -fexceptions tests/window-events-offscreen.c build/window-events.o build/objc-try.o -framework AppKit -framework ApplicationServices -lobjc -o $@
test-window-events: build/window-events-offscreen-test
	MKD_PANEL_CHANNEL=notice-fixture ./build/window-events-offscreen-test

DOCK_CONTRACTS_OBJS := build/dock-frame.o build/dock-floor.o build/code-page.o build/image-uuid.o build/calls.o build/objc-try.o build/minimize-targets.o
build/dock-contracts-test: tests/dock-floor-background.c tests/dock-retire-contract.c tests/minimize-target.c $(DOCK_CONTRACTS_OBJS) | build
	$(C99S) -fno-vectorize -fexceptions -fblocks tests/dock-floor-background.c tests/dock-retire-contract.c tests/minimize-target.c $(DOCK_CONTRACTS_OBJS) $(CACHE_LIBS) -framework Foundation -framework QuartzCore -o $@
test-dock-contracts: build/dock-contracts-test build/assets/panel/pieces.tsv
	./build/dock-contracts-test

build/runtime-unload-test: tests/runtime-unload.c | build
	$(C99S) tests/runtime-unload.c -framework AppKit -lobjc -o $@
test-runtime-unload-cf: build/runtime-unload-test build/menubar.dylib build/dock-tile.dylib build/dock-background.dylib
	MKD_UNLOAD_DELAY_MS=$(UNLOAD_DELAY) ./build/runtime-unload-test --batch-cf
test-runtime-unload-appkit-nonres: build/runtime-unload-test build/menubar-status.dylib build/window-buttons.dylib build/finder-preview.dylib build/assets/buttons/close_active@2x.png
	MKD_UNLOAD_DELAY_MS=$(UNLOAD_DELAY) ./build/runtime-unload-test --batch-appkit-nonres
test-runtime-unload-appkit-res: build/runtime-unload-test build/menubar-status.dylib build/window-buttons.dylib build/finder-preview.dylib build/assets/buttons/close_active@2x.png
	MKD_UNLOAD_DELAY_MS=$(UNLOAD_DELAY) ./build/runtime-unload-test --batch-appkit-res
test-runtime-unload: test-runtime-unload-cf test-runtime-unload-appkit-nonres test-runtime-unload-appkit-res

build/preview-test: tests/preview.c build/objc-try.o | build
	$(C99) -fexceptions tests/preview.c build/objc-try.o $(CACHE_LIBS) -framework Foundation -framework QuickLook -framework CoreServices -o $@
test-preview: build/preview-test build/mkd-thumbnail build/assets/icons/places/folder/256.png
	MKD_PREVIEW_FIXTURES_DIR="$(CURDIR)/build/test-fixtures/preview" ./build/preview-test

build/window-buttons-test: tests/window-buttons.c | build
	$(C99S) tests/window-buttons.c -framework AppKit -framework QuartzCore -lobjc -o $@
build/window-buttons-old-sdk-test: tests/window-buttons.c | build
	$(C99S) -Wl,-platform_version,macos,11.0,15.5 tests/window-buttons.c -framework AppKit -framework QuartzCore -lobjc -o $@
test-buttons-renderers: build/window-buttons-test build/window-buttons-old-sdk-test build/window-buttons.dylib build/assets/buttons/close_active@2x.png
	MKD_UNLOAD_DELAY_MS=$(UNLOAD_DELAY) ./build/window-buttons-test "$(CURDIR)/build/window-buttons.dylib" "$(CURDIR)/build/assets/buttons"
	MKD_UNLOAD_DELAY_MS=$(UNLOAD_DELAY) ./build/window-buttons-old-sdk-test "$(CURDIR)/build/window-buttons.dylib" "$(CURDIR)/build/assets/buttons"

MENUBAR_CONTRACTS_SRCS := tests/menubar-style.c tests/menubar-fade.c tests/menubar-control-port.c tests/owner-record.c tests/binary-contract.c
MENUBAR_CONTRACTS_OBJS := build/server-style.o build/server-sky.o build/server-popup.o build/code-page.o build/calls.o build/dock-frame.o build/raster-cache.o build/import-page.o build/menubar-ipc.o build/owner-ctl.o build/config.o build/task-port.o build/util.o build/image-uuid.o build/notification-owner.o build/notification-padding.o
build/menubar-contracts-test: $(MENUBAR_CONTRACTS_SRCS) $(MENUBAR_CONTRACTS_OBJS) | build
	$(C99S) -fblocks $(MENUBAR_CONTRACTS_SRCS) $(MENUBAR_CONTRACTS_OBJS) -framework CoreFoundation -framework CoreGraphics -framework ImageIO -framework QuartzCore -framework Foundation -framework ApplicationServices -lobjc -F/System/Library/PrivateFrameworks -framework SkyLight -o $@
test-menubar-contracts: build/menubar-contracts-test
	./build/menubar-contracts-test /System/Library/CoreServices/NotificationCenter.app/Contents/MacOS/NotificationCenter

build/mkd-lifecycle-test: tests/mkd-lifecycle.c $(MKD_OBJS) | build
	$(HOST_C99) tests/mkd-lifecycle.c $(MKD_OBJS) $(MKD_LIBS) -o $@
test-mkd-lifecycle: build/mkd-lifecycle-test
	./build/mkd-lifecycle-test

HOST_UNIT_SRCS := tests/host-unit.c tests/status-owners-c.c tests/runtime-ctl.c tests/windowserver-replace.c
build/host-unit-test: $(HOST_UNIT_SRCS) $(MKD_OBJS) build/icon-bitmap.o build/icon-theme.o | build
	$(HOST_C99) $(HOST_UNIT_SRCS) $(MKD_OBJS) build/icon-bitmap.o build/icon-theme.o $(MKD_LIBS) -framework Accelerate -o $@
test-host-unit: build/host-unit-test
	./build/host-unit-test

build/standalone-binary-test: tests/standalone-binary.c build/util-host.o | build
	$(HOST_C99) tests/standalone-binary.c build/util-host.o -o $@
test-standalone-binary: build/standalone-binary-test build/mkd
	./build/standalone-binary-test "$(CURDIR)/build/mkd"

THEME_TEST_OBJS := build/config-host.o build/util-host.o build/process-host.o build/kde-core.o build/cache-publish.o
build/theme-pipeline-test: tests/theme-switch-c.c tests/theme.c $(THEME_TEST_OBJS) | build
	$(HOST_C99) tests/theme-switch-c.c tests/theme.c $(THEME_TEST_OBJS) -framework CoreServices -framework CoreFoundation -lz -lcurl -o $@
test-theme-pipeline: build/theme-pipeline-test build/foldericon-core
	./build/theme-pipeline-test

build/root-task-port-test: tests/root-task-port.c build/task-port.o build/util.o tests/test-debugger.plist | build
	$(C99S) -Wl,-dead_strip tests/root-task-port.c build/task-port.o build/util.o -o $@
	codesign --force --sign - --entitlements tests/test-debugger.plist $@
test-root-task-port: build/root-task-port-test build/mkd-root
	./build/root-task-port-test "$(CURDIR)/build/mkd-root"

build/kde-svg-test: tests/kde-svg.c $(EXPORT_SVG_OBJS) | build
	$(HOST_C99) $(RSVG_CFLAGS) tests/kde-svg.c $(EXPORT_SVG_OBJS) $(RSVG_LIBS) -lz -o $@
test-kde-svg: build/kde-svg-test
	./build/kde-svg-test

build/inject-smoke-target: tests/inject-smoke-target.c tests/inject-smoke-target.plist | build
	$(C99) tests/inject-smoke-target.c -framework CoreFoundation -o $@
	codesign --force --sign - --entitlements tests/inject-smoke-target.plist $@
build/inject-smoke-runtime.dylib: tests/inject-smoke-runtime.c | build
	$(C99) -dynamiclib tests/inject-smoke-runtime.c -o $@
	codesign --force --sign - $@
build/inject-smoke-loader: tests/inject-smoke-loader.c $(INJECT_OBJS) src/inject/entitlements.plist | build
	$(C99S) -Wl,-dead_strip -Isrc/inject tests/inject-smoke-loader.c $(INJECT_OBJS) -o $@
	$(SIGN_ENT)
test-inject: build/inject-smoke-target build/inject-smoke-runtime.dylib build/inject-smoke-loader build/mkd-inject build/mkd-reclaim build/dock-call build/dock-background.dylib build/menubar.dylib
	luajit tests/inject-smoke.lua

PANEL_PURE_OBJS := build/menubar-items.o build/tray-grid.o build/tray-layout.o build/tiling-reserve.o build/image-uuid.o build/import-page.o build/code-page.o build/calls.o build/notification-owner.o
build/panel-pure-test: tests/panel-pure.c tests/status-discovery.c $(PANEL_PURE_OBJS) | build
	$(C99S) -fblocks tests/panel-pure.c tests/status-discovery.c $(PANEL_PURE_OBJS) -framework ApplicationServices -framework CoreFoundation -framework Foundation -lobjc -o $@
test-panel-pure: build/panel-pure-test
	./build/panel-pure-test

STATUS_TX_OBJS := build/status-transport.o build/owner-ctl.o build/config.o build/util.o build/task-port.o
build/status-transport-test: tests/status-transport.c $(STATUS_TX_OBJS) tests/test-debugger.plist | build
	$(C99S) -fblocks tests/status-transport.c $(STATUS_TX_OBJS) -framework IOSurface -framework CoreGraphics -framework CoreFoundation -framework ApplicationServices -framework Foundation -lobjc -lbsm -o $@
	codesign --force --sign - --entitlements tests/test-debugger.plist $@
build/status-transport-app-test: tests/status-transport-app.m $(STATUS_TX_OBJS) tests/test-debugger.plist | build
	$(OBJC) -fblocks tests/status-transport-app.m $(STATUS_TX_OBJS) -framework AppKit -framework ApplicationServices -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lbsm -o $@
	codesign --force --sign - --entitlements tests/test-debugger.plist $@
test-status-transport: build/status-transport-test
	MKD_ROOT_SOCKET=/nonexistent ./build/status-transport-test
test-status-transport-app: build/status-transport-app-test build/menubar-status-test.dylib build/menubar-status build/menubar-status.dylib
	./build/status-transport-app-test "$(CURDIR)/build/menubar-status-test.dylib"

STATUS_UNIT_OBJS := build/status-lifecycle-unit.o build/status-bitmap-unit.o build/status-menus-unit.o $(STATUS_MODELS) build/image-uuid.o build/menubar-items.o build/status-render.o build/status-transport.o build/status-windows.o build/code-page.o build/popup.o build/popup-hold.o build/popup-place.o build/menubar-ipc.o build/calls.o build/objc-try.o
build/status-lifecycle-unit.o: tests/status-lifecycle.m | build
	$(OBJC) -fobjc-arc-exceptions -c tests/status-lifecycle.m -o $@
build/status-bitmap-unit.o: tests/status-bitmap.m | build
	$(OBJC) -c tests/status-bitmap.m -o $@
build/status-menus-unit.o: tests/status-menus.m | build
	$(C99S) -fblocks -c tests/status-menus.m -o $@
build/status-unit-test: $(STATUS_UNIT_OBJS) | build
	$(CC) -arch $(ARCH) -fobjc-arc $(STATUS_UNIT_OBJS) -framework AppKit -framework QuartzCore -framework IOSurface -lbsm -o $@
test-status-unit: build/status-unit-test
	./build/status-unit-test

build/menubar-status-test: tests/menubar-status.m build/status-transport.o build/menubar-ipc.o build/tray-accessibility.o | build
	$(OBJC) tests/menubar-status.m build/status-transport.o build/menubar-ipc.o build/tray-accessibility.o -framework AppKit -framework IOSurface -framework QuartzCore -lbsm -o $@
test-status-runtime-core: build/menubar-status-test build/menubar-status-test.dylib
	MKD_PANEL_CHANNEL=test-status-core ./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --suite-core
test-status-runtime-popups: build/menubar-status-test build/menubar-status-test.dylib
	MKD_PANEL_CHANNEL=test-status-popups ./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --suite-popups
test-status-runtime: test-status-runtime-core test-status-runtime-popups
test-status-order-runtime: build/menubar-status-test build/menubar-status-test.dylib
	MKD_PANEL_CHANNEL=order-fixture ./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --order

build/process-lifecycle-fixture: tests/process-lifecycle-child.c build/panel-ready.o | build
	$(C99S) tests/process-lifecycle-child.c build/panel-ready.o -o $@
build/process-lifecycle-test: tests/process-lifecycle.c build/status-launch.o build/process.o build/util.o | build
	$(C99S) -fblocks -Wl,-dead_strip tests/process-lifecycle.c build/status-launch.o build/process.o build/util.o -framework Foundation -lobjc -o $@
test-process-lifecycle: build/process-lifecycle-test build/process-lifecycle-fixture build/panel-session
	./build/process-lifecycle-test

PANEL_UI_SRCS := tests/panel-gpu.c tests/panel-background.c tests/fullscreen-invariants.c tests/tray-applets.c tests/server-settings.c tests/dock-menu.c
build/panel-ui-test: $(PANEL_UI_SRCS) $(PANEL_COMMON_OBJS) | build
	$(C99S) -fexceptions -fblocks -Wl,-dead_strip $(PANEL_UI_SRCS) $(PANEL_COMMON_OBJS) -framework CoreServices $(PANEL_COMMON_LIBS) -o $@
test-panel-ui: build/panel-ui-test assets
	MKD_DATA_DIR=/nonexistent ./build/panel-ui-test "$(CURDIR)"

POPUP_OBJS := build/popup.o build/popup-hold.o build/popup-place.o build/popup-session.o build/native-events.o
build/popup-place-test: tests/popup-place.c $(POPUP_OBJS) | build
	$(C99S) -fexceptions tests/popup-place.c $(POPUP_OBJS) -framework AppKit -lobjc -o $@
test-popup: build/popup-place-test
	./build/popup-place-test

ABI_OBJS := build/buttons-contract.o build/finder-preview.o build/icon-bitmap.o build/notification-padding.o build/work-area.o build/image-uuid.o build/objc-try.o
build/native-abi-contracts-test: tests/native-abi-contracts.c $(ABI_OBJS) | build
	$(C99S) tests/native-abi-contracts.c $(ABI_OBJS) $(CACHE_LIBS) -framework AppKit -framework Accelerate -framework Foundation -framework QuickLook -framework CoreServices -o $@
test-native-abi-contracts: build/native-abi-contracts-test build/window-buttons.dylib build/assets/buttons/close_active@2x.png
	./build/native-abi-contracts-test

# --- Object compilation rules ---
# Runtime modules moved from Objective-C to C: Cocoa may throw through them,
# linking build/objc-try.o once at final dylib/binary link time.
OBJC_C := build/status-render.o build/status-ax.o build/status-lifecycle.o \
	$(DOCK_ITEMS_OBJS) build/tray-item-view.o \
	build/icon-task-manager.o build/task-artwork.o $(PANEL_HOST_OBJS) build/panel-popup.o build/space-state.o \
	build/native-events.o build/popup.o build/popup-hold.o build/popup-place.o build/surface.o \
	build/spaces.o build/menubar-ipc.o build/work-area.o build/icon-highlight.o \
	build/tray-applets.o build/tray-art.o build/applet-audio.o build/applet-power.o \
	build/applet-keyboard.o build/applet-radios.o build/tray-accessibility.o \
	build/panel-background.o build/panel-preview.o build/clock-view.o build/global-menu-widget.o build/fade-sources.o \
	build/source-layout.o build/tray-highlight.o build/status-events.o build/status-menus.o \
	build/status-replay.o build/status-cc.o
$(OBJC_C): | build
build/applet-audio.o: src/panel/applet-audio.c; $(OBJC_CC) src/panel/applet-audio.c -o $@
build/applet-keyboard.o: src/panel/applet-keyboard.c; $(OBJC_CC) src/panel/applet-keyboard.c -o $@
build/applet-power.o: src/panel/applet-power.c; $(OBJC_CC) src/panel/applet-power.c -o $@
build/applet-radios.o: src/panel/applet-radios.c; $(OBJC_CC) src/panel/applet-radios.c -o $@
build/clock-view.o: src/panel/clock-view.c; $(OBJC_CC) src/panel/clock-view.c -o $@
build/dock-items.o: src/panel/dock-items.c; $(OBJC_CC) src/panel/dock-items.c -o $@
build/dock-menu.o: src/panel/dock-menu.c; $(OBJC_CC) src/panel/dock-menu.c -o $@
build/dock-menu-icons.o: src/panel/dock-menu-icons.c; $(OBJC_CC) src/panel/dock-menu-icons.c -o $@
build/dock-recent.o: src/panel/dock-recent.c; $(OBJC_CC) src/panel/dock-recent.c -o $@
build/dock-windows.o: src/panel/dock-windows.c; $(OBJC_CC) src/panel/dock-windows.c -o $@
build/fade-sources.o: src/panel/fade-sources.c; $(OBJC_CC) src/panel/fade-sources.c -o $@
build/global-menu-widget.o: src/panel/global-menu-widget.c; $(OBJC_CC) src/panel/global-menu-widget.c -o $@
build/icon-highlight.o: src/panel/icon-highlight.c; $(OBJC_CC) src/panel/icon-highlight.c -o $@
build/icon-task-manager.o: src/panel/icon-task-manager.c; $(OBJC_CC) src/panel/icon-task-manager.c -o $@
build/task-artwork.o: src/panel/task-artwork.c; $(OBJC_CC) src/panel/task-artwork.c -o $@
build/menubar-ipc.o: src/menubar/menubar-ipc.c; $(OBJC_CC) src/menubar/menubar-ipc.c -o $@
build/native-events.o: src/menubar/native-events.c; $(OBJC_CC) src/menubar/native-events.c -o $@
build/panel-background.o: src/menubar/panel-background.c; $(OBJC_CC) src/menubar/panel-background.c -o $@
build/panel-bootstrap.o: src/panel/panel-bootstrap.c; $(OBJC_CC) src/panel/panel-bootstrap.c -o $@
build/panel-host.o: src/panel/panel-host.c; $(OBJC_CC) src/panel/panel-host.c -o $@
build/panel-mirrors.o: src/panel/panel-mirrors.c; $(OBJC_CC) src/panel/panel-mirrors.c -o $@
build/panel-motion.o: src/panel/panel-motion.c; $(OBJC_CC) src/panel/panel-motion.c -o $@
build/panel-report.o: src/panel/panel-report.c; $(OBJC_CC) src/panel/panel-report.c -o $@
build/panel-status.o: src/panel/panel-status.c; $(OBJC_CC) src/panel/panel-status.c -o $@
build/panel-popup.o: src/panel/panel-popup.c; $(OBJC_CC) src/panel/panel-popup.c -o $@
build/panel-preview.o: src/panel/preview.c; $(OBJC_CC) src/panel/preview.c -o $@
build/popup-hold.o: src/menubar/popup-hold.c; $(OBJC_CC) src/menubar/popup-hold.c -o $@
build/popup-place.o: src/menubar/popup-place.c; $(OBJC_CC) src/menubar/popup-place.c -o $@
build/popup.o: src/menubar/popup.c; $(OBJC_CC) src/menubar/popup.c -o $@
build/source-layout.o: src/panel/source-layout.c; $(OBJC_CC) src/panel/source-layout.c -o $@
build/space-state.o: src/panel/space-state.c; $(OBJC_CC) src/panel/space-state.c -o $@
build/spaces.o: src/menubar/spaces.c; $(OBJC_CC) src/menubar/spaces.c -o $@
build/status-ax.o: src/menubar/status-ax.c; $(OBJC_CC) src/menubar/status-ax.c -o $@
build/status-cc.o: src/menubar/status-cc.c; $(OBJC_CC) src/menubar/status-cc.c -o $@
build/status-events.o: src/menubar/status-events.c; $(OBJC_CC) src/menubar/status-events.c -o $@
build/status-lifecycle.o: src/menubar/status-lifecycle.c; $(OBJC_CC) src/menubar/status-lifecycle.c -o $@
build/status-menus.o: src/menubar/status-menus.c; $(OBJC_CC) src/menubar/status-menus.c -o $@
build/status-render.o: src/menubar/status-render.c; $(OBJC_CC) src/menubar/status-render.c -o $@
build/status-replay.o: src/menubar/status-replay.c; $(OBJC_CC) src/menubar/status-replay.c -o $@
build/surface.o: src/menubar/surface.c; $(OBJC_CC) src/menubar/surface.c -o $@
build/tray-accessibility.o: src/panel/tray-accessibility.c; $(OBJC_CC) src/panel/tray-accessibility.c -o $@
build/tray-applets.o: src/panel/tray-applets.c; $(OBJC_CC) src/panel/tray-applets.c -o $@
build/tray-art.o: src/panel/tray-art.c; $(OBJC_CC) src/panel/tray-art.c -o $@
build/tray-highlight.o: src/panel/tray-highlight.c; $(OBJC_CC) src/panel/tray-highlight.c -o $@
build/tray-item-view.o: src/panel/tray-item-view.c; $(OBJC_CC) src/panel/tray-item-view.c -o $@
build/work-area.o: src/menubar/work-area.c; $(OBJC_CC) src/menubar/work-area.c -o $@

C99_OBJS := build/app-menu.o build/buttons-contract.o build/calls.o build/fade-channel.o \
	build/import-page.o build/menubar-fade.o build/minimize-target.o build/notification-owner.o build/tray-grid.o
$(C99_OBJS): | build
build/app-menu.o: src/dock/app-menu.c; $(C99) -c src/dock/app-menu.c -o $@
build/buttons-contract.o: src/buttons/contract.c; $(C99) -c src/buttons/contract.c -o $@
build/calls.o: src/inject/calls.c; $(C99) -c src/inject/calls.c -o $@
build/fade-channel.o: src/dock/fade-channel.c; $(C99) -c src/dock/fade-channel.c -o $@
build/import-page.o: src/dock/import-page.c; $(C99) -c src/dock/import-page.c -o $@
build/menubar-fade.o: src/dock/menubar-fade.c; $(C99) -c src/dock/menubar-fade.c -o $@
build/minimize-target.o: src/dock/minimize-target.c; $(C99) -c src/dock/minimize-target.c -o $@
build/notification-owner.o: src/menubar/notification-owner.c; $(C99) -c src/menubar/notification-owner.c -o $@
build/tray-grid.o: src/panel/tray-grid.c; $(C99) -c src/panel/tray-grid.c -o $@

C99S_OBJS := build/clock.o build/code-page.o build/config.o build/dock-call.o build/dock-floor.o \
	build/host-state.o build/icon-cache.o build/image-uuid.o build/menubar-items.o \
	build/minimize-targets.o build/process.o build/server-settings.o build/status-discovery.o \
	build/task-port.o build/tray-layout.o build/util.o build/window-query.o
$(C99S_OBJS): | build
build/clock.o: src/panel/clock.c; $(C99S) -c src/panel/clock.c -o $@
build/code-page.o: src/menubar/code-page.c; $(C99S) -c src/menubar/code-page.c -o $@
build/config.o: src/config.c; $(C99S) -c src/config.c -o $@
build/dock-call.o: src/dock/call.c; $(C99S) -c src/dock/call.c -o $@
build/dock-floor.o: src/dock/floor.c; $(C99S) -c src/dock/floor.c -o $@
build/host-state.o: src/panel/host-state.c; $(C99S) -c src/panel/host-state.c -o $@
build/icon-cache.o: src/icon-cache.c; $(C99S) -c src/icon-cache.c -o $@
build/image-uuid.o: src/menubar/image-uuid.c; $(C99S) -c src/menubar/image-uuid.c -o $@
build/menubar-items.o: src/menubar/menubar-items.c; $(C99S) -c src/menubar/menubar-items.c -o $@
build/minimize-targets.o: src/panel/minimize-targets.c; $(C99S) -c src/panel/minimize-targets.c -o $@
build/process.o: src/panel/process.c; $(C99S) -c src/panel/process.c -o $@
build/server-settings.o: src/panel/server-settings.c; $(C99S) -c src/panel/server-settings.c -o $@
build/status-discovery.o: src/panel/status-discovery.c; $(C99S) -c src/panel/status-discovery.c -o $@
build/task-port.o: src/inject/task-port.c; $(C99S) -c src/inject/task-port.c -o $@
build/tray-layout.o: src/panel/tray-layout.c; $(C99S) -c src/panel/tray-layout.c -o $@
build/util.o: src/util.c; $(C99S) -c src/util.c -o $@
build/window-query.o: src/panel/window-query.c; $(C99S) -c src/panel/window-query.c -o $@

C99S_BLOCKS_OBJS := build/dock-session.o build/inject.o build/native-overview.o build/owner-ctl.o \
	build/panel-ready.o build/status-launch.o build/status-transport.o build/status-windows.o build/window-events.o
$(C99S_BLOCKS_OBJS): | build
build/dock-session.o: src/panel/dock-session.c; $(C99S) -Wno-deprecated-declarations -fblocks -c src/panel/dock-session.c -o $@
build/inject.o: src/inject/inject.c; $(C99S) -fblocks -c src/inject/inject.c -o $@
build/native-overview.o: src/menubar/native-overview.c; $(C99S) -fblocks -c src/menubar/native-overview.c -o $@
build/owner-ctl.o: src/menubar/owner-ctl.c; $(C99S) -fblocks -c src/menubar/owner-ctl.c -o $@
build/panel-ready.o: src/panel/ready.c; $(C99S) -fblocks -c src/panel/ready.c -o $@
build/status-launch.o: src/panel/status-launch.c; $(C99S) -fblocks -c src/panel/status-launch.c -o $@
build/status-transport.o: src/menubar/status-transport.c; $(C99S) -fblocks -c src/menubar/status-transport.c -o $@
build/status-windows.o: src/menubar/status-windows.c; $(C99S) -fblocks -c src/menubar/status-windows.c -o $@
build/window-events.o: src/panel/window-events.c; $(C99S) -fblocks -c src/panel/window-events.c -o $@

$(SERVER_NOVEC_OBJS): | build
build/kawase.o: src/menubar/kawase.c; $(C99S) -fno-vectorize -fblocks -c src/menubar/kawase.c -o $@
build/server-channel.o: src/menubar/server-channel.c; $(C99S) -fno-vectorize -fblocks -c src/menubar/server-channel.c -o $@
build/server-sky.o: src/menubar/server-sky.c; $(C99S) -fno-vectorize -fblocks -c src/menubar/server-sky.c -o $@
build/server-popup.o: src/menubar/server-popup.c; $(C99S) -fno-vectorize -fblocks -c src/menubar/server-popup.c -o $@
build/server-style.o: src/menubar/server-style.c; $(C99S) -fno-vectorize -fblocks -c src/menubar/server-style.c -o $@

HOST_OBJS := build/bundle.o build/cache-publish.o build/config-host.o build/diag.o build/dock-call-host.o build/icon-theme.o \
	build/menubar-items-host.o build/mkd-style.o build/process-host.o build/report.o build/runtime-ctl.o \
	build/status-owners.o build/theme-host.o build/theme-switch.o build/util-host.o
$(HOST_OBJS): | build
build/bundle.o: src/bundle.c; $(HOST_C99) -c src/bundle.c -o $@
build/cache-publish.o: src/cache-publish.c; $(HOST_C99) -c src/cache-publish.c -o $@
build/config-host.o: src/config.c; $(HOST_C99) -c src/config.c -o $@
build/diag.o: src/diag.c; $(HOST_C99) -c src/diag.c -o $@
build/dock-call-host.o: src/dock/call.c; $(HOST_C99) -c src/dock/call.c -o $@
build/icon-theme.o: src/icon-theme.c; $(HOST_C99) -c src/icon-theme.c -o $@
build/menubar-items-host.o: src/menubar/menubar-items.c; $(HOST_C99) -c src/menubar/menubar-items.c -o $@
build/mkd-style.o: src/mkd-style.c; $(HOST_C99) -c src/mkd-style.c -o $@
build/process-host.o: src/panel/process.c; $(HOST_C99) -c src/panel/process.c -o $@
build/report.o: src/report.c; $(HOST_C99) -c src/report.c -o $@
build/runtime-ctl.o: src/runtime-ctl.c; $(HOST_C99) -c src/runtime-ctl.c -o $@
build/status-owners.o: src/status-owners.c; $(HOST_C99) -c src/status-owners.c -o $@
build/theme-host.o: src/theme.c; $(HOST_C99) -c src/theme.c -o $@
build/theme-switch.o: src/theme-switch.c; $(HOST_C99) -c src/theme-switch.c -o $@
build/util-host.o: src/util.c; $(HOST_C99) -c src/util.c -o $@

# Special flag / multi-arch / assembly objects
build/dock-frame.o: src/dock/frame.c | build; $(C99) -fno-vectorize -fvisibility=hidden -c src/dock/frame.c -o $@
build/raster-cache.o: src/raster-cache.c | build; $(C99S) -fno-vectorize -fvisibility=hidden -c src/raster-cache.c -o $@
build/dock-retire.o: src/dock/retire.c | build; $(C99) -fexceptions -fblocks -c src/dock/retire.c -o $@
build/dock-background.o: src/dock/background.c | build; $(C99) -fno-vectorize -fexceptions -c src/dock/background.c -o $@
build/finder-preview.o: src/finder/preview.c | build; $(C99) -fno-vectorize -fexceptions -c src/finder/preview.c -o $@
build/status-model.o: src/menubar/status-model.c | build; $(C99S) -fexceptions -c src/menubar/status-model.c -o $@
build/popup-session.o: src/menubar/popup-session.c | build; $(C99S) -fexceptions -c src/menubar/popup-session.c -o $@
build/tiling-reserve.o: src/overview/tiling-reserve.c | build; $(C99S) -fno-vectorize -c src/overview/tiling-reserve.c -o $@
build/kde-core.o: src/kde-core.c | build; $(CC) -arch arm64 -arch arm64e -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c src/kde-core.c -o $@
build/icon-bitmap.o: src/icon-bitmap.c | build; $(CC) -arch arm64 -arch arm64e -std=c99 -O2 -Wall -Wextra -c src/icon-bitmap.c -o $@
build/kde-svg.o: src/kde-svg.c | build; $(HOST_C99) $(RSVG_CFLAGS) -c src/kde-svg.c -o $@
build/bootstrap.o: src/inject/bootstrap.S | build; $(CC) -arch $(ARCH) -c src/inject/bootstrap.S -o $@
build/objc-try.o: src/objc-try.S | build; $(CC) -arch $(ARCH) -c src/objc-try.S -o $@
build/notification-padding.o: tests/notification-padding.S | build; $(CC) -arch $(ARCH) -c tests/notification-padding.S -o $@

# Runtime objects converted to C. dyld never unloads an image with Objective-C
# metadata, so these must stay free of it (optimization: per-app stale images).
OBJC_FREE := $(OBJC_C) $(C99_OBJS) $(SERVER_NOVEC_OBJS) \
	build/clock.o build/code-page.o build/dock-call.o build/dock-floor.o build/host-state.o \
	build/image-uuid.o build/menubar-items.o build/minimize-targets.o build/process.o \
	build/server-settings.o build/status-discovery.o build/task-port.o build/tray-layout.o \
	build/util.o build/window-query.o build/dock-frame.o build/raster-cache.o build/dock-retire.o \
	build/dock-background.o build/finder-preview.o build/tiling-reserve.o \
	build/dock-session.o build/native-overview.o build/owner-ctl.o build/panel-ready.o \
	build/status-launch.o build/status-transport.o build/status-windows.o build/window-events.o \
	build/status-model.o build/popup-session.o build/status.o build/status-test.o build/objc-try.o
test-objc-free: $(OBJC_FREE)
	luajit tests/objc-free.lua $(OBJC_FREE)
test-language-policy:
	luajit tests/language-policy.lua

# Live and performance checks
build/panel-installed-test: tests/panel-installed.c build/fade-channel.o | build
	$(C99S) tests/panel-installed.c build/fade-channel.o -framework ApplicationServices -o $@
build/panel-retirement-test: tests/panel-retirement.c | build
	$(HOST_C99) tests/panel-retirement.c -framework ApplicationServices -o $@
test-panel-integrated: build/panel-installed-test
	./build/panel-installed-test
test-panel-retirement: build/panel-retirement-test build/menubar-status
	./build/panel-retirement-test "$(CURDIR)"
test-panel-retirement-complete: build/panel-retirement-test build/menubar-status
	./build/panel-retirement-test "$(CURDIR)" --complete
test-live: build/panel-installed-test build/panel-retirement-test build/menubar-status
	pgrep -fl 'panel-items panel'
	mkd -v -p -s
	./build/panel-installed-test
	./build/panel-retirement-test "$(CURDIR)"
test-smoke: test-live
test-lifetimes-run: test-runtime-unload test-preview test-process-lifecycle
test-performance: production assets build/runtime-unload-test build/preview-test build/process-lifecycle-test build/process-lifecycle-fixture build/menubar-status-test build/menubar-status-test.dylib build/window-events-offscreen-test build/inject-smoke-target build/inject-smoke-runtime.dylib build/inject-smoke-loader
	luajit tests/time-budget.lua 1 test-lifetimes -- env MKD_UNLOAD_DELAY_MS=$(UNLOAD_DELAY) ./build/runtime-unload-test --batch-cf :: env MKD_UNLOAD_DELAY_MS=$(UNLOAD_DELAY) ./build/runtime-unload-test --batch-appkit-nonres :: env MKD_UNLOAD_DELAY_MS=$(UNLOAD_DELAY) ./build/runtime-unload-test --batch-appkit-res :: env MKD_PREVIEW_FIXTURES_DIR="$(CURDIR)/build/test-fixtures/preview" ./build/preview-test :: ./build/process-lifecycle-test
	luajit tests/time-budget.lua 0.200 "test-status-order-runtime test-window-events" -- ./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --order :: ./build/window-events-offscreen-test
	luajit tests/time-budget.lua 0.4 test-process-lifecycle -- ./build/process-lifecycle-test
	luajit tests/time-budget.lua 0.75 test-inject -- luajit tests/inject-smoke.lua
test-panel-performance:
	luajit tests/time-budget.lua 0.200 "panel start" -- mkd -p 1
	luajit tests/time-budget.lua 0.200 "panel stop" -- mkd -p 0

test-suite: \
	test-status-runtime-popups test-status-transport-app test-language-policy test-status-runtime-core \
	test-objc-free test-status-transport test-host-unit test-panel-ui \
	test-runtime-unload-appkit-nonres test-mkd-lifecycle test-runtime-unload-appkit-res test-standalone-binary \
	test-buttons-renderers test-root-task-port test-inject test-theme-pipeline \
	test-runtime-unload-cf test-kde-svg test-menubar-contracts \
	test-process-lifecycle test-dock-contracts test-panel-pure test-status-unit \
	test-native-abi-contracts test-preview test-popup test-window-events
