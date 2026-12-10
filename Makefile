# One build tree for every mak4 component. Outputs go to build/.
.DEFAULT_GOAL := all
# Injected dylibs must be arm64e (boot-args -arm64e_preview_abi).
ARCH := $(shell uname -m | sed 's/^arm64$$/arm64e/')
# Injected images are loaded by content hash and a loaded image stays mapped, so a rebuild of
# the same source must give the same bytes: clang's loop vectorizer orders some lanes
# differently from run to run, and the linked debug map names clang's temporary objects.
CACHE_LIBS := -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -lz
C99 := $(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra
C99S := $(C99) -Wdeclaration-after-statement
OBJC := $(C99) -fobjc-arc
OBJCS := $(C99S) -fobjc-arc
build:
	@mkdir -p $@

CORE_HELPERS := build/mak4-root build/appicon-core build/foldericon-core build/dock-call build/mak4-inject build/mak4-reclaim build/mak4-windowserver build/window-buttons build/mak4-thumbnail
CORES := build/mak4 $(CORE_HELPERS)
build/runtime-ctl.o build/runtime-ctl-test \
    build/mak4-windowserver build/windowserver-replace-test: src/digest.h

# Media thumbnails for files Quick Look cannot open, from FFmpeg's libraries
# (the host architecture: Homebrew builds them without arm64e).
build/mak4-thumbnail: src/thumbnail.c | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement src/thumbnail.c $$(pkg-config --cflags --libs libavformat libavcodec libavutil libswscale) -framework CoreFoundation -framework CoreGraphics -framework ImageIO -o $@
DYLIBS := build/overview-wallpaper.dylib build/dock-tile.dylib build/dock-background.dylib build/dock-services.dylib build/menubar.dylib build/finder-preview.dylib build/window-buttons.dylib

.PHONY: all production install cores dylibs test clean

.PHONY: test-suite test-lifetimes-run
test: all
	+luajit tests/time-budget.lua 10 "test-lifetimes test-panel-preview" -- $(MAKE) test-lifetimes-run AUTO_INSTALL=0
	$(MAKE) -j5 test-suite AUTO_INSTALL=0
PREFIX ?= $(or $(HOMEBREW_PREFIX),$(shell cat build/.install-prefix 2>/dev/null),/usr/local)
PANEL_RUNTIME = build/panel-session build/panel-items build/menubar-bar build/menubar-bar.dylib build/menubar-status build/menubar-status.dylib build/top-windows
EXPORTERS = build/panel-export build/tasks-export build/buttons-export build/aurorae-export build/icon-export build/icon-lookup build/svg-filter
# Installed artifacts only. Probes, benchmarks and test dylibs stay in build/.
PRODUCTION_ARTIFACTS = $(CORES) $(DYLIBS) $(PANEL_RUNTIME) $(EXPORTERS) build/mak4-dockd
production: cores dylibs assets $(PANEL_RUNTIME) $(EXPORTERS) assets/tasks/pieces.tsv assets/panel/solid/pieces.tsv build/mak4-dockd
.PHONY: manuals
manuals:
	@if command -v quire >/dev/null && test -d docs; then quire sync >/dev/null; fi
all: production build/mak4-install
	@if test -f build/.install-prefix && test "$(AUTO_INSTALL)" != 0; then if command -v quire >/dev/null && test -d docs; then quire sync >/dev/null; fi; build/mak4-install "$$(cat build/.install-prefix)"; fi
install: production build/mak4-install manuals
	build/mak4-install "$(PREFIX)" "$(DESTDIR)"
cores: $(CORES)
dylibs: $(DYLIBS)

# --- icon-cache cores (client binaries, admin writes happen at run time) ---
build/icon-cache.o: src/icon-cache.c src/icon-cache.h src/icon-bitmap.h src/asset-path.h src/digest.h src/image.h src/kde-core.h src/objc.h src/util.h | build
	$(C99S) -c src/icon-cache.c -o $@
build/appicon-core: src/appicon.c src/icon-cache.h src/icon-bitmap.h src/image.h src/util.h src/util.c build/icon-cache.o build/icon-bitmap.o build/kde-core.o | build
	$(C99S) src/appicon.c src/util.c build/icon-cache.o build/icon-bitmap.o build/kde-core.o $(CACHE_LIBS) -o $@
build/foldericon-core: src/foldericon.c src/icon-cache.h src/icon-bitmap.h src/util.h src/util.c build/icon-cache.o build/icon-bitmap.o build/kde-core.o | build
	$(C99S) src/foldericon.c src/util.c build/icon-cache.o build/icon-bitmap.o build/kde-core.o $(CACHE_LIBS) -o $@

# --- injected dylibs (native loads; LLDB for Finder launch-time loading) ---
build/menubar-bar build/menubar-status: src/menubar/control-client.h
build/menubar-status.dylib build/menubar-status-test.dylib build/menubar-status-test: src/panel/tray-grid.h build/tray-metrics.o
build/menubar-bar.dylib build/menubar-bar-test build/panel-items: src/panel/applet-hover.h src/panel/icon-highlight.h
build/panel-items: src/panel/window-moves.h build/window-moves.o src/menubar/spaces.h src/menubar/skylight-build.h src/panel/window-events.h
build/panel-items: src/menubar/reveal-state.h
build/window-events-live-test: tests/window-events-live.c src/panel/window-events.h build/window-events.o build/objc-try.o
	$(C99S) -fblocks -fexceptions tests/window-events-live.c build/window-events.o build/objc-try.o -framework AppKit -lobjc -o $@
.PHONY: test-window-events test-native-menu-frames
test-window-events: build/window-events-live-test
	./build/window-events-live-test
test-native-menu-frames: test-window-events
build/dock-tile.dylib: src/dock/tile.c src/image.h src/dock/port.h src/objc.h src/inject/unload.h src/inject/calls.h build/calls.o | build
	$(C99) -dynamiclib -Wl,-S $< build/calls.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -o $@
build/import-page.o: src/dock/import-page.c src/dock/import-page.h src/menubar/code-page.h
build/calls.o: src/inject/calls.c src/inject/calls.h
build/dock-lifecycle.o: src/dock/lifecycle.c src/dock/lifecycle.h src/dock/dock-objc.h src/dock/import-page.h src/inject/calls.h
build/frame-gate.o: src/dock/frame-gate.c src/dock/frame-gate.h src/dock/dock-objc.h src/dock/minimize-target.h src/dock/import-page.h src/dock/lifecycle.h src/inject/calls.h
build/background-layers.o: src/dock/background-layers.c src/dock/background-layers.h
build/background-layers-test: tests/background-layers.m build/background-layers.o
	$(OBJC) $< build/background-layers.o -framework QuartzCore -framework Foundation -framework CoreGraphics -o $@
build/floor-producer.o: src/dock/floor-producer.c src/dock/floor-producer.h src/dock/background-layers.h src/menubar/code-page.h src/menubar/image-uuid.h src/objc.h
build/dock-frame.o: src/dock/frame.c src/dock/frame.h src/dock/frame-piece.h src/image.h
build/dock-background.o: src/dock/background.c src/dock/dock-objc.h src/dock/background-layers.h src/dock/floor-producer.h src/dock/frame-gate.h src/dock/frame.h src/dock/lifecycle.h src/dock/menubar-fade.h src/dock/minimize-target.h src/dock/port.h src/dock/server-handoff.h src/inject/calls.h src/inject/unload.h src/objc.h src/objc-hook.h build/objc-try.o | build
	$(C99) -fno-vectorize -fexceptions -c $< -o $@.c.o
	ld -r -arch $(ARCH) $@.c.o build/objc-try.o -o $@
	rm -f $@.c.o
build/dock-background.dylib: build/dock-background.o build/dock-frame.o build/server-handoff.o build/handoff-protocol.o build/background-layers.o build/floor-producer.o build/frame-piece.o build/menubar-fade.o build/fade-channel.o build/import-page.o build/frame-gate.o build/minimize-target.o build/code-page.o build/image-uuid.o build/dock-lifecycle.o build/calls.o | build
	$(CC) -arch $(ARCH) -dynamiclib -fno-vectorize -Wl,-S $(filter-out %.h,$^) $(CACHE_LIBS) -o $@
build/dock-floor-background-test: tests/dock-floor-background.c src/dock/background.c src/dock/dock-objc.h src/dock/background-layers.h src/dock/floor-producer.h src/dock/frame-gate.h src/dock/frame.h src/dock/lifecycle.h src/dock/menubar-fade.h src/dock/minimize-target.h src/dock/port.h src/dock/server-handoff.h src/inject/calls.h src/inject/unload.h src/objc.h src/objc-hook.h build/dock-frame.o build/background-layers.o build/floor-producer.o build/frame-piece.o build/code-page.o build/image-uuid.o build/calls.o build/objc-try.o | build
	$(C99) -fno-vectorize -fexceptions $< build/dock-frame.o build/background-layers.o build/floor-producer.o build/frame-piece.o build/code-page.o build/image-uuid.o build/calls.o build/objc-try.o $(CACHE_LIBS) -framework Foundation -framework QuartzCore -o $@
test-dock-floor-background: assets/panel/pieces.tsv
test-suite: test-dock-floor-background test-background-layers
build/dock-retirement-probe.dylib: scripts/dock-retirement-probe.c scripts/probe-helpers.h src/objc.h | build
	$(C99) -dynamiclib scripts/dock-retirement-probe.c -framework CoreFoundation -framework CoreGraphics -lobjc -o $@
	codesign --force --sign - $@
build/dock-retirement-client: tests/dock-retirement-client.c | build
	$(C99S) tests/dock-retirement-client.c -framework AppKit -lobjc -o $@
build/dock-autohide-probe: scripts/dock-autohide-probe.c | build
	$(C99) scripts/dock-autohide-probe.c -o $@

.PHONY: test-dock-retirement-live
test-dock-retirement-live: build/dock-retirement-probe.dylib build/dock-retirement-client build/dock-reservation-probe build/dock-autohide-probe
	luajit tests/dock-retirement.lua

.PHONY: test-dock-minimize-live
test-dock-minimize-live: build/dock-retirement-client
	luajit tests/dock-minimize.lua
build/dock-services.dylib: src/dock/services.c src/dock/port.h src/inject/unload.h | build
	$(C99) -dynamiclib -Wl,-S $< -framework CoreFoundation -lobjc -o $@
build/dock-client-probe: scripts/dock-client-probe.c src/dock/registration-protocol.h build/registration-protocol.o build/native-dock-spaces.o src/dock/native-spaces.h build/native-dock-geometry.o src/dock/native-geometry.h src/menubar/skylight-build.h | build
	$(C99S) -Wno-deprecated-declarations scripts/dock-client-probe.c build/registration-protocol.o build/native-dock-spaces.o build/native-dock-geometry.o -framework AppKit -lobjc -o $@
build/dock-label-redirect.dylib: scripts/dock-label-redirect.c scripts/probe-helpers.h | build
	$(C99) -dynamiclib scripts/dock-label-redirect.c -o $@
build/mak4-dockd: src/dock/compat-daemon.c build/handoff-protocol.o src/dock/handoff-protocol.h src/dock/preference-protocol.h build/preference-protocol.o src/dock/registration-protocol.h build/registration-protocol.o build/native-dock-spaces.o src/dock/native-spaces.h build/native-dock-geometry.o src/dock/native-geometry.h src/menubar/skylight-build.h build/spring-preferences.o src/dock/spring-preferences.h build/label-protocol.o src/dock/label-protocol.h | build
	$(C99S) -fblocks src/dock/compat-daemon.c build/handoff-protocol.o build/registration-protocol.o build/preference-protocol.o build/label-protocol.o build/spring-preferences.o build/native-dock-spaces.o build/native-dock-geometry.o -framework CoreFoundation -framework ApplicationServices -lbsm -o $@
build/dock-daemon-contract: tests/dock-daemon.c src/dock/preference-protocol.h build/preference-protocol.o src/dock/registration-protocol.h build/registration-protocol.o build/native-dock-spaces.o src/dock/native-spaces.h build/native-dock-geometry.o src/dock/native-geometry.h src/menubar/skylight-build.h build/spring-preferences.o src/dock/spring-preferences.h build/label-protocol.o src/dock/label-protocol.h | build
	$(C99S) -Wno-deprecated-declarations tests/dock-daemon.c build/registration-protocol.o build/preference-protocol.o build/label-protocol.o build/spring-preferences.o build/native-dock-spaces.o build/native-dock-geometry.o -framework Foundation -framework ApplicationServices -lobjc -o $@

.PHONY: test-dock-daemon
test-dock-daemon: build/mak4-dockd build/dock-daemon-contract build/dock-client-probe build/dock-label-redirect.dylib
	./build/dock-daemon-contract "$(CURDIR)/build/mak4-dockd" "$(CURDIR)/build/dock-client-probe" "$(CURDIR)/build/dock-label-redirect.dylib"
build/dock-badges.o: src/panel/dock-badges.c src/panel/dock-badges.h
build/dock-menu-test: tests/dock-menu.c build/dock-items.o build/app-menu.o build/task-port.o build/dock-options.o build/app-windows.o build/dock-spaces.o src/panel/dock-items.h src/panel/dock-options.h src/dock/app-menu.h src/panel/app-windows.h src/panel/dock-spaces.h build/task-model.o build/launch-environment.o build/app-activate.o build/window-spaces.o | build
	$(C99S) tests/dock-menu.c build/dock-items.o build/app-menu.o build/task-port.o build/dock-options.o build/app-windows.o build/dock-spaces.o build/task-model.o build/launch-environment.o build/app-activate.o build/window-spaces.o -framework AppKit -framework ApplicationServices -lobjc -o $@

.PHONY: test-dock-menu
test-dock-menu: build/dock-menu-test
	./build/dock-menu-test
test-suite: test-dock-menu
build/folder-artwork.o: src/finder/artwork.c src/finder/artwork.h src/image.h
build/finder-preview.o: src/finder/preview.c src/finder/artwork.h src/finder/factory.h src/finder/image.h src/finder/watch.h src/dock/port.h src/inject/unload.h src/image.h src/objc.h build/objc-try.o | build
	$(C99) -fno-vectorize -fexceptions -c $< -o $@.c.o
	ld -r -arch $(ARCH) $@.c.o build/objc-try.o -o $@
	rm -f $@.c.o
build/finder-preview.dylib: build/finder-preview.o build/folder-artwork.o build/folder-watch.o build/folder-factory.o build/folder-image.o build/icon-bitmap.o | build
	$(CC) -arch $(ARCH) -dynamiclib -fno-vectorize -Wl,-S $(filter %.o,$^) $(CACHE_LIBS) -framework QuickLook -framework CoreServices -o $@
build/folder-watch-test: tests/folder-watch.c tests/helpers.h src/finder/watch.h build/folder-watch.o
	$(C99S) $< build/folder-watch.o -framework CoreServices -o $@
build/runtime-unload-test: tests/runtime-unload.c | build
	$(C99S) tests/runtime-unload.c -framework AppKit -lobjc -o $@

.PHONY: test-runtime-unload
UNLOAD_TESTS := test-unload-bar test-unload-status test-unload-buttons test-unload-preview test-unload-services test-unload-tile test-unload-background
LIFETIME_TESTS := test-runtime-unload test-server-unload test-folder-watch test-preview test-status-launch test-panel-process
test-lifetimes-run: test-runtime-unload
	+$(MAKE) -j5 $(filter-out test-runtime-unload,$(LIFETIME_TESTS)) test-panel-preview AUTO_INSTALL=0
test-runtime-unload: build/runtime-unload-test build/menubar-bar.dylib build/menubar-status.dylib build/window-buttons.dylib build/finder-preview.dylib build/dock-services.dylib build/dock-tile.dylib build/dock-background.dylib
	+luajit tests/time-budget.lua 5 test-runtime-unload -- $(MAKE) -j10 $(UNLOAD_TESTS) AUTO_INSTALL=0

.PHONY: $(UNLOAD_TESTS)
test-unload-bar: build/runtime-unload-test build/menubar-bar.dylib
	MAK4_PANEL_CHANNEL=unload-bar ./build/runtime-unload-test build/menubar-bar.dylib mak4_menubar_bar_call restore tests/bar-unload
test-unload-status: build/runtime-unload-test build/menubar-status.dylib
	MAK4_PANEL_CHANNEL=unload-status ./build/runtime-unload-test build/menubar-status.dylib mak4_menubar_status_call restore tests/status-unload
test-unload-buttons: test-unload-buttons-restore test-unload-buttons-release
test-unload-buttons-restore: build/runtime-unload-test build/window-buttons.dylib
	./build/runtime-unload-test build/window-buttons.dylib mak4_buttons_call restore assets/buttons
test-unload-buttons-release: build/runtime-unload-test build/window-buttons.dylib
	./build/runtime-unload-test build/window-buttons.dylib mak4_buttons_call release assets/buttons

.PHONY: test-resident-unload
build/unload-fence-test: tests/unload-fence.c src/inject/unload.h | build
	$(C99) $< -framework CoreFoundation -o $@
test-resident-unload: build/unload-fence-test build/runtime-unload-test build/menubar-bar.dylib build/menubar-status.dylib $(DYLIBS)
	./build/unload-fence-test
	+MAK4_TEST_RESIDENT=1 $(MAKE) -j5 $(UNLOAD_TESTS) AUTO_INSTALL=0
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
LIFETIME_FIXTURES = build/runtime-unload-test build/window-buttons.dylib build/finder-preview.dylib build/dock-services.dylib build/dock-tile.dylib build/dock-background.dylib build/server-unload-test build/menubar.dylib build/folder-watch-test build/preview-test build/status-launch-test build/panel-session build/panel-process-fixture
test: $(LIFETIME_FIXTURES) build/panel-preview-test
test-lifetimes: $(LIFETIME_FIXTURES)
	+luajit tests/time-budget.lua 10 test-lifetimes -- $(MAKE) -j5 $(LIFETIME_TESTS) AUTO_INSTALL=0
build/window-buttons.dylib: src/buttons/runtime.c src/buttons/contract.c src/buttons/contract.h src/buttons/metrics.h src/dock/port.h src/image.h src/objc.h src/inject/unload.h | build
	$(C99) -dynamiclib -Wl,-S src/buttons/runtime.c src/buttons/contract.c -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -o $@
build/buttons-contract-test: tests/buttons-contract.c src/buttons/contract.c src/buttons/contract.h src/buttons/metrics.h | build
	$(C99S) tests/buttons-contract.c src/buttons/contract.c -framework AppKit -lobjc -o $@
build/buttons-restore-probe: scripts/buttons-restore-probe.c scripts/probe-helpers.h | build
	$(C99S) scripts/buttons-restore-probe.c -framework AppKit -framework QuartzCore -lobjc -o $@

.PHONY: probe-buttons-restore
probe-buttons-restore: build/buttons-restore-probe
	@mkdir -p build/probe
	./build/buttons-restore-probe "$(PREFIX)/libexec/mak4/build/window-buttons.dylib" "$(PREFIX)/libexec/mak4/assets/buttons" > build/probe/buttons-restore.txt

SERVER_OBJECTS := build/image-uuid.o build/menu-output.o build/code-page.o build/menu-status.o build/menu-visibility.o build/companions.o build/companion-trace.o build/reveal-notice.o build/reveal-state.o build/kawase.o build/filter-chain.o build/calls.o build/window-drag.o build/server-channel.o
build/filter-chain.o: src/menubar/filter-chain.c src/menubar/filter-chain.h
build/kawase.o: src/menubar/kawase.c src/menubar/code-page.h src/menubar/kawase.h src/menubar/filter-chain.h src/inject/calls.h | build
	clang -arch $(ARCH) -std=c99 -g -O2 -Wall -Wextra -c $< -o $@
SERVER_PATCH_OBJECTS := build/server-skylight.o build/server-companions.o build/server-visibility.o build/server-menu-status.o build/server-outputs.o
SERVER_OBJECTS += build/menu-context.o build/menu-status-code.o $(SERVER_PATCH_OBJECTS) build/server-runtime.o
build/server-skylight.o: src/menubar/server-skylight.c src/menubar/server-skylight.h src/menubar/image-uuid.h
build/server-companions.o: src/menubar/server-companions.c src/menubar/server-companions.h src/menubar/server-skylight.h src/menubar/companion-trace.h src/menubar/companions.h src/menubar/reveal-notice.h
build/server-visibility.o: src/menubar/server-visibility.c src/menubar/server-visibility.h src/menubar/server-companions.h src/menubar/server-skylight.h src/menubar/code-page.h src/menubar/companion-trace.h src/menubar/companions.h src/menubar/menu-visibility.h src/menubar/reveal-notice.h
build/server-menu-status.o: src/menubar/server-menu-status.c src/menubar/server-menu-status.h src/menubar/server-skylight.h src/menubar/menu-status.h src/menubar/menu-status-code.h
build/server-outputs.o: src/menubar/server-outputs.c src/menubar/server-outputs.h src/menubar/server-companions.h src/menubar/server-menu-status.h src/menubar/server-visibility.h src/menubar/server-skylight.h src/menubar/code-page.h src/menubar/companion-trace.h src/menubar/companions.h src/menubar/menu-context.h src/menubar/menu-output.h src/menubar/menu-status.h src/menubar/menu-visibility.h src/menubar/reveal-notice.h
build/server-runtime.o: src/menubar/runtime.c src/menubar/kawase.h src/menubar/server-channel.h src/menubar/server-outputs.h src/menubar/server-skylight.h src/menubar/window-drag.h
$(SERVER_PATCH_OBJECTS) build/server-runtime.o: | build
	$(C99S) -fno-vectorize -fblocks -c $< -o $@
build/menu-status-code.o: src/menubar/menu-status-code.c src/menubar/code-page.h src/menubar/menu-status-code.h src/menubar/menu-status.h
build/menu-status-code-test: tests/menu-status-code.c build/menu-status-code.o build/menu-status.o build/menu-context.o build/code-page.o
	$(C99) tests/menu-status-code.c build/menu-status-code.o build/menu-status.o build/menu-context.o build/code-page.o -o $@
build/menubar.dylib: $(SERVER_OBJECTS) | build
	$(CC) -arch $(ARCH) -dynamiclib -Wl,-S $(SERVER_OBJECTS) -framework CoreFoundation -framework CoreGraphics -framework IOSurface -Wl,-exported_symbol,_menubar_run -Wl,-exported_symbol,_mak4_menubar_rearm -framework Metal -framework Foundation -o $@

# Status item models.
STATUS_MODELS := build/status-order-key.o build/status-lifecycle.o build/status-model.o build/status-model-layout.o build/status-model-notify.o build/status-contract.o build/status-order.o build/status-accessibility.o build/status-ax-target.o build/popup-content.o
build/status-model.o: src/menubar/status-model.c src/menubar/status-model.h src/menubar/status-contract.h src/menubar/status-model-layout.h src/menubar/status-model-notify.h
build/status-model-notify.o: src/menubar/status-model-notify.c src/menubar/status-model-notify.h | build
	$(C99S) -fexceptions -c src/menubar/status-model-notify.c -o $@
build/status-model-layout.o: src/menubar/status-model-layout.c src/menubar/status-model-layout.h src/menubar/status-model.h
build/popup-content.o: src/menubar/popup-content.c src/menubar/popup-content.h src/menubar/popup-place.h src/objc.h
build/status-order.o: src/menubar/status-order.c src/menubar/status-order.h
build/status-contract.o: src/menubar/status-contract.c src/menubar/status-contract.h

# Front end, root commands after one password, and peak RSS for the run summary.
MAK4_DEPS := src/mak4.c src/asset-path.h src/bundle.h build/bundle.o src/report.h build/report.o src/runtime-ctl.h build/runtime-ctl.o build/dock-call-host.o src/status-owners.h build/status-owners.o src/icons.c src/icons.h src/theme.c src/theme.h src/theme-switch.h build/theme-switch.o build/kde-core.o build/cache-publish.o src/command.h src/util.c src/util.h src/arg.h src/panel/process.c src/panel/process.h
MAK4_LIBS := -framework ApplicationServices -framework CoreFoundation -framework CoreGraphics -framework Foundation -lobjc -lz
build/bundle.o: src/bundle.c src/bundle.h src/digest.h src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c src/bundle.c -o $@
build/report.o: src/report.c src/report.h src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c src/report.c -o $@
build/runtime-ctl.o: src/runtime-ctl.c src/runtime-ctl.h src/dock/call.h src/digest.h src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c src/runtime-ctl.c -o $@
build/dock-call-host.o: src/dock/call.c src/dock/call.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c src/dock/call.c -o $@
build/status-owners.o: src/status-owners.c src/status-owners.h src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c src/status-owners.c -o $@
build/theme-switch.o: src/theme-switch.c src/theme-switch.h src/theme.h src/asset-path.h src/cache-publish.h src/kde-core.h src/objc.h src/panel/process.h src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c src/theme-switch.c -o $@
build/mak4-runtime: tests/runtime-ctl-main.c src/runtime-ctl.h build/runtime-ctl.o build/dock-call-host.o src/util.c src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/runtime-ctl-main.c build/runtime-ctl.o build/dock-call-host.o src/util.c -framework CoreFoundation -o $@
build/mak4: $(MAK4_DEPS) build/mak4.bundle | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement src/mak4.c src/icons.c src/theme.c build/bundle.o build/report.o build/runtime-ctl.o build/dock-call-host.o build/status-owners.o build/theme-switch.o build/kde-core.o build/cache-publish.o src/util.c src/panel/process.c -Wl,-sectcreate,__DATA,__mak4bundle,build/mak4.bundle $(MAK4_LIBS) -o $@
	codesign --force --sign - $@
build/mak4-cli-test: tests/mak4-cli.c $(MAK4_DEPS) | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/mak4-cli.c src/icons.c src/theme.c build/bundle.o build/report.o build/runtime-ctl.o build/dock-call-host.o build/status-owners.o build/theme-switch.o build/kde-core.o build/cache-publish.o src/util.c src/panel/process.c $(MAK4_LIBS) -o $@
build/mak4-lifecycle-test: tests/mak4-lifecycle.c $(MAK4_DEPS) | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/mak4-lifecycle.c src/icons.c src/theme.c build/bundle.o build/report.o build/runtime-ctl.o build/dock-call-host.o build/status-owners.o build/theme-switch.o build/kde-core.o build/cache-publish.o src/util.c src/panel/process.c $(MAK4_LIBS) -o $@
build/mak4-elevation-test: tests/mak4-elevation.c $(MAK4_DEPS) | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/mak4-elevation.c src/icons.c src/theme.c build/bundle.o build/report.o build/runtime-ctl.o build/dock-call-host.o build/status-owners.o build/theme-switch.o build/kde-core.o build/cache-publish.o src/util.c src/panel/process.c $(MAK4_LIBS) -o $@
build/theme-test: tests/theme.c $(MAK4_DEPS) | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/theme.c src/icons.c src/theme.c build/bundle.o build/report.o build/runtime-ctl.o build/dock-call-host.o build/status-owners.o build/theme-switch.o build/kde-core.o build/cache-publish.o src/util.c src/panel/process.c $(MAK4_LIBS) -o $@
.PHONY: test-cli test-install test-standalone-binary
test-cli: build/mak4-cli-test build/mak4-lifecycle-test build/theme-test
	./build/mak4-cli-test
	./build/mak4-lifecycle-test
	./build/theme-test
build/mak4-install-test: tests/mak4-install.c src/install.c src/asset-path.h src/util.c src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/mak4-install.c src/util.c -o $@
test-install: build/mak4-install-test
	./build/mak4-install-test
build/standalone-binary-test: tests/standalone-binary.c tests/helpers.h src/util.c src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/standalone-binary.c src/util.c -o $@
test-standalone-binary: build/standalone-binary-test build/mak4
	./build/standalone-binary-test "$(CURDIR)/build/mak4"
build/asset-path-test: tests/asset-path.c tests/helpers.h src/asset-path.h src/util.c src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/asset-path.c src/util.c -o $@
build/theme-switch-c-test: tests/theme-switch-c.c tests/helpers.h src/theme-switch.c src/theme-switch.h src/theme.h src/asset-path.h src/cache-publish.h src/kde-core.h src/objc.h src/panel/process.c src/panel/process.h src/panel/exit-wait.h src/util.c src/util.h build/kde-core.o build/cache-publish.o | build
	$(C99S) tests/theme-switch-c.c src/util.c src/panel/process.c build/kde-core.o build/cache-publish.o -framework CoreFoundation -framework Foundation -lobjc -lz -o $@
.PHONY: test-theme-switch-c
test-theme-switch-c: build/theme-switch-c-test
	./build/theme-switch-c-test
test-suite: test-cli test-install test-standalone-binary test-asset-path test-theme-switch-c
build/mak4-root: src/root.c src/inject/task-port.h src/inject/entitlements.plist | build
	$(C99S) src/root.c -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/root-task-port-test: tests/root-task-port.c src/root.c src/inject/task-port.h build/task-port.o tests/inject-reclaim-probe.plist | build
	$(C99S) tests/root-task-port.c build/task-port.o -o $@
	codesign --force --sign - --entitlements tests/inject-reclaim-probe.plist $@
.PHONY: test-root-task-port
test-root-task-port: build/root-task-port-test build/mak4-root
	./build/root-task-port-test "$(CURDIR)/build/mak4-root"
test-suite: test-root-task-port
.PHONY: test-elevation
test-elevation: build/mak4-elevation-test
	./build/mak4-elevation-test
build/mak4-install: src/install.c src/asset-path.h src/util.c src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement src/install.c src/util.c -o $@
build/mak4-windowserver: src/windowserver.c src/util.c src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement src/windowserver.c src/util.c -o $@
build/report-test: tests/report.c src/report.c src/report.h tests/helpers.h src/util.c src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/report.c src/util.c -o $@
.PHONY: test-report
test-report: build/report-test
	./build/report-test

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
# them is generated into assets/ (gitignored) when missing. Needs librsvg, cairo,
# and rsvg-convert.
#   oxygen        Plasma theme, colours, look-and-feel   (panel frame)
#   oxygen-icons  the icon theme                         (tray icons, folder icon)
#   libplasma     Plasma 6.8.4 panel geometry            (panel layout)
VENDOR_DIR ?= $(shell if [ -d vendor/oxygen ]; then echo vendor; else c=$$(git rev-parse --git-common-dir 2>/dev/null); if [ -n "$$c" ] && [ -d "$$c/../vendor/oxygen" ]; then echo "$$(cd "$$c/.." && pwd)/vendor"; else echo vendor; fi; fi)
KDE_SOURCES := $(VENDOR_DIR)/oxygen=https://invent.kde.org/plasma/oxygen.git@refs/tags/v6.8.4 \
               $(VENDOR_DIR)/oxygen-icons=https://invent.kde.org/frameworks/oxygen-icons.git@refs/tags/v6.32.0 \
               $(VENDOR_DIR)/libplasma=https://invent.kde.org/plasma/libplasma.git@refs/tags/v6.8.4
.PHONY: kde-sources update-kde-sources assets
# The artwork's sources: the Plasma theme and colour scheme come from THEME_SOURCE,
# the icon theme from ICON_THEME. Changing any of them regenerates assets/.
THEME_SOURCE ?= $(VENDOR_DIR)/oxygen
PLASMA_THEME ?= oxygen
ICON_THEME ?= $(VENDOR_DIR)/oxygen-icons
COLOR_SCHEME ?= Oxygen
# An Aurorae decoration directory for the window buttons; empty draws Oxygen's.
DECORATION ?=
PLASMA_DIR := $(THEME_SOURCE)/desktoptheme/$(PLASMA_THEME)
COLOR_FILE := $(THEME_SOURCE)/color-schemes/$(COLOR_SCHEME).colors
THEME_ENV := PLASMA_DIR="$(PLASMA_DIR)" ICON_DIR="$(ICON_THEME)" COLOR_FILE="$(COLOR_FILE)" MAK4_VENDOR_DIR="$(VENDOR_DIR)"
THEME_KEY := $(PLASMA_DIR) $(ICON_THEME) $(COLOR_FILE) $(DECORATION)
# KSvg falls back to Breeze for artwork a theme does not ship (Breeze Light and Dark
# carry only colours), and recolours stylesheets with the theme's colours, or the
# selected colour scheme for a theme without them.
FALLBACK_DIR := $(VENDOR_DIR)/libplasma/src/desktoptheme/breeze
theme_svg = $(firstword $(wildcard $(PLASMA_DIR)/$(1)) $(FALLBACK_DIR)/$(1))
THEME_COLORS := $(firstword $(wildcard $(PLASMA_DIR)/colors $(COLOR_FILE)))
$(shell mkdir -p build; [ "$$(cat build/theme.stamp 2>/dev/null)" = "$(THEME_KEY)" ] || echo "$(THEME_KEY)" >build/theme.stamp)
kde-sources:
	@for s in $(KDE_SOURCES); do dir=$${s%%=*}; spec=$${s#*=}; [ -d $$dir ] && continue; \
	  echo "Fetching $$dir"; mkdir -p $$(dirname $$dir) && git init -q $$dir && git -C $$dir remote add origin $${spec%@*} && \
	  git -C $$dir fetch -q --depth 1 origin $${spec##*@} && git -C $$dir checkout -q FETCH_HEAD || { rm -rf $$dir; exit 1; }; done
ASSETS := assets/panel/pieces.tsv assets/panel/solid/pieces.tsv \
          assets/buttons/close_active@2x.png \
          assets/tray/colors assets/icons/places/folder/256.png assets/tasks/pieces.tsv
assets: $(ASSETS)
BUNDLE_ARTIFACTS = $(CORE_HELPERS) $(DYLIBS) $(PANEL_RUNTIME) $(EXPORTERS) build/mak4-dockd
build/mak4-pack: src/pack.c src/bundle.h src/digest.h src/util.c src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement src/pack.c src/util.c -lz -o $@
build/mak4.bundle: build/mak4-pack $(BUNDLE_ARTIFACTS) $(ASSETS) \
    $(wildcard config/* themes/* profiles/*) | build
	./build/mak4-pack $@ $(BUNDLE_ARTIFACTS) config themes profiles assets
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
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $$(pkg-config --cflags librsvg-2.0 cairo) -c src/kde-svg.c -o $@
build/panel-export: src/dock/export.c src/kde-svg.h src/kde-core.h src/util.h src/util.c build/kde-svg.o build/kde-core.o | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $$(pkg-config --cflags librsvg-2.0 cairo) src/dock/export.c src/util.c build/kde-svg.o build/kde-core.o $$(pkg-config --libs librsvg-2.0 cairo) -lz -o $@
assets/panel/pieces.tsv: build/panel-export build/theme.stamp | kde-sources
	./build/panel-export $(call theme_svg,widgets/panel-background.svg) assets/panel $(THEME_COLORS)
	cp $(firstword $(wildcard $(PLASMA_DIR)/plasmarc) $(FALLBACK_DIR)/plasmarc) assets/panel/plasmarc
# The opaque panel pixels Plasma cross-fades in as panelOpacity rises (Panel.qml:166-180):
# solid/widgets/panel-background.svg is the same frame without the themed 70% body opacity, and
# keeps the theme's solid/ override convention inside the panel assets directory.
assets/panel/solid/pieces.tsv: build/panel-export build/theme.stamp | kde-sources
	svg="$(PLASMA_DIR)/solid/widgets/panel-background.svg"; [ -f "$$svg" ] || svg="$(FALLBACK_DIR)/solid/widgets/panel-background.svg"; ./build/panel-export "$$svg" assets/panel/solid $(THEME_COLORS)

build/buttons-export: src/buttons/export.c src/buttons/metrics.h src/image.h src/kde-core.h src/util.h src/util.c build/kde-core.o | build
	$(C99S) src/buttons/export.c src/util.c build/kde-core.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lz -o $@
assets/buttons/close_active@2x.png: $(if $(DECORATION),build/aurorae-export,build/buttons-export) build/theme.stamp
	$(if $(DECORATION),./build/aurorae-export "$(DECORATION)",./build/buttons-export) assets/buttons $(if $(DECORATION),$(THEME_COLORS),$(if $(filter Oxygen,$(COLOR_SCHEME)),,$(THEME_COLORS)))
build/aurorae-export: src/buttons/aurorae-export.c src/buttons/metrics.h src/kde-svg.h src/kde-core.h src/util.h src/util.c build/kde-svg.o build/kde-core.o | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $$(pkg-config --cflags librsvg-2.0 cairo) src/buttons/aurorae-export.c src/util.c build/kde-svg.o build/kde-core.o $$(pkg-config --libs librsvg-2.0 cairo) -lz -o $@
.PHONY: test-aurorae-export
test-aurorae-export: build/aurorae-export
	luajit tests/aurorae-export.lua build/aurorae-export
build/icon-theme.o: src/icon-theme.c src/icon-theme.h src/kde-core.h src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c src/icon-theme.c -o $@
build/icon-export: src/icon-export.c src/icon-theme.h src/kde-svg.h src/kde-core.h src/image.h src/asset-path.h src/util.h src/util.c build/icon-theme.o build/kde-svg.o build/kde-core.o | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $$(pkg-config --cflags librsvg-2.0 cairo) src/icon-export.c src/util.c build/icon-theme.o build/kde-svg.o build/kde-core.o $$(pkg-config --libs librsvg-2.0 cairo) -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lz -o $@
build/kde-svg-test: tests/kde-svg.c src/kde-svg.h src/kde-core.h src/util.h src/util.c build/kde-svg.o build/kde-core.o | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $$(pkg-config --cflags librsvg-2.0 cairo) tests/kde-svg.c src/util.c build/kde-svg.o build/kde-core.o $$(pkg-config --libs librsvg-2.0 cairo) -lz -o $@
.PHONY: test-kde-svg
test-kde-svg: build/kde-svg-test
	./build/kde-svg-test
test-suite: test-kde-svg
build/icon-lookup: src/icon-lookup.c src/icon-theme.h src/arg.h src/util.h src/util.c build/icon-theme.o build/kde-core.o | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement src/icon-lookup.c src/util.c build/icon-theme.o build/kde-core.o -lz -o $@
build/svg-filter: src/svg-filter.c src/kde-core.h src/util.h src/util.c build/kde-core.o | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement src/svg-filter.c src/util.c build/kde-core.o -lz -o $@
assets/tray/colors: build/icon-export build/theme.stamp | kde-sources
	$(THEME_ENV) ./build/icon-export tray --plasma "$(PLASMA_DIR)" --fallback-plasma "$(FALLBACK_DIR)" --icons "$(ICON_THEME)" $(if $(THEME_COLORS),--colors "$(THEME_COLORS)") --out assets/tray
assets/icons/places/folder/256.png: build/icon-export build/theme.stamp | kde-sources
	$(THEME_ENV) ./build/icon-export icons --icons "$(ICON_THEME)" --plasma "$(PLASMA_DIR)" $(if $(THEME_COLORS),--colors "$(THEME_COLORS)") --out assets/icons places/folder places/start-here-kde

# --- tests (no privileged writes) ---
build/raster-cache.o: src/menubar/raster-cache.c src/menubar/raster-cache.h | build
	$(CC) -arch $(ARCH) -std=c99 -D_POSIX_C_SOURCE=200809L -O2 -Wall -Wextra -fvisibility=hidden -c $< -o $@
build/panel-image.o: src/menubar/panel-image.c src/dock/frame.h src/dock/frame-piece.h src/menubar/panel-image.h src/menubar/raster-cache.h src/menubar/raster-stretch.h src/image.h
build/frame-piece.o: src/dock/frame-piece.c src/dock/frame-piece.h
build/raster-stretch.o: src/menubar/raster-stretch.c src/menubar/raster-stretch.h
build/surface.o: src/menubar/surface.c src/objc.h src/menubar/surface.h src/menubar/panel-geometry.h src/menubar/panel-theme.h src/menubar/panel-blur.h
build/remote.o: src/menubar/remote.c src/objc.h src/menubar/remote.h src/menubar/control-name.h
build/spaces.o: src/menubar/spaces.c src/objc.h src/menubar/spaces.h src/menubar/skylight-build.h
build/presentation-cache.o: src/panel/presentation-cache.c src/panel/presentation-cache.h
build/task-theme.o: src/panel/task-theme.c src/panel/task-theme.h src/menubar/raster-cache.h
build/task-model.o: src/panel/task-model.c src/panel/task-model.h
build/window-coverage.o: src/menubar/window-coverage.c src/menubar/window-coverage.h src/objc.h src/panel/window-query.h src/panel/window-spaces.h
MENU_PANEL_OBJECTS = build/dock-frame.o build/frame-piece.o build/surface.o build/popup-anchor.o build/applet-hover.o build/remote.o build/spaces.o build/panel-image.o build/raster-cache.o build/raster-stretch.o build/clock-line.o build/clock-renderer.o build/clock-layout.o build/row-geometry.o build/window-coverage.o build/icon-highlight.o build/panel-appearance.o build/panel-blur.o build/panel-material.o build/image-uuid.o build/panel-theme.o build/panel-geometry.o
build/menu-panel.o: $(MENU_PANEL_OBJECTS) Makefile
	ld -arch $(ARCH) -r -keep_private_externs $(MENU_PANEL_OBJECTS) -o $@
build/panel-background-test: tests/panel-background.c src/menubar/panel-background.c src/menubar/panel-background.h src/menubar/panel-geometry.h src/menubar/panel-appearance.h src/menubar/surface.h src/menubar/panel-image.h build/menu-panel.o build/window-spaces.o build/window-query.o
	$(C99) -fblocks -fexceptions tests/panel-background.c build/menu-panel.o build/window-spaces.o build/window-query.o $(CACHE_LIBS) -framework AppKit -framework QuartzCore -o $@

# Fast checks: no foreground app, safe to run while working.
build/native-titles-test: tests/native-titles.m src/menubar/native-titles.h build/native-titles.o build/image-uuid.o | build
	$(OBJC) tests/native-titles.m build/native-titles.o build/image-uuid.o -framework AppKit -o $@

.PHONY: test-status-tracking
test-status-tracking: build/menubar-status-test build/menubar-status-test.dylib
	MAK4_PANEL_CHANNEL=test ./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --tracking-only
test-suite: test-status-tracking
test-suite: all build/mak4 build/panel-background-test assets/panel/pieces.tsv assets/panel/solid/pieces.tsv
	./build/panel-background-test

# Live checks: menus are serial; the unrelated signed injection child runs alongside them.
.PHONY: test-live test-live-menus test-live-inject
LIVE_FIXTURES = build/mak4-inject build/menubar-bar.dylib build/menubar-bar build/menubar-bar-test build/menubar-status.dylib build/menubar-status build/menubar-status-test build/menubar-status-test.dylib build/menubar-events-test build/inject-smoke-target build/inject-smoke-runtime.dylib build/inject-smoke-loader build/dock-call build/dock-background.dylib build/menubar.dylib
test-live: $(LIVE_FIXTURES)
	pgrep -fl 'panel-items panel'
	+luajit tests/time-budget.lua 20 test-live -- $(MAKE) -j2 test-live-inject test-live-menus AUTO_INSTALL=0
test-live-menus: build/menubar-status-test build/menubar-status-test.dylib build/menubar-events-test build/menubar-bar-test build/menubar-bar.dylib
	$(MAKE) test-status-drawing AUTO_INSTALL=0
	./build/menubar-events-test
	./build/menubar-bar-test "$(CURDIR)/build/menubar-bar.dylib"
test-live-inject: build/inject-smoke-target build/inject-smoke-runtime.dylib build/inject-smoke-loader build/mak4-inject build/mak4-runtime build/dock-call build/dock-background.dylib build/menubar.dylib
	luajit tests/inject-smoke.lua
build/inject-smoke-target: tests/inject-smoke-target.c tests/inject-smoke-target.plist
	$(C99) $< -framework CoreFoundation -o $@
	codesign --force --sign - --entitlements tests/inject-smoke-target.plist $@
build/inject-smoke-runtime.dylib: tests/inject-smoke-runtime.c
	$(C99) -dynamiclib tests/inject-smoke-runtime.c -o $@
	codesign --force --sign - $@
build/inject-main.o: src/inject/main.c src/inject/bootstrap.S src/inject/api.h src/inject/launch.h src/inject/reclaim.h src/inject/request.h src/inject/task-port.h | build
	$(CC) -arch arm64e -std=c99 -O2 -Wall -Wextra -c $< -o $@
build/inject-main-lib.o: src/inject/main.c src/inject/bootstrap.S src/inject/api.h src/inject/reclaim.h src/inject/request.h src/inject/task-port.h | build
	$(CC) -arch arm64e -std=c99 -O2 -Wall -Wextra -DMAK4_INJECT_LIBRARY -c $< -o $@
build/inject-smoke-loader: tests/inject-smoke-loader.c build/inject-main-lib.o src/inject/bootstrap.S src/inject/api.h src/inject/entitlements.plist build/inject-reclaim.o build/task-port.o
	$(C99S) -Isrc/inject tests/inject-smoke-loader.c build/inject-main-lib.o src/inject/bootstrap.S build/inject-reclaim.o build/task-port.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

# Live, with the installed panel on: Mission Control fade without native outputs.
.PHONY: test-panel-fade
build/panel-fade-test: tests/panel-fade.c | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wno-deprecated-declarations -fblocks $< -framework ApplicationServices -framework CoreServices -o $@
test-panel-fade: build/panel-fade-test
	pgrep -fl 'panel-items panel'
	./build/panel-fade-test "$(PREFIX)/libexec/mak4"

# Live, with the installed panel on: Apple's menu bar produces no window.
.PHONY: test-panel-retirement
build/panel-retirement-test: tests/panel-retirement.c | build
	$(CC) -std=c99 -O2 -Wall -Wextra $< -framework ApplicationServices -o $@
test-panel-retirement: build/panel-retirement-test
	./build/panel-retirement-test "$(PREFIX)/libexec/mak4"

.PHONY: test-panel-retirement-complete
test-panel-retirement-complete: build/panel-retirement-test
	./build/panel-retirement-test "$(PREFIX)/libexec/mak4" --complete
clean:
	rm -rf build man

# arm64e enables Apple's authenticated thread-state setters and pthread pointers.
build/task-port.o: src/inject/task-port.c src/inject/task-port.h
build/inject-launch.o: src/inject/launch.c src/inject/launch.h src/inject/task-port.h | build
	$(CC) -arch arm64e -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@
build/mak4-inject: build/inject-main.o src/inject/bootstrap.S src/inject/api.h src/inject/launch.h build/inject-launch.o build/task-port.o src/inject/entitlements.plist | build
	$(CC) -arch arm64e -std=c99 -O2 -Wall -Wextra build/inject-main.o src/inject/bootstrap.S build/inject-launch.o build/inject-reclaim.o build/task-port.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/inject-reclaim.o: src/inject/reclaim.c src/inject/reclaim.h src/inject/request.h src/inject/task-port.h src/process.h
build/mak4-reclaim: src/inject/reclaim-main.c build/inject-reclaim.o build/task-port.o src/inject/entitlements.plist | build
	$(C99S) $< build/inject-reclaim.o build/task-port.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/mak4-inject build/window-buttons build/style-cache-test build/menubar-bar build/menubar-status: build/inject-reclaim.o build/task-port.o build/mak4-reclaim src/inject/reclaim.h src/inject/request.h
build/window-buttons: src/buttons/controller.c build/inject-main-lib.o src/inject/bootstrap.S src/inject/api.h src/inject/entitlements.plist build/owner-record.o src/menubar/owner-record.h src/panel/ready.h build/panel-ready.o | build
	$(CC) -arch arm64e -std=c99 -O2 -Wall -Wextra -fblocks -DMAK4_INJECT_LIBRARY src/buttons/controller.c build/inject-main-lib.o src/inject/bootstrap.S build/inject-reclaim.o build/task-port.o build/owner-record.o build/panel-ready.o -framework AppKit -framework ApplicationServices -framework Foundation -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/backup-test: tests/backup.c tests/helpers.h src/icon-cache.h src/util.h src/util.c build/icon-cache.o build/icon-bitmap.o build/kde-core.o | build
	$(C99S) tests/backup.c src/util.c build/icon-cache.o build/icon-bitmap.o build/kde-core.o $(CACHE_LIBS) -o $@
build/preview-test: tests/preview.c src/finder/preview.c build/folder-artwork.o build/folder-watch.o build/folder-factory.o build/folder-image.o build/icon-bitmap.o build/objc-try.o | build build/mak4-thumbnail
	$(C99) -fexceptions tests/preview.c build/folder-artwork.o build/folder-watch.o build/folder-factory.o build/folder-image.o build/icon-bitmap.o build/objc-try.o $(CACHE_LIBS) -framework Foundation -framework QuickLook -framework CoreServices -o $@

# System applets the panel draws from state (src/panel/tray-applets.c).
TRAY_APPLETS := build/tray-applets.o build/tray-battery.o build/tray-keyboard.o build/tray-playing.o build/tray-radios.o build/tray-sound.o build/tray-art.o build/battery-icon.o build/wifi-level.o
TRAY_APPLET_LIBS := -framework Carbon -framework CoreAudio -framework CoreText -framework CoreWLAN -framework Foundation -framework ImageIO -framework IOBluetooth -framework IOKit
# The panel side adds the Core Animation expander (src/panel/tray-expander.c).
PANEL_TRAY := $(TRAY_APPLETS) build/tray-expander.o build/status-record.o build/status-launch.o build/tray-grid.o build/tray-metrics.o build/status-order.o build/tray-layout.o build/tray-accessibility.o build/fade-sources.o build/window-query.o build/source-layout.o build/composition-cache.o build/menu-notice.o build/update-schedule.o build/owner-watch.o build/window-events.o build/status-notice.o
PANEL_TRAY += build/input-region.o build/launch-environment.o build/minimize-targets.o build/docking.o build/space-state.o build/space-fronts.o build/space-reveal.o build/reveal-events.o build/dock-session.o build/dock-call.o build/dock-badges.o build/menu-query.o build/native-overview.o build/remote-view.o
PANEL_TRAY += build/notification-owner.o build/notification-padding.o build/status-startup.o build/menu-actions.o build/ax-menu-view.o build/status-discovery.o
build/input-region.o: src/panel/input-region.c src/panel/input-region.h
build/launch-environment.o: src/panel/launch-environment.c src/panel/launch-environment.h
build/reveal-events.o: src/panel/reveal-events.c src/panel/reveal-events.h
build/space-fronts.o: src/panel/space-fronts.c src/panel/space-fronts.h src/panel/space-state.h src/panel/window-spaces.h src/menubar/spaces.h src/objc.h
build/window-spaces.o: src/panel/window-spaces.c src/panel/window-spaces.h src/menubar/skylight-build.h
build/space-state.o: src/panel/space-state.c src/panel/space-state.h src/panel/docking.h src/panel/space-reveal.h
build/panel-items: src/panel/space-state.h
build/menu-query.o: src/panel/menu-query.c src/panel/menu-query.h
build/menu-actions.o: src/panel/menu-actions.c src/panel/menu-actions.h
build/ax-menu-view.o: src/panel/ax-menu-view.c src/panel/ax-menu-view.h src/panel/menu-actions.h src/menubar/remote.h
build/panel-items: src/panel/ax-menu-view.h
build/panel-items: src/panel/menu-query.h
build/dock-session.o: src/panel/dock-session.c src/panel/dock-session.h src/digest.h src/dock/call.h | build
	$(C99S) -Wno-deprecated-declarations -fblocks -c src/panel/dock-session.c -o $@
build/docking.o: src/panel/docking.c src/panel/docking.h
build/panel-items: build/docking.o src/panel/docking.h build/dock-session.o src/panel/dock-session.h
build/window-events.o: src/panel/window-events.c src/panel/window-events.h src/menubar/skylight-build.h
build/owner-watch.o: src/panel/owner-watch.c src/panel/owner-watch.h src/panel/status-record.h
build/status-notice.o: src/panel/status-notice.c src/panel/status-notice.h src/menubar/skylight-build.h
build/update-schedule.o: src/panel/update-schedule.c src/panel/update-schedule.h
build/menu-notice.o: src/menubar/menu-notice.c src/menubar/menu-notice.h
build/source-layout-bridge.o: src/panel/source-layout.c src/panel/source-layout.h src/panel/source-layout-state.h src/panel/retired-keys.h
build/source-layout-state.o: src/panel/source-layout-state.c src/panel/source-layout-state.h
build/retired-keys.o: src/panel/retired-keys.c src/panel/retired-keys.h
build/source-layout.o: build/source-layout-bridge.o build/source-layout-state.o build/retired-keys.o
	ld -arch $(ARCH) -r -keep_private_externs build/source-layout-bridge.o build/source-layout-state.o build/retired-keys.o -o $@
build/composition-cache.o: src/panel/composition-cache.c src/panel/composition-cache.h src/panel/retired-keys.h
build/menubar-bar.dylib: build/menu-sources.o src/menubar/menu-sources.h
build/menu-sources.o: src/menubar/menu-sources.c src/menubar/menu-sources.h
build/window-query.o: src/panel/window-query.c src/panel/window-query.h
build/fade-sources.o: src/panel/fade-sources.c src/panel/fade-sources.h src/panel/window-query.h
build/status-ax-target.o: src/menubar/status-ax-target.c src/menubar/status-ax-target.h
build/status-accessibility.o: src/menubar/status-accessibility.c src/objc.h src/menubar/status-accessibility.h src/menubar/status-ax-target.h
build/tray-accessibility.o: src/panel/tray-accessibility.c src/panel/tray-accessibility.h
build/status-accessibility-runtime-test: tests/status-accessibility-runtime.m build/status-pixels.o build/tray-accessibility.o
	$(OBJC) tests/status-accessibility-runtime.m build/status-pixels.o build/tray-accessibility.o -framework AppKit -framework IOSurface -lbsm -o $@

.PHONY: test-status-accessibility-runtime
test-status-accessibility-runtime: build/status-accessibility-runtime-test build/menubar-status-test.dylib
	./build/status-accessibility-runtime-test "$(CURDIR)/build/menubar-status-test.dylib"
build/tray-grid.o: src/panel/tray-grid.c src/panel/tray-grid.h
build/tray-layout.o: src/panel/tray-layout.c src/panel/tray-layout.h src/panel/tray-grid.h src/menubar/status-order.h
build/tray-grid-test: tests/tray-grid.c build/tray-grid.o build/tray-metrics.o
	$(C99) tests/tray-grid.c build/tray-grid.o build/tray-metrics.o -o $@
build/status-record.o: src/panel/status-record.c src/panel/status-record.h src/process.h

# Separate, configurable surface; opt-in preview until geometry/status parity is verified.
build/native-overview.o: src/menubar/native-overview.c src/menubar/native-overview.h src/objc.h
build/native-overview-test: tests/native-overview.c src/menubar/native-overview.c src/menubar/native-overview.h src/objc.h src/objc-hook.h | build
	$(C99S) -fblocks tests/native-overview.c -framework ApplicationServices -framework Foundation -lobjc -o $@
test-suite: test-native-overview

MENU_PANEL_DEPS := src/menubar/popup-place.h src/menubar/remote.h src/panel/status-notice.h src/menubar/popup-anchor.h src/menubar/panel-geometry.h src/menubar/panel-background.h src/menubar/panel-appearance.h src/menubar/panel-image.h src/menubar/spaces.h src/menubar/skylight-build.h src/menubar/native-overview.h src/dock/frame.h src/image.h build/menu-panel.o build/reveal-state.o build/native-overview.o build/panel-background.o
build/panel-background.o: src/menubar/panel-background.c src/menubar/panel-background.h src/menubar/panel-geometry.h src/menubar/spaces.h src/menubar/surface.h src/menubar/panel-appearance.h src/menubar/panel-blur.h src/menubar/panel-image.h src/menubar/panel-material.h src/menubar/panel-theme.h src/menubar/raster-cache.h src/menubar/window-coverage.h src/objc.h src/objc-hook.h
build/remote-view.o: src/panel/remote-view.c src/panel/remote-view.h src/menubar/remote.h src/menubar/popup-anchor.h src/panel/tray-applets.h src/panel/tray-expander.h src/panel/tray-accessibility.h
build/panel-items: src/panel/remote-view.h build/remote-view.o
# The Global Menu runtime: C only, so its image can unload from the owner.
BAR_OBJECTS := build/bar.o build/command-reply.o build/native-titles.o \
    build/menu-panel.o build/weak-ivar.o \
    build/menu-accessibility.o build/menu-model.o build/menu-view.o \
    build/menu-session.o build/menu-input.o build/native-events.o \
    build/popup-menu.o build/popup-hold.o build/menu-sources.o \
    build/work-area.o build/notification-padding.o build/menu-control.o build/calls.o \
    build/window-spaces.o build/window-query.o
build/menubar-bar.dylib: $(BAR_OBJECTS) | build
	$(CC) -arch $(ARCH) -dynamiclib -Wl,-S $(BAR_OBJECTS) $(CACHE_LIBS) -framework AppKit -framework QuartzCore -framework CoreText -framework ColorSync -o $@
build/bar.o: src/menubar/bar.c src/objc.h src/inject/calls.h src/inject/unload.h src/menubar/command-reply.h src/menubar/menu-accessibility.h src/menubar/menu-control.h src/menubar/menu-input.h src/menubar/menu-model.h src/menubar/menu-session.h src/menubar/menu-sources.h src/menubar/menu-view.h src/menubar/native-events.h src/menubar/native-titles.h src/menubar/panel-geometry.h src/menubar/panel-image.h src/menubar/popup-anchor.h src/menubar/popup-hold.h src/menubar/popup-menu.h src/menubar/remote.h src/menubar/spaces.h src/menubar/surface.h src/menubar/work-area.h src/panel/applet-hover.h
build/popup-anchor.o: src/menubar/popup-anchor.c src/objc.h src/menubar/popup-anchor.h src/menubar/popup-place.h
build/notification-padding.o: src/menubar/notification-padding.c src/menubar/notification-padding.h
build/work-area.o: src/menubar/work-area.c src/objc.h src/menubar/work-area.h src/menubar/image-uuid.h src/menubar/notification-padding.h
build/work-area-test: tests/work-area.c tests/notification-padding.S build/work-area.o build/image-uuid.o build/notification-padding.o
	$(C99) -Werror tests/work-area.c tests/notification-padding.S build/work-area.o build/image-uuid.o build/notification-padding.o -framework AppKit -o $@
build/applet-hover.o: src/panel/applet-hover.c src/objc.h src/panel/applet-hover.h src/panel/icon-highlight.h
build/menu-control.o: src/menubar/menu-control.c src/menubar/menu-control.h src/menubar/control-name.h
build/cache-publish.o: src/cache-publish.c src/cache-publish.h Makefile | build
	$(CC) -arch arm64 -arch arm64e -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c src/cache-publish.c -o $@
build/cache-publish-test: tests/cache-publish.c src/cache-publish.c src/cache-publish.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/cache-publish.c src/cache-publish.c -o $@
.PHONY: test-cache-publish
build/control-client.o: src/menubar/control-client.c src/menubar/control-client.h src/menubar/control-name.h
build/native-events.o build/status.o build/status-test.o build/status-lifecycle.o build/popup-hold.o: src/objc-hook.h

.PHONY: test-control-client
test-control-client: build/menubar-control-port-test
	./build/menubar-control-port-test
build/menubar-bar build/menubar-status build/style-cache-test build/menubar-control-port-test: build/control-client.o src/menubar/control-client.h
build/menubar-bar build/menubar-status build/style-cache-test: build/owner-record.o build/owner-batch.o build/owner-set.o src/menubar/owner-record.h
build/owner-record.o: src/menubar/owner-record.c src/menubar/owner-record.h
build/owner-record-test: tests/owner-record.c build/owner-record.o
	$(C99S) tests/owner-record.c build/owner-record.o -framework ApplicationServices -o $@
build/owner-batch.o: src/menubar/owner-batch.c src/menubar/owner-batch.h
build/menubar-bar build/menubar-status build/style-cache-test: build/owner-batch.o src/menubar/owner-batch.h
build/owner-set.o: src/menubar/owner-set.c src/menubar/owner-set.h
build/menubar-bar build/menubar-status build/style-cache-test: build/owner-set.o src/menubar/owner-set.h
build/title-controller-test.o: src/menubar/title-controller.c src/menubar/title-controller.h src/cache-publish.h src/inject/api.h | build
	$(C99) -fblocks -DMAK4_TITLE_CONTROLLER_TEST -c src/menubar/title-controller.c -o $@
build/style-cache-test: tests/style-cache.c build/title-controller-test.o src/menubar/title-controller.h src/cache-publish.h build/cache-publish.o build/inject-main-lib.o src/inject/bootstrap.S src/inject/api.h | build
	$(C99S) -fblocks tests/style-cache.c build/title-controller-test.o build/inject-main-lib.o src/inject/bootstrap.S build/inject-reclaim.o build/task-port.o build/cache-publish.o build/control-client.o build/owner-record.o build/owner-batch.o build/owner-set.o build/panel-ready.o -framework ApplicationServices -framework AppKit -lobjc -o $@
test-cache-publish: build/cache-publish-test build/style-cache-test
	./build/cache-publish-test
	./build/style-cache-test
build/menubar-bar: src/menubar/title-controller.c src/cache-publish.h build/cache-publish.o build/inject-main-lib.o src/inject/bootstrap.S src/inject/api.h src/inject/entitlements.plist | build
	$(CC) -arch arm64e -std=c99 -O2 -Wall -Wextra -fblocks -DMAK4_INJECT_LIBRARY -DMAK4_MENU_RUNTIME='"menubar-bar"' -DMAK4_MENU_ENTRY='"mak4_menubar_bar_call"' -DMAK4_MENU_STATE='"menu-bar"' -DMAK4_MENU_STYLE='"/config/menubar.json"' -DMAK4_MENU_STYLE_FILE='"bar.json"' src/menubar/title-controller.c build/inject-main-lib.o src/inject/bootstrap.S build/inject-reclaim.o build/task-port.o build/cache-publish.o build/control-client.o build/owner-record.o build/owner-batch.o build/owner-set.o build/panel-ready.o -framework ApplicationServices -framework AppKit -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

# The status runtime: C only, so its image can unload from the owner. Each
# build names its button proxies after its own content.
STATUS_OBJECTS := build/status-navigation.o build/command-reply.o build/menu-panel.o build/status-input.o \
    build/work-area.o build/notification-padding.o \
    build/native-events.o build/status-pixels.o build/status-transport.o \
    build/tray-metrics.o build/status-view.o build/status-canvas.o \
    build/status-entry.o build/status-views.o build/status-scene.o \
    build/status-banner.o \
    build/weak-ivar.o build/status-registration.o \
    $(STATUS_MODELS) build/popup-place.o \
    build/menu-control.o build/calls.o build/window-spaces.o build/window-query.o
STATUS_SOURCES := src/menubar/mb-objc.h src/menubar/status-canvas.h src/menubar/status-navigation.h src/menubar/status.c src/menubar/status-input.h src/objc.h src/inject/calls.h \
    src/menubar/work-area.h \
    src/inject/unload.h src/menubar/status-entry.h \
    src/menubar/status-lifecycle.h src/menubar/status-views.h \
    src/menubar/status-view.h src/menubar/status-transport.h src/menubar/status-scene.h \
    src/menubar/status-banner.h \
    src/menubar/remote.h src/menubar/surface.h src/menubar/spaces.h \
    src/menubar/menu-control.h src/menubar/popup-anchor.h
build/status.o: $(STATUS_SOURCES) build/objc-try.o | build
	$(C99) -fexceptions -fblocks \
	    -DMAK4_STATUS_CLASS=MAK4StatusView_$$(/usr/bin/openssl dgst -sha256 $(STATUS_SOURCES) | /usr/bin/openssl dgst -sha256 | awk '{print substr($$NF,1,16)}') \
	    -c src/menubar/status.c -o $@.c.o
	ld -r -arch $(ARCH) $@.c.o build/objc-try.o -o $@
build/status-test.o: $(STATUS_SOURCES) build/objc-try.o | build
	$(C99) -fexceptions -fblocks \
	    -DMAK4_STATUS_CLASS=MAK4StatusTest_$$(/usr/bin/openssl dgst -sha256 $(STATUS_SOURCES) | /usr/bin/openssl dgst -sha256 | awk '{print substr($$NF,1,16)}') \
	    -c src/menubar/status.c -o $@.c.o
	ld -r -arch $(ARCH) $@.c.o build/objc-try.o -o $@
build/menubar-status.dylib: build/status.o $(STATUS_OBJECTS) | build
	$(CC) -arch $(ARCH) -dynamiclib -Wl,-S build/status.o $(STATUS_OBJECTS) $(CACHE_LIBS) -framework AppKit -framework QuartzCore -framework IOSurface -framework ColorSync -lbsm -o $@
build/menubar-status-test.dylib: build/status-test.o $(STATUS_OBJECTS) | build
	$(CC) -arch $(ARCH) -dynamiclib -Wl,-S build/status-test.o $(STATUS_OBJECTS) $(CACHE_LIBS) -framework AppKit -framework QuartzCore -framework IOSurface -framework ColorSync -lbsm -o $@
build/menubar-status: src/menubar/title-controller.c src/cache-publish.h build/cache-publish.o build/inject-main-lib.o src/inject/bootstrap.S src/inject/api.h src/inject/task-port.h src/inject/entitlements.plist | build
	$(CC) -arch arm64e -std=c99 -O2 -Wall -Wextra -fblocks -DMAK4_STATUS_CAPABILITY -DMAK4_INJECT_LIBRARY -DMAK4_MENU_INCLUDE_ACCESSORY -DMAK4_MENU_SUPPORT_REFRESH -DMAK4_MENU_RUNTIME='"menubar-status"' -DMAK4_MENU_ENTRY='"mak4_menubar_status_call"' -DMAK4_MENU_STATE='"menu-status"' -DMAK4_MENU_STYLE='"/config/menubar.json"' -DMAK4_MENU_STYLE_FILE='"bar.json"' src/menubar/title-controller.c build/inject-main-lib.o src/inject/bootstrap.S build/inject-reclaim.o build/task-port.o build/cache-publish.o build/status-offer.o build/control-client.o build/owner-record.o build/owner-batch.o build/owner-set.o build/panel-ready.o -framework Foundation -framework ApplicationServices -framework CoreGraphics -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/menubar-bar-test: tests/menubar-bar.m | build
	$(OBJC) tests/menubar-bar.m -framework AppKit -o $@
build/status-pixels.o: src/menubar/status-pixels.c src/menubar/status-pixels.h
build/status-transport.o: src/menubar/status-transport.c src/menubar/status-transport.h src/menubar/status-pixels.h src/process.h
build/status-offer.o: src/menubar/status-offer.c src/menubar/status-offer.h src/inject/task-port.h
build/status-transport-test: tests/status-transport.c build/status-transport.o build/status-offer.o build/task-port.o build/status-pixels.o src/menubar/status-transport.h src/menubar/status-offer.h
	$(C99S) -fblocks $< build/status-transport.o build/status-offer.o build/task-port.o build/status-pixels.o -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lbsm -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@
build/status-transport-app-test: tests/status-transport-app.m build/status-transport.o build/status-offer.o build/task-port.o build/status-pixels.o src/menubar/status-transport.h src/menubar/status-offer.h
	$(OBJC) -fblocks $< build/status-transport.o build/status-offer.o build/task-port.o build/status-pixels.o -framework AppKit -framework IOSurface -framework CoreGraphics -lbsm -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

.PHONY: test-status-transport-app
test-status-transport-app: build/status-transport-app-test build/menubar-status-test.dylib build/menubar-status build/menubar-status.dylib
	./build/status-transport-app-test "$(CURDIR)/build/menubar-status-test.dylib"
build/menubar-status: build/status-offer.o src/menubar/status-offer.h
build/menubar-status.dylib build/menubar-status-test.dylib build/panel-items: build/status-transport.o src/menubar/status-transport.h
build/status-launch.o: src/panel/status-launch.c src/panel/status-launch.h src/panel/status-record.h src/panel/exit-wait.h
build/status-launch-fixture.o: src/panel/status-launch.c src/panel/status-launch.h src/panel/status-record.h src/panel/exit-wait.h
	$(C99S) -fblocks -Dproc_pidpath=fixture_proc_pidpath -c src/panel/status-launch.c -o $@
build/status-launch-child: tests/status-launch-child.c | build
	$(CC) -std=c99 -O2 -Wall -Wextra tests/status-launch-child.c -o $@
build/status-launch-test: tests/status-launch.c build/status-launch-fixture.o build/status-record.o build/exit-wait.o build/status-launch-child
	$(C99S) tests/status-launch.c build/status-launch-fixture.o build/status-record.o build/exit-wait.o -framework Foundation -lobjc -o $@
build/exit-wait.o: src/panel/exit-wait.c src/panel/exit-wait.h
PANEL_TRAY += build/exit-wait.o
build/exit-wait-test: tests/exit-wait.c build/exit-wait.o
	$(C99) $< build/exit-wait.o -o $@

.PHONY: test-status-launch
test-status-launch: build/status-launch-test build/exit-wait-test
	./build/exit-wait-test
	luajit tests/time-budget.lua 0.10 test-status-launch -- ./build/status-launch-test
build/panel-items: build/status-pixels.o src/menubar/status-pixels.h src/panel/remote-view.h $(PANEL_TRAY) src/panel/tray-applets.h src/panel/tray-expander.h
build/menubar-status.dylib build/menubar-status-test.dylib: build/status-pixels.o build/status-view.o build/status-canvas.o build/status-entry.o build/status-views.o build/weak-ivar.o build/status-registration.o build/status-lifecycle.o build/popup-place.o src/menubar/popup-place.h src/menubar/status-views.h src/menubar/status-registration.h src/menubar/status-view.h src/menubar/status-pixels.h src/menubar/status-lifecycle.h src/menubar/status-contract.h src/menubar/status-order.h src/menubar/status-accessibility.h build/status-banner.o src/menubar/status-banner.h
build/status-lifecycle.o: src/menubar/status-lifecycle.c src/objc.h src/menubar/status-lifecycle.h src/menubar/status-contract.h src/menubar/status-model.h
build/status-lifecycle-test: tests/status-lifecycle.m $(STATUS_MODELS)
	$(OBJC) -fobjc-arc-exceptions tests/status-lifecycle.m $(STATUS_MODELS) -framework AppKit -o $@

.PHONY: test-status-lifecycle
test-status-lifecycle: build/status-lifecycle-test
	MAK4_PANEL_CHANNEL=lifecycle ./build/status-lifecycle-test
build/menubar-status.dylib build/menubar-status-test.dylib: $(STATUS_MODELS)
build/status-registration.o: src/menubar/status-registration.c src/objc.h src/menubar/status-registration.h
build/status-views.o: src/menubar/status-views.c src/objc.h src/menubar/status-views.h src/menubar/status-model.h
build/tray-art.o: src/panel/tray-art.c src/panel/tray-art.h src/image.h src/text-line.h
build/tray-battery.o: src/panel/tray-battery.c src/panel/tray-battery.h src/menubar/battery-icon.h
build/tray-sound.o: src/panel/tray-sound.c src/panel/tray-sound.h
build/tray-playing.o: src/panel/tray-playing.c src/panel/tray-playing.h
build/tray-keyboard.o: src/panel/tray-keyboard.c src/panel/tray-keyboard.h
build/tray-expander.o: src/panel/tray-expander.c src/panel/tray-expander.h src/panel/tray-art.h
build/tray-applets.o: src/panel/tray-applets.c src/panel/tray-applets.h src/panel/tray-art.h src/panel/tray-battery.h src/panel/tray-sound.h src/panel/tray-playing.h src/panel/tray-keyboard.h src/panel/tray-radios.h
build/tray-radios.o: src/panel/tray-radios.c src/panel/tray-radios.h src/menubar/wifi-level.h
build/tray-battery-test: tests/tray-battery.c src/panel/tray-art.h src/panel/tray-battery.h build/tray-art.o build/icon-highlight.o build/tray-battery.o build/battery-icon.o
	$(C99) $< build/tray-art.o build/icon-highlight.o build/tray-battery.o build/battery-icon.o -framework CoreFoundation -framework CoreGraphics -framework CoreText -framework ImageIO -framework IOKit -o $@

.PHONY: test-tray-battery
test-tray-battery: build/tray-battery-test assets
	./build/tray-battery-test assets/tray
build/tray-sound-test: tests/tray-sound.c src/panel/tray-sound.h build/tray-sound.o
	$(C99) tests/tray-sound.c build/tray-sound.o -framework CoreFoundation -framework CoreAudio -o $@
build/tray-playing-test: tests/tray-playing.c src/panel/tray-playing.h build/tray-playing.o
	$(C99) tests/tray-playing.c build/tray-playing.o -framework CoreFoundation -o $@
build/tray-keyboard-test: tests/tray-keyboard.c src/panel/tray-keyboard.h build/tray-keyboard.o
	$(C99) $< build/tray-keyboard.o -framework Carbon -o $@
build/tray-applets-test: tests/tray-applets.c src/panel/tray-applets.h src/panel/tray-art.h $(TRAY_APPLETS) build/icon-highlight.o
	$(C99) $< $(TRAY_APPLETS) build/icon-highlight.o -framework CoreFoundation -framework CoreGraphics $(TRAY_APPLET_LIBS) -o $@

.PHONY: test-tray-applets
test-tray-applets: build/tray-applets-test assets
	./build/tray-applets-test assets/tray
build/tray-expander-test: tests/tray-expander.c src/panel/tray-expander.h src/panel/tray-art.h build/tray-expander.o build/tray-art.o build/icon-highlight.o
	$(C99S) tests/tray-expander.c build/tray-expander.o build/tray-art.o build/icon-highlight.o -framework QuartzCore -framework CoreGraphics -framework Foundation -framework CoreText -framework ImageIO -lobjc -o $@

.PHONY: test-tray-expander
test-tray-expander: build/tray-expander-test assets
	./build/tray-expander-test assets/tray
build/battery-icon.o: src/menubar/battery-icon.c src/menubar/battery-icon.h
build/popup-place.o: src/menubar/popup-place.c src/menubar/popup-place.h
build/status-canvas.o: src/menubar/status-canvas.c src/menubar/status-canvas.h src/menubar/status-pixels.h
build/status-view.o: src/menubar/status-view.c src/objc.h src/menubar/status-view.h src/menubar/status-pixels.h src/menubar/status-canvas.h
build/status-view.o build/tray-art.o: src/panel/tray-placement.h
build/status-scene.o: src/menubar/status-scene.c src/menubar/status-scene.h src/objc.h
build/status-banner.o: src/menubar/status-banner.c src/menubar/status-banner.h src/menubar/popup-place.h src/menubar/remote.h src/objc.h src/objc-hook.h
build/status-banner-test: tests/status-banner.m build/status-pixels.o | build
	$(OBJC) $< build/status-pixels.o -framework AppKit -framework IOSurface -lbsm -o $@

.PHONY: test-status-banner
test-status-banner: build/status-banner-test build/menubar-status-test.dylib
	MAK4_PANEL_CHANNEL=status-banner ./build/status-banner-test "$(CURDIR)/build/menubar-status-test.dylib"
test-suite: test-status-banner
build/status-extended-input-test: tests/status-extended-input.m build/status-pixels.o | build
	$(OBJC) tests/status-extended-input.m build/status-pixels.o -framework AppKit -framework IOSurface -lbsm -o $@

.PHONY: test-status-extended-input
test-status-extended-input: build/status-extended-input-test build/menubar-status-test.dylib
	MAK4_PANEL_CHANNEL=extended-input ./build/status-extended-input-test "$(CURDIR)/build/menubar-status-test.dylib"

build/status-pixels-test: tests/status-pixels.c src/menubar/status-pixels.h build/status-pixels.o
	$(C99) tests/status-pixels.c build/status-pixels.o -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lbsm -o $@
build/objc-inspect: scripts/objc-inspect.c scripts/probe-helpers.h src/objc.h | build
	$(C99S) scripts/objc-inspect.c -framework AppKit -lobjc -o $@
build/menubar-events-test: tests/menubar-events.c src/menubar/native-events.h build/native-events.o | build
	$(C99S) -fexceptions tests/menubar-events.c build/native-events.o -framework AppKit -lobjc -o $@

.PHONY: test-native-events
test-native-events: build/menubar-events-test
	./build/menubar-events-test
build/menubar-status-test: tests/menubar-status.m build/weak-ivar.o build/remote.o | build
	$(OBJC) $< build/status-pixels.o build/status-view.o build/status-canvas.o build/weak-ivar.o build/remote.o -framework AppKit -framework IOSurface -framework QuartzCore -lbsm -o $@
build/menubar-status-test: build/status-pixels.o build/status-view.o build/status-canvas.o src/menubar/status-pixels.h src/menubar/status-view.h

.PHONY: test-status-drawing
test-status-drawing: build/menubar-status-test build/menubar-status-test.dylib
	./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --hidden-item-only
	MAK4_PANEL_CHANNEL=test ./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --windowless-tray-only
build/menubar-control-port-test: tests/menubar-control-port.c build/menu-control.o build/control-client.o src/menubar/menu-control.h src/menubar/control-name.h | build
	$(C99) $< build/menu-control.o build/control-client.o -framework Foundation -o $@

# Independent panel task model: public LaunchServices/Workspace, no native Dock host.
TASK_APPLET_OBJECTS := build/window-spaces.o build/task-image.o build/app-menu.o build/task-port.o build/badge-text.o build/task-geometry.o build/task-badge.o build/presentation-cache.o build/task-theme.o build/task-model.o build/preview-metrics.o build/dock-options.o build/app-activate.o build/app-windows.o build/dock-spaces.o
TASK_APPLET_DEPS := src/menubar/popup-anchor.h src/menubar/popup-place.h src/dock/app-menu.h src/panel/dock-options.h src/panel/app-activate.h src/panel/app-windows.h src/panel/dock-spaces.h src/panel/task-badge.h src/panel/clock-renderer.h src/panel/row-geometry.h build/task-applet.o src/panel/task-applet.h src/panel/icon-highlight.h src/panel/task-geometry.h src/dock/frame.h src/panel/badge-text.h $(TASK_APPLET_OBJECTS)
build/app-activate.o: src/panel/app-activate.c src/panel/app-activate.h src/panel/window-spaces.h
build/app-windows.o: src/panel/app-windows.c src/panel/app-windows.h src/panel/window-spaces.h src/menubar/skylight-build.h
build/dock-spaces.o: src/panel/dock-spaces.c src/panel/dock-spaces.h src/menubar/skylight-build.h
build/dock-options.o: src/panel/dock-options.c src/panel/dock-options.h src/panel/app-windows.h src/panel/dock-spaces.h
build/dock-items.o: src/panel/dock-items.c src/panel/dock-items.h src/panel/task-model.h src/dock/app-menu.h src/panel/dock-options.h src/panel/app-activate.h src/panel/app-windows.h src/panel/dock-spaces.h src/panel/launch-environment.h
build/task-image.o: src/panel/task-image.c src/panel/task-image.h src/panel/task-theme.h src/panel/task-geometry.h src/dock/frame.h src/image.h
build/task-applet.o: src/panel/task-applet.c src/panel/task-applet.h src/panel/dock-items.h src/panel/task-image.h src/panel/task-geometry.h src/panel/task-badge.h src/panel/badge-text.h src/panel/presentation-cache.h src/panel/icon-highlight.h src/image.h src/menubar/popup-anchor.h
build/panel-preview.o: src/panel/preview.c src/panel/preview.h src/panel/task-applet.h src/panel/dock-items.h src/panel/clock-line.h src/panel/clock-renderer.h src/panel/row-geometry.h src/panel/presentation-cache.h src/panel/preview-metrics.h src/menubar/panel-image.h src/menubar/panel-geometry.h src/menubar/surface.h src/menubar/spaces.h src/objc.h

# Signed for task ports of apps, which hold their Dock client ports (src/dock/app-menu.h).
build/server-settings.o: src/panel/server-settings.c src/panel/server-settings.h src/objc.h src/asset-path.h src/menubar/panel-geometry.h src/menubar/surface.h

.PHONY: test-server-settings
test-server-settings: build/panel-items
	luajit tests/server-settings.lua
build/host-state.o: src/panel/host-state.c src/panel/host-state.h
build/panel-host.o: src/panel/panel-host.c src/panel/panel-host.h src/panel/host-state.h src/panel/docking.h src/menubar/panel-background.h src/menubar/surface.h src/menubar/spaces.h src/menubar/window-coverage.h src/panel/preview.h src/menubar/panel-image.h src/menubar/panel-geometry.h src/asset-path.h
build/panel-items: src/panel/items-cli.c src/panel/server-settings.h build/server-settings.o build/panel-host.o build/host-state.o src/panel/panel-host.h src/menubar/surface.h build/panel-preview.o src/panel/preview.h src/menubar/panel-image.h src/menubar/panel-geometry.h build/dock-items.o src/panel/dock-items.h src/dock/fade-channel.h build/fade-channel.o $(TASK_APPLET_DEPS) $(MENU_PANEL_DEPS) build/objc-try.o | build
	$(C99S) -fblocks -fexceptions src/panel/items-cli.c build/server-settings.o build/panel-host.o build/host-state.o build/panel-background.o build/panel-preview.o build/dock-items.o build/fade-channel.o build/task-applet.o build/menu-panel.o build/reveal-state.o -framework AppKit -framework ApplicationServices -framework QuartzCore -framework UniformTypeIdentifiers $(CACHE_LIBS) build/status-pixels.o build/status-transport.o $(PANEL_TRAY) build/panel-ready.o -framework IOSurface $(TRAY_APPLET_LIBS) -lbsm build/window-moves.o $(TASK_APPLET_OBJECTS) build/objc-try.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

.PHONY: test-panel-host
test-panel-host: test-panel-integrated test-panel-fade

# Generated manuals are built on demand when docs/ and quire are present.
.PHONY: test-manuals
test-manuals: manuals
	@if test -d man; then mandoc -T lint -W warning man/man*/*; else echo "SKIP: quire not installed; no generated manuals"; fi
	@if command -v quire >/dev/null && test -d docs; then quire check; fi

.PHONY: test-panel-process
test-panel-process: build/panel-process-test build/panel-session build/panel-process-fixture
	./build/panel-process-test
	luajit tests/panel-guard.lua

build/status-owners-c-test: tests/status-owners-c.c src/status-owners.c src/status-owners.h tests/helpers.h src/util.c src/util.h | build
	$(C99S) tests/status-owners-c.c src/util.c -o $@
.PHONY: test-status-owners-c
test-status-owners-c: build/status-owners-c-test
	./build/status-owners-c-test
test-suite: test-status-owners-c

build/runtime-ctl-test: tests/runtime-ctl.c src/runtime-ctl.c src/runtime-ctl.h src/dock/call.h src/digest.h tests/helpers.h src/util.c src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/runtime-ctl.c src/util.c -framework CoreFoundation -o $@
.PHONY: test-runtime-ctl
test-runtime-ctl: build/runtime-ctl-test
	./build/runtime-ctl-test
test-suite: test-runtime-ctl
build/panel-process-test: tests/panel-process.c src/panel/process.c src/panel/process.h src/panel/exit-wait.c src/panel/exit-wait.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra tests/panel-process.c src/panel/process.c src/panel/exit-wait.c -o $@
build/panel-process-fixture: tests/panel-process-child.c src/panel/ready.h build/panel-ready.o | build
	$(C99) $< build/panel-ready.o -o $@
build/menubar-bar build/menubar-status build/window-buttons build/style-cache-test: src/panel/ready.h build/panel-ready.o
build/panel-items: src/panel/ready.h build/panel-ready.o
build/panel-ready.o: src/panel/ready.c src/panel/ready.h
build/status-startup.o: src/panel/status-startup.c src/panel/status-startup.h src/panel/status-record.h
build/panel-items: src/panel/status-startup.h build/status-startup.o
build/mak4 build/mak4-cli-test build/mak4-lifecycle-test build/mak4-elevation-test build/theme-test: src/process.h

.PHONY: test-panel-fallback
test-panel-fallback: build/panel-installed-test
	./build/panel-installed-test --fallback

# Plasma Task.qml uses widgets/tasks FrameSvg, independently of the panel frame.
build/tasks-export: src/panel/tasks-export.c src/kde-svg.h src/kde-core.h src/util.h src/util.c build/kde-svg.o build/kde-core.o | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $$(pkg-config --cflags librsvg-2.0 cairo) src/panel/tasks-export.c src/util.c build/kde-svg.o build/kde-core.o $$(pkg-config --libs librsvg-2.0 cairo) -lz -o $@
assets/tasks/pieces.tsv: build/tasks-export build/theme.stamp | kde-sources
	src="$(PLASMA_DIR)/widgets/tasks.svg"; [ -f "$$src" ] || src="$(FALLBACK_DIR)/widgets/tasks.svg"; ./build/tasks-export "$$src" assets/tasks $(THEME_COLORS)
build/panel-session: src/panel/session.c | build
	$(CC) -std=c11 -O2 -Wall -Wextra src/panel/session.c -o $@
build/clock-line.o: src/panel/clock-line.c src/panel/clock-line.h src/text-line.h
build/preview-metrics.o: src/panel/preview-metrics.c src/panel/preview-metrics.h
build/row-geometry.o: src/panel/row-geometry.c src/panel/row-geometry.h

.PHONY: test-panel-preview test-panel-gpu
test-panel-preview: build/panel-preview-test
	MAK4_DATA_DIR=/nonexistent ./build/panel-preview-test "$(CURDIR)"
build/panel-gpu-test: tests/panel-gpu.c build/panel-preview.o build/dock-items.o build/task-applet.o build/menu-panel.o build/status-pixels.o $(PANEL_TRAY) $(TASK_APPLET_DEPS) build/objc-try.o | build
	$(C99S) -fexceptions -fblocks tests/panel-gpu.c build/panel-preview.o build/dock-items.o build/task-applet.o build/menu-panel.o build/status-pixels.o $(PANEL_TRAY) -framework AppKit -framework ApplicationServices -framework QuartzCore -framework UniformTypeIdentifiers -framework IOSurface $(TRAY_APPLET_LIBS) -lbsm $(CACHE_LIBS) $(TASK_APPLET_OBJECTS) build/objc-try.o -o $@
test-panel-gpu: build/panel-gpu-test
	MAK4_DATA_DIR=/nonexistent ./build/panel-gpu-test "$(CURDIR)"
test-suite: test-panel-gpu

.PHONY: test-menu-layout
test-menu-layout: build/menubar-bar-test build/menubar-bar.dylib
	./build/menubar-bar-test "$(CURDIR)/build/menubar-bar.dylib"
build/panel-preview-test: tests/panel-preview.c build/panel-preview.o src/panel/preview.h src/menubar/surface.h src/menubar/panel-image.h src/menubar/panel-geometry.h build/dock-items.o src/panel/dock-items.h $(TASK_APPLET_DEPS) build/menu-panel.o build/window-query.o build/launch-environment.o build/objc-try.o | build
	$(C99S) -fexceptions -fblocks tests/panel-preview.c build/panel-preview.o build/dock-items.o build/task-applet.o build/menu-panel.o build/window-query.o build/launch-environment.o -framework AppKit -framework ApplicationServices -framework QuartzCore -framework UniformTypeIdentifiers $(CACHE_LIBS) $(TASK_APPLET_OBJECTS) build/objc-try.o -o $@
build/status-discovery.o: src/panel/status-discovery.c src/panel/status-discovery.h src/menubar/notification-owner.h
build/top-windows: src/top-windows.c build/status-discovery.o build/notification-owner.o build/notification-padding.o | build
	$(C99S) src/top-windows.c build/status-discovery.o build/notification-owner.o build/notification-padding.o -framework AppKit -framework ApplicationServices -framework CoreGraphics -framework CoreFoundation -o $@

# Integrated panel, live: host + Global Menu runtime in the dedicated fixture only.
build/panel-installed-test: tests/panel-installed.c | build
	$(CC) -std=c99 -O2 -Wall -Wextra tests/panel-installed.c -framework ApplicationServices -o $@
.PHONY: test-panel-integrated
test-panel-integrated: build/panel-installed-test
	./build/panel-installed-test
build/panel-reveal-live-test: tests/panel-reveal-live.c build/space-reveal.o src/panel/space-reveal.h | build
	$(C99S) -fblocks tests/panel-reveal-live.c build/space-reveal.o -framework AppKit -lobjc -o $@
.PHONY: test-panel-reveal test-panel-fullscreen
test-panel-reveal: build/panel-reveal-live-test
	pgrep -fl 'panel-items panel'
	luajit tests/time-budget.lua 2 test-panel-reveal -- env -u MAK4_PEAK -u MAK4_MENU_CONFIG -u MAK4_MENUBAR_RC -u MAK4_ICONS_RC -u MAK4_NO_RELAUNCH luajit tests/panel-reveal-live.lua
test-panel-fullscreen: test-panel-reveal
build/window-drag.o: src/menubar/window-drag.c src/menubar/window-drag.h src/menubar/code-page.h
build/server-channel.o: src/menubar/server-channel.c src/menubar/server-channel.h src/inject/calls.h src/inject/unload.h
build/server-unload-test: tests/server-unload.c | build
	$(C99) tests/server-unload.c -framework CoreFoundation -o $@

.PHONY: test-server-unload
test-server-unload: build/server-unload-test build/menubar.dylib
	./build/server-unload-test "$(CURDIR)/build/menubar.dylib"

.PHONY: test-resident-server-unload
test-resident-server-unload: build/server-unload-test build/menubar.dylib
	MAK4_TEST_RESIDENT=1 ./build/server-unload-test "$(CURDIR)/build/menubar.dylib"
build/minimize-latency-fixture: scripts/minimize-latency.c | build
	$(C99S) scripts/minimize-latency.c -framework AppKit -framework QuartzCore -lobjc -o $@

.PHONY: test-minimize-latency-live
test-minimize-latency-live: build/minimize-latency-fixture build/dock-retirement-client
	luajit scripts/minimize-latency
build/minimize-target.o: src/dock/minimize-target.c src/dock/minimize-target.h src/dock/dock-objc.h src/dock/lifecycle.h src/objc.h src/inject/calls.h
build/minimize-targets.o: src/panel/minimize-targets.c src/panel/minimize-targets.h src/dock/minimize-target.h src/objc.h
build/icon-highlight.o: src/panel/icon-highlight.c src/panel/icon-highlight.h
build/tray-art.o: src/panel/icon-highlight.h

# Runtime modules moved from Objective-C to C: Cocoa may throw through them.
OBJC_C_TRY := build/status-view.o build/status-accessibility.o build/status-lifecycle.o build/presentation-cache.o build/task-model.o build/dock-options.o build/dock-items.o build/remote-view.o build/task-applet.o build/panel-host.o
OBJC_C := build/space-fronts.o build/status-registration.o build/popup-hold.o build/menu-model.o build/native-titles.o build/native-events.o build/menu-accessibility.o build/menu-view.o build/menu-session.o build/menu-input.o build/popup-menu.o build/status-views.o build/surface.o build/spaces.o build/remote.o build/bar.o build/popup-anchor.o build/work-area.o build/applet-hover.o build/menu-control.o build/status-entry.o build/composition-cache.o build/tray-radios.o build/tray-accessibility.o build/ax-menu-view.o build/panel-background.o build/panel-preview.o
$(OBJC_C): | build
	$(C99) -fexceptions -fblocks -c $(filter %.c,$^) -o $@
$(OBJC_C_TRY): build/objc-try.o | build
	$(C99) -fexceptions -fblocks -c $(filter %.c,$^) -o $@.c.o
	ld -r -arch $(ARCH) $@.c.o build/objc-try.o -o $@
	rm -f $@.c.o
build/objc-try.o: src/objc-try.S | build
	$(CC) -arch $(ARCH) -c $< -o $@
build/clock-renderer.o: src/panel/clock-renderer.c src/panel/clock-renderer.h src/panel/clock-line.h src/panel/clock-layout.h
build/clock-layout.o: src/panel/clock-layout.c src/panel/clock-layout.h
build/badge-text.o: src/panel/badge-text.c src/panel/badge-text.h
build/task-geometry.o: src/panel/task-geometry.c src/panel/task-geometry.h
build/task-badge.o: src/panel/task-badge.c src/panel/task-badge.h src/panel/task-geometry.h src/text-line.h
build/panel-appearance.o: src/menubar/panel-appearance.c src/menubar/panel-appearance.h
build/panel-theme.o: src/menubar/panel-theme.c src/menubar/panel-theme.h
build/panel-geometry.o: src/menubar/panel-geometry.c src/menubar/panel-geometry.h src/menubar/panel-appearance.h
build/window-moves.o: src/panel/window-moves.c src/panel/window-moves.h
build/tray-metrics.o: src/panel/tray-metrics.c src/panel/tray-grid.h
build/reveal-state.o: src/menubar/reveal-state.c src/menubar/reveal-state.h
build/menu-model.o build/status-entry.o build/menu-view.o build/menu-accessibility.o build/status-views.o: src/objc-hook.h
build/menubar-bar.dylib: build/weak-ivar.o
build/weak-ivar.o: src/menubar/weak-ivar.c src/menubar/weak-ivar.h
build/menubar-bar.dylib: build/menu-accessibility.o
build/menu-accessibility.o: src/menubar/menu-accessibility.c src/objc.h src/inject/calls.h src/menubar/menu-accessibility.h src/menubar/weak-ivar.h
build/popup-menu.o: src/menubar/popup-menu.c src/objc.h src/menubar/popup-menu.h src/menubar/weak-ivar.h
build/popup-menu-test: tests/popup-menu.m build/popup-menu.o build/weak-ivar.o
	$(OBJCS) -fobjc-arc-exceptions tests/popup-menu.m build/popup-menu.o build/weak-ivar.o -framework AppKit -o $@
build/status-entry.o: src/menubar/status-entry.c src/objc.h src/menubar/status-entry.h src/menubar/status-canvas.h
build/status-lifecycle.o: src/menubar/status-entry.h src/menubar/status-canvas.h
build/status-canvas-test: tests/status-canvas.c build/status-canvas.o build/status-pixels.o
	$(C99) tests/status-canvas.c build/status-canvas.o build/status-pixels.o -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lbsm -o $@
build/menubar-bar.dylib: build/menu-model.o
build/menu-model.o: src/menubar/menu-model.c src/objc.h src/menubar/menu-model.h
build/menubar-bar.dylib: build/menu-view.o
build/menu-view.o: src/menubar/menu-view.c src/objc.h src/menubar/menu-view.h src/menubar/menu-model.h src/menubar/menu-accessibility.h
build/menubar-bar.dylib: build/popup-hold.o
build/popup-hold.o: src/menubar/popup-hold.c src/objc.h src/menubar/popup-hold.h
build/popup-hold-test: tests/popup-hold.m build/popup-hold.o
	$(OBJCS) -fobjc-arc-exceptions tests/popup-hold.m build/popup-hold.o -framework AppKit -o $@
build/menubar-bar.dylib: build/menu-session.o
build/menu-session.o: src/menubar/menu-session.c src/objc.h src/menubar/menu-session.h src/menubar/menu-view.h src/menubar/menu-model.h src/menubar/popup-hold.h
build/menu-session-test: tests/menu-session.m build/menu-session.o build/menu-input.o build/menu-sources.o build/native-events.o build/popup-menu.o build/menu-view.o build/menu-model.o build/menu-accessibility.o build/calls.o build/weak-ivar.o build/popup-hold.o
	$(OBJCS) -fobjc-arc-exceptions tests/menu-session.m build/menu-session.o build/menu-input.o build/menu-sources.o build/native-events.o build/popup-menu.o build/menu-view.o build/menu-model.o build/menu-accessibility.o build/calls.o build/weak-ivar.o build/popup-hold.o -framework AppKit -framework CoreText -o $@
build/native-events.o: src/menubar/native-events.c src/objc.h src/menubar/native-events.h
build/menubar-bar.dylib: build/menu-input.o
build/menu-input.o: src/menubar/menu-input.c src/objc.h src/menubar/menu-sources.h src/menubar/menu-input.h src/menubar/menu-session.h src/menubar/menu-model.h src/menubar/menu-view.h src/menubar/native-events.h src/menubar/popup-menu.h src/menubar/panel-geometry.h
build/command-reply.o: src/menubar/command-reply.c src/menubar/command-reply.h src/objc.h
build/menubar-bar.dylib build/menubar-status.dylib build/menubar-status-test.dylib: build/command-reply.o src/menubar/command-reply.h
build/space-reveal.o: src/panel/space-reveal.c src/panel/space-reveal.h src/menubar/skylight-build.h

# Own-process registration, with the installed panel's discovery left alone.
build/status-notice-live-test: tests/status-notice-live.c build/status-notice.o
	$(C99S) -fblocks tests/status-notice-live.c build/status-notice.o -framework AppKit -lobjc -o $@
.PHONY: test-status-notice-live
test-status-notice-live: build/status-notice-live-test
	MAK4_PANEL_CHANNEL=notice-fixture ./build/status-notice-live-test
build/native-titles.o: src/menubar/native-titles.c src/objc.h src/menubar/native-titles.h src/menubar/image-uuid.h
build/reveal-notice.o: src/menubar/reveal-notice.c src/menubar/reveal-notice.h
build/menubar.dylib: src/menubar/reveal-notice.h
build/companion-trace.o: src/menubar/companion-trace.c src/menubar/companion-trace.h
build/menubar.dylib: src/menubar/companion-trace.h
build/companions.o: src/menubar/companions.c src/menubar/companions.h src/menubar/companion-trace.h src/menubar/reveal-state.h
build/menubar.dylib: src/menubar/companions.h
build/menu-visibility.o: src/menubar/menu-visibility.c src/menubar/menu-visibility.h
build/menubar.dylib: src/menubar/menu-visibility.h
build/menu-status.o: src/menubar/menu-status.c src/menubar/menu-status.h src/menubar/menu-context.h
build/menubar.dylib: src/menubar/menu-status.h
build/menu-context.o: src/menubar/menu-context.c src/menubar/menu-context.h
build/menubar.dylib: src/menubar/menu-context.h
build/menu-context-test: tests/menu-context.c build/menu-context.o
	$(C99) -fblocks tests/menu-context.c build/menu-context.o -o $@
build/code-page.o: src/menubar/code-page.c src/menubar/code-page.h
build/menubar.dylib: src/menubar/code-page.h
build/code-page-test: tests/code-page.c build/code-page.o
	$(C99S) tests/code-page.c build/code-page.o -o $@
build/menu-output.o: src/menubar/menu-output.c src/menubar/menu-output.h
build/menubar.dylib: src/menubar/menu-output.h
build/image-uuid.o: src/menubar/image-uuid.c src/menubar/image-uuid.h src/objc-hook.h
build/menubar.dylib: src/menubar/image-uuid.h
build/image-uuid-test: tests/image-uuid.c build/image-uuid.o
	$(C99S) tests/image-uuid.c build/image-uuid.o -lobjc -o $@

.PHONY: test-panel-source-reveal
test-panel-source-reveal: build/native-titles-test build/panel-reveal-live-test
	MAK4_PANEL_CHANNEL=titles-fixture ./build/native-titles-test
	pgrep -fl 'panel-items panel'
	env -u MAK4_PEAK -u MAK4_MENU_CONFIG -u MAK4_MENUBAR_RC -u MAK4_ICONS_RC -u MAK4_NO_RELAUNCH luajit tests/panel-reveal-live.lua

.PHONY: test-panel-toolbar-hold
test-panel-toolbar-hold: build/panel-reveal-live-test
	pgrep -fl 'panel-items panel'
	env -u MAK4_PEAK -u MAK4_MENU_CONFIG -u MAK4_MENUBAR_RC -u MAK4_ICONS_RC -u MAK4_NO_RELAUNCH luajit tests/panel-reveal-live.lua 3

.PHONY: test-panel-new-space
build/reveal-recipient-probe: scripts/reveal-recipient-probe.c | build
	$(C99S) -fblocks $< -framework CoreGraphics -framework CoreFoundation -o $@
test-panel-new-space: build/panel-reveal-live-test build/reveal-recipient-probe
	pgrep -fl 'panel-items panel'
	./build/reveal-recipient-probe env -u MAK4_PEAK -u MAK4_MENU_CONFIG -u MAK4_MENUBAR_RC -u MAK4_ICONS_RC -u MAK4_NO_RELAUNCH luajit tests/panel-reveal-live.lua 3 --new-space
build/status-order-key.o: src/menubar/status-order-key.c src/menubar/status-order-key.h
build/status-entry.o build/status-lifecycle.o: src/menubar/status-order-key.h
build/status-order-runtime-test: tests/status-order-runtime.m build/tray-layout.o build/tray-grid.o build/tray-metrics.o build/status-order.o build/status-pixels.o | build
	$(OBJCS) $< build/tray-layout.o build/tray-grid.o build/tray-metrics.o build/status-order.o build/status-pixels.o -framework AppKit -framework IOSurface -lbsm -o $@
.PHONY: test-status-order-runtime
test-status-order-runtime: build/status-order-runtime-test build/menubar-status.dylib
	MAK4_PANEL_CHANNEL=order-fixture ./build/status-order-runtime-test "$(CURDIR)/build/menubar-status.dylib"
test-status-order-window-events: build/status-order-runtime-test build/menubar-status.dylib build/window-events-live-test
	+luajit tests/time-budget.lua 2 "test-status-order-runtime test-window-events" -- $(MAKE) test-status-order-runtime test-window-events AUTO_INSTALL=0

.PHONY: test-icon-lookup
test-icon-lookup: build/icon-lookup build/icon-export
	MAK4_VENDOR_DIR="$(VENDOR_DIR)" luajit tests/icon-lookup.lua build/icon-lookup

# Runtime objects converted to C. dyld never unloads an image with Objective-C
# metadata, so these must stay free of it (optimization: per-app stale images).
OBJC_FREE := build/notification-padding.o build/image-uuid.o build/menu-output.o build/code-page.o build/command-reply.o build/popup-content.o \
    build/status-order-key.o build/status-model.o build/status-contract.o \
    build/status-order.o build/status-ax-target.o build/status-pixels.o \
    build/status-canvas.o build/status-transport.o build/status-offer.o \
    build/menu-sources.o build/control-client.o build/reveal-state.o \
    build/tray-metrics.o build/tray-grid.o build/popup-place.o \
    build/menu-status.o build/menu-status-code.o build/menu-context.o build/menu-visibility.o build/companions.o build/companion-trace.o build/reveal-notice.o build/kawase.o \
    build/filter-chain.o build/calls.o build/window-drag.o \
    build/server-channel.o $(SERVER_PATCH_OBJECTS) build/server-runtime.o build/import-page.o build/exit-wait.o \
    build/dock-lifecycle.o build/dock-background.o build/dock-frame.o build/panel-image.o build/finder-preview.o build/background-layers.o build/floor-producer.o build/frame-gate.o build/minimize-target.o \
    build/minimize-targets.o $(OBJC_C) $(OBJC_C_TRY) build/objc-try.o build/status.o build/status-scene.o build/status-test.o \
    build/server-settings.o build/status-discovery.o build/tray-expander.o build/tray-layout.o build/fade-sources.o build/status-launch.o build/source-layout-bridge.o build/dock-badges.o
.PHONY: test-objc-free
test-objc-free: $(OBJC_FREE)
	luajit tests/objc-free.lua $(OBJC_FREE)
test-suite: test-objc-free
build/windowserver-replace-test: tests/windowserver-replace.c src/windowserver.c src/util.c src/util.h | build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wno-deprecated-declarations tests/windowserver-replace.c src/util.c -o $@

.PHONY: test-performance test-performance-live test-status-order-window-events
test-performance: production build/runtime-unload-test build/server-unload-test build/folder-watch-test build/preview-test build/status-launch-test build/panel-process-fixture build/panel-preview-test build/status-order-runtime-test build/window-events-live-test
	luajit tests/test-budgets.lua own
test-performance-live: production build/panel-reveal-live-test $(LIVE_FIXTURES)
	pgrep -fl 'panel-items panel'
	luajit tests/test-budgets.lua live
build/wifi-level.o: src/menubar/wifi-level.c src/menubar/wifi-level.h
build/status-input.o: src/menubar/status-input.c src/menubar/status-input.h
build/status-bitmap-test: tests/status-bitmap.m build/status-view.o build/status-canvas.o build/status-pixels.o build/status-scene.o
	$(OBJC) tests/status-bitmap.m build/status-view.o build/status-canvas.o build/status-pixels.o build/status-scene.o -framework AppKit -framework QuartzCore -framework IOSurface -lbsm -o $@
build/status-navigation.o: src/menubar/status-navigation.c src/menubar/status-navigation.h src/menubar/status-accessibility.h src/objc.h
	$(C99) -fblocks -c src/menubar/status-navigation.c -o $@
build/native-dock-geometry.o: src/dock/native-geometry.c src/dock/native-geometry.h src/menubar/skylight-build.h
build/native-dock-spaces.o: src/dock/native-spaces.c src/dock/native-spaces.h src/menubar/skylight-build.h
build/spring-preferences.o: src/dock/spring-preferences.c src/dock/spring-preferences.h
build/label-protocol.o: src/dock/label-protocol.c src/dock/label-protocol.h
build/preference-protocol.o: src/dock/preference-protocol.c src/dock/preference-protocol.h
build/registration-protocol.o: src/dock/registration-protocol.c src/dock/registration-protocol.h
build/app-menu.o: src/dock/app-menu.c src/dock/app-menu.h src/inject/task-port.h
build/fade-channel.o: src/dock/fade-channel.c src/dock/fade-channel.h
build/menubar-fade.o: src/dock/menubar-fade.c src/dock/menubar-fade.h src/dock/fade-channel.h src/dock/import-page.h src/inject/calls.h
build/folder-watch.o: src/finder/watch.c src/finder/watch.h
build/panel-blur.o: src/menubar/panel-blur.c src/menubar/panel-blur.h
build/icon-bitmap.o: src/icon-bitmap.c src/icon-bitmap.h | build
	$(CC) -arch arm64 -arch arm64e -std=c99 -O2 -Wall -Wextra -c src/icon-bitmap.c -o $@
build/folder-factory.o: src/finder/factory.c src/finder/factory.h src/objc.h
build/appicon-core build/foldericon-core build/backup-test build/preview-test build/finder-preview.dylib: build/icon-bitmap.o src/icon-bitmap.h
build/finder-preview.dylib: build/folder-factory.o src/finder/factory.h
build/icon-bitmap-test: tests/icon-bitmap.c build/icon-bitmap.o src/icon-bitmap.h
	$(CC) -std=c99 -O2 -Wall -Wextra tests/icon-bitmap.c build/icon-bitmap.o -o $@
build/finder-contract-test: tests/finder-contract.c build/folder-factory.o build/icon-bitmap.o src/finder/factory.h src/icon-bitmap.h src/objc.h
	$(C99) tests/finder-contract.c build/folder-factory.o build/icon-bitmap.o -framework CoreFoundation -framework CoreGraphics -lobjc -o $@
.PHONY: test-finder-contract test-icon-bitmap
build/overview-wallpaper.dylib: src/overview/overview-wallpaper.c build/menubar-fade.o build/fade-channel.o build/import-page.o build/code-page.o build/calls.o src/dock/menubar-fade.h src/inject/unload.h src/objc.h
	$(C99) -dynamiclib -fno-vectorize -Wl,-S src/overview/overview-wallpaper.c build/menubar-fade.o build/fade-channel.o build/import-page.o build/code-page.o build/calls.o -framework QuartzCore -framework Foundation -framework CoreGraphics -framework CoreFoundation -lobjc -o $@
build/menubar-fade-test: tests/menubar-fade.c src/dock/menubar-fade.c src/dock/menubar-fade.h src/dock/fade-channel.c src/dock/fade-channel.h src/dock/import-page.h build/import-page.o build/code-page.o build/calls.o
	$(C99S) tests/menubar-fade.c build/import-page.o build/code-page.o build/calls.o -framework CoreGraphics -framework CoreFoundation -o $@
build/menubar-fade-import-test: tests/menubar-fade-import.c src/dock/menubar-fade.c src/dock/menubar-fade.h src/dock/fade-channel.c src/dock/fade-channel.h src/dock/import-page.h build/import-page.o build/code-page.o build/calls.o
	$(C99S) tests/menubar-fade-import.c build/import-page.o build/code-page.o build/calls.o -framework CoreGraphics -framework CoreFoundation -F/System/Library/PrivateFrameworks -framework SkyLight -o $@

.PHONY: test-menubar-fade
test-menubar-fade: build/menubar-fade-test build/menubar-fade-import-test
	./build/menubar-fade-test
	./build/menubar-fade-import-test
build/folder-image.o: src/finder/image.c src/finder/image.h src/finder/artwork.h src/objc.h
build/buttons-restore-old-sdk-probe: scripts/buttons-restore-probe.c
	$(C99S) -Wl,-platform_version,macos,11.0,15.5 scripts/buttons-restore-probe.c -framework AppKit -framework QuartzCore -lobjc -o $@

.PHONY: test-buttons-renderers
test-buttons-renderers: build/buttons-restore-probe build/buttons-restore-old-sdk-probe build/window-buttons.dylib
	./build/buttons-restore-probe "$(CURDIR)/build/window-buttons.dylib" "$(CURDIR)/assets/buttons"
	./build/buttons-restore-old-sdk-probe "$(CURDIR)/build/window-buttons.dylib" "$(CURDIR)/assets/buttons"
build/notification-owner.o: src/menubar/notification-owner.c src/menubar/notification-owner.h src/menubar/notification-padding.h
build/notification-owner-test: tests/notification-owner.c build/notification-owner.o build/notification-padding.o
	$(C99) tests/notification-owner.c build/notification-owner.o build/notification-padding.o -framework CoreFoundation -o $@
test-notification-owner: build/notification-owner-test
	./build/notification-owner-test /System/Library/CoreServices/NotificationCenter.app/Contents/MacOS/NotificationCenter
build/status-tracking-input-test: tests/status-tracking-input.c build/status-transport.o build/status-pixels.o
	$(C99S) -fblocks tests/status-tracking-input.c build/status-transport.o build/status-pixels.o -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lbsm -o $@
build/panel-material.o: src/menubar/panel-material.c src/menubar/panel-material.h src/menubar/panel-blur.h src/menubar/image-uuid.h src/objc.h
build/panel-material-test: tests/panel-material.c build/panel-material.o build/panel-blur.o build/image-uuid.o
	$(C99) tests/panel-material.c build/panel-material.o build/panel-blur.o build/image-uuid.o -framework AppKit -framework QuartzCore -lobjc -o $@
build/handoff-protocol.o: src/dock/handoff-protocol.c src/dock/handoff-protocol.h
build/server-handoff.o: src/dock/server-handoff.c src/dock/server-handoff.h src/dock/handoff-protocol.h
build/universal-owner.o: tests/universal-owner.c tests/universal-owner.h src/menubar/skylight-build.h
build/dock-ownership-test: tests/dock-ownership.c build/universal-owner.o tests/universal-owner.h | build
	$(C99S) tests/dock-ownership.c build/universal-owner.o -framework CoreFoundation -framework CoreGraphics -framework Security -o $@
test-suite: test-dock-ownership

# --- Shared header prerequisites and grouped compilation rules ---
build/bar.o build/menu-accessibility.o build/menu-input.o build/menu-session.o build/menu-view.o build/popup-menu.o build/status-accessibility.o build/status-ax-target.o build/status-banner.o build/status-contract.o build/status-lifecycle.o build/status-model.o build/status-registration.o build/status-scene.o build/status-views.o: src/menubar/mb-objc.h
HELPER_TEST_BINS := build/asset-path-test build/background-layers-test build/backup-test build/cache-publish-test build/dock-daemon-contract build/dock-floor-background-test build/dock-menu-test build/finder-contract-test build/folder-watch-test build/kde-svg-test build/mak4-cli-test build/mak4-install-test build/mak4-lifecycle-test build/menu-session-test build/menubar-bar-test build/menubar-control-port-test build/menubar-events-test build/menubar-fade-test build/menubar-status-test build/native-overview-test build/notification-owner-test build/owner-record-test build/panel-background-test build/panel-gpu-test build/panel-installed-test build/panel-material-test build/panel-preview-test build/panel-process-test build/panel-retirement-test build/panel-reveal-live-test build/popup-hold-test build/popup-menu-test build/preview-test build/root-task-port-test build/runtime-ctl-test build/runtime-unload-test build/server-unload-test build/status-accessibility-runtime-test build/status-banner-test build/status-bitmap-test build/status-extended-input-test build/status-launch-test build/status-lifecycle-test build/status-order-runtime-test build/status-owners-c-test build/status-pixels-test build/status-transport-app-test build/status-transport-test build/style-cache-test build/theme-switch-c-test build/theme-test build/windowserver-replace-test
$(HELPER_TEST_BINS): tests/helpers.h

C99_OBJS := build/app-menu.o build/battery-icon.o build/calls.o build/dock-lifecycle.o build/exit-wait.o build/fade-channel.o build/filter-chain.o build/folder-artwork.o build/folder-factory.o build/folder-image.o build/folder-watch.o build/import-page.o build/input-region.o build/label-protocol.o build/launch-environment.o build/menu-notice.o build/menubar-fade.o build/minimize-target.o build/minimize-targets.o build/native-dock-geometry.o build/native-dock-spaces.o build/notification-owner.o build/notification-padding.o build/panel-blur.o build/panel-material.o build/popup-place.o build/preference-protocol.o build/registration-protocol.o build/reveal-state.o build/server-channel.o build/spring-preferences.o build/status-ax-target.o build/status-contract.o build/status-model.o build/status-order.o build/status-pixels.o build/status-record.o build/status-scene.o build/task-image.o build/tray-applets.o build/tray-art.o build/tray-battery.o build/tray-grid.o build/tray-keyboard.o build/tray-metrics.o build/tray-playing.o build/tray-sound.o build/wifi-level.o build/window-drag.o
$(C99_OBJS): | build
	$(C99) -c $(firstword $(filter %.c %.m,$^)) -o $@
C99S_OBJS := build/app-activate.o build/app-windows.o build/background-layers.o build/badge-text.o build/clock-layout.o build/clock-line.o build/clock-renderer.o build/code-page.o build/command-reply.o build/companion-trace.o build/control-client.o build/dock-call.o build/dock-spaces.o build/docking.o build/fade-sources.o build/floor-producer.o build/handoff-protocol.o build/host-state.o build/icon-highlight.o build/image-uuid.o build/inject-reclaim.o build/menu-sources.o build/menu-status-code.o build/menu-visibility.o build/owner-record.o build/panel-appearance.o build/panel-theme.o build/popup-content.o build/preview-metrics.o build/retired-keys.o build/reveal-notice.o build/row-geometry.o build/server-settings.o build/source-layout-state.o build/space-reveal.o build/space-state.o build/status-canvas.o build/status-discovery.o build/status-input.o build/status-model-layout.o build/status-order-key.o build/status-startup.o build/task-badge.o build/task-geometry.o build/task-port.o build/tray-expander.o build/tray-layout.o build/universal-owner.o build/update-schedule.o build/window-coverage.o build/window-query.o build/window-spaces.o
$(C99S_OBJS): | build
C99S_BLOCKS_OBJS := build/companions.o build/dock-badges.o build/frame-gate.o build/menu-actions.o build/menu-context.o build/menu-output.o build/menu-query.o build/menu-status.o build/native-overview.o build/owner-batch.o build/owner-set.o build/owner-watch.o build/panel-ready.o build/reveal-events.o build/server-handoff.o build/source-layout-bridge.o build/status-banner.o build/status-launch.o build/status-notice.o build/status-offer.o build/status-transport.o build/window-events.o build/window-moves.o
$(C99S_BLOCKS_OBJS): | build
C99_VIS_OBJS := build/frame-piece.o build/raster-stretch.o build/task-theme.o
$(C99_VIS_OBJS): | build
C99S_VIS_OBJS := build/panel-geometry.o build/weak-ivar.o
$(C99S_VIS_OBJS): | build
C99_NOVEC_VIS_OBJS := build/dock-frame.o build/panel-image.o
$(C99_NOVEC_VIS_OBJS): | build
build/app-activate.o:
	$(C99S) -c src/panel/app-activate.c -o $@
build/app-windows.o:
	$(C99S) -c src/panel/app-windows.c -o $@
build/background-layers.o:
	$(C99S) -c src/dock/background-layers.c -o $@
build/badge-text.o:
	$(C99S) -c src/panel/badge-text.c -o $@
build/clock-layout.o:
	$(C99S) -c src/panel/clock-layout.c -o $@
build/clock-line.o:
	$(C99S) -c src/panel/clock-line.c -o $@
build/clock-renderer.o:
	$(C99S) -c src/panel/clock-renderer.c -o $@
build/code-page.o:
	$(C99S) -c src/menubar/code-page.c -o $@
build/command-reply.o:
	$(C99S) -c src/menubar/command-reply.c -o $@
build/companion-trace.o:
	$(C99S) -c src/menubar/companion-trace.c -o $@
build/control-client.o:
	$(C99S) -c src/menubar/control-client.c -o $@
build/dock-call.o:
	$(C99S) -c src/dock/call.c -o $@
build/dock-spaces.o:
	$(C99S) -c src/panel/dock-spaces.c -o $@
build/docking.o:
	$(C99S) -c src/panel/docking.c -o $@
build/fade-sources.o:
	$(C99S) -c src/panel/fade-sources.c -o $@
build/floor-producer.o:
	$(C99S) -c src/dock/floor-producer.c -o $@
build/handoff-protocol.o:
	$(C99S) -c src/dock/handoff-protocol.c -o $@
build/host-state.o:
	$(C99S) -c src/panel/host-state.c -o $@
build/icon-highlight.o:
	$(C99S) -c src/panel/icon-highlight.c -o $@
build/image-uuid.o:
	$(C99S) -c src/menubar/image-uuid.c -o $@
build/inject-reclaim.o:
	$(C99S) -c src/inject/reclaim.c -o $@
build/menu-sources.o:
	$(C99S) -c src/menubar/menu-sources.c -o $@
build/menu-status-code.o:
	$(C99S) -c src/menubar/menu-status-code.c -o $@
build/menu-visibility.o:
	$(C99S) -c src/menubar/menu-visibility.c -o $@
build/owner-record.o:
	$(C99S) -c src/menubar/owner-record.c -o $@
build/panel-appearance.o:
	$(C99S) -c src/menubar/panel-appearance.c -o $@
build/panel-theme.o:
	$(C99S) -c src/menubar/panel-theme.c -o $@
build/popup-content.o:
	$(C99S) -c src/menubar/popup-content.c -o $@
build/preview-metrics.o:
	$(C99S) -c src/panel/preview-metrics.c -o $@
build/retired-keys.o:
	$(C99S) -c src/panel/retired-keys.c -o $@
build/reveal-notice.o:
	$(C99S) -c src/menubar/reveal-notice.c -o $@
build/row-geometry.o:
	$(C99S) -c src/panel/row-geometry.c -o $@
build/server-settings.o:
	$(C99S) -c src/panel/server-settings.c -o $@
build/source-layout-state.o:
	$(C99S) -c src/panel/source-layout-state.c -o $@
build/space-reveal.o:
	$(C99S) -c src/panel/space-reveal.c -o $@
build/space-state.o:
	$(C99S) -c src/panel/space-state.c -o $@
build/status-canvas.o:
	$(C99S) -c src/menubar/status-canvas.c -o $@
build/status-discovery.o:
	$(C99S) -c src/panel/status-discovery.c -o $@
build/status-input.o:
	$(C99S) -c src/menubar/status-input.c -o $@
build/status-model-layout.o:
	$(C99S) -c src/menubar/status-model-layout.c -o $@
build/status-order-key.o:
	$(C99S) -c src/menubar/status-order-key.c -o $@
build/status-startup.o:
	$(C99S) -c src/panel/status-startup.c -o $@
build/task-badge.o:
	$(C99S) -c src/panel/task-badge.c -o $@
build/task-geometry.o:
	$(C99S) -c src/panel/task-geometry.c -o $@
build/task-port.o:
	$(C99S) -c src/inject/task-port.c -o $@
build/tray-expander.o:
	$(C99S) -c src/panel/tray-expander.c -o $@
build/tray-layout.o:
	$(C99S) -c src/panel/tray-layout.c -o $@
build/universal-owner.o:
	$(C99S) -c tests/universal-owner.c -o $@
build/update-schedule.o:
	$(C99S) -c src/panel/update-schedule.c -o $@
build/window-coverage.o:
	$(C99S) -c src/menubar/window-coverage.c -o $@
build/window-query.o:
	$(C99S) -c src/panel/window-query.c -o $@
build/window-spaces.o:
	$(C99S) -c src/panel/window-spaces.c -o $@
build/companions.o:
	$(C99S) -fblocks -c src/menubar/companions.c -o $@
build/dock-badges.o:
	$(C99S) -fblocks -c src/panel/dock-badges.c -o $@
build/frame-gate.o:
	$(C99S) -fblocks -c src/dock/frame-gate.c -o $@
build/menu-actions.o:
	$(C99S) -fblocks -c src/panel/menu-actions.c -o $@
build/menu-context.o:
	$(C99S) -fblocks -c src/menubar/menu-context.c -o $@
build/menu-output.o:
	$(C99S) -fblocks -c src/menubar/menu-output.c -o $@
build/menu-query.o:
	$(C99S) -fblocks -c src/panel/menu-query.c -o $@
build/menu-status.o:
	$(C99S) -fblocks -c src/menubar/menu-status.c -o $@
build/native-overview.o:
	$(C99S) -fblocks -c src/menubar/native-overview.c -o $@
build/owner-batch.o:
	$(C99S) -fblocks -c src/menubar/owner-batch.c -o $@
build/owner-set.o:
	$(C99S) -fblocks -c src/menubar/owner-set.c -o $@
build/owner-watch.o:
	$(C99S) -fblocks -c src/panel/owner-watch.c -o $@
build/panel-ready.o:
	$(C99S) -fblocks -c src/panel/ready.c -o $@
build/reveal-events.o:
	$(C99S) -fblocks -c src/panel/reveal-events.c -o $@
build/server-handoff.o:
	$(C99S) -fblocks -c src/dock/server-handoff.c -o $@
build/source-layout-bridge.o:
	$(C99S) -fblocks -c src/panel/source-layout.c -o $@
build/status-banner.o:
	$(C99S) -fblocks -c src/menubar/status-banner.c -o $@
build/status-launch.o:
	$(C99S) -fblocks -c src/panel/status-launch.c -o $@
build/status-notice.o:
	$(C99S) -fblocks -c src/panel/status-notice.c -o $@
build/status-offer.o:
	$(C99S) -fblocks -c src/menubar/status-offer.c -o $@
build/status-transport.o:
	$(C99S) -fblocks -c src/menubar/status-transport.c -o $@
build/window-events.o:
	$(C99S) -fblocks -c src/panel/window-events.c -o $@
build/window-moves.o:
	$(C99S) -fblocks -c src/panel/window-moves.c -o $@
build/frame-piece.o:
	$(C99) -fvisibility=hidden -c src/dock/frame-piece.c -o $@
build/raster-stretch.o:
	$(C99) -fvisibility=hidden -c src/menubar/raster-stretch.c -o $@
build/task-theme.o:
	$(C99) -fvisibility=hidden -c src/panel/task-theme.c -o $@
build/panel-geometry.o:
	$(C99S) -fvisibility=hidden -c src/menubar/panel-geometry.c -o $@
build/weak-ivar.o:
	$(C99S) -fvisibility=hidden -c src/menubar/weak-ivar.c -o $@
build/dock-frame.o:
	$(C99) -fno-vectorize -fvisibility=hidden -c src/dock/frame.c -o $@
build/panel-image.o:
	$(C99) -fno-vectorize -fvisibility=hidden -c src/menubar/panel-image.c -o $@

SIMPLE_TESTS := test-asset-path test-background-layers test-dock-floor-background test-buttons-contract test-menu-status-code test-tray-grid test-work-area test-owner-record test-status-transport test-tray-sound test-tray-playing test-tray-keyboard test-status-pixels test-popup-menu test-status-canvas test-popup-hold test-menu-session test-menu-context test-code-page test-image-uuid test-windowserver-replace test-status-bitmap test-icon-bitmap test-finder-contract test-status-tracking-input test-panel-material test-dock-ownership test-native-overview
SIMPLE_STANDALONE_TESTS := test-folder-watch test-preview
.PHONY: $(SIMPLE_TESTS) $(SIMPLE_STANDALONE_TESTS)
$(SIMPLE_TESTS) $(SIMPLE_STANDALONE_TESTS): test-%: build/%-test
	./build/$*-test
build/background-layers-test build/buttons-restore-old-sdk-probe build/code-page-test build/dock-floor-background-test build/exit-wait-test build/finder-contract-test build/folder-watch-test build/icon-bitmap-test build/image-uuid-test build/inject-smoke-loader build/inject-smoke-runtime.dylib build/inject-smoke-target build/menu-context-test build/menu-panel.o build/menu-session-test build/menu-status-code-test build/menubar-fade-import-test build/menubar-fade-test build/notification-owner-test build/kde-svg-test build/overview-wallpaper.dylib build/owner-record-test build/panel-gpu-test build/panel-background-test build/panel-material-test build/popup-hold-test build/popup-menu-test build/source-layout.o build/status-accessibility-runtime-test build/status-banner-test build/status-bitmap-test build/status-launch-fixture.o build/status-launch-test build/status-lifecycle-test build/status-navigation.o build/status-notice-live-test build/status-pixels-test build/status-tracking-input-test build/status-transport-app-test build/status-transport-test build/tray-applets-test build/tray-battery-test build/tray-expander-test build/tray-grid-test build/tray-keyboard-test build/tray-playing-test build/tray-sound-test build/window-events-live-test build/work-area-test: | build

.PHONY: test-smoke
test-smoke: build/dock-retirement-client
	pgrep -fl 'panel-items panel'
	mak4 -p -s
	luajit tests/dock-minimize.lua
