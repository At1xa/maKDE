# One build tree for every mkd component. Outputs go to build/.
.DEFAULT_GOAL := all
JOBS ?= 8
JOBS_FLAG_0 := -j$(JOBS)
MAKEFLAGS += $(JOBS_FLAG_$(MAKELEVEL))
AUTO_INSTALL ?= 1
test test-%: AUTO_INSTALL = 0
# Injected dylibs must be arm64e (boot-args -arm64e_preview_abi).
ARCH ?= arm64e
# Injected images are loaded by content hash and a loaded image stays mapped, so a rebuild of
# the same source must give the same bytes: clang's loop vectorizer orders some lanes
# differently from run to run, and the linked debug map names clang's temporary objects.
CACHE_LIBS := -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -lz
C99 := $(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra
C99S := $(C99) -Wdeclaration-after-statement
HOST_C99 := $(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement
OBJC := $(C99) -fobjc-arc
OBJCS := $(C99S) -fobjc-arc
build:
	@mkdir -p $@

CORE_HELPERS := build/mkd-root build/appicon-core build/foldericon-core build/dock-call build/mkd-inject build/mkd-reclaim build/mkd-windowserver build/window-buttons build/mkd-thumbnail
CORES := build/mkd $(CORE_HELPERS)
build/runtime-ctl.o build/runtime-ctl-test \
    build/mkd-windowserver build/windowserver-replace-test: src/digest.h

# Media thumbnails for files Quick Look cannot open, from FFmpeg's libraries
# (the host architecture: Homebrew builds them without arm64e).
build/mkd-thumbnail: src/thumbnail.c | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement src/thumbnail.c $$(pkg-config --cflags --libs libavformat libavcodec libavutil libswscale) -framework CoreFoundation -framework CoreGraphics -framework ImageIO -o $@
DYLIBS := build/overview-wallpaper.dylib build/dock-tile.dylib build/dock-background.dylib build/dock-services.dylib build/menubar.dylib build/finder-preview.dylib build/window-buttons.dylib

.PHONY: all production install cores dylibs test clean release

.PHONY: test-suite test-lifetimes-run
test: production assets build/mkd-install
	+luajit tests/time-budget.lua 10 "test-lifetimes test-panel-preview" -- $(MAKE) test-lifetimes-run AUTO_INSTALL=0
	$(MAKE) test-suite AUTO_INSTALL=0
PREFIX ?=
PANEL_RUNTIME = build/panel-session build/panel-items build/menubar-bar build/menubar-bar.dylib build/menubar-status build/menubar-status.dylib build/top-windows
EXPORTERS = build/panel-export build/tasks-export build/buttons-export build/aurorae-export build/icon-export build/icon-lookup build/svg-filter
# Installed artifacts only. Probes, benchmarks and test dylibs stay in build/.
PRODUCTION_ARTIFACTS = $(CORES) $(DYLIBS) $(PANEL_RUNTIME) $(EXPORTERS) build/mkd-dockd
production: cores dylibs $(PANEL_RUNTIME) $(EXPORTERS) build/mkd-dockd
.PHONY: manuals
manuals:
	@if command -v quire >/dev/null && test -d docs; then quire sync >/dev/null && quire man build/man; fi
all: production build/mkd-install
	@if test -f build/.install-prefix && test "$(AUTO_INSTALL)" != 0; then if command -v quire >/dev/null && test -d docs; then quire sync >/dev/null && quire man build/man; fi; build/mkd-install "$$(cat build/.install-prefix)"; fi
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
build/icon-cache.o: src/icon-cache.c src/icon-cache.h src/icon-bitmap.h src/asset-path.h src/digest.h src/image.h src/kde-core.h src/objc.h src/util.h | build
	$(C99S) -c src/icon-cache.c -o $@
build/appicon-core: src/appicon.c src/icon-cache.h src/icon-bitmap.h src/image.h src/util.h build/util.o build/icon-cache.o build/icon-bitmap.o build/kde-core.o | build
	$(C99S) src/appicon.c build/util.o build/icon-cache.o build/icon-bitmap.o build/kde-core.o $(CACHE_LIBS) -framework Accelerate -o $@
build/foldericon-core: src/foldericon.c src/icon-cache.h src/icon-bitmap.h src/util.h build/util.o build/icon-cache.o build/icon-bitmap.o build/kde-core.o | build
	$(C99S) src/foldericon.c build/util.o build/icon-cache.o build/icon-bitmap.o build/kde-core.o $(CACHE_LIBS) -framework Accelerate -o $@

# --- injected dylibs (native loads; LLDB for Finder launch-time loading) ---
build/menubar-bar build/menubar-status: src/menubar/menubar-ipc.h
build/menubar-status.dylib build/menubar-status-test.dylib build/menubar-status-test: src/panel/tray-grid.h build/tray-grid.o
build/menubar-bar-test build/panel-items: src/panel/applet-hover.h src/panel/icon-highlight.h
build/panel-items: src/panel/window-moves.h src/menubar/spaces.h src/menubar/skylight-build.h src/panel/window-events.h
build/panel-items: src/menubar/reveal-state.h
build/window-events-live-test: tests/window-events-live.c src/panel/window-events.h build/window-events.o build/objc-try.o
	$(C99S) -fblocks -fexceptions tests/window-events-live.c build/window-events.o build/objc-try.o -framework AppKit -framework ApplicationServices -lobjc -o $@
build/window-subscriptions-test: tests/window-subscriptions.c tests/helpers.h src/panel/window-events.c src/panel/window-events.h src/panel/status-notice.h src/panel/window-moves.h src/menubar/skylight-build.h | build
	$(C99S) -fblocks tests/window-subscriptions.c -framework ApplicationServices -framework CoreFoundation -o $@
.PHONY: test-window-events test-native-menu-frames test-window-subscriptions
test-window-subscriptions: build/window-subscriptions-test
	./build/window-subscriptions-test
test-suite: test-window-subscriptions
test-window-events: build/window-events-live-test test-window-subscriptions
	./build/window-events-live-test
test-native-menu-frames: test-window-events
build/dock-tile.dylib: src/dock/tile.c src/dock/dock-objc.h src/image.h src/dock/port.h src/objc.h src/objc-hook.h src/inject/unload.h src/inject/calls.h build/calls.o | build
	$(C99) -dynamiclib -Wl,-S src/dock/tile.c build/calls.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -o $@
build/import-page.o: src/dock/import-page.c src/dock/import-page.h src/menubar/code-page.h src/menubar/arm64-match.h
build/calls.o: src/inject/calls.c src/inject/calls.h
build/dock-retire.o: src/dock/retire.c src/dock/retire.h src/dock/dock-objc.h src/dock/minimize-target.h src/dock/import-page.h src/menubar/arm64-match.h src/inject/calls.h src/objc.h src/objc-hook.h | build
	$(C99) -fblocks -c src/dock/retire.c -o $@
build/dock-floor.o: src/dock/floor.c src/dock/floor.h src/menubar/code-page.h src/menubar/image-uuid.h src/objc.h | build
	$(C99S) -c src/dock/floor.c -o $@
build/background-layers-test: tests/background-layers.m build/dock-floor.o build/code-page.o build/image-uuid.o
	$(OBJC) tests/background-layers.m build/dock-floor.o build/code-page.o build/image-uuid.o -framework QuartzCore -framework Foundation -framework CoreGraphics -o $@
build/dock-frame.o: src/dock/frame.c src/dock/frame.h src/image.h
build/dock-background.o: src/dock/background.c src/dock/dock-objc.h src/dock/floor.h src/dock/frame.h src/dock/menubar-fade.h src/dock/minimize-target.h src/dock/port.h src/dock/retire.h src/dock/server-handoff.h src/inject/calls.h src/inject/unload.h src/objc.h src/objc-hook.h build/objc-try.o | build
	$(C99) -fno-vectorize -fexceptions -c src/dock/background.c -o $@.c.o
	ld -r -arch $(ARCH) $@.c.o build/objc-try.o -o $@
	rm -f $@.c.o
DOCK_BG_OBJS = build/dock-background.o build/dock-frame.o build/server-handoff.o build/dock-floor.o build/menubar-fade.o build/fade-channel.o build/import-page.o build/minimize-target.o build/code-page.o build/image-uuid.o build/dock-retire.o build/calls.o
build/dock-background.dylib: $(DOCK_BG_OBJS) | build
	$(CC) -arch $(ARCH) -dynamiclib -fno-vectorize -Wl,-S $(DOCK_BG_OBJS) $(CACHE_LIBS) -o $@
build/dock-floor-background-test: tests/dock-floor-background.c src/dock/background.c src/dock/dock-objc.h src/dock/floor.h src/dock/frame.h src/dock/menubar-fade.h src/dock/minimize-target.h src/dock/port.h src/dock/retire.h src/dock/server-handoff.h src/inject/calls.h src/inject/unload.h src/objc.h src/objc-hook.h build/dock-frame.o build/dock-floor.o build/code-page.o build/image-uuid.o build/calls.o build/objc-try.o | build
	$(C99) -fno-vectorize -fexceptions tests/dock-floor-background.c build/dock-frame.o build/dock-floor.o build/code-page.o build/image-uuid.o build/calls.o build/objc-try.o $(CACHE_LIBS) -framework Foundation -framework QuartzCore -o $@
test-dock-floor-background: build/assets/panel/pieces.tsv
test-suite: test-dock-floor-background test-background-layers
build/dock-retirement-probe.dylib: scripts/dock-retirement-probe.c scripts/probe-helpers.h src/objc.h | build
	$(C99) -dynamiclib scripts/dock-retirement-probe.c -framework CoreFoundation -framework CoreGraphics -lobjc -o $@
	codesign --force --sign - $@
build/dock-retirement-client: tests/dock-retirement-client.c tests/helpers.h | build
	$(C99S) tests/dock-retirement-client.c -framework AppKit -framework ApplicationServices -lobjc -o $@
build/dock-autohide-probe: scripts/dock-autohide-probe.c | build
	$(C99) scripts/dock-autohide-probe.c -o $@

.PHONY: test-dock-retirement-live
test-dock-retirement-live: build/dock-retirement-probe.dylib build/dock-retirement-client build/dock-reservation-probe build/dock-autohide-probe build/dock-call build/mkd-inject build/panel-items
	luajit tests/dock-retirement.lua

.PHONY: test-dock-minimize-live
test-dock-minimize-live: build/dock-retirement-client build/dock-call
	luajit tests/dock-minimize.lua
build/dock-services.dylib: src/dock/services.c src/dock/port.h src/inject/unload.h | build
	$(C99) -dynamiclib -Wl,-S src/dock/services.c -framework CoreFoundation -lobjc -o $@
build/dock-client-probe: scripts/dock-client-probe.c src/dock/protocol.h src/dock/native-state.h build/dock-protocol.o build/dock-native-state.o src/menubar/skylight-build.h | build
	$(C99S) -Wno-deprecated-declarations scripts/dock-client-probe.c build/dock-protocol.o build/dock-native-state.o -framework AppKit -lobjc -o $@
build/dock-label-redirect.dylib: scripts/dock-label-redirect.c scripts/probe-helpers.h | build
	$(C99) -dynamiclib scripts/dock-label-redirect.c -o $@
build/compat-server.o: src/dock/compat-server.c src/dock/compat-server.h src/dock/protocol.h src/dock/native-state.h src/menubar/skylight-build.h | build
	$(C99S) -fblocks -c src/dock/compat-server.c -o $@
build/mkd-dockd: src/dock/compat-daemon.c src/dock/compat-server.h src/dock/protocol.h src/dock/native-state.h build/compat-server.o build/dock-protocol.o build/dock-native-state.o src/menubar/skylight-build.h | build
	$(C99S) -fblocks src/dock/compat-daemon.c build/compat-server.o build/dock-protocol.o build/dock-native-state.o -framework CoreFoundation -lbsm -o $@
build/dock-daemon-contract: tests/dock-daemon.c src/dock/protocol.h src/dock/native-state.h build/dock-protocol.o build/dock-native-state.o src/menubar/skylight-build.h | build
	$(C99S) -Wno-deprecated-declarations tests/dock-daemon.c build/dock-protocol.o build/dock-native-state.o -framework Foundation -framework ApplicationServices -lobjc -o $@

.PHONY: test-dock-daemon
test-dock-daemon: build/mkd-dockd build/dock-daemon-contract build/dock-client-probe build/dock-label-redirect.dylib
	./build/dock-daemon-contract "$(CURDIR)/build/mkd-dockd" "$(CURDIR)/build/dock-client-probe" "$(CURDIR)/build/dock-label-redirect.dylib"
build/dock-badges.o: src/panel/dock-badges.c src/panel/dock-badges.h src/dock/compat-server.h src/objc.h src/objc-hook.h | build
build/dock-session.o: src/panel/dock-session.c src/panel/dock-session.h src/asset-path.h src/digest.h src/dock/call.h | build
build/minimize-targets.o: src/panel/minimize-targets.c src/panel/minimize-targets.h src/dock/minimize-target.h src/objc.h | build
DOCK_ITEMS_OBJS := build/dock-items.o build/dock-menu-icons.o build/dock-recent.o
build/dock-menu-test: tests/dock-menu.c $(DOCK_ITEMS_OBJS) build/app-menu.o build/task-port.o src/panel/dock-items.h src/panel/dock-options.h src/dock/app-menu.h src/panel/app-windows.h build/window-query.o build/util.o | build
	$(C99S) -Wl,-dead_strip tests/dock-menu.c $(DOCK_ITEMS_OBJS) build/app-menu.o build/task-port.o build/window-query.o build/util.o -framework AppKit -framework ApplicationServices -framework ImageIO -framework CoreServices -lobjc -o $@

.PHONY: test-dock-menu
test-dock-menu: build/dock-menu-test
	./build/dock-menu-test
test-suite: test-dock-menu
build/finder-preview.o: src/finder/preview.c src/finder/preview.h src/asset-path.h src/digest.h src/dock/port.h src/inject/unload.h src/image.h src/objc.h src/objc-hook.h build/objc-try.o | build
	$(C99) -fno-vectorize -fexceptions -c src/finder/preview.c -o $@.c.o
	ld -r -arch $(ARCH) $@.c.o build/objc-try.o -o $@
	rm -f $@.c.o
build/finder-preview.dylib: build/finder-preview.o | build
	$(CC) -arch $(ARCH) -dynamiclib -fno-vectorize -Wl,-S build/finder-preview.o $(CACHE_LIBS) -framework QuickLook -framework CoreServices -o $@
build/folder-watch-test: tests/folder-watch.c tests/helpers.h src/finder/preview.h build/finder-preview.o | build
	$(C99S) tests/folder-watch.c build/finder-preview.o $(CACHE_LIBS) -framework Foundation -framework QuickLook -framework CoreServices -o $@
build/runtime-unload-test: tests/runtime-unload.c | build
	$(C99S) tests/runtime-unload.c -framework AppKit -lobjc -o $@

.PHONY: test-runtime-unload
UNLOAD_TESTS := test-unload-bar test-unload-status test-unload-buttons test-unload-preview test-unload-services test-unload-tile test-unload-background
LIFETIME_REST := test-server-unload test-folder-watch test-preview test-status-launch test-panel-process
LIFETIME_TESTS := test-runtime-unload $(LIFETIME_REST)
test-lifetimes-run: test-runtime-unload
	+$(MAKE) $(LIFETIME_REST) test-panel-preview AUTO_INSTALL=0
test-runtime-unload: build/runtime-unload-test build/menubar-bar.dylib build/menubar-status.dylib build/window-buttons.dylib build/finder-preview.dylib build/dock-services.dylib build/dock-tile.dylib build/dock-background.dylib build/assets/buttons/close_active@2x.png
	+luajit tests/time-budget.lua 5 test-runtime-unload -- $(MAKE) $(UNLOAD_TESTS) AUTO_INSTALL=0

.PHONY: $(UNLOAD_TESTS)
test-unload-bar: build/runtime-unload-test build/menubar-bar.dylib
	MKD_PANEL_CHANNEL=unload-bar ./build/runtime-unload-test build/menubar-bar.dylib mkd_menubar_bar_call restore tests/bar-unload
test-unload-status: build/runtime-unload-test build/menubar-status.dylib
	MKD_PANEL_CHANNEL=unload-status ./build/runtime-unload-test build/menubar-status.dylib mkd_menubar_status_call restore tests/status-unload
test-unload-buttons: test-unload-buttons-restore test-unload-buttons-release
test-unload-buttons-restore: build/runtime-unload-test build/window-buttons.dylib build/assets/buttons/close_active@2x.png
	./build/runtime-unload-test build/window-buttons.dylib mkd_buttons_call restore build/assets/buttons
test-unload-buttons-release: build/runtime-unload-test build/window-buttons.dylib build/assets/buttons/close_active@2x.png
	./build/runtime-unload-test build/window-buttons.dylib mkd_buttons_call release build/assets/buttons

.PHONY: test-resident-unload
build/unload-fence-test: tests/unload-fence.c src/inject/unload.h | build
	$(C99) $< -framework CoreFoundation -o $@
test-resident-unload: build/unload-fence-test build/runtime-unload-test build/menubar-bar.dylib build/menubar-status.dylib $(DYLIBS)
	./build/unload-fence-test
	+MKD_TEST_RESIDENT=1 $(MAKE) $(UNLOAD_TESTS) AUTO_INSTALL=0
test-suite: test-resident-unload
test-unload-preview: test-unload-preview-restore test-unload-preview-release
test-unload-preview-restore: build/runtime-unload-test build/finder-preview.dylib
	./build/runtime-unload-test build/finder-preview.dylib port restore "$(CURDIR)"
test-unload-preview-release: build/runtime-unload-test build/finder-preview.dylib
	./build/runtime-unload-test build/finder-preview.dylib port release "$(CURDIR)"
test-unload-services: build/runtime-unload-test build/dock-services.dylib
	./build/runtime-unload-test build/dock-services.dylib idle release
test-unload-tile: build/runtime-unload-test build/dock-tile.dylib
	./build/runtime-unload-test build/dock-tile.dylib idle release
test-unload-background: build/runtime-unload-test build/dock-background.dylib
	./build/runtime-unload-test build/dock-background.dylib idle release

.PHONY: test-lifetimes test-preview
LIFETIME_FIXTURES = build/runtime-unload-test build/window-buttons.dylib build/finder-preview.dylib build/dock-services.dylib build/dock-tile.dylib build/dock-background.dylib build/server-unload-test build/menubar.dylib build/folder-watch-test build/preview-test build/status-launch-test build/exit-wait-test build/panel-process-test build/panel-session build/panel-process-fixture
test: $(LIFETIME_FIXTURES) build/panel-preview-test
test-lifetimes: $(LIFETIME_FIXTURES) assets
	+luajit tests/time-budget.lua 10 test-lifetimes -- $(MAKE) $(LIFETIME_TESTS) AUTO_INSTALL=0
test-preview: build/assets/icons/places/folder/256.png
build/buttons-contract.o: src/buttons/contract.c src/buttons/contract.h src/buttons/metrics.h | build
	$(C99) -c src/buttons/contract.c -o $@
build/window-buttons.dylib: src/buttons/runtime.c build/buttons-contract.o src/buttons/contract.h src/buttons/metrics.h src/dock/port.h src/image.h src/objc.h src/objc-hook.h src/inject/unload.h | build
	$(C99) -dynamiclib -Wl,-S src/buttons/runtime.c build/buttons-contract.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -o $@
build/buttons-contract-test: tests/buttons-contract.c build/buttons-contract.o src/buttons/contract.h src/buttons/metrics.h | build
	$(C99S) tests/buttons-contract.c build/buttons-contract.o -framework AppKit -lobjc -o $@
build/buttons-restore-probe: scripts/buttons-restore-probe.c scripts/probe-helpers.h | build
	$(C99S) scripts/buttons-restore-probe.c -framework AppKit -framework QuartzCore -lobjc -o $@

.PHONY: probe-buttons-restore
probe-buttons-restore: build/buttons-restore-probe build/window-buttons.dylib build/assets/buttons/close_active@2x.png
	@mkdir -p build/probe
	./build/buttons-restore-probe "$(CURDIR)/build/window-buttons.dylib" "$(CURDIR)/build/assets/buttons" > build/probe/buttons-restore.txt

SERVER_OBJECTS := build/image-uuid.o build/code-page.o build/kawase.o build/server-channel.o build/calls.o build/server-sky.o build/server-style.o build/dock-frame.o
build/kawase.o: src/menubar/kawase.c src/menubar/code-page.h src/menubar/kawase.h src/menubar/noise.h src/menubar/server-channel.h src/menubar/server-sky.h src/menubar/server-style.h src/menubar/arm64-match.h src/objc.h src/inject/calls.h src/inject/unload.h | build
	$(C99S) -g -fno-vectorize -fblocks -c src/menubar/kawase.c -o $@
build/server-channel.o: src/menubar/server-channel.c src/menubar/server-channel.h src/inject/calls.h src/inject/unload.h | build
	$(C99S) -fno-vectorize -fblocks -c src/menubar/server-channel.c -o $@
build/server-sky.o: src/menubar/server-sky.c src/menubar/server-sky.h src/menubar/reveal-state.h src/menubar/arm64-match.h src/menubar/code-page.h src/menubar/skylight-build.h | build
	$(C99S) -fno-vectorize -fblocks -c src/menubar/server-sky.c -o $@
build/server-style.o: src/menubar/server-style.c src/menubar/server-style.h src/menubar/server-sky.h src/menubar/arm64-match.h src/menubar/code-page.h src/dock/frame.h src/inject/calls.h src/objc.h | build
	$(C99S) -fno-vectorize -fblocks -c src/menubar/server-style.c -o $@
build/menubar-style-test: tests/menubar-style.c src/menubar/server-style.h src/menubar/server-sky.h src/menubar/code-page.h src/objc.h build/server-style.o build/server-sky.o build/code-page.o build/calls.o build/dock-frame.o | build
	$(C99S) -fblocks tests/menubar-style.c build/server-style.o build/server-sky.o build/code-page.o build/calls.o build/dock-frame.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -framework QuartzCore -framework Foundation -lobjc -F/System/Library/PrivateFrameworks -framework SkyLight -o $@
test-suite: test-menubar-style
build/menu-status-code-test: tests/menu-status-code.c src/menubar/server-sky.h build/server-sky.o build/code-page.o
	$(C99) tests/menu-status-code.c build/server-sky.o build/code-page.o -o $@
build/menubar.dylib: $(SERVER_OBJECTS) | build
	$(CC) -arch $(ARCH) -dynamiclib -Wl,-S $(SERVER_OBJECTS) -framework CoreFoundation -framework CoreGraphics -framework ImageIO -framework IOSurface -Wl,-exported_symbol,_menubar_run -Wl,-exported_symbol,_mkd_menubar_rearm -framework Metal -framework Foundation -o $@

# Status item models.
STATUS_MODELS := build/status-lifecycle.o build/status-model.o build/status-ax.o
build/status-model.o: src/menubar/status-model.c src/menubar/status-model.h src/menubar/image-uuid.h src/objc.h src/objc-hook.h | build
	$(C99S) -fexceptions -c src/menubar/status-model.c -o $@

# Front end, root commands after one password, and peak RSS for the run summary.
MKD_OBJS := build/theme-host.o build/config-host.o build/bundle.o build/diag.o build/mkd-style.o build/report.o build/runtime-ctl.o build/dock-call-host.o build/status-owners.o build/theme-switch.o build/kde-core.o build/cache-publish.o build/util-host.o build/process-host.o
MKD_DEPS := src/mkd.c src/asset-path.h src/bundle.h src/config.h src/diag.h src/digest.h src/dock/call.h src/mkd-style.h src/report.h src/runtime-ctl.h src/status-owners.h src/theme.h src/theme-switch.h src/util.h src/menubar/skylight-build.h src/panel/process.h $(MKD_OBJS)
MKD_LIBS := -framework ApplicationServices -framework CoreFoundation -framework CoreGraphics -lz -lcompression -lcurl
build/util-host.o: src/util.c src/util.h | build
	$(HOST_C99) -c src/util.c -o $@
build/config-host.o: src/config.c src/config.h src/util.h | build
	$(HOST_C99) -c src/config.c -o $@
build/config.o: src/config.c src/config.h src/util.h | build
	$(C99S) -c src/config.c -o $@
build/theme-host.o: src/theme.c src/theme.h src/asset-path.h src/config.h src/kde-core.h src/util.h | build
	$(HOST_C99) -c src/theme.c -o $@
build/process-host.o: src/panel/process.c src/panel/process.h src/panel/exit-wait.h src/util.h | build
	$(HOST_C99) -c src/panel/process.c -o $@
build/process.o: src/panel/process.c src/panel/process.h src/panel/exit-wait.h src/util.h | build
	$(C99S) -c src/panel/process.c -o $@
build/bootstrap.o: src/inject/bootstrap.S | build
	$(CC) -arch $(ARCH) -c src/inject/bootstrap.S -o $@
build/bundle.o: src/bundle.c src/bundle.h src/digest.h src/util.h | build
	$(HOST_C99) -c src/bundle.c -o $@
build/diag.o: src/diag.c src/diag.h src/menubar/image-uuid.h src/menubar/skylight-build.h src/util.h | build
	$(HOST_C99) -c src/diag.c -o $@
build/mkd-style.o: src/mkd-style.c src/mkd-style.h src/asset-path.h src/config.h src/kde-core.h src/util.h | build
	$(HOST_C99) -c src/mkd-style.c -o $@
build/report.o: src/report.c src/report.h src/util.h | build
	$(HOST_C99) -c src/report.c -o $@
build/runtime-ctl.o: src/runtime-ctl.c src/runtime-ctl.h src/dock/call.h src/digest.h src/util.h | build
	$(HOST_C99) -c src/runtime-ctl.c -o $@
build/dock-call-host.o: src/dock/call.c src/dock/call.h | build
	$(HOST_C99) -c src/dock/call.c -o $@
build/status-owners.o: src/status-owners.c src/status-owners.h src/util.h | build
	$(HOST_C99) -c src/status-owners.c -o $@
build/theme-switch.o: src/theme-switch.c src/theme-switch.h src/theme.h src/asset-path.h src/cache-publish.h src/config.h src/kde-core.h src/panel/process.h src/util.h | build
	$(HOST_C99) -c src/theme-switch.c -o $@
build/mkd-runtime: tests/runtime-ctl-main.c src/runtime-ctl.h build/runtime-ctl.o build/dock-call-host.o build/util-host.o src/util.h | build
	$(HOST_C99) tests/runtime-ctl-main.c build/runtime-ctl.o build/dock-call-host.o build/util-host.o -framework CoreFoundation -o $@
build/mkd: $(MKD_DEPS) build/mkd.bundle | build
	$(HOST_C99) src/mkd.c $(MKD_OBJS) -Wl,-sectcreate,__DATA,__mkdbundle,build/mkd.bundle $(MKD_LIBS) -o $@
	codesign --force --sign - $@
build/mkd-cli-test: tests/mkd-cli.c $(MKD_DEPS) | build
	$(HOST_C99) tests/mkd-cli.c $(MKD_OBJS) $(MKD_LIBS) -o $@
build/mkd-lifecycle-test: tests/mkd-lifecycle.c $(MKD_DEPS) | build
	$(HOST_C99) tests/mkd-lifecycle.c $(MKD_OBJS) $(MKD_LIBS) -o $@
build/mkd-elevation-test: tests/mkd-elevation.c $(MKD_DEPS) | build
	$(HOST_C99) tests/mkd-elevation.c $(MKD_OBJS) $(MKD_LIBS) -o $@
build/theme-test: tests/theme.c build/theme-host.o build/config-host.o src/theme.h src/config.h src/asset-path.h build/util-host.o src/util.h build/kde-core.o | build
	$(HOST_C99) tests/theme.c build/theme-host.o build/config-host.o build/kde-core.o build/util-host.o -framework CoreServices -framework CoreFoundation -lz -o $@
.PHONY: test-cli test-install test-standalone-binary
test-cli: build/mkd-cli-test build/mkd-lifecycle-test build/theme-test
	./build/mkd-cli-test
	./build/mkd-lifecycle-test
	./build/theme-test
build/mkd-install-test: tests/mkd-install.c src/install.c build/util-host.o src/util.h | build
	$(HOST_C99) tests/mkd-install.c build/util-host.o -o $@
test-install: build/mkd-install-test
	./build/mkd-install-test
build/standalone-binary-test: tests/standalone-binary.c tests/helpers.h build/util-host.o src/util.h | build
	$(HOST_C99) tests/standalone-binary.c build/util-host.o -o $@
test-standalone-binary: build/standalone-binary-test build/mkd
	./build/standalone-binary-test "$(CURDIR)/build/mkd"
build/asset-path-test: tests/asset-path.c tests/helpers.h src/asset-path.h build/util-host.o src/util.h | build
	$(HOST_C99) tests/asset-path.c build/util-host.o -o $@
build/theme-switch-c-test: tests/theme-switch-c.c tests/helpers.h src/theme-switch.c src/theme-switch.h src/theme.h src/asset-path.h src/cache-publish.h src/config.h build/config.o src/kde-core.h build/process.o src/panel/process.h src/panel/exit-wait.h build/util.o src/util.h build/kde-core.o build/cache-publish.o | build
	$(C99S) tests/theme-switch-c.c build/config.o build/util.o build/process.o build/kde-core.o build/cache-publish.o -framework CoreFoundation -lz -lcurl -o $@
.PHONY: test-theme-switch-c
test-theme-switch-c: build/theme-switch-c-test
	./build/theme-switch-c-test
test-suite: test-cli test-install test-standalone-binary test-asset-path test-theme-switch-c
build/mkd-root: src/root.c src/inject/task-port.h src/util.h build/util.o src/inject/entitlements.plist | build
	$(C99S) -Wl,-dead_strip src/root.c build/util.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/root-task-port-test: tests/root-task-port.c src/root.c src/inject/task-port.h src/util.h build/task-port.o build/util.o tests/inject-reclaim-probe.plist | build
	$(C99S) -Wl,-dead_strip tests/root-task-port.c build/task-port.o build/util.o -o $@
	codesign --force --sign - --entitlements tests/inject-reclaim-probe.plist $@
.PHONY: test-root-task-port
test-root-task-port: build/root-task-port-test build/mkd-root
	./build/root-task-port-test "$(CURDIR)/build/mkd-root"
test-suite: test-root-task-port
.PHONY: test-elevation
test-elevation: build/mkd-elevation-test
	./build/mkd-elevation-test
build/mkd-install: src/install.c build/util-host.o src/util.h | build
	$(HOST_C99) src/install.c build/util-host.o -o $@
build/mkd-windowserver: src/windowserver.c build/util-host.o src/util.h | build
	$(HOST_C99) src/windowserver.c build/util-host.o -o $@
build/report-test: tests/report.c src/report.c src/report.h tests/helpers.h build/util-host.o src/util.h | build
	$(HOST_C99) tests/report.c build/util-host.o -o $@
.PHONY: test-report test-diag
test-report: build/report-test
	./build/report-test
build/diag-test: tests/diag.c src/diag.h build/diag.o tests/helpers.h build/util-host.o src/util.h | build
	$(HOST_C99) tests/diag.c build/diag.o build/util-host.o -framework CoreFoundation -o $@
test-diag: build/diag-test
	./build/diag-test
test-suite: test-diag

# Talks to the Dock runtimes once they are loaded (no lldb).
build/dock-call.o: src/dock/call.c src/dock/call.h
build/dock-call: src/dock/call-main.c build/dock-call.o src/dock/call.h | build
	$(C99S) src/dock/call-main.c build/dock-call.o -framework CoreFoundation -o $@

# Read-only native reservation diagnostic, admitted only for the analyzed SkyLight UUID.
build/dock-reservation-probe: scripts/dock-reservation-probe.c scripts/probe-helpers.h src/objc.h | build
	$(C99S) scripts/dock-reservation-probe.c -framework AppKit -lobjc -o $@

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
THEME_ENV := PLASMA_DIR="$(PLASMA_DIR)" ICON_DIR="$(ICON_THEME)" COLOR_FILE="$(COLOR_FILE)" MKD_VENDOR_DIR="$(VENDOR_DIR)"
THEME_KEY := $(PLASMA_DIR) $(ICON_THEME) $(COLOR_FILE) $(DECORATION)
# KSvg falls back to Breeze for artwork a theme does not ship (Breeze Light and Dark
# carry only colours), and recolours stylesheets with the theme's colours, or the
# selected colour scheme for a theme without them.
FALLBACK_DIR := $(VENDOR_DIR)/libplasma/src/desktoptheme/breeze
theme_svg = $(firstword $(wildcard $(PLASMA_DIR)/$(1)) $(FALLBACK_DIR)/$(1))
THEME_COLORS := $(firstword $(wildcard $(PLASMA_DIR)/colors $(COLOR_FILE)))
$(shell mkdir -p build; [ "$$(cat build/theme.stamp 2>/dev/null)" = "$(THEME_KEY)" ] || echo "$(THEME_KEY)" >build/theme.stamp)
kde-sources:
	@$(VD_SH); for s in oxygen=https://invent.kde.org/plasma/oxygen.git@refs/tags/v6.8.4 oxygen-icons=https://invent.kde.org/frameworks/oxygen-icons.git@refs/tags/v6.32.0 libplasma=https://invent.kde.org/plasma/libplasma.git@refs/tags/v6.8.4; do dir="$$vd/$${s%%=*}"; spec=$${s#*=}; [ -d "$$dir" ] && continue; \
	  echo "Fetching $$dir"; mkdir -p "$$(dirname "$$dir")" && git init -q "$$dir" && git -C "$$dir" remote add origin "$${spec%@*}" && \
	  git -C "$$dir" fetch -q --depth 1 origin "$${spec##*@}" && git -C "$$dir" checkout -q FETCH_HEAD || { rm -rf "$$dir"; exit 1; }; done
ASSETS := build/assets/panel/pieces.tsv build/assets/panel/solid/pieces.tsv \
          build/assets/buttons/close_active@2x.png \
          build/assets/tray/colors build/assets/icons/places/folder/256.png build/assets/tasks/pieces.tsv
assets: $(ASSETS)
BUNDLE_ARTIFACTS = $(CORE_HELPERS) $(DYLIBS) $(PANEL_RUNTIME) $(EXPORTERS) build/mkd-dockd
build/mkd-pack: src/pack.c src/bundle.h src/digest.h build/util-host.o src/util.h | build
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
build/kde-core.o: src/kde-core.c src/kde-core.h src/asset-path.h src/util.h | build
	$(CC) -arch arm64 -arch arm64e -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c src/kde-core.c -o $@
build/kde-svg.o: src/kde-svg.c src/kde-svg.h src/kde-core.h src/util.h | build
	$(HOST_C99) $$(pkg-config --cflags librsvg-2.0 cairo) -c src/kde-svg.c -o $@
build/panel-export: src/dock/export.c src/kde-svg.h src/kde-core.h src/util.h build/util-host.o build/kde-svg.o build/kde-core.o | build
	$(HOST_C99) $$(pkg-config --cflags librsvg-2.0 cairo) src/dock/export.c build/util-host.o build/kde-svg.o build/kde-core.o $$(pkg-config --libs librsvg-2.0 cairo) -lz -o $@
build/assets/panel/pieces.tsv: build/panel-export build/theme.stamp | kde-sources
	$(TS_SH); svg="$$pd/widgets/panel-background.svg"; [ -f "$$svg" ] || svg="$$fb/widgets/panel-background.svg"; ./build/panel-export "$$svg" build/assets/panel $${colors:+"$$colors"}
	$(TS_SH); rc="$$pd/plasmarc"; [ -f "$$rc" ] || rc="$$fb/plasmarc"; cp "$$rc" build/assets/panel/plasmarc
# The opaque panel pixels Plasma cross-fades in as panelOpacity rises (Panel.qml:166-180):
# solid/widgets/panel-background.svg is the same frame without the themed 70% body opacity, and
# keeps the theme's solid/ override convention inside the panel assets directory.
build/assets/panel/solid/pieces.tsv: build/panel-export build/theme.stamp | kde-sources
	$(TS_SH); svg="$$pd/solid/widgets/panel-background.svg"; [ -f "$$svg" ] || svg="$$fb/solid/widgets/panel-background.svg"; ./build/panel-export "$$svg" build/assets/panel/solid $${colors:+"$$colors"}

build/buttons-export: src/buttons/export.c src/buttons/metrics.h src/image.h src/kde-core.h src/util.h build/util.o build/kde-core.o | build
	$(C99S) src/buttons/export.c build/util.o build/kde-core.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lz -o $@
build/assets/buttons/close_active@2x.png: build/buttons-export build/aurorae-export build/theme.stamp
	$(TS_SH); if [ -n "$(DECORATION)" ]; then ./build/aurorae-export "$(DECORATION)" build/assets/buttons $${colors:+"$$colors"}; elif [ "$(COLOR_SCHEME)" = Oxygen ]; then ./build/buttons-export build/assets/buttons; else ./build/buttons-export build/assets/buttons $${colors:+"$$colors"}; fi
build/aurorae-export: src/buttons/aurorae-export.c src/buttons/metrics.h src/kde-svg.h src/kde-core.h src/util.h build/util-host.o build/kde-svg.o build/kde-core.o | build
	$(HOST_C99) $$(pkg-config --cflags librsvg-2.0 cairo) src/buttons/aurorae-export.c build/util-host.o build/kde-svg.o build/kde-core.o $$(pkg-config --libs librsvg-2.0 cairo) -lz -o $@
.PHONY: test-aurorae-export
test-aurorae-export: build/aurorae-export
	luajit tests/aurorae-export.lua build/aurorae-export
test-suite: test-aurorae-export
build/icon-theme.o: src/icon-theme.c src/icon-theme.h src/kde-core.h src/util.h | build
	$(HOST_C99) -c src/icon-theme.c -o $@
build/icon-export: src/icon-export.c src/icon-theme.h src/kde-svg.h src/kde-core.h src/image.h src/asset-path.h src/util.h build/util-host.o build/icon-theme.o build/kde-svg.o build/kde-core.o | build
	$(HOST_C99) $$(pkg-config --cflags librsvg-2.0 cairo) src/icon-export.c build/util-host.o build/icon-theme.o build/kde-svg.o build/kde-core.o $$(pkg-config --libs librsvg-2.0 cairo) -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lz -o $@
build/kde-svg-test: tests/kde-svg.c src/kde-svg.h src/kde-core.h src/util.h build/util-host.o build/kde-svg.o build/kde-core.o | build
	$(HOST_C99) $$(pkg-config --cflags librsvg-2.0 cairo) tests/kde-svg.c build/util-host.o build/kde-svg.o build/kde-core.o $$(pkg-config --libs librsvg-2.0 cairo) -lz -o $@
.PHONY: test-kde-svg
test-kde-svg: build/kde-svg-test
	./build/kde-svg-test
test-suite: test-kde-svg
build/icon-lookup: src/icon-lookup.c src/icon-theme.h src/util.h build/util-host.o build/icon-theme.o build/kde-core.o | build
	$(HOST_C99) src/icon-lookup.c build/util-host.o build/icon-theme.o build/kde-core.o -lz -o $@
build/svg-filter: src/svg-filter.c src/kde-core.h src/util.h build/util-host.o build/kde-core.o | build
	$(HOST_C99) src/svg-filter.c build/util-host.o build/kde-core.o -lz -o $@
build/assets/tray/colors: build/icon-export build/theme.stamp | kde-sources
	$(TS_SH); PLASMA_DIR="$$pd" ICON_DIR="$$it" COLOR_FILE="$$cf" MKD_VENDOR_DIR="$$vd" ./build/icon-export tray --plasma "$$pd" --fallback-plasma "$$fb" --icons "$$it" $${colors:+--colors "$$colors"} --out build/assets/tray
build/assets/icons/places/folder/256.png: build/icon-export build/theme.stamp | kde-sources
	$(TS_SH); PLASMA_DIR="$$pd" ICON_DIR="$$it" COLOR_FILE="$$cf" MKD_VENDOR_DIR="$$vd" ./build/icon-export icons --icons "$$it" --plasma "$$pd" $${colors:+--colors "$$colors"} --out build/assets/icons places/folder places/start-here-kde places/user-trash places/user-trash-full

# --- tests (no privileged writes) ---
build/surface.o: src/menubar/surface.c src/objc.h src/objc-hook.h src/dock/frame.h src/dock/frame-piece.h src/menubar/image-uuid.h src/menubar/surface.h src/menubar/panel-geometry.h src/menubar/spaces.h
build/spaces.o: src/menubar/spaces.c src/objc.h src/menubar/spaces.h src/menubar/skylight-build.h src/panel/window-query.h src/panel/window-spaces.h
build/menubar-ipc.o: src/menubar/menubar-ipc.c src/objc.h src/menubar/menubar-ipc.h src/menubar/remote.h
MENU_PANEL_OBJECTS = build/dock-frame.o build/surface.o build/spaces.o build/popup.o build/popup-hold.o build/popup-place.o build/popup-session.o build/native-events.o build/menubar-ipc.o build/clock.o build/icon-highlight.o build/image-uuid.o
build/menu-panel.o: $(MENU_PANEL_OBJECTS) Makefile
	ld -arch $(ARCH) -r -keep_private_externs $(MENU_PANEL_OBJECTS) -o $@
build/panel-background-test: tests/panel-background.c src/panel/window-query.h src/menubar/panel-background.c src/menubar/panel-background.h src/menubar/noise.h src/menubar/panel-geometry.h src/menubar/surface.h src/menubar/spaces.h build/menu-panel.o build/window-query.o
	$(C99) -fblocks -fexceptions tests/panel-background.c build/menu-panel.o build/window-query.o $(CACHE_LIBS) -framework AppKit -framework QuartzCore -o $@

# Fast checks: no foreground app, safe to run while working.
build/native-titles-test: tests/native-titles.m src/menubar/native-titles.h build/native-titles.o build/image-uuid.o | build
	$(OBJC) tests/native-titles.m build/native-titles.o build/image-uuid.o -framework AppKit -o $@

.PHONY: test-status-tracking
test-status-tracking: build/menubar-status-test build/menubar-status-test.dylib
	MKD_PANEL_CHANNEL=test ./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --tracking-only
test-suite: test-status-tracking
test-suite: production build/mkd-install build/mkd build/panel-background-test build/assets/panel/pieces.tsv build/assets/panel/solid/pieces.tsv
	./build/panel-background-test

# Live checks: menus are serial; the unrelated signed injection child runs alongside them.
.PHONY: test-live test-live-menus test-live-inject
LIVE_FIXTURES = build/mkd-inject build/menubar-bar.dylib build/menubar-bar build/menubar-bar-test build/menubar-status.dylib build/menubar-status build/menubar-status-test build/menubar-status-test.dylib build/menubar-events-test build/inject-smoke-target build/inject-smoke-runtime.dylib build/inject-smoke-loader build/dock-call build/dock-background.dylib build/menubar.dylib
test-live: $(LIVE_FIXTURES)
	pgrep -fl 'panel-items panel'
	+luajit tests/time-budget.lua 20 test-live -- $(MAKE) test-live-inject test-live-menus AUTO_INSTALL=0
test-live-menus: build/menubar-status-test build/menubar-status-test.dylib build/menubar-events-test build/menubar-bar-test build/menubar-bar.dylib
	$(MAKE) test-status-drawing AUTO_INSTALL=0
	./build/menubar-events-test
	./build/menubar-bar-test "$(CURDIR)/build/menubar-bar.dylib"
test-live-inject: build/inject-smoke-target build/inject-smoke-runtime.dylib build/inject-smoke-loader build/mkd-inject build/mkd-runtime build/dock-call build/dock-background.dylib build/menubar.dylib
	luajit tests/inject-smoke.lua
build/inject-smoke-target: tests/inject-smoke-target.c tests/inject-smoke-target.plist
	$(C99) $< -framework CoreFoundation -o $@
	codesign --force --sign - --entitlements tests/inject-smoke-target.plist $@
build/inject-smoke-runtime.dylib: tests/inject-smoke-runtime.c
	$(C99) -dynamiclib tests/inject-smoke-runtime.c -o $@
	codesign --force --sign - $@
build/inject.o: src/inject/inject.c src/inject/api.h src/inject/task-port.h src/process.h src/util.h | build
	$(C99S) -fblocks -c src/inject/inject.c -o $@
build/inject-smoke-loader: tests/inject-smoke-loader.c build/inject.o build/bootstrap.o src/inject/api.h src/inject/entitlements.plist build/task-port.o build/util.o | build
	$(C99S) -Wl,-dead_strip -Isrc/inject tests/inject-smoke-loader.c build/inject.o build/bootstrap.o build/task-port.o build/util.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

# Live, with the installed panel on: Mission Control fade without native outputs.
.PHONY: test-panel-fade
build/panel-fade-test: tests/panel-fade.c | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wno-deprecated-declarations -fblocks tests/panel-fade.c -framework ApplicationServices -framework CoreServices -o $@
test-panel-fade: build/panel-fade-test
	pgrep -fl 'panel-items panel'
	./build/panel-fade-test "$(CURDIR)"

# Live, with the installed panel on: Apple's menu bar produces no window.
.PHONY: test-panel-retirement
build/panel-retirement-test: tests/panel-retirement.c | build
	$(CC) -std=c99 -O2 -Wall -Wextra tests/panel-retirement.c -framework ApplicationServices -o $@
test-panel-retirement: build/panel-retirement-test build/menubar-status
	./build/panel-retirement-test "$(CURDIR)"

.PHONY: test-panel-retirement-complete
test-panel-retirement-complete: build/panel-retirement-test build/menubar-status
	./build/panel-retirement-test "$(CURDIR)" --complete
clean:
	rm -rf build

# arm64e enables Apple's authenticated thread-state setters and pthread pointers.
build/task-port.o: src/inject/task-port.c src/inject/task-port.h src/digest.h
build/mkd-inject: src/inject/cli.c build/inject.o build/bootstrap.o src/inject/api.h build/task-port.o build/util.o src/inject/entitlements.plist | build
	$(C99S) -Wl,-dead_strip src/inject/cli.c build/inject.o build/bootstrap.o build/task-port.o build/util.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/mkd-reclaim: src/inject/reclaim-main.c build/inject.o build/bootstrap.o src/inject/api.h build/task-port.o build/util.o src/inject/entitlements.plist | build
	$(C99S) -Wl,-dead_strip src/inject/reclaim-main.c build/inject.o build/bootstrap.o build/task-port.o build/util.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/mkd-inject build/window-buttons build/style-cache-test build/menubar-bar build/menubar-status: build/inject.o build/task-port.o build/mkd-reclaim
build/util.o: src/util.c src/util.h | build
	$(C99S) -c src/util.c -o $@
build/window-buttons: src/buttons/controller.c build/inject.o build/bootstrap.o src/inject/api.h src/inject/entitlements.plist build/owner-ctl.o src/menubar/owner-ctl.h build/cache-publish.o build/config.o build/util.o src/panel/ready.h build/panel-ready.o | build
	$(C99S) -fblocks -Wl,-dead_strip src/buttons/controller.c build/inject.o build/bootstrap.o build/task-port.o build/owner-ctl.o build/cache-publish.o build/config.o build/util.o build/panel-ready.o -framework CoreFoundation -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/preview-test: tests/preview.c src/finder/preview.c src/finder/preview.h src/asset-path.h src/digest.h src/dock/port.h src/inject/unload.h src/image.h src/objc.h src/objc-hook.h build/objc-try.o | build build/mkd-thumbnail
	$(C99) -fexceptions tests/preview.c build/objc-try.o $(CACHE_LIBS) -framework Foundation -framework QuickLook -framework CoreServices -o $@

# System applets and expander the panel draws from state (src/panel/tray-applets.c).
TRAY_APPLETS := build/tray-applets.o build/tray-art.o
TRAY_APPLET_LIBS := -framework Carbon -framework CoreAudio -framework CoreText -framework CoreWLAN -framework Foundation -framework ImageIO -framework IOBluetooth -framework IOKit -framework QuartzCore -lobjc
PANEL_TRAY := $(TRAY_APPLETS) build/status-launch.o build/tray-grid.o build/tray-layout.o build/tray-accessibility.o build/update-schedule.o build/window-events.o
PANEL_TRAY += build/space-state.o build/dock-call.o build/dock-badges.o build/dock-session.o build/minimize-targets.o build/native-overview.o build/ax-menu-view.o build/remote-view.o build/fade-sources.o build/source-layout.o build/menu-query.o
PANEL_TRAY += build/notification-owner.o build/status-discovery.o build/compat-server.o build/dock-protocol.o build/dock-native-state.o
build/space-state.o: src/panel/space-state.c src/panel/space-state.h src/panel/docking.h src/panel/space-fronts.h src/panel/space-reveal.h src/panel/reveal-events.h src/panel/window-query.h src/menubar/spaces.h src/menubar/skylight-build.h src/objc.h
build/panel-items: src/panel/space-state.h
build/panel-items: src/panel/ax-menu-view.h src/panel/menu-query.h
build/panel-items: src/panel/docking.h src/panel/dock-session.h
build/window-events.o: src/panel/window-events.c src/panel/window-events.h src/panel/status-notice.h src/panel/window-moves.h src/menubar/skylight-build.h
build/update-schedule.o: src/panel/update-schedule.c src/panel/update-schedule.h
build/window-query.o: src/panel/window-query.c src/panel/window-query.h src/menubar/skylight-build.h
build/status-ax.o: src/menubar/status-ax.c src/objc.h src/menubar/status-ax.h
build/tray-accessibility.o: src/panel/tray-accessibility.c src/panel/tray-accessibility.h
build/status-accessibility-runtime-test: tests/status-accessibility-runtime.m build/status-transport.o build/tray-accessibility.o
	$(OBJC) tests/status-accessibility-runtime.m build/status-transport.o build/tray-accessibility.o -framework AppKit -framework IOSurface -lbsm -o $@

.PHONY: test-status-accessibility-runtime
test-status-accessibility-runtime: build/status-accessibility-runtime-test build/menubar-status-test.dylib
	./build/status-accessibility-runtime-test "$(CURDIR)/build/menubar-status-test.dylib"
build/tray-grid.o: src/panel/tray-grid.c src/panel/tray-grid.h
build/tray-layout.o: src/panel/tray-layout.c src/panel/tray-layout.h src/panel/tray-grid.h src/menubar/status-order.h
build/tray-grid-test: tests/tray-grid.c build/tray-grid.o
	$(C99) tests/tray-grid.c build/tray-grid.o -o $@

# Separate, configurable surface; opt-in preview until geometry/status parity is verified.
build/native-overview.o: src/menubar/native-overview.c src/menubar/native-overview.h src/objc.h
build/native-overview-test: tests/native-overview.c src/menubar/native-overview.c src/menubar/native-overview.h src/objc.h src/objc-hook.h | build
	$(C99S) -fblocks tests/native-overview.c -framework ApplicationServices -framework Foundation -lobjc -o $@
test-suite: test-native-overview

MENU_PANEL_DEPS := src/menubar/popup-place.h src/menubar/popup-session.h src/menubar/remote.h src/panel/status-notice.h src/menubar/popup-anchor.h src/menubar/panel-geometry.h src/menubar/panel-background.h src/menubar/surface.h src/menubar/spaces.h src/menubar/skylight-build.h src/menubar/native-overview.h src/dock/frame.h src/image.h build/menu-panel.o build/native-overview.o build/panel-background.o
build/panel-background.o: src/menubar/panel-background.c src/menubar/panel-background.h src/menubar/noise.h src/menubar/panel-geometry.h src/menubar/spaces.h src/menubar/surface.h src/objc.h src/objc-hook.h
build/ax-menu-view.o: src/panel/ax-menu-view.c src/panel/ax-menu-view.h src/panel/view-util.h src/panel/composition-cache.h src/menubar/remote.h src/image.h src/lru.h src/objc.h src/objc-hook.h
build/remote-view.o: src/panel/remote-view.c src/panel/remote-view.h src/panel/view-util.h src/panel/ax-menu-view.h src/menubar/remote.h src/menubar/popup-anchor.h src/menubar/popup-place.h src/menubar/popup-session.h src/panel/tray-applets.h src/panel/tray-expander.h src/panel/tray-accessibility.h src/objc.h src/objc-hook.h
build/fade-sources.o: src/panel/fade-sources.c src/panel/fade-sources.h src/objc.h src/objc-hook.h
build/source-layout.o: src/panel/source-layout.c src/panel/source-layout.h src/panel/source-layout-state.h src/panel/retired-keys.h src/panel/composition-cache.h src/menubar/remote.h src/objc.h src/objc-hook.h
build/menu-query.o: src/panel/menu-query.c src/panel/menu-query.h
build/panel-items: src/panel/remote-view.h build/ax-menu-view.o build/remote-view.o build/fade-sources.o build/source-layout.o build/menu-query.o
# The Global Menu runtime: C only, so its image can unload from the owner.
BAR_OBJECTS := build/bar.o build/native-titles.o \
    build/dock-frame.o build/surface.o build/spaces.o build/popup.o build/popup-hold.o build/popup-place.o build/popup-session.o build/menubar-ipc.o build/image-uuid.o \
    build/menu-model.o build/native-events.o \
    build/calls.o \
    build/window-query.o
build/menubar-bar.dylib: $(BAR_OBJECTS) | build
	$(CC) -arch $(ARCH) -dynamiclib -Wl,-S -Wl,-dead_strip -Wl,-dead_strip_dylibs -Wl,-exported_symbol,_mkd_menubar_bar_call $(BAR_OBJECTS) $(CACHE_LIBS) -framework AppKit -framework QuartzCore -framework CoreText -framework ColorSync -o $@
build/bar.o: src/menubar/bar.c src/objc.h src/objc-hook.h src/inject/calls.h src/inject/unload.h src/menubar/command-reply.h src/menubar/menu-control.h src/menubar/menu-model.h src/menubar/native-events.h src/menubar/native-titles.h src/menubar/panel-geometry.h src/menubar/popup-anchor.h src/menubar/popup-hold.h src/menubar/popup-menu.h src/menubar/popup-place.h src/menubar/popup-session.h src/menubar/remote.h src/menubar/spaces.h src/menubar/surface.h
build/popup.o: src/menubar/popup.c src/objc.h src/objc-hook.h src/menubar/popup-anchor.h src/menubar/popup-menu.h src/menubar/popup-place.h
build/popup-hold.o: src/menubar/popup-hold.c src/objc.h src/objc-hook.h src/menubar/popup-hold.h
build/popup-place.o: src/menubar/popup-place.c src/objc.h src/menubar/popup-anchor.h src/menubar/popup-place.h
build/popup-session.o: src/menubar/popup-session.c src/menubar/popup-session.h src/menubar/native-events.h src/menubar/popup-anchor.h src/menubar/popup-hold.h src/menubar/popup-place.h src/objc.h | build
	$(C99S) -fexceptions -c src/menubar/popup-session.c -o $@
build/work-area.o: src/menubar/work-area.c src/objc.h src/menubar/work-area.h src/menubar/image-uuid.h src/menubar/notification-padding.h
build/notification-padding.o: tests/notification-padding.S | build
	$(CC) -arch $(ARCH) -c tests/notification-padding.S -o $@
build/work-area-test: tests/work-area.c build/notification-padding.o build/work-area.o build/image-uuid.o src/menubar/notification-padding.h
	$(C99) -Werror tests/work-area.c build/notification-padding.o build/work-area.o build/image-uuid.o -framework AppKit -o $@
build/icon-highlight.o: src/panel/icon-highlight.c src/objc.h src/panel/applet-hover.h src/panel/icon-highlight.h
build/cache-publish.o: src/cache-publish.c src/cache-publish.h Makefile | build
	$(CC) -arch arm64 -arch arm64e -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c src/cache-publish.c -o $@
build/cache-publish-test: tests/cache-publish.c build/cache-publish.o src/cache-publish.h | build
	$(HOST_C99) tests/cache-publish.c build/cache-publish.o -o $@
.PHONY: test-cache-publish
build/native-events.o build/status.o build/status-test.o build/status-lifecycle.o: src/objc-hook.h

.PHONY: test-control-client
test-control-client: build/menubar-control-port-test
	./build/menubar-control-port-test
build/menubar-bar build/menubar-status build/style-cache-test build/menubar-control-port-test: build/menubar-ipc.o src/menubar/menubar-ipc.h
build/menubar-bar build/menubar-status build/style-cache-test: build/owner-ctl.o build/cache-publish.o build/config.o build/util.o src/menubar/owner-ctl.h
build/owner-ctl.o: src/menubar/owner-ctl.c src/menubar/owner-ctl.h src/asset-path.h src/cache-publish.h src/config.h src/digest.h src/inject/task-port.h src/process.h src/util.h
build/owner-record-test: tests/owner-record.c build/owner-ctl.o build/cache-publish.o build/config.o build/task-port.o build/util.o
	$(C99S) tests/owner-record.c build/owner-ctl.o build/cache-publish.o build/config.o build/task-port.o build/util.o -framework ApplicationServices -framework CoreFoundation -o $@
build/style-cache-test: tests/style-cache.c src/menubar/owner-ctl.h src/cache-publish.h build/owner-ctl.o build/cache-publish.o build/config.o build/task-port.o build/util.o | build
	$(C99S) -fblocks tests/style-cache.c build/owner-ctl.o build/cache-publish.o build/config.o build/task-port.o build/util.o -framework ApplicationServices -framework AppKit -lobjc -o $@
test-cache-publish: build/cache-publish-test build/style-cache-test
	./build/cache-publish-test
	./build/style-cache-test
build/menubar-bar: src/menubar/title-controller.c src/menubar/owner-ctl.h build/owner-ctl.o build/cache-publish.o build/config.o build/util.o build/inject.o build/bootstrap.o src/inject/api.h src/inject/entitlements.plist | build
	$(C99S) -fblocks -Wl,-dead_strip -DMKD_TITLE_MODE=0 src/menubar/title-controller.c build/inject.o build/bootstrap.o build/task-port.o build/cache-publish.o build/config.o build/util.o build/menubar-ipc.o build/owner-ctl.o build/panel-ready.o -framework CoreFoundation -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

# The status runtime: C only, so its image can unload from the owner. Each
# build names its button proxies after its own content.
STATUS_OBJECTS := build/menu-panel.o build/code-page.o \
    build/work-area.o \
    build/status-transport.o \
    build/tray-grid.o build/status-render.o \
    build/status-windows.o build/status-events.o \
    $(STATUS_MODELS) \
    build/calls.o build/window-query.o
STATUS_SOURCES := src/menubar/status.c src/menubar/status-lifecycle.c src/menubar/status-lifecycle.h \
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
build/status-events.o: src/menubar/status-events.c src/menubar/status-events.h src/menubar/status-ax.h src/objc.h
build/status.o: $(STATUS_SOURCES) build/objc-try.o | build
	$(C99) -fexceptions -fblocks \
	    -DMKD_STATUS_CLASS=$$(luajit scripts/status-class.lua MKDStatusView $(STATUS_SOURCES)) \
	    -c src/menubar/status.c -o $@.c.o
	ld -r -arch $(ARCH) $@.c.o build/objc-try.o -o $@
build/status-test.o: $(STATUS_SOURCES) build/objc-try.o | build
	$(C99) -fexceptions -fblocks \
	    -DMKD_STATUS_CLASS=$$(luajit scripts/status-class.lua MKDStatusTest $(STATUS_SOURCES)) \
	    -c src/menubar/status.c -o $@.c.o
	ld -r -arch $(ARCH) $@.c.o build/objc-try.o -o $@
build/menubar-status.dylib: build/status.o $(STATUS_OBJECTS) | build
	$(CC) -arch $(ARCH) -dynamiclib -Wl,-S build/status.o $(STATUS_OBJECTS) $(CACHE_LIBS) -framework AppKit -framework QuartzCore -framework IOSurface -framework ColorSync -lbsm -o $@
build/menubar-status-test.dylib: build/status-test.o $(STATUS_OBJECTS) | build
	$(CC) -arch $(ARCH) -dynamiclib -Wl,-S build/status-test.o $(STATUS_OBJECTS) $(CACHE_LIBS) -framework AppKit -framework QuartzCore -framework IOSurface -framework ColorSync -lbsm -o $@
build/menubar-status: src/menubar/title-controller.c src/menubar/owner-ctl.h build/owner-ctl.o build/cache-publish.o build/config.o build/util.o build/inject.o build/bootstrap.o src/inject/api.h src/inject/task-port.h src/inject/entitlements.plist | build
	$(C99S) -fblocks -Wl,-dead_strip -DMKD_TITLE_MODE=1 src/menubar/title-controller.c build/inject.o build/bootstrap.o build/task-port.o build/cache-publish.o build/config.o build/util.o build/menubar-ipc.o build/owner-ctl.o build/panel-ready.o -framework CoreFoundation -framework ApplicationServices -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/menubar-bar-test: tests/menubar-bar.m | build
	$(OBJC) tests/menubar-bar.m -framework AppKit -o $@
build/status-transport.o: src/menubar/status-transport.c src/menubar/status-transport.h src/menubar/status-pixels.h src/process.h
build/status-transport-test: tests/status-transport.c build/status-transport.o build/owner-ctl.o build/cache-publish.o build/config.o build/util.o build/task-port.o src/menubar/status-transport.h src/menubar/owner-ctl.h
	$(C99S) -fblocks tests/status-transport.c build/status-transport.o build/owner-ctl.o build/cache-publish.o build/config.o build/util.o build/task-port.o -framework IOSurface -framework CoreGraphics -framework CoreFoundation -framework ApplicationServices -framework Foundation -lobjc -lbsm -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/status-transport-app-test: tests/status-transport-app.m build/status-transport.o build/owner-ctl.o build/cache-publish.o build/config.o build/util.o build/task-port.o src/menubar/status-transport.h src/menubar/owner-ctl.h
	$(OBJC) -fblocks tests/status-transport-app.m build/status-transport.o build/owner-ctl.o build/cache-publish.o build/config.o build/util.o build/task-port.o -framework AppKit -framework ApplicationServices -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lbsm -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

.PHONY: test-status-transport-app
test-status-transport-app: build/status-transport-app-test build/menubar-status-test.dylib build/menubar-status build/menubar-status.dylib
	./build/status-transport-app-test "$(CURDIR)/build/menubar-status-test.dylib"
build/menubar-status.dylib build/menubar-status-test.dylib build/panel-items: build/status-transport.o src/menubar/status-transport.h
build/status-launch.o: src/panel/status-launch.c src/panel/status-launch.h src/panel/status-record.h src/panel/status-startup.h src/panel/owner-watch.h src/util.h src/process.h src/objc.h
build/status-launch-child: tests/status-launch-child.c | build
	$(CC) -std=c99 -O2 -Wall -Wextra tests/status-launch-child.c -o $@
build/status-launch-test: tests/status-launch.c build/status-launch.o build/util.o build/status-launch-child
	$(C99S) -fblocks -Wl,-dead_strip tests/status-launch.c build/status-launch.o build/util.o -framework Foundation -lobjc -o $@
PANEL_TRAY += build/util.o
build/exit-wait-test: tests/exit-wait.c build/util.o
	$(C99) -Wl,-dead_strip tests/exit-wait.c build/util.o -o $@

.PHONY: test-status-launch
test-status-launch: build/status-launch-test build/exit-wait-test
	./build/exit-wait-test
	luajit tests/time-budget.lua 0.10 test-status-launch -- ./build/status-launch-test
build/panel-items: src/menubar/status-pixels.h src/panel/remote-view.h $(PANEL_TRAY) src/panel/tray-applets.h src/panel/tray-expander.h
build/menubar-status.dylib build/menubar-status-test.dylib: build/status-render.o build/status-lifecycle.o src/menubar/popup-place.h src/menubar/status-render.h src/menubar/status-pixels.h src/menubar/status-lifecycle.h src/menubar/status-model.h src/menubar/status-order.h src/menubar/status-ax.h build/status-windows.o src/menubar/status-windows.h
build/status-lifecycle.o: src/menubar/status-lifecycle.c src/objc.h src/menubar/status-lifecycle.h src/menubar/status-model.h
build/status-lifecycle-test: tests/status-lifecycle.m $(STATUS_MODELS) build/image-uuid.o
	$(OBJC) -fobjc-arc-exceptions tests/status-lifecycle.m $(STATUS_MODELS) build/image-uuid.o -framework AppKit -o $@

.PHONY: test-status-lifecycle
test-status-lifecycle: build/status-lifecycle-test
	MKD_PANEL_CHANNEL=lifecycle ./build/status-lifecycle-test
build/menubar-status.dylib build/menubar-status-test.dylib: $(STATUS_MODELS)
build/tray-applets.o: src/panel/tray-applets.c src/panel/tray-applets.h src/menubar/battery-icon.h src/menubar/wifi-level.h src/objc.h src/objc-hook.h src/util.h
build/tray-art.o: src/panel/tray-art.c src/panel/tray-applets.h src/panel/tray-placement.h src/panel/icon-highlight.h src/image.h src/lru.h src/text-line.h src/objc.h
build/tray-battery-test: tests/tray-battery.c src/panel/tray-applets.h $(TRAY_APPLETS) build/icon-highlight.o
	$(C99) tests/tray-battery.c $(TRAY_APPLETS) build/icon-highlight.o -framework CoreFoundation -framework CoreGraphics $(TRAY_APPLET_LIBS) -o $@

.PHONY: test-tray-battery
test-tray-battery: build/tray-battery-test assets
	./build/tray-battery-test build/assets/tray
build/tray-sound-test: tests/tray-sound.c src/panel/tray-applets.h $(TRAY_APPLETS) build/icon-highlight.o
	$(C99) tests/tray-sound.c $(TRAY_APPLETS) build/icon-highlight.o -framework CoreFoundation -framework CoreGraphics $(TRAY_APPLET_LIBS) -o $@
build/tray-playing-test: tests/tray-playing.c src/panel/tray-applets.h $(TRAY_APPLETS) build/icon-highlight.o
	$(C99) tests/tray-playing.c $(TRAY_APPLETS) build/icon-highlight.o -framework CoreFoundation -framework CoreGraphics $(TRAY_APPLET_LIBS) -o $@
build/tray-keyboard-test: tests/tray-keyboard.c src/panel/tray-applets.h $(TRAY_APPLETS) build/icon-highlight.o
	$(C99) tests/tray-keyboard.c $(TRAY_APPLETS) build/icon-highlight.o -framework CoreFoundation -framework CoreGraphics $(TRAY_APPLET_LIBS) -o $@
build/tray-applets-test: tests/tray-applets.c src/panel/tray-applets.h $(TRAY_APPLETS) build/icon-highlight.o
	$(C99) tests/tray-applets.c $(TRAY_APPLETS) build/icon-highlight.o -framework CoreFoundation -framework CoreGraphics $(TRAY_APPLET_LIBS) -o $@

.PHONY: test-tray-applets
test-tray-applets: build/tray-applets-test assets
	./build/tray-applets-test build/assets/tray
build/tray-expander-test: tests/tray-expander.c src/panel/tray-applets.h $(TRAY_APPLETS) build/icon-highlight.o
	$(C99S) tests/tray-expander.c $(TRAY_APPLETS) build/icon-highlight.o -framework CoreFoundation -framework CoreGraphics $(TRAY_APPLET_LIBS) -o $@

.PHONY: test-tray-expander
test-tray-expander: build/tray-expander-test assets
	./build/tray-expander-test build/assets/tray
build/status-render.o: src/menubar/status-render.c src/objc.h src/menubar/status-render.h src/menubar/status-pixels.h src/panel/tray-placement.h
build/status-windows.o: src/menubar/status-windows.c src/menubar/status-windows.h src/menubar/arm64-match.h src/menubar/code-page.h src/menubar/popup-place.h src/menubar/remote.h src/objc.h src/objc-hook.h
build/status-banner-test: tests/status-banner.m build/status-transport.o | build
	$(OBJC) tests/status-banner.m build/status-transport.o -framework AppKit -framework IOSurface -lbsm -o $@

.PHONY: test-status-banner
test-status-banner: build/status-banner-test build/menubar-status-test.dylib
	MKD_PANEL_CHANNEL=status-banner ./build/status-banner-test "$(CURDIR)/build/menubar-status-test.dylib"
test-suite: test-status-banner
build/status-extended-input-test: tests/status-extended-input.m build/status-transport.o | build
	$(OBJC) tests/status-extended-input.m build/status-transport.o -framework AppKit -framework IOSurface -lbsm -o $@

.PHONY: test-status-extended-input
test-status-extended-input: build/status-extended-input-test build/menubar-status-test.dylib
	MKD_PANEL_CHANNEL=extended-input ./build/status-extended-input-test "$(CURDIR)/build/menubar-status-test.dylib"

build/status-pixels-test: tests/status-pixels.c src/menubar/status-pixels.h build/status-transport.o
	$(C99) tests/status-pixels.c build/status-transport.o -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lbsm -o $@
build/objc-inspect: scripts/objc-inspect.c scripts/probe-helpers.h src/objc.h | build
	$(C99S) scripts/objc-inspect.c -framework AppKit -lobjc -o $@
build/menubar-events-test: tests/menubar-events.c src/menubar/native-events.h build/native-events.o | build
	$(C99S) -fexceptions tests/menubar-events.c build/native-events.o -framework AppKit -lobjc -o $@

.PHONY: test-native-events
test-native-events: build/menubar-events-test
	./build/menubar-events-test
build/menubar-status-test: tests/menubar-status.m build/menubar-ipc.o build/status-transport.o build/status-render.o src/menubar/status-pixels.h src/menubar/status-render.h | build
	$(OBJC) tests/menubar-status.m build/status-transport.o build/status-render.o build/menubar-ipc.o -framework AppKit -framework IOSurface -framework QuartzCore -lbsm -o $@

.PHONY: test-status-drawing
test-status-drawing: build/menubar-status-test build/menubar-status-test.dylib
	./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --hidden-item-only
	MKD_PANEL_CHANNEL=test ./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --windowless-tray-only
	MKD_PANEL_CHANNEL=test ./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --bottom-popups-live
build/menubar-control-port-test: tests/menubar-control-port.c build/menubar-ipc.o src/menubar/menubar-ipc.h | build
	$(C99) tests/menubar-control-port.c build/menubar-ipc.o -framework Foundation -lobjc -o $@

# Independent panel task model: public LaunchServices/Workspace, no native Dock host.
TASK_APPLET_OBJECTS := build/window-query.o build/app-menu.o build/task-port.o
TASK_APPLET_DEPS := src/menubar/popup-anchor.h src/menubar/popup-place.h src/dock/app-menu.h src/panel/dock-options.h src/panel/app-windows.h src/panel/clock-renderer.h src/panel/row-geometry.h build/task-applet.o src/panel/task-applet.h src/panel/icon-highlight.h src/dock/frame.h $(TASK_APPLET_OBJECTS)
build/dock-menu-icons.o: src/panel/dock-menu-icons.c src/panel/dock-menu-icons.h src/panel/dock-items.h src/lru.h src/objc.h
build/dock-recent.o: src/panel/dock-recent.c src/panel/dock-recent.h src/lru.h src/objc.h
build/dock-items.o: src/panel/dock-items.c src/panel/dock-items.h src/panel/dock-menu-icons.h src/panel/dock-recent.h src/dock/app-menu.h src/panel/dock-options.h src/panel/app-windows.h src/panel/window-spaces.h src/panel/exit-wait.h src/menubar/skylight-build.h src/objc.h
build/task-applet.o: src/panel/task-applet.c src/panel/task-applet.h src/panel/view-util.h src/panel/dock-items.h src/panel/icon-highlight.h src/image.h src/text-line.h src/dock/frame.h src/menubar/panel-geometry.h src/menubar/surface.h src/menubar/popup-anchor.h src/menubar/popup-place.h src/menubar/popup-session.h src/objc.h
build/panel-preview.o: src/panel/preview.c src/panel/preview.h src/panel/view-util.h src/panel/task-applet.h src/panel/dock-items.h src/panel/clock-line.h src/panel/clock-renderer.h src/panel/row-geometry.h src/panel/presentation-cache.h src/menubar/panel-geometry.h src/menubar/surface.h src/menubar/spaces.h src/objc.h src/objc-hook.h

# Signed for task ports of apps, which hold their Dock client ports (src/dock/app-menu.h).
build/server-settings.o: src/panel/server-settings.c src/panel/server-settings.h src/objc.h src/asset-path.h src/menubar/panel-geometry.h src/menubar/surface.h

.PHONY: test-server-settings test-language-policy test-proc
test-server-settings: build/panel-items
	luajit tests/server-settings.lua
test-language-policy:
	luajit tests/language-policy.lua
test-proc:
	luajit tests/proc-test.lua
test-suite: test-language-policy test-server-settings test-proc
test-suite: test-code-page test-image-uuid test-tray-grid test-menu-context test-menu-status-code test-icon-bitmap test-buttons-contract test-status-pixels test-status-canvas test-owner-record test-windowserver-replace test-report test-cache-publish test-menubar-fade test-notification-owner test-elevation test-control-client
test-suite: test-popup-menu test-popup-hold test-menu-session test-status-lifecycle test-status-bitmap test-panel-material test-finder-contract
build/host-state.o: src/panel/host-state.c src/panel/host-state.h src/menubar/spaces.h
build/panel-popup.o: src/panel/panel-popup.c src/panel/panel-popup.h src/panel/composition-cache.h src/menubar/popup-session.h src/menubar/popup-anchor.h src/menubar/popup-menu.h src/menubar/popup-place.h src/menubar/remote.h src/panel/ax-menu-view.h src/panel/remote-view.h src/panel/task-applet.h src/objc.h src/objc-hook.h src/util.h
build/panel-host.o: src/panel/panel-host.c src/panel/panel-host.h src/panel/view-util.h src/panel/panel-popup.h src/panel/host-state.h src/panel/docking.h src/panel/space-reveal.h src/menubar/reveal-state.h src/menubar/menu-notice.h src/menubar/panel-background.h src/menubar/surface.h src/menubar/spaces.h src/panel/preview.h src/menubar/panel-geometry.h src/menubar/native-overview.h src/asset-path.h src/objc.h
build/panel-items: src/panel/items-cli.c src/config.h build/config.o src/panel/server-settings.h build/server-settings.o build/panel-host.o build/panel-popup.o build/host-state.o src/panel/panel-host.h src/menubar/surface.h build/panel-preview.o src/panel/preview.h src/menubar/panel-geometry.h $(DOCK_ITEMS_OBJS) src/panel/dock-items.h src/dock/fade-channel.h build/fade-channel.o $(TASK_APPLET_DEPS) $(MENU_PANEL_DEPS) build/objc-try.o | build
	$(C99S) -fblocks -fexceptions -Wl,-dead_strip src/panel/items-cli.c build/config.o build/server-settings.o build/panel-host.o build/panel-popup.o build/host-state.o build/panel-background.o build/panel-preview.o $(DOCK_ITEMS_OBJS) build/fade-channel.o build/task-applet.o build/menu-panel.o -framework AppKit -framework ApplicationServices -framework QuartzCore -framework UniformTypeIdentifiers $(CACHE_LIBS) build/status-transport.o $(PANEL_TRAY) build/panel-ready.o -framework IOSurface $(TRAY_APPLET_LIBS) -lbsm $(TASK_APPLET_OBJECTS) build/objc-try.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/fullscreen-invariants-test: tests/fullscreen-invariants.c tests/helpers.h src/panel/space-fronts.h build/panel-host.o build/panel-popup.o build/host-state.o build/panel-background.o build/panel-preview.o $(DOCK_ITEMS_OBJS) build/fade-channel.o build/task-applet.o build/menu-panel.o build/status-transport.o $(PANEL_TRAY) build/panel-ready.o $(TASK_APPLET_OBJECTS) build/objc-try.o | build
	$(C99S) -fblocks -fexceptions -Wl,-dead_strip tests/fullscreen-invariants.c build/panel-host.o build/panel-popup.o build/host-state.o build/panel-background.o build/panel-preview.o $(DOCK_ITEMS_OBJS) build/fade-channel.o build/task-applet.o build/menu-panel.o build/status-transport.o $(PANEL_TRAY) build/panel-ready.o $(TASK_APPLET_OBJECTS) build/objc-try.o -framework AppKit -framework ApplicationServices -framework QuartzCore -framework UniformTypeIdentifiers -framework IOSurface $(CACHE_LIBS) $(TRAY_APPLET_LIBS) -lbsm -o $@
.PHONY: test-fullscreen-invariants
test-fullscreen-invariants: build/fullscreen-invariants-test assets
	MKD_DATA_DIR=/nonexistent ./build/fullscreen-invariants-test "$(CURDIR)"
test-suite: test-fullscreen-invariants

.PHONY: test-panel-host
test-panel-host: test-panel-integrated test-panel-fade

# Generated manuals are built on demand when docs/ and quire are present.
.PHONY: test-manuals
test-manuals: manuals
	@if test -d build/man; then mandoc -T lint -W warning build/man/man*/*; else echo "SKIP: quire not installed; no generated manuals"; fi
	@if command -v quire >/dev/null && test -d docs; then quire check; fi
test-suite: test-manuals

.PHONY: test-panel-process
test-panel-process: build/panel-process-test build/panel-session build/panel-process-fixture
	./build/panel-process-test
	luajit tests/panel-guard.lua

build/status-owners-c-test: tests/status-owners-c.c src/status-owners.c src/status-owners.h tests/helpers.h build/util.o src/util.h | build
	$(C99S) tests/status-owners-c.c build/util.o -o $@
.PHONY: test-status-owners-c
test-status-owners-c: build/status-owners-c-test
	./build/status-owners-c-test
test-suite: test-status-owners-c

build/runtime-ctl-test: tests/runtime-ctl.c src/runtime-ctl.c src/runtime-ctl.h src/dock/call.h src/digest.h tests/helpers.h build/util-host.o src/util.h | build
	$(HOST_C99) tests/runtime-ctl.c build/util-host.o -framework CoreFoundation -o $@
.PHONY: test-runtime-ctl
test-runtime-ctl: build/runtime-ctl-test
	./build/runtime-ctl-test
test-suite: test-runtime-ctl
build/panel-process-test: tests/panel-process.c build/process-host.o src/panel/process.h build/util-host.o src/panel/exit-wait.h | build
	$(HOST_C99) -Wl,-dead_strip tests/panel-process.c build/process-host.o build/util-host.o -o $@
build/panel-process-fixture: tests/panel-process-child.c src/panel/ready.h build/panel-ready.o | build
	$(C99) $< build/panel-ready.o -o $@
build/menubar-bar build/menubar-status build/window-buttons build/style-cache-test: src/panel/ready.h build/panel-ready.o
build/panel-items: src/panel/ready.h build/panel-ready.o
build/panel-ready.o: src/panel/ready.c src/panel/ready.h
build/panel-items: src/panel/status-startup.h
build/mkd build/mkd-cli-test build/mkd-lifecycle-test build/mkd-elevation-test: src/process.h

.PHONY: test-panel-fallback
test-panel-fallback: build/panel-installed-test
	./build/panel-installed-test --fallback

# Plasma Task.qml uses widgets/tasks FrameSvg, independently of the panel frame.
build/tasks-export: src/panel/tasks-export.c src/kde-svg.h src/kde-core.h src/util.h build/util-host.o build/kde-svg.o build/kde-core.o | build
	$(HOST_C99) $$(pkg-config --cflags librsvg-2.0 cairo) src/panel/tasks-export.c build/util-host.o build/kde-svg.o build/kde-core.o $$(pkg-config --libs librsvg-2.0 cairo) -lz -o $@
build/assets/tasks/pieces.tsv: build/tasks-export build/theme.stamp | kde-sources
	$(TS_SH); src="$$pd/widgets/tasks.svg"; [ -f "$$src" ] || src="$$fb/widgets/tasks.svg"; ./build/tasks-export "$$src" build/assets/tasks $${colors:+"$$colors"}
build/panel-session: src/panel/session.c | build
	$(CC) -std=c11 -O2 -Wall -Wextra src/panel/session.c -o $@

.PHONY: test-panel-preview test-panel-gpu
test-panel-preview: build/panel-preview-test assets
	MKD_DATA_DIR=/nonexistent ./build/panel-preview-test "$(CURDIR)"
build/panel-gpu-test: tests/panel-gpu.c src/panel/fade-sources.h build/panel-preview.o $(DOCK_ITEMS_OBJS) build/task-applet.o build/menu-panel.o build/status-transport.o $(PANEL_TRAY) $(TASK_APPLET_DEPS) build/objc-try.o | build
	$(C99S) -fexceptions -fblocks -Wl,-dead_strip tests/panel-gpu.c build/panel-preview.o $(DOCK_ITEMS_OBJS) build/task-applet.o build/menu-panel.o build/status-transport.o $(PANEL_TRAY) -framework AppKit -framework ApplicationServices -framework QuartzCore -framework UniformTypeIdentifiers -framework IOSurface $(TRAY_APPLET_LIBS) -lbsm $(CACHE_LIBS) $(TASK_APPLET_OBJECTS) build/objc-try.o -o $@
test-panel-gpu: build/panel-gpu-test assets
	MKD_DATA_DIR=/nonexistent ./build/panel-gpu-test "$(CURDIR)"
test-suite: test-panel-gpu

.PHONY: test-menu-layout
test-menu-layout: build/menubar-bar-test build/menubar-bar.dylib
	./build/menubar-bar-test "$(CURDIR)/build/menubar-bar.dylib"
build/panel-preview-test: tests/panel-preview.c build/panel-preview.o src/panel/preview.h src/menubar/surface.h src/menubar/panel-geometry.h $(DOCK_ITEMS_OBJS) src/panel/dock-items.h $(TASK_APPLET_DEPS) build/menu-panel.o build/util.o build/objc-try.o | build
	$(C99S) -fexceptions -fblocks -Wl,-dead_strip tests/panel-preview.c build/panel-preview.o $(DOCK_ITEMS_OBJS) build/task-applet.o build/menu-panel.o build/util.o -framework AppKit -framework ApplicationServices -framework QuartzCore -framework UniformTypeIdentifiers $(CACHE_LIBS) $(TASK_APPLET_OBJECTS) build/objc-try.o -o $@
build/status-discovery.o: src/panel/status-discovery.c src/panel/status-discovery.h src/menubar/notification-owner.h
build/top-windows: src/top-windows.c build/status-discovery.o build/notification-owner.o | build
	$(C99S) src/top-windows.c build/status-discovery.o build/notification-owner.o -framework ApplicationServices -framework CoreGraphics -framework CoreFoundation -o $@

# Integrated panel, live: host + Global Menu runtime with an existing fullscreen app or TextEdit.
build/panel-installed-test: tests/panel-installed.c build/fade-channel.o | build
	$(C99) tests/panel-installed.c build/fade-channel.o -framework ApplicationServices -o $@
.PHONY: test-panel-integrated
test-panel-integrated: build/panel-installed-test
	./build/panel-installed-test
build/panel-reveal-live-test: tests/panel-reveal-live.c build/space-state.o build/fade-channel.o src/panel/space-reveal.h | build
	$(C99S) -fblocks -Wl,-dead_strip tests/panel-reveal-live.c build/space-state.o build/fade-channel.o -framework AppKit -framework ApplicationServices -lobjc -o $@
.PHONY: test-panel-reveal test-panel-fullscreen
test-panel-reveal: build/panel-reveal-live-test
	pgrep -fl 'panel-items panel'
	luajit tests/time-budget.lua 10 test-panel-reveal -- env -u MKD_PEAK -u MKD_MENU_CONFIG -u MKD_MENUBAR_RC -u MKD_ICONS_RC -u MKD_NO_RELAUNCH luajit tests/panel-reveal-live.lua
test-panel-fullscreen: test-panel-reveal
build/server-unload-test: tests/server-unload.c | build
	$(C99) tests/server-unload.c -framework CoreFoundation -o $@

.PHONY: test-server-unload
test-server-unload: build/server-unload-test build/menubar.dylib
	./build/server-unload-test "$(CURDIR)/build/menubar.dylib"

.PHONY: test-resident-server-unload
test-resident-server-unload: build/server-unload-test build/menubar.dylib
	MKD_TEST_RESIDENT=1 ./build/server-unload-test "$(CURDIR)/build/menubar.dylib"
build/minimize-latency-fixture: scripts/minimize-latency.c | build
	$(C99S) scripts/minimize-latency.c -framework AppKit -framework QuartzCore -lobjc -o $@

.PHONY: test-minimize-latency-live
test-minimize-latency-live: build/minimize-latency-fixture build/dock-retirement-client build/dock-call
	luajit scripts/minimize-latency.lua
build/minimize-target.o: src/dock/minimize-target.c src/dock/minimize-target.h src/dock/dock-objc.h src/objc.h src/objc-hook.h src/inject/calls.h
# Runtime modules moved from Objective-C to C: Cocoa may throw through them.
OBJC_C_TRY := build/status-render.o build/status-ax.o build/status-lifecycle.o build/dock-items.o build/dock-recent.o build/remote-view.o build/task-applet.o build/panel-host.o build/panel-popup.o
OBJC_C := build/space-state.o build/menu-model.o build/native-titles.o build/native-events.o build/popup.o build/popup-hold.o build/popup-place.o build/surface.o build/spaces.o build/menubar-ipc.o build/bar.o build/work-area.o build/icon-highlight.o build/tray-applets.o build/tray-art.o build/tray-accessibility.o build/panel-background.o build/panel-preview.o build/dock-menu-icons.o build/ax-menu-view.o build/fade-sources.o build/source-layout.o build/menu-query.o build/status-events.o
$(OBJC_C): | build
	$(C99) -fexceptions -fblocks -c $(filter %.c,$^) -o $@
$(OBJC_C_TRY): build/objc-try.o | build
	$(C99) -fexceptions -fblocks -c $(filter %.c,$^) -o $@.c.o
	ld -r -arch $(ARCH) $@.c.o build/objc-try.o -o $@
	rm -f $@.c.o
build/objc-try.o: src/objc-try.S | build
	$(CC) -arch $(ARCH) -c src/objc-try.S -o $@
build/clock.o: src/panel/clock.c src/panel/clock-renderer.h src/panel/clock-line.h src/panel/presentation-cache.h src/panel/row-geometry.h src/text-line.h
build/menu-model.o build/native-titles.o: src/objc-hook.h
build/popup-menu-test: tests/popup-menu.m build/popup.o build/popup-place.o
	$(OBJCS) -fobjc-arc-exceptions tests/popup-menu.m build/popup.o build/popup-place.o -framework AppKit -o $@
build/status-canvas-test: tests/status-canvas.c build/status-render.o build/status-transport.o
	$(C99) tests/status-canvas.c build/status-render.o build/status-transport.o -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lobjc -lbsm -o $@
build/menubar-bar.dylib: build/menu-model.o
build/menu-model.o: src/menubar/menu-model.c src/objc.h src/inject/calls.h src/menubar/menu-model.h src/menubar/native-events.h src/menubar/panel-geometry.h src/menubar/popup-hold.h src/menubar/popup-menu.h src/menubar/popup-session.h src/menubar/weak-ivar.h
build/popup-hold-test: tests/popup-hold.m build/popup-hold.o
	$(OBJCS) -fobjc-arc-exceptions tests/popup-hold.m build/popup-hold.o -framework AppKit -o $@
build/popup-place-test: tests/popup-place.c src/objc.h src/objc-hook.h src/menubar/popup-place.h src/menubar/popup-anchor.h src/menubar/popup-hold.h src/menubar/popup-session.h src/menubar/native-events.h build/popup.o build/popup-hold.o build/popup-place.o build/popup-session.o build/native-events.o | build
	$(C99S) -fexceptions tests/popup-place.c build/popup.o build/popup-hold.o build/popup-place.o build/popup-session.o build/native-events.o -framework AppKit -lobjc -o $@
test-suite: test-popup-place
build/menu-session-test: tests/menu-session.m src/menubar/menu-model.h build/native-events.o build/popup.o build/popup-hold.o build/popup-place.o build/popup-session.o build/menu-model.o build/calls.o
	$(OBJCS) -fobjc-arc-exceptions tests/menu-session.m build/native-events.o build/popup.o build/popup-hold.o build/popup-place.o build/popup-session.o build/menu-model.o build/calls.o -framework AppKit -framework CoreText -o $@
build/native-events.o: src/menubar/native-events.c src/objc.h src/menubar/native-events.h

# Own-process registration, with the installed panel's discovery left alone.
build/status-notice-live-test: tests/status-notice-live.c build/window-events.o
	$(C99S) -fblocks tests/status-notice-live.c build/window-events.o -framework AppKit -framework ApplicationServices -lobjc -o $@
.PHONY: test-status-notice-live
test-status-notice-live: build/status-notice-live-test
	MKD_PANEL_CHANNEL=notice-fixture ./build/status-notice-live-test
build/native-titles.o: src/menubar/native-titles.c src/objc.h src/objc-hook.h src/menubar/native-titles.h src/menubar/image-uuid.h
build/menubar.dylib: src/menubar/server-sky.h src/menubar/server-style.h
build/menu-context-test: tests/menu-context.c build/server-sky.o build/code-page.o
	$(C99) -fblocks tests/menu-context.c build/server-sky.o build/code-page.o -o $@
build/code-page.o: src/menubar/code-page.c src/menubar/code-page.h
build/menubar.dylib: src/menubar/code-page.h
build/code-page-test: tests/code-page.c build/code-page.o
	$(C99S) tests/code-page.c build/code-page.o -o $@
build/image-uuid.o: src/menubar/image-uuid.c src/menubar/image-uuid.h src/objc-hook.h
build/menubar.dylib: src/menubar/image-uuid.h
build/image-uuid-test: tests/image-uuid.c build/image-uuid.o
	$(C99S) tests/image-uuid.c build/image-uuid.o -lobjc -o $@

.PHONY: test-panel-source-reveal
test-panel-source-reveal: build/native-titles-test build/panel-reveal-live-test
	MKD_PANEL_CHANNEL=titles-fixture ./build/native-titles-test
	pgrep -fl 'panel-items panel'
	env -u MKD_PEAK -u MKD_MENU_CONFIG -u MKD_MENUBAR_RC -u MKD_ICONS_RC -u MKD_NO_RELAUNCH luajit tests/panel-reveal-live.lua

.PHONY: test-panel-toolbar-hold
test-panel-toolbar-hold: build/panel-reveal-live-test
	pgrep -fl 'panel-items panel'
	env -u MKD_PEAK -u MKD_MENU_CONFIG -u MKD_MENUBAR_RC -u MKD_ICONS_RC -u MKD_NO_RELAUNCH luajit tests/panel-reveal-live.lua 3

.PHONY: test-panel-new-space
build/reveal-recipient-probe: scripts/reveal-recipient-probe.c | build
	$(C99S) -fblocks $< -framework CoreGraphics -framework CoreFoundation -o $@
test-panel-new-space: build/panel-reveal-live-test build/reveal-recipient-probe
	pgrep -fl 'panel-items panel'
	./build/reveal-recipient-probe env -u MKD_PEAK -u MKD_MENU_CONFIG -u MKD_MENUBAR_RC -u MKD_ICONS_RC -u MKD_NO_RELAUNCH luajit tests/panel-reveal-live.lua 3 --new-space
build/status-order-runtime-test: tests/status-order-runtime.m build/tray-layout.o build/tray-grid.o build/status-transport.o | build
	$(OBJCS) tests/status-order-runtime.m build/tray-layout.o build/tray-grid.o build/status-transport.o -framework AppKit -framework IOSurface -lbsm -o $@
.PHONY: test-status-order-runtime
test-status-order-runtime: build/status-order-runtime-test build/menubar-status.dylib
	MKD_PANEL_CHANNEL=order-fixture ./build/status-order-runtime-test "$(CURDIR)/build/menubar-status.dylib"
test-status-order-window-events: build/status-order-runtime-test build/menubar-status.dylib build/window-events-live-test
	+luajit tests/time-budget.lua 2 "test-status-order-runtime test-window-events" -- $(MAKE) test-status-order-runtime test-window-events AUTO_INSTALL=0

.PHONY: test-icon-lookup
test-icon-lookup: build/icon-lookup build/icon-export
	$(VD_SH); MKD_VENDOR_DIR="$$vd" luajit tests/icon-lookup.lua build/icon-lookup
test-suite: test-icon-lookup

# Runtime objects converted to C. dyld never unloads an image with Objective-C
# metadata, so these must stay free of it (optimization: per-app stale images).
OBJC_FREE := build/image-uuid.o build/code-page.o \
    build/status-model.o \
    build/status-windows.o \
    build/status-transport.o build/owner-ctl.o \
    build/tray-grid.o \
    build/kawase.o build/calls.o \
    build/server-sky.o build/server-style.o build/import-page.o build/util.o build/tiling-reserve.o \
    build/dock-retire.o build/dock-background.o build/dock-frame.o build/compat-server.o build/native-overview.o build/finder-preview.o build/dock-floor.o build/minimize-target.o \
    $(OBJC_C) $(OBJC_C_TRY) build/objc-try.o build/popup-session.o build/status.o build/status-test.o \
    build/server-settings.o build/status-discovery.o build/tray-layout.o build/status-launch.o build/dock-badges.o build/dock-session.o build/minimize-targets.o build/window-query.o build/window-events.o
.PHONY: test-objc-free
test-objc-free: $(OBJC_FREE)
	luajit tests/objc-free.lua $(OBJC_FREE)
test-suite: test-objc-free
build/windowserver-replace-test: tests/windowserver-replace.c src/windowserver.c build/util-host.o src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wno-deprecated-declarations tests/windowserver-replace.c build/util-host.o -o $@

.PHONY: test-performance test-performance-live test-status-order-window-events
test-performance: production assets build/runtime-unload-test build/server-unload-test build/folder-watch-test build/preview-test build/status-launch-test build/panel-process-fixture build/panel-preview-test build/status-order-runtime-test build/window-events-live-test
	luajit tests/test-budgets.lua own
test-performance-live: production build/panel-reveal-live-test $(LIVE_FIXTURES)
	pgrep -fl 'panel-items panel'
	luajit tests/test-budgets.lua live
build/status-bitmap-test: tests/status-bitmap.m build/status-render.o build/status-transport.o build/status-windows.o build/code-page.o build/popup.o build/popup-hold.o build/popup-place.o build/menubar-ipc.o
	$(OBJC) tests/status-bitmap.m build/status-render.o build/status-transport.o build/status-windows.o build/code-page.o build/popup.o build/popup-hold.o build/popup-place.o build/menubar-ipc.o -framework AppKit -framework QuartzCore -framework IOSurface -lbsm -o $@
build/dock-native-state.o: src/dock/native-state.c src/dock/native-state.h src/menubar/skylight-build.h | build
	$(C99S) -c src/dock/native-state.c -o $@
build/dock-protocol.o: src/dock/protocol.c src/dock/protocol.h | build
	$(C99S) -c src/dock/protocol.c -o $@
build/app-menu.o: src/dock/app-menu.c src/dock/app-menu.h src/inject/task-port.h src/menubar/arm64-match.h
build/fade-channel.o: src/dock/fade-channel.c src/dock/fade-channel.h
build/menubar-fade.o: src/dock/menubar-fade.c src/dock/menubar-fade.h src/dock/fade-channel.h src/dock/import-page.h src/inject/calls.h
build/icon-bitmap.o: src/icon-bitmap.c src/icon-bitmap.h | build
	$(CC) -arch arm64 -arch arm64e -std=c99 -O2 -Wall -Wextra -c src/icon-bitmap.c -o $@
build/appicon-core build/foldericon-core: build/icon-bitmap.o src/icon-bitmap.h
build/icon-bitmap-test: tests/icon-bitmap.c build/icon-bitmap.o src/icon-bitmap.h
	$(CC) -std=c99 -O2 -Wall -Wextra tests/icon-bitmap.c build/icon-bitmap.o -framework Accelerate -o $@
build/finder-contract-test: tests/finder-contract.c build/finder-preview.o build/icon-bitmap.o src/finder/preview.h src/icon-bitmap.h src/objc.h | build
	$(C99) tests/finder-contract.c build/finder-preview.o build/icon-bitmap.o $(CACHE_LIBS) -framework Accelerate -framework Foundation -framework QuickLook -framework CoreServices -o $@
.PHONY: test-finder-contract test-icon-bitmap
build/tiling-reserve.o: src/overview/tiling-reserve.c src/overview/tiling-reserve.h src/dock/import-page.h src/inject/calls.h src/menubar/arm64-match.h src/menubar/code-page.h src/menubar/image-uuid.h | build
	$(C99S) -fno-vectorize -c src/overview/tiling-reserve.c -o $@
build/overview-wallpaper.dylib: src/overview/overview-wallpaper.c build/tiling-reserve.o build/image-uuid.o build/menubar-fade.o build/fade-channel.o build/import-page.o build/code-page.o build/calls.o src/overview/tiling-reserve.h src/dock/menubar-fade.h src/inject/unload.h src/objc.h
	$(C99) -dynamiclib -fno-vectorize -Wl,-S src/overview/overview-wallpaper.c build/tiling-reserve.o build/image-uuid.o build/menubar-fade.o build/fade-channel.o build/import-page.o build/code-page.o build/calls.o -framework QuartzCore -framework Foundation -framework CoreGraphics -framework CoreFoundation -lobjc -o $@
build/tiling-reserve-test: tests/tiling-reserve.c build/tiling-reserve.o build/image-uuid.o build/import-page.o build/code-page.o build/calls.o src/overview/tiling-reserve.h src/menubar/image-uuid.h | build
	$(C99S) tests/tiling-reserve.c build/tiling-reserve.o build/image-uuid.o build/import-page.o build/code-page.o build/calls.o -lobjc -o $@
.PHONY: test-tiling-reserve
test-tiling-reserve: build/tiling-reserve-test
	./build/tiling-reserve-test
test-suite: test-tiling-reserve
build/menubar-fade-test: tests/menubar-fade.c src/dock/menubar-fade.c src/dock/menubar-fade.h src/dock/fade-channel.c src/dock/fade-channel.h src/dock/import-page.h build/import-page.o build/code-page.o build/calls.o
	$(C99S) tests/menubar-fade.c build/import-page.o build/code-page.o build/calls.o -framework CoreGraphics -framework CoreFoundation -o $@
build/menubar-fade-import-test: tests/menubar-fade-import.c src/dock/menubar-fade.c src/dock/menubar-fade.h src/dock/fade-channel.c src/dock/fade-channel.h src/dock/import-page.h build/import-page.o build/code-page.o build/calls.o
	$(C99S) tests/menubar-fade-import.c build/import-page.o build/code-page.o build/calls.o -framework CoreGraphics -framework CoreFoundation -F/System/Library/PrivateFrameworks -framework SkyLight -o $@

.PHONY: test-menubar-fade
test-menubar-fade: build/menubar-fade-test build/menubar-fade-import-test
	./build/menubar-fade-test
	./build/menubar-fade-import-test
build/buttons-restore-old-sdk-probe: scripts/buttons-restore-probe.c
	$(C99S) -Wl,-platform_version,macos,11.0,15.5 scripts/buttons-restore-probe.c -framework AppKit -framework QuartzCore -lobjc -o $@

.PHONY: test-buttons-renderers
test-buttons-renderers: build/buttons-restore-probe build/buttons-restore-old-sdk-probe build/window-buttons.dylib build/assets/buttons/close_active@2x.png
	./build/buttons-restore-probe "$(CURDIR)/build/window-buttons.dylib" "$(CURDIR)/build/assets/buttons"
	./build/buttons-restore-old-sdk-probe "$(CURDIR)/build/window-buttons.dylib" "$(CURDIR)/build/assets/buttons"
build/notification-owner.o: src/menubar/notification-owner.c src/menubar/notification-owner.h src/menubar/notification-padding.h
build/notification-owner-test: tests/notification-owner.c build/notification-owner.o
	$(C99) tests/notification-owner.c build/notification-owner.o -framework CoreFoundation -o $@
test-notification-owner: build/notification-owner-test
	./build/notification-owner-test /System/Library/CoreServices/NotificationCenter.app/Contents/MacOS/NotificationCenter
build/status-tracking-input-test: tests/status-tracking-input.c build/status-transport.o
	$(C99S) -fblocks tests/status-tracking-input.c build/status-transport.o -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lbsm -o $@
build/panel-material-test: tests/panel-material.c src/menubar/panel-geometry.h src/menubar/surface.h build/surface.o build/spaces.o build/image-uuid.o build/dock-frame.o build/window-query.o
	$(C99) tests/panel-material.c build/surface.o build/spaces.o build/image-uuid.o build/dock-frame.o build/window-query.o $(CACHE_LIBS) -framework AppKit -framework QuartzCore -o $@
build/handoff-protocol.o: src/dock/handoff-protocol.c src/dock/handoff-protocol.h
build/server-handoff.o: src/dock/server-handoff.c src/dock/server-handoff.h src/dock/protocol.h
build/universal-owner.o: tests/universal-owner.c tests/universal-owner.h src/menubar/skylight-build.h
build/dock-ownership-test: tests/dock-ownership.c build/universal-owner.o tests/universal-owner.h | build
	$(C99S) tests/dock-ownership.c build/universal-owner.o -framework CoreFoundation -framework CoreGraphics -framework Security -o $@
test-suite: test-dock-ownership

# --- Shared header prerequisites and grouped compilation rules ---
HELPER_TEST_BINS := build/asset-path-test build/background-layers-test build/cache-publish-test build/dock-daemon-contract build/dock-floor-background-test build/dock-menu-test build/finder-contract-test build/folder-watch-test build/fullscreen-invariants-test build/kde-svg-test build/mkd-cli-test build/mkd-install-test build/mkd-lifecycle-test build/menu-session-test build/menubar-bar-test build/menubar-control-port-test build/menubar-events-test build/menubar-fade-test build/menubar-status-test build/menubar-style-test build/native-overview-test build/notification-owner-test build/owner-record-test build/panel-background-test build/panel-gpu-test build/panel-installed-test build/panel-material-test build/panel-preview-test build/panel-process-test build/panel-retirement-test build/panel-reveal-live-test build/popup-hold-test build/popup-menu-test build/popup-place-test build/preview-test build/root-task-port-test build/runtime-ctl-test build/runtime-unload-test build/server-unload-test build/status-accessibility-runtime-test build/status-banner-test build/status-bitmap-test build/status-extended-input-test build/status-launch-test build/status-lifecycle-test build/status-order-runtime-test build/status-owners-c-test build/status-pixels-test build/status-transport-app-test build/status-transport-test build/style-cache-test build/theme-switch-c-test build/theme-test build/windowserver-replace-test
$(HELPER_TEST_BINS): tests/helpers.h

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
C99S_OBJS := build/clock.o build/code-page.o build/dock-call.o build/host-state.o build/image-uuid.o build/minimize-targets.o build/server-settings.o build/status-discovery.o build/task-port.o build/tray-layout.o build/universal-owner.o build/update-schedule.o build/window-query.o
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
build/universal-owner.o:
	$(C99S) -c tests/universal-owner.c -o $@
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

SIMPLE_TESTS := test-asset-path test-background-layers test-dock-floor-background test-buttons-contract test-menu-status-code test-menubar-style test-tray-grid test-work-area test-owner-record test-status-transport test-tray-sound test-tray-playing test-tray-keyboard test-status-pixels test-popup-menu test-popup-place test-status-canvas test-popup-hold test-menu-session test-menu-context test-code-page test-image-uuid test-windowserver-replace test-status-bitmap test-icon-bitmap test-finder-contract test-status-tracking-input test-panel-material test-dock-ownership test-native-overview
SIMPLE_STANDALONE_TESTS := test-folder-watch test-preview
.PHONY: $(SIMPLE_TESTS) $(SIMPLE_STANDALONE_TESTS)
$(SIMPLE_TESTS) $(SIMPLE_STANDALONE_TESTS): test-%: build/%-test
	./build/$*-test
build/background-layers-test build/buttons-restore-old-sdk-probe build/code-page-test build/dock-floor-background-test build/exit-wait-test build/finder-contract-test build/folder-watch-test build/icon-bitmap-test build/image-uuid-test build/inject-smoke-loader build/inject-smoke-runtime.dylib build/inject-smoke-target build/menu-context-test build/menu-panel.o build/menu-session-test build/menu-status-code-test build/menubar-fade-import-test build/menubar-fade-test build/notification-owner-test build/kde-svg-test build/overview-wallpaper.dylib build/owner-record-test build/panel-gpu-test build/panel-background-test build/panel-material-test build/popup-hold-test build/popup-menu-test build/popup-place-test build/status-accessibility-runtime-test build/status-banner-test build/status-bitmap-test build/status-launch-test build/status-lifecycle-test build/status-notice-live-test build/status-pixels-test build/status-tracking-input-test build/status-transport-app-test build/status-transport-test build/tray-applets-test build/tray-battery-test build/tray-expander-test build/tray-grid-test build/tray-keyboard-test build/tray-playing-test build/tray-sound-test build/window-events-live-test build/work-area-test: | build

.PHONY: test-smoke
test-smoke: build/dock-retirement-client
	pgrep -fl 'panel-items panel'
	mkd -p -s
	luajit tests/dock-minimize.lua
