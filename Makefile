# One build tree for every mak4 component. Outputs go to build/.
.DEFAULT_GOAL := all
CXX := clang++
CXXFLAGS := -std=c++17 -O2 -Wall -Wextra
# Injected dylibs must be arm64e (boot-args -arm64e_preview_abi).
ARCH := $(shell uname -m | sed 's/^arm64$$/arm64e/')
# Injected images are loaded by content hash and a loaded image stays mapped, so a rebuild of
# the same source must give the same bytes: clang's loop vectorizer orders some lanes
# differently from run to run, and the linked debug map names clang's temporary objects.
DYLIB := -arch $(ARCH) -std=c++17 -O2 -Wall -Wextra -dynamiclib -fno-vectorize -Wl,-S
CACHE_LIBS := -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -lz

CORES := build/mak4 build/mak4-root build/mak4-hash build/mak4-sync build/mak4-report build/appicon-core build/foldericon-core build/dock-call build/mak4-inject build/mak4-reclaim build/mak4-windowserver build/window-buttons build/mak4-thumbnail

build/mak4 build/mak4-cli-test build/mak4-lifecycle-test \
    build/mak4-elevation-test build/theme-test build/mak4-icons-test \
    build/mak4-hash build/mak4-windowserver build/windowserver-replace-test: src/digest.h

# Media thumbnails for files Quick Look cannot open, from FFmpeg's libraries
# (the host architecture: Homebrew builds them without arm64e).
build/mak4-thumbnail: src/thumbnail.c
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< $$(pkg-config --cflags --libs libavformat libavcodec libavutil libswscale) -framework CoreFoundation -framework CoreGraphics -framework ImageIO -o $@
.PHONY: probe-thumbnail
probe-thumbnail: build/mak4-thumbnail
	@mkdir -p build/probe
	luajit scripts/thumbnail-compare.lua build/mak4-thumbnail | tee build/probe/thumbnail.txt
DYLIBS := build/overview-wallpaper.dylib build/dock-tile.dylib build/dock-background.dylib build/dock-services.dylib build/menubar.dylib build/menubar-icons.dylib build/finder-preview.dylib build/window-buttons.dylib

.PHONY: all production install cores dylibs test clean

.PHONY: test-suite test-lifetimes-run
test: all
	+luajit tests/time-budget.lua 10 "test-lifetimes test-panel-preview" -- $(MAKE) test-lifetimes-run AUTO_INSTALL=0
	$(MAKE) -j5 test-suite AUTO_INSTALL=0
PREFIX ?= $(or $(HOMEBREW_PREFIX),$(shell cat build/.install-prefix 2>/dev/null),/usr/local)
PANEL_RUNTIME = build/panel-session build/panel-items build/menubar-bar build/menubar-bar.dylib build/menubar-status build/menubar-status.dylib build/top-windows
# Installed artifacts only. Probes, benchmarks and test dylibs stay in build/.
PRODUCTION_ARTIFACTS = $(CORES) $(DYLIBS) $(PANEL_RUNTIME) build/mak4-dockd
production: cores dylibs assets $(PANEL_RUNTIME) build/dock-client-probe build/dock-label-redirect.dylib build/dock-label-contract assets/tasks/pieces.tsv assets/panel/solid/pieces.tsv
production: build/mak4-dockd build/dock-daemon-contract
	@mkdir -p build
	@printf '%s\n' $(PRODUCTION_ARTIFACTS) > build/.production-manifest
all: production build/mak4-install
	@if test -f build/.install-prefix && test "$(AUTO_INSTALL)" != 0; then build/mak4-install "$$(cat build/.install-prefix)"; fi
install: production build/mak4-install
	build/mak4-install "$(PREFIX)" "$(DESTDIR)"
cores: $(CORES)
dylibs: $(DYLIBS)

# --- icon-cache cores (client binaries, admin writes happen at run time) ---
build/%-core: src/%.cpp src/iconcache.hpp src/image.h src/fit.hpp src/preview.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< build/icon-bitmap.o $(CACHE_LIBS) $(LDLIBS) -o $@

# --- injected dylibs (native loads; LLDB for Finder launch-time loading) ---
build/menubar-bar build/menubar-status: src/menubar/control-client.h
build/menubar-icons.dylib build/menubar-icon-host-test: src/panel/applet-hover.h src/panel/icon-highlight.h
build/menubar-icons.dylib build/menubar-icon-host-test build/menubar-wifi-native-test: src/text-line.h
build/menubar-icons.dylib build/menubar-icon-host-test build/menubar-wifi-native-test: src/menubar/status-activation.h build/status-activation.o
build/menubar-status.dylib build/menubar-status-test.dylib build/menubar-status-test: src/panel/tray-grid.h build/tray-metrics.o
build/panel-row-test: src/panel/tray-grid.h build/tray-metrics.o
build/menubar-bar.dylib build/menubar-bar-test build/panel-items build/panel-host-test: src/panel/applet-hover.h src/panel/icon-highlight.h
build/panel-items build/panel-host-test build/panel-fallback-model-test: src/panel/window-moves.h build/window-moves.o src/menubar/spaces.h src/menubar/skylight-build.h src/panel/window-events.h
build/panel-items build/panel-host-test build/panel-fallback-model-test: src/menubar/reveal-state.h

build/window-events-live-test: tests/window-events.m src/panel/window-events.h build/window-events.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc -fblocks $< build/window-events.o -framework AppKit -o $@
.PHONY: test-window-events test-native-menu-frames
test-window-events: build/window-events-live-test build/window-events-test
	./build/window-events-test
	./build/window-events-live-test
test-native-menu-frames: test-window-events

build/dock-tile.dylib: src/dock/tile.c src/image.h src/dock/port.h src/objc.h src/inject/unload.h src/inject/calls.h build/calls.o
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -dynamiclib -Wl,-S $< build/calls.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -o $@

build/import-page.o: src/dock/import-page.c src/dock/import-page.h src/menubar/code-page.h

build/calls.o: src/inject/calls.c src/inject/calls.h

build/dock-lifecycle.o: src/dock/lifecycle.c src/dock/lifecycle.h src/dock/import-page.h src/inject/calls.h

build/frame-gate.o: src/dock/frame-gate.c src/dock/frame-gate.h src/dock/minimize-target.h src/dock/import-page.h src/dock/lifecycle.h src/inject/calls.h

build/background-layers.o: src/dock/background-layers.c src/dock/background-layers.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/background-layers-test: tests/background-layers.m build/background-layers.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/background-layers.o -framework QuartzCore -framework Foundation -o $@
.PHONY: test-background-layers
test-background-layers: build/background-layers-test
	./build/background-layers-test
test-suite: test-background-layers

build/frame-render.o: src/dock/frame-render.cpp src/dock/frame-render.h src/dock/frame.hpp src/dock/frame-piece.h src/iconcache.hpp src/image.h
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fno-vectorize -fvisibility=hidden -fvisibility-inlines-hidden -c $< -o $@

build/dock-background.o: src/dock/background.c src/dock/background-layers.h src/dock/frame-gate.h src/dock/frame-render.h src/dock/lifecycle.h src/dock/menubar-fade.h src/dock/minimize-target.h src/dock/port.h src/dock/server-handoff.h src/inject/calls.h src/inject/unload.h src/objc.h src/objc-hook.h build/objc-try.o
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fno-vectorize -fexceptions -c $< -o $@.c.o
	ld -r -arch $(ARCH) $@.c.o build/objc-try.o -o $@
	rm -f $@.c.o

build/dock-background.dylib: build/dock-background.o build/frame-render.o build/server-handoff.o build/handoff-protocol.o build/background-layers.o build/frame-piece.o build/menubar-fade.o build/fade-channel.o build/import-page.o build/frame-gate.o build/minimize-target.o build/code-page.o build/dock-lifecycle.o build/calls.o
	@mkdir -p build
	$(CC) -arch $(ARCH) -dynamiclib -fno-vectorize -Wl,-S $^ $(CACHE_LIBS) -lc++ -o $@

build/dock-retirement-probe.dylib: scripts/dock-retirement-probe.c
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -dynamiclib $< -framework CoreFoundation -framework CoreGraphics -lobjc -o $@
	codesign --force --sign - $@

build/dock-lifecycle-probe.dylib: scripts/dock-lifecycle-probe.c
	@mkdir -p build/probe/dock-retirement
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -dynamiclib -DMAK4_DOCK_PROBE_OUTPUT='"$(CURDIR)/build/probe/dock-retirement/census.txt"' $< -framework CoreFoundation -framework CoreGraphics -lobjc -o $@
	codesign --force --sign - $@

build/dock-order-probe.dylib: scripts/dock-order-probe.c build/import-page.o build/code-page.o
	@mkdir -p build/probe/dock-retirement
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -dynamiclib -DMAK4_DOCK_PROBE_OUTPUT='"$(CURDIR)/build/probe/dock-retirement/order.txt"' $< build/import-page.o build/code-page.o -lobjc -o $@
	codesign --force --sign - $@

build/status-replicant-probe.dylib: scripts/status-replicant-probe.m
	@mkdir -p build/probe/status-replicant
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc -dynamiclib -DMAK4_REPLICANT_PROBE_OUTPUT='"$(CURDIR)/build/probe/status-replicant/log.txt"' $< -framework AppKit -o $@
	codesign --force --sign - $@

build/menu-window-probe: scripts/menu-window-probe.m
	@mkdir -p build/probe/menu-window
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< -framework AppKit -framework QuartzCore -o $@

build/window-notice-probe: scripts/window-notice-probe.m
	@mkdir -p build/probe/window-notice
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< -framework AppKit -o $@

build/clock-detach-probe.dylib: scripts/clock-detach-probe.m
	@mkdir -p build
	clang -arch arm64e -O2 -Wall -Wextra -Wno-deprecated-declarations -Wno-arc-performSelector-leaks -fobjc-arc -dynamiclib $< -framework AppKit -o $@

build/display-mode-probe: scripts/display-mode-probe.c scripts/display-window-state.c scripts/display-window-state.h
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< scripts/display-window-state.c -framework ApplicationServices -o $@

build/panel-transition-probe: scripts/panel-transition-probe.m
	@mkdir -p build/probe/panel-transition
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< -framework AppKit -o $@

build/dock-retirement-client: tests/dock-retirement-client.m
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< -framework AppKit -o $@

build/dock-autohide-probe: scripts/dock-autohide-probe.c
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< -o $@

.PHONY: test-dock-retirement-live
test-dock-retirement-live: build/dock-retirement-probe.dylib build/dock-retirement-client build/dock-reservation-probe build/dock-autohide-probe
	luajit tests/dock-retirement.lua

.PHONY: test-dock-minimize-live
test-dock-minimize-live: build/dock-retirement-client
	luajit tests/dock-minimize.lua

build/dock-services.dylib: src/dock/services.c src/dock/port.h src/inject/unload.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -dynamiclib -Wl,-S $< -framework CoreFoundation -lobjc -o $@

build/dock-client-probe: scripts/dock-client-probe.mm src/dock/registration-protocol.h build/registration-protocol.o build/native-dock-spaces.o src/dock/native-spaces.h build/native-dock-geometry.o src/dock/native-geometry.h src/menubar/skylight-build.h
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -Wno-deprecated-declarations -fobjc-arc $< build/registration-protocol.o build/native-dock-spaces.o build/native-dock-geometry.o -framework AppKit -o $@

# Read-only contract recovery against native Dock; never part of production.
build/dock-registration-test: scripts/dock-registration-probe.mm src/dock/registration-protocol.h build/registration-protocol.o
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -Wno-deprecated-declarations $< build/registration-protocol.o -framework AppKit -framework Carbon -o $@
.PHONY: test-dock-registration
test-dock-registration: build/dock-registration-test
	./build/dock-registration-test

build/dock-label-redirect.dylib: scripts/dock-label-redirect.c
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -dynamiclib $< -o $@

build/dock-label-contract: tests/dock-label-contract.mm src/dock/label-protocol.h build/label-protocol.o
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc $< build/label-protocol.o -framework Foundation -lbsm -o $@

build/mak4-dockd: src/dock/compat-daemon.c build/handoff-protocol.o src/dock/handoff-protocol.h src/dock/preference-protocol.h build/preference-protocol.o src/dock/registration-protocol.h build/registration-protocol.o build/native-dock-spaces.o src/dock/native-spaces.h build/native-dock-geometry.o src/dock/native-geometry.h src/menubar/skylight-build.h build/spring-preferences.o src/dock/spring-preferences.h build/label-protocol.o src/dock/label-protocol.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks $< build/handoff-protocol.o build/registration-protocol.o build/preference-protocol.o build/label-protocol.o build/spring-preferences.o build/native-dock-spaces.o build/native-dock-geometry.o -framework CoreFoundation -framework ApplicationServices -lbsm -o $@

build/dock-daemon-contract: tests/dock-daemon.mm src/dock/preference-protocol.h build/preference-protocol.o src/dock/registration-protocol.h build/registration-protocol.o build/native-dock-spaces.o src/dock/native-spaces.h build/native-dock-geometry.o src/dock/native-geometry.h src/menubar/skylight-build.h build/spring-preferences.o src/dock/spring-preferences.h build/label-protocol.o src/dock/label-protocol.h
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -Wno-deprecated-declarations -fobjc-arc $< build/registration-protocol.o build/preference-protocol.o build/label-protocol.o build/spring-preferences.o build/native-dock-spaces.o build/native-dock-geometry.o -framework Foundation -framework ApplicationServices -o $@

.PHONY: test-dock-daemon
test-dock-daemon: build/mak4-dockd build/dock-daemon-contract build/dock-client-probe build/dock-label-redirect.dylib
	./build/dock-daemon-contract "$(CURDIR)/build/mak4-dockd" "$(CURDIR)/build/dock-client-probe" "$(CURDIR)/build/dock-label-redirect.dylib"

build/dock-badges.o: src/panel/dock-badges.m src/panel/dock-badges.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc -c $< -o $@

build/dock-badges-test: tests/dock-badges.mm build/dock-badges.o src/panel/dock-badges.h build/dock-items.o build/app-menu.o build/dock-options.o src/panel/dock-items.h build/task-model.o build/launch-environment.o build/app-activate.o build/window-spaces.o
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc tests/dock-badges.mm build/dock-badges.o build/dock-items.o build/app-menu.o build/dock-options.o build/task-model.o build/launch-environment.o build/app-activate.o build/window-spaces.o -framework AppKit -framework ApplicationServices -o $@

.PHONY: test-dock-badges
test-dock-badges: build/mak4-dockd build/dock-badges-test build/dock-client-probe build/dock-label-redirect.dylib
	./build/dock-badges-test "$(CURDIR)/build/mak4-dockd" "$(CURDIR)/build/dock-client-probe" "$(CURDIR)/build/dock-label-redirect.dylib"

.PHONY: test-dock-label-contract
test-dock-label-contract: build/dock-client-probe build/dock-label-redirect.dylib build/dock-label-contract
	./build/dock-label-contract "$(CURDIR)/build/dock-client-probe" "$(CURDIR)/build/dock-label-redirect.dylib"
	./build/dock-label-contract "$(CURDIR)/build/dock-client-probe" "$(CURDIR)/build/dock-label-redirect.dylib" ""
	./build/dock-label-contract "$(CURDIR)/build/dock-client-probe" "$(CURDIR)/build/dock-label-redirect.dylib" "7 • Küçük 🐧"

build/folder-artwork.o: src/finder/artwork.c src/finder/artwork.h src/image.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/folder-artwork-test: tests/folder-artwork.c build/folder-artwork.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/folder-artwork.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -o $@

.PHONY: test-folder-artwork
test-folder-artwork: build/folder-artwork-test
	MAK4_ROOT="$(CURDIR)" ./build/folder-artwork-test on
	MAK4_ROOT="$(CURDIR)" ./build/folder-artwork-test off

test-suite: test-folder-artwork

build/finder-preview.dylib: src/finder/preview.cpp build/folder-artwork.o src/finder/artwork.h build/folder-image.o src/finder/image.h src/finder/watch.h build/folder-watch.o src/preview.hpp src/dock/port.hpp src/inject/unload.h src/iconcache.hpp src/image.h
	@mkdir -p build
	$(CXX) $(DYLIB) $< build/folder-artwork.o build/folder-watch.o build/folder-factory.o build/folder-image.o build/icon-bitmap.o $(CACHE_LIBS) -framework QuickLook -framework CoreServices -o $@

build/folder-watch-test: tests/folder-watch.cpp tests/check.hpp src/finder/watch.h build/folder-watch.o
	$(CXX) -arch $(ARCH) $(CXXFLAGS) $< build/folder-watch.o -framework CoreServices -o $@
.PHONY: test-folder-watch
test-folder-watch: build/folder-watch-test
	./build/folder-watch-test

build/folder-workers-test: tests/folder-workers.cpp build/folder-artwork.o build/folder-image.o src/finder/image.h tests/check.hpp src/finder/preview.cpp src/finder/watch.h build/folder-watch.o src/preview.hpp src/dock/port.hpp src/inject/unload.h src/iconcache.hpp src/image.h
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -Wno-auto-var-id $< build/folder-artwork.o build/folder-watch.o build/folder-factory.o build/folder-image.o build/icon-bitmap.o $(CACHE_LIBS) -framework Foundation -framework QuickLook -framework CoreServices -o $@
.PHONY: test-folder-workers
test-folder-workers: build/folder-workers-test
	./build/folder-workers-test
test-suite: test-folder-workers

build/runtime-unload-test: tests/runtime-unload.m
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< -framework AppKit -o $@

.PHONY: test-runtime-unload
UNLOAD_TESTS := test-unload-bar test-unload-status test-unload-icons test-unload-buttons test-unload-preview test-unload-services test-unload-tile test-unload-background
LIFETIME_TESTS := test-runtime-unload test-server-unload test-folder-watch test-preview test-status-launch test-panel-process
test-lifetimes-run: test-runtime-unload
	+$(MAKE) -j5 $(filter-out test-runtime-unload,$(LIFETIME_TESTS)) test-panel-preview AUTO_INSTALL=0
test-runtime-unload: build/runtime-unload-test build/menubar-bar.dylib build/menubar-status.dylib build/menubar-icons.dylib build/window-buttons.dylib build/finder-preview.dylib build/dock-services.dylib build/dock-tile.dylib build/dock-background.dylib
	+luajit tests/time-budget.lua 5 test-runtime-unload -- $(MAKE) -j10 $(UNLOAD_TESTS) AUTO_INSTALL=0

.PHONY: $(UNLOAD_TESTS)
test-unload-bar: build/runtime-unload-test build/menubar-bar.dylib
	MAK4_PANEL_CHANNEL=unload-bar ./build/runtime-unload-test build/menubar-bar.dylib mak4_menubar_bar_call restore tests/bar-unload
test-unload-status: build/runtime-unload-test build/menubar-status.dylib
	MAK4_PANEL_CHANNEL=unload-status ./build/runtime-unload-test build/menubar-status.dylib mak4_menubar_status_call restore tests/status-unload
test-unload-icons: build/runtime-unload-test build/menubar-icons.dylib
	./build/runtime-unload-test build/menubar-icons.dylib idle release
test-unload-buttons: test-unload-buttons-restore test-unload-buttons-release
test-unload-buttons-restore: build/runtime-unload-test build/window-buttons.dylib
	./build/runtime-unload-test build/window-buttons.dylib mak4_buttons_call restore assets/buttons
test-unload-buttons-release: build/runtime-unload-test build/window-buttons.dylib
	./build/runtime-unload-test build/window-buttons.dylib mak4_buttons_call release assets/buttons

.PHONY: test-resident-unload
build/unload-fence-test: tests/unload-fence.c src/inject/unload.h
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< -framework CoreFoundation -o $@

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

test-preview: build/preview-test
	./build/preview-test

build/window-buttons.dylib: src/buttons/runtime.c src/buttons/contract.c src/buttons/contract.h src/buttons/metrics.h src/dock/port.h src/image.h src/objc.h src/inject/unload.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -dynamiclib -Wl,-S src/buttons/runtime.c src/buttons/contract.c -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -o $@

build/buttons-contract-probe: scripts/buttons-contract-probe.m
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< -framework AppKit -o $@

build/buttons-contract-test: tests/buttons-contract.m src/buttons/contract.c src/buttons/contract.h src/buttons/metrics.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc tests/buttons-contract.m src/buttons/contract.c -framework AppKit -o $@

.PHONY: test-buttons-contract
test-buttons-contract: build/buttons-contract-test
	./build/buttons-contract-test
test-suite: test-buttons-contract

build/buttons-restore-probe: scripts/buttons-restore-probe.m
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< -framework AppKit -framework QuartzCore -o $@

build/native-menu-geometry-probe: scripts/native-menu-geometry-probe.m
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< -framework AppKit -framework ApplicationServices -o $@

.PHONY: probe-buttons-restore
probe-buttons-restore: build/buttons-restore-probe
	@mkdir -p build/probe
	./build/buttons-restore-probe "$(PREFIX)/libexec/mak4/build/window-buttons.dylib" "$(PREFIX)/libexec/mak4/assets/buttons" > build/probe/buttons-restore.txt

SERVER_OBJECTS := build/image-uuid.o build/menu-output.o build/code-page.o build/menu-status.o build/menu-visibility.o build/companions.o build/companion-trace.o build/reveal-notice.o build/reveal-state.o build/kawase.o build/filter-chain.o build/calls.o build/window-drag.o build/server-channel.o

build/filter-chain.o: src/menubar/filter-chain.c src/menubar/filter-chain.h

build/filter-chain-test: tests/filter-chain.c build/filter-chain.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/filter-chain.o -o $@

.PHONY: test-filter-chain
test-filter-chain: build/filter-chain-test
	./build/filter-chain-test
test-suite: test-filter-chain

build/kawase.o: src/menubar/kawase.c src/menubar/code-page.h src/menubar/kawase.h src/menubar/filter-chain.h src/inject/calls.h
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -g -O2 -Wall -Wextra -c $< -o $@

build/companion-policy.o: src/menubar/companion-policy.c src/menubar/companion-policy.h
build/companion-code.o: src/menubar/companion-code.c src/menubar/companion-code.h
SERVER_PATCH_OBJECTS := build/server-skylight.o build/server-companions.o build/server-visibility.o build/server-menu-status.o build/server-outputs.o
SERVER_OBJECTS += build/companion-code.o build/menu-context.o build/menu-status-code.o $(SERVER_PATCH_OBJECTS) build/server-runtime.o

build/server-skylight.o: src/menubar/server-skylight.c src/menubar/server-skylight.h src/menubar/image-uuid.h
build/server-companions.o: src/menubar/server-companions.c src/menubar/server-companions.h src/menubar/server-skylight.h src/menubar/companion-code.h src/menubar/companion-policy.h src/menubar/companion-trace.h src/menubar/companions.h src/menubar/reveal-notice.h
build/server-visibility.o: src/menubar/server-visibility.c src/menubar/server-visibility.h src/menubar/server-companions.h src/menubar/server-skylight.h src/menubar/code-page.h src/menubar/companion-trace.h src/menubar/companions.h src/menubar/menu-visibility.h src/menubar/reveal-notice.h
build/server-menu-status.o: src/menubar/server-menu-status.c src/menubar/server-menu-status.h src/menubar/server-skylight.h src/menubar/menu-status.h src/menubar/menu-status-code.h
build/server-outputs.o: src/menubar/server-outputs.c src/menubar/server-outputs.h src/menubar/server-companions.h src/menubar/server-menu-status.h src/menubar/server-visibility.h src/menubar/server-skylight.h src/menubar/code-page.h src/menubar/companion-trace.h src/menubar/companions.h src/menubar/menu-context.h src/menubar/menu-output.h src/menubar/menu-status.h src/menubar/menu-visibility.h src/menubar/reveal-notice.h
build/server-runtime.o: src/menubar/runtime.c src/menubar/kawase.h src/menubar/server-channel.h src/menubar/server-outputs.h src/menubar/server-skylight.h src/menubar/window-drag.h
$(SERVER_PATCH_OBJECTS) build/server-runtime.o:
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fno-vectorize -fblocks -c $< -o $@

build/menu-status-code.o: src/menubar/menu-status-code.c src/menubar/code-page.h src/menubar/menu-status-code.h src/menubar/menu-status.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/menu-status-code-test: tests/menu-status-code.c build/menu-status-code.o build/menu-status.o build/menu-context.o build/code-page.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/menu-status-code.o build/menu-status.o build/menu-context.o build/code-page.o -o $@
.PHONY: test-menu-status-code
test-menu-status-code: build/menu-status-code-test
	./build/menu-status-code-test
test-suite: test-menu-status-code

build/menubar.dylib: build/companion-policy.o $(SERVER_OBJECTS)
	@mkdir -p build
	$(CC) -arch $(ARCH) -dynamiclib -Wl,-S build/companion-policy.o $(SERVER_OBJECTS) -framework CoreFoundation -framework CoreGraphics -framework IOSurface -Wl,-exported_symbol,_menubar_run -framework Metal -framework Foundation -o $@

# Oxygen status icons, loaded into ControlCenter and TextInputMenuAgent.
ICON_OWNER := build/icon-owner.o build/status-contract.o build/module-icons.o
STATUS_MODELS := build/status-order-key.o build/status-lifecycle.o build/status-model.o build/status-model-layout.o build/status-model-notify.o build/status-contract.o build/status-order.o build/status-accessibility.o build/status-ax-target.o build/popup-content.o

build/status-model.o: src/menubar/status-model.c src/menubar/status-model.h src/menubar/status-contract.h src/menubar/status-model-layout.h src/menubar/status-model-notify.h

build/status-model-notify.o: src/menubar/status-model-notify.c src/menubar/status-model-notify.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fexceptions -c $< -o $@
build/status-model-notify-test: tests/status-model-notify.m build/status-model-notify.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc -fobjc-arc-exceptions $< build/status-model-notify.o -framework AppKit -o $@
.PHONY: test-status-model-notify
test-status-model-notify: build/status-model-notify-test
	./build/status-model-notify-test
test-suite: test-status-model-notify

build/status-model-layout.o: src/menubar/status-model-layout.c src/menubar/status-model-layout.h src/menubar/status-model.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/status-model-layout-test: tests/status-model-layout.m build/status-model-layout.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/status-model-layout.o -framework AppKit -o $@
.PHONY: test-status-model-layout
test-status-model-layout: build/status-model-layout-test
	./build/status-model-layout-test
test-suite: test-status-model-layout

build/popup-material.o: src/menubar/popup-material.c src/menubar/popup-material.h src/objc.h

build/popup-content.o: src/menubar/popup-content.c src/menubar/popup-content.h src/menubar/popup-place.h src/objc.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/status-order.o: src/menubar/status-order.c src/menubar/status-order.h

build/status-order-test: tests/status-order.c build/status-order.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/status-order.o -o $@

.PHONY: test-status-order
test-status-order: build/status-order-test
	./build/status-order-test
test-suite: test-status-order

build/status-contract.o: src/menubar/status-contract.c src/menubar/status-contract.h

build/icon-owner.o: src/menubar/icon-owner.c src/objc.h src/menubar/icon-owner.h src/menubar/status-contract.h

build/icon-owner-test: tests/icon-owner.m build/icon-owner.o $(STATUS_MODELS)
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/icon-owner.o $(STATUS_MODELS) -framework AppKit -o $@

.PHONY: test-icon-owner
test-icon-owner: build/icon-owner-test
	MAK4_PANEL_CHANNEL=icon-owner ./build/icon-owner-test
test-suite: test-icon-owner

build/module-icons.o: src/menubar/module-icons.c src/menubar/module-icons.h

build/module-icons-test: tests/module-icons.c build/module-icons.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/module-icons.o -o $@

.PHONY: test-module-icons
test-module-icons: build/module-icons-test assets/tray/colors
	./build/module-icons-test assets/tray
test-suite: test-module-icons

build/menubar-icons.dylib build/menubar-icon-host-test build/menubar-wifi-native-test: build/wifi-level.o src/menubar/wifi-level.h $(ICON_OWNER) src/menubar/icon-owner.h src/menubar/module-icons.h build/clock-line.o build/clock-renderer.o build/clock-layout.o src/panel/clock-line.h build/icon-highlight.o src/panel/icon-highlight.h build/tray-art.o src/panel/tray-art.h
build/menubar-icons.dylib: src/menubar/icons.cpp build/calls.o src/inject/calls.h src/menubar/wifi-events.hpp src/panel/clock-renderer.hpp src/dock/port.hpp src/inject/unload.h src/iconcache.hpp src/image.h src/menubar/battery-icon.h src/panel/tray-battery.h src/panel/tray-playing.h src/panel/tray-sound.h build/battery-icon.o build/tray-battery.o build/tray-sound.o build/tray-playing.o
	@mkdir -p build
	$(CXX) $(DYLIB) $< build/status-activation.o build/wifi-channel.o build/wifi-level.o build/clock-line.o build/clock-renderer.o build/clock-layout.o build/battery-icon.o build/tray-battery.o build/tray-sound.o build/tray-playing.o $(ICON_OWNER) build/calls.o $(CACHE_LIBS) -framework AppKit -framework CoreAudio -framework CoreText -framework IOKit -framework Carbon build/icon-highlight.o build/tray-art.o -o $@

# Front end, root commands after one password, and peak RSS for the run summary.
build/mak4: src/mak4.c src/icons.c src/icons.h src/menubar/module-icons.c src/menubar/module-icons.h src/theme.c src/theme.h src/command.h src/util.c src/util.h src/arg.h src/panel/exit-wait.c src/panel/exit-wait.h src/panel/process.c src/panel/process.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement src/mak4.c src/icons.c src/theme.c src/util.c src/menubar/module-icons.c src/panel/exit-wait.c src/panel/process.c -o $@
build/mak4-cli-test: tests/mak4-cli.c src/mak4.c src/icons.c src/icons.h src/menubar/module-icons.c src/menubar/module-icons.h src/theme.c src/theme.h src/command.h src/util.c src/util.h src/panel/exit-wait.c src/panel/exit-wait.h src/panel/process.c src/panel/process.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/mak4-cli.c src/icons.c src/theme.c src/util.c src/menubar/module-icons.c src/panel/exit-wait.c src/panel/process.c -o $@
build/mak4-lifecycle-test: tests/mak4-lifecycle.c src/mak4.c src/icons.c src/icons.h src/menubar/module-icons.c src/menubar/module-icons.h src/theme.c src/theme.h src/command.h src/util.c src/util.h src/panel/exit-wait.c src/panel/exit-wait.h src/panel/process.c src/panel/process.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/mak4-lifecycle.c src/icons.c src/theme.c src/util.c src/menubar/module-icons.c src/panel/exit-wait.c src/panel/process.c -o $@
build/mak4-elevation-test: tests/mak4-elevation.c src/mak4.c src/icons.c src/icons.h src/menubar/module-icons.c src/menubar/module-icons.h src/theme.c src/theme.h src/command.h src/util.c src/util.h src/panel/exit-wait.c src/panel/exit-wait.h src/panel/process.c src/panel/process.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/mak4-elevation.c src/icons.c src/theme.c src/util.c src/menubar/module-icons.c src/panel/exit-wait.c src/panel/process.c -o $@
build/theme-test: tests/theme.c src/mak4.c src/icons.c src/icons.h src/menubar/module-icons.c src/menubar/module-icons.h src/theme.c src/theme.h src/command.h src/util.c src/util.h src/panel/exit-wait.c src/panel/exit-wait.h src/panel/process.c src/panel/process.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/theme.c src/icons.c src/theme.c src/util.c src/menubar/module-icons.c src/panel/exit-wait.c src/panel/process.c -o $@
build/mak4-icons-test: tests/mak4-icons.c src/mak4.c src/icons.c src/icons.h src/menubar/module-icons.c src/menubar/module-icons.h src/theme.c src/theme.h src/command.h src/util.c src/util.h src/panel/exit-wait.c src/panel/exit-wait.h src/panel/process.c src/panel/process.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/mak4-icons.c src/icons.c src/theme.c src/util.c src/menubar/module-icons.c src/panel/exit-wait.c src/panel/process.c -o $@
.PHONY: test-cli test-icons test-install
test-cli: build/mak4-cli-test build/mak4-lifecycle-test build/theme-test build/mak4-report
	./build/mak4-cli-test
	./build/mak4-lifecycle-test
	./build/theme-test
test-icons: build/mak4-icons-test
	./build/mak4-icons-test
build/mak4-install-test: tests/mak4-install.c src/install.c src/util.c src/util.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/mak4-install.c src/util.c -o $@
test-install: build/mak4-install-test build/mak4-sync build/mak4-hash
	./build/mak4-install-test "$(CURDIR)/build/mak4-sync" "$(CURDIR)/build/mak4-hash"
test-suite: test-cli test-icons test-install
build/util-test: tests/util.c src/util.c src/util.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra tests/util.c src/util.c -o $@
.PHONY: test-util
test-util: build/util-test
	./build/util-test
test-suite: test-util

build/object-lookup-test: tests/object-lookup.c src/objc.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< -framework CoreFoundation -lobjc -o $@
.PHONY: test-object-lookup
test-object-lookup: build/object-lookup-test
	./build/object-lookup-test
test-suite: test-object-lookup
build/mak4-root: src/root.c
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra $< -o $@
.PHONY: test-elevation
test-elevation: build/mak4-elevation-test
	./build/mak4-elevation-test
test-suite: test-elevation
build/mak4-hash: src/hash.c
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra $< -o $@

build/digest-test: tests/digest.c src/digest.h
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< -o $@
.PHONY: test-digest
test-digest: build/digest-test
	./build/digest-test
test-suite: test-digest
build/mak4-sync: src/sync.c src/util.c src/util.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra src/sync.c src/util.c -o $@
build/mak4-install: src/install.c src/util.c src/util.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement src/install.c src/util.c -o $@
build/mak4-windowserver: src/windowserver.c src/util.c src/util.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement src/windowserver.c src/util.c -o $@
build/mak4-report: src/report.c src/util.c src/util.h src/arg.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra src/report.c src/util.c -o $@
build/report-test: tests/report.c src/report.c src/util.c src/util.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/report.c src/util.c -o $@
.PHONY: test-report
test-report: build/report-test build/mak4-report
	./build/report-test
	/bin/bash tests/report.sh
test-suite: test-report

# Talks to the Dock runtimes once they are loaded (no lldb).
build/dock-call.o: src/dock/call.c src/dock/call.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/dock-call: src/dock/call-main.c build/dock-call.o src/dock/call.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement src/dock/call-main.c build/dock-call.o -framework CoreFoundation -o $@

# Read-only native reservation diagnostic, admitted only for the analyzed SkyLight UUID.
build/dock-reservation-probe: scripts/dock-reservation-probe.mm
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@

build/transition-probe: scripts/transition-probe.mm build/native-overview.o src/menubar/native-overview.h
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc $< build/native-overview.o -framework AppKit -framework ApplicationServices -o $@

# --- KDE sources and the artwork made from them ---------------------------------
# Nothing KDE ships is kept in this repo: the upstream checkouts are fetched beside
# the sources (gitignored) at the pinned commits below, and every asset drawn from
# them is generated into assets/ (gitignored) when missing. Needs Qt6 (QtSvg,
# QtGui) and rsvg-convert.
#   oxygen        Plasma theme, colours, look-and-feel   (panel frame)
#   oxygen-icons  the icon theme                         (tray icons, folder icon)
#   kguiaddons    KColorUtils                            (window buttons)
#   ksvg          KSvg 6.19 FrameSvg and colour stylesheets (panel artwork)
#   libplasma     Plasma 6.4.6 panel geometry            (panel layout)
KDE_SOURCES := oxygen=https://invent.kde.org/plasma/oxygen.git@4ac6bae59ccc4140cad2dc585f2946aa78f99b7f \
               oxygen-icons=https://invent.kde.org/frameworks/oxygen-icons.git@acf76c74a1ab863a6cdf31d36ec29bbc710eed58 \
               kguiaddons=https://invent.kde.org/frameworks/kguiaddons.git@3309faa29c96ee580b313c7b4ab0ac08038386c1 \
               ksvg=https://invent.kde.org/frameworks/ksvg.git@dc56f39510e68b916d64530f46dbb296beef95cc \
               libplasma=https://invent.kde.org/plasma/libplasma.git@refs/tags/v6.4.6
.PHONY: kde-sources update-oxygen assets
# The artwork's sources: the Plasma theme and colour scheme come from THEME_SOURCE,
# the icon theme from ICON_THEME. Changing any of them regenerates assets/.
THEME_SOURCE ?= oxygen
PLASMA_THEME ?= oxygen
ICON_THEME ?= oxygen-icons
COLOR_SCHEME ?= Oxygen
# An Aurorae decoration directory for the window buttons; empty draws Oxygen's.
DECORATION ?=
PLASMA_DIR := $(THEME_SOURCE)/desktoptheme/$(PLASMA_THEME)
COLOR_FILE := $(THEME_SOURCE)/color-schemes/$(COLOR_SCHEME).colors
THEME_ENV := PLASMA_DIR="$(PLASMA_DIR)" ICON_DIR="$(ICON_THEME)" COLOR_FILE="$(COLOR_FILE)"
THEME_KEY := $(PLASMA_DIR) $(ICON_THEME) $(COLOR_FILE) $(DECORATION)
# KSvg falls back to Breeze for artwork a theme does not ship (Breeze Light and Dark
# carry only colours), and recolours stylesheets with the theme's colours, or the
# selected colour scheme for a theme without them.
FALLBACK_DIR := libplasma/src/desktoptheme/breeze
theme_svg = $(firstword $(wildcard $(PLASMA_DIR)/$(1)) $(FALLBACK_DIR)/$(1))
THEME_COLORS := $(firstword $(wildcard $(PLASMA_DIR)/colors $(COLOR_FILE)))
$(shell mkdir -p build; [ "$$(cat build/theme.stamp 2>/dev/null)" = "$(THEME_KEY)" ] || echo "$(THEME_KEY)" >build/theme.stamp)
kde-sources:
	@for s in $(KDE_SOURCES); do dir=$${s%%=*}; spec=$${s#*=}; [ -d $$dir ] && continue; \
	  echo "Fetching $$dir"; git init -q $$dir && git -C $$dir remote add origin $${spec%@*} && \
	  git -C $$dir fetch -q --depth 1 origin $${spec##*@} && git -C $$dir checkout -q FETCH_HEAD || { rm -rf $$dir; exit 1; }; done
ASSETS := assets/panel/pieces.tsv assets/panel/solid/pieces.tsv \
          assets/buttons/close_active@2x.png \
          assets/tray/colors assets/icons/places/folder/256.png assets/tasks/pieces.tsv
assets: $(ASSETS)
# Moves every checkout to upstream's latest commit and regenerates the artwork;
# copy the printed commits into KDE_SOURCES to keep them.
update-oxygen: kde-sources
	@for s in $(KDE_SOURCES); do dir=$${s%%=*}; git -C $$dir fetch -q --depth 1 origin HEAD && \
	  git -C $$dir checkout -q FETCH_HEAD && echo "$$dir $$(git -C $$dir rev-parse HEAD)"; done
	rm -f $(ASSETS)
	$(MAKE) assets

build/panel-export: src/dock/export.cpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 $< $$(pkg-config --cflags --libs Qt6Svg Qt6Gui) "-Wl,-rpath,$$(pkg-config --variable=libdir Qt6Gui)" -o $@
assets/panel/pieces.tsv: build/panel-export build/theme.stamp | kde-sources
	./build/panel-export $(call theme_svg,widgets/panel-background.svg) assets/panel $(THEME_COLORS)
	cp $(PLASMA_DIR)/plasmarc assets/panel/plasmarc
# The opaque panel pixels Plasma cross-fades in as panelOpacity rises (Panel.qml:166-180):
# solid/widgets/panel-background.svg is the same frame without the themed 70% body opacity, and
# keeps the theme's solid/ override convention inside the panel assets directory.
assets/panel/solid/pieces.tsv: build/panel-export build/theme.stamp | kde-sources
	./build/panel-export $(call theme_svg,solid/widgets/panel-background.svg) assets/panel/solid $(THEME_COLORS)

KCOLORS := kguiaddons/src/colors
build/buttons-export: src/buttons/export.cpp src/buttons/kguiaddons_export.h src/buttons/metrics.h | kde-sources
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Isrc/buttons -I$(KCOLORS) src/buttons/export.cpp $(KCOLORS)/kcolorutils.cpp $(KCOLORS)/kcolorspaces.cpp $$(pkg-config --cflags --libs Qt6Gui) "-Wl,-rpath,$$(pkg-config --variable=libdir Qt6Gui)" -o $@
assets/buttons/close_active@2x.png: $(if $(DECORATION),build/aurorae-export,build/buttons-export) build/theme.stamp
	QT_QPA_PLATFORM=offscreen $(if $(DECORATION),./build/aurorae-export "$(DECORATION)",./build/buttons-export) assets/buttons

build/aurorae-export: src/buttons/aurorae-export.cpp src/buttons/metrics.h
	@mkdir -p build
	$(CXX) -std=c++17 -O2 $< $$(pkg-config --cflags --libs Qt6Svg Qt6Gui) "-Wl,-rpath,$$(pkg-config --variable=libdir Qt6Gui)" -o $@
.PHONY: test-aurorae-export
test-aurorae-export: build/aurorae-export
	luajit tests/aurorae-export.lua build/aurorae-export
test-suite: test-aurorae-export

build/icon-lookup: src/icon-lookup.c src/arg.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< -o $@

build/svg-filter: src/svg-filter.c
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< -lz -o $@

assets/tray/colors: assets/build-tray.sh build/svg-filter build/icon-lookup build/theme.stamp | kde-sources
	$(THEME_ENV) bash assets/build-tray.sh

assets/icons/places/folder/256.png: assets/build-icons.sh build/svg-filter build/theme.stamp | kde-sources
	$(THEME_ENV) bash assets/build-icons.sh places/folder

# --- tests (no privileged writes) ---
build/wifi-events-test: tests/wifi-events.cpp src/menubar/wifi-events.hpp src/menubar/wifi-channel.h build/wifi-channel.o build/wifi-level.o
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) $< build/wifi-channel.o build/wifi-level.o -o $@

build/clock-test: tests/clock.c src/panel/clock-layout.h build/clock-layout.o
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/clock-layout.o -o $@

build/panel-appearance-test: tests/panel-appearance.cpp tests/check.hpp src/menubar/panel-appearance.h build/panel-appearance.o
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) $< build/panel-appearance.o -o $@

build/raster-cache.o: src/menubar/raster-cache.c src/menubar/raster-cache.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -D_POSIX_C_SOURCE=200809L -O2 -Wall -Wextra -fvisibility=hidden -c $< -o $@

build/panel-image.o: src/menubar/panel-image.cpp src/dock/frame-piece.h src/menubar/panel-image.hpp src/menubar/panel-image.h src/menubar/raster-cache.h src/menubar/raster-policy.h src/menubar/raster-stretch.h src/dock/frame.hpp src/iconcache.hpp src/image.h
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fvisibility=hidden -fvisibility-inlines-hidden -c $< -o $@

build/frame-piece.o: src/dock/frame-piece.c src/dock/frame-piece.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fvisibility=hidden -c $< -o $@

build/frame-piece-test: tests/frame-piece.c build/frame-piece.o src/dock/frame-piece.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/frame-piece.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -o $@

.PHONY: test-frame-piece
test-frame-piece: build/frame-piece-test
	./build/frame-piece-test assets/panel/north-center.png assets/panel/solid/north-center.png
test-suite: test-frame-piece

build/raster-stretch-bench: scripts/raster-stretch-bench.c build/raster-stretch.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/raster-stretch.o -framework CoreFoundation -framework CoreGraphics -o $@

.PHONY: probe-raster-stretch
probe-raster-stretch: build/raster-stretch-bench
	@mkdir -p build/probe
	./build/raster-stretch-bench > build/probe/raster-stretch.txt

build/raster-stretch.o: src/menubar/raster-stretch.c src/menubar/raster-stretch.h
build/surface.o: src/menubar/surface.c src/objc.h src/menubar/surface.h src/menubar/panel-geometry.h src/menubar/panel-theme.h
build/remote.o: src/menubar/remote.c src/objc.h src/menubar/remote.h src/menubar/control-name.h
build/spaces.o: src/menubar/spaces.c src/objc.h src/menubar/spaces.h src/menubar/skylight-build.h

build/mask-image.o: src/menubar/mask-image.c src/objc.h src/menubar/mask-image.h

build/presentation-cache.o: src/panel/presentation-cache.m src/panel/presentation-cache.h

build/task-theme.o: src/panel/task-theme.c src/panel/task-theme.h src/menubar/raster-cache.h

build/task-theme-test: tests/task-theme.c build/task-theme.o build/raster-cache.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $^ -framework CoreGraphics -framework CoreFoundation -o $@

.PHONY: test-task-theme
test-task-theme: build/task-theme-test
	./build/task-theme-test
test-suite: test-task-theme

build/task-model.o: src/panel/task-model.m src/panel/task-model.h

build/task-model-test: tests/task-model.m build/task-model.o
	$(CC) -arch $(ARCH) -fobjc-arc -O2 -Wall -Wextra $^ -framework AppKit -o $@

.PHONY: test-task-model
test-task-model: build/task-model-test
	./build/task-model-test
test-suite: test-task-model

build/window-coverage.o: src/menubar/window-coverage.c src/menubar/window-coverage.h src/objc.h
build/window-coverage-test: tests/window-coverage.m build/window-coverage.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $^ -framework Foundation -framework CoreGraphics -o $@
.PHONY: test-window-coverage
test-window-coverage: build/window-coverage-test
	./build/window-coverage-test
test-suite: test-window-coverage

MENU_PANEL_OBJECTS = build/frame-piece.o build/surface.o build/popup-anchor.o build/applet-hover.o build/remote.o build/spaces.o build/panel-image.o build/raster-cache.o build/raster-stretch.o build/mask-image.o build/clock-line.o build/clock-renderer.o build/clock-layout.o build/row-geometry.o build/window-coverage.o build/icon-highlight.o build/panel-appearance.o build/panel-blur.o build/panel-material.o build/image-uuid.o build/panel-theme.o build/panel-geometry.o
build/menu-panel.o: $(MENU_PANEL_OBJECTS) Makefile
	ld -arch $(ARCH) -r -keep_private_externs $(MENU_PANEL_OBJECTS) -o $@

build/presentation-cache-test: tests/presentation-cache.m build/presentation-cache.o
	$(CC) -arch $(ARCH) -fobjc-arc -O2 -Wall -Wextra $^ -framework AppKit -o $@

.PHONY: test-presentation-cache
test-presentation-cache: build/presentation-cache-test
	./build/presentation-cache-test
test-suite: test-presentation-cache

build/raster-stretch-test: tests/raster-stretch.c build/raster-stretch.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $^ -framework CoreGraphics -framework CoreFoundation -o $@

.PHONY: test-raster-stretch
test-raster-stretch: build/raster-stretch-test
	./build/raster-stretch-test
test-suite: test-raster-stretch

build/panel-mask-stretch.o: scripts/panel-mask-stretch.m src/menubar/mask-image.h src/menubar/raster-stretch.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -fobjc-arc -O2 -Wall -Wextra -c $< -o $@

build/panel-mask-stretch: scripts/panel-raster-render.cpp build/panel-mask-stretch.o build/menu-panel.o
	$(CXX) -arch $(ARCH) $(CXXFLAGS) $^ $(CACHE_LIBS) -framework AppKit -framework QuartzCore -framework Metal -o $@

.PHONY: probe-panel-mask-stretch
probe-panel-mask-stretch: build/panel-mask-stretch
	./build/panel-mask-stretch assets/panel

build/panel-raster-probe.o: scripts/panel-raster.c
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/panel-raster-probe: scripts/panel-raster-render.cpp build/panel-raster-probe.o build/menu-panel.o
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -DMAK4_RASTER_STATS $^ $(CACHE_LIBS) -framework AppKit -o $@

build/panel-raster-compact-probe: scripts/panel-raster-render.cpp build/panel-raster-probe.o build/menu-panel.o
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -DMAK4_RASTER_STATS -DMAK4_COMPACT_MASKS $^ $(CACHE_LIBS) -framework AppKit -o $@

build/raster-settle.o: scripts/raster-settle.c src/menubar/raster-cache.h src/menubar/raster-policy.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@
build/raster-settle: scripts/panel-raster-render.cpp build/raster-settle.o build/menu-panel.o
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -DMAK4_RASTER_STATS -DMAK4_COMPACT_MASKS $^ $(CACHE_LIBS) -framework AppKit -o $@

build/panel-test: tests/panel.cpp tests/check.hpp build/menu-panel.o src/menubar/panel-geometry.h src/menubar/panel-image.hpp src/dock/frame.hpp src/iconcache.hpp src/image.h
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) $< build/menu-panel.o $(CACHE_LIBS) -framework AppKit -o $@

# Breeze, Breeze Light and Breeze Dark through the exporter and frame.hpp.
build/theme-frames-test: tests/theme-frames.cpp build/frame-piece.o src/dock/frame-piece.h tests/check.hpp src/dock/frame.hpp src/iconcache.hpp src/image.h
	$(CXX) -arch $(ARCH) $(CXXFLAGS) $< build/frame-piece.o $(CACHE_LIBS) -o $@
.PHONY: test-theme-frames
test-theme-frames: build/theme-frames-test build/panel-export | kde-sources
	@mkdir -p build/probe/theme-frames
	QT_QPA_PLATFORM=offscreen ./build/panel-export $(FALLBACK_DIR)/widgets/panel-background.svg build/probe/theme-frames/breeze >/dev/null
	for t in breeze-light breeze-dark; do QT_QPA_PLATFORM=offscreen ./build/panel-export $(FALLBACK_DIR)/widgets/panel-background.svg build/probe/theme-frames/$$t libplasma/src/desktoptheme/$$t/colors >/dev/null || exit 1; done
	./build/theme-frames-test build/probe/theme-frames/breeze=239,240,241 build/probe/theme-frames/breeze-light=239,240,241 build/probe/theme-frames/breeze-dark=32,35,38
test-suite: test-theme-frames


build/panel-background-test: tests/panel-background.mm tests/check.hpp src/menubar/panel-geometry.h src/menubar/panel-background.hpp src/menubar/panel-appearance.h src/menubar/surface-config.hpp src/menubar/surface.h src/menubar/panel-image.hpp build/menu-panel.o
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc $< build/menu-panel.o $(filter-out -lobjc,$(CACHE_LIBS)) -framework AppKit -framework QuartzCore -o $@


# Fast checks: no foreground app, safe to run while working.
build/reveal-state-test: tests/reveal-state.c src/menubar/reveal-state.h build/reveal-state.o
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/reveal-state.o -o $@

.PHONY: test-native-reveal
test-native-reveal: build/mak4-hash build/reveal-state.o
	bash tests/reveal-native.sh

build/space-windows-test: tests/space-windows.mm tests/check.hpp src/menubar/space-windows.hpp src/menubar/spaces.h build/spaces.o src/menubar/skylight-build.h
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc $< build/spaces.o -framework AppKit -o $@
.PHONY: test-space-windows
test-space-windows: build/space-windows-test
	./build/space-windows-test


build/native-titles-test: tests/native-titles.m src/menubar/native-titles.h build/native-titles.o build/appkit-method.o build/image-uuid.o
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/native-titles.o build/appkit-method.o build/image-uuid.o -framework AppKit -o $@

build/dock-import-page-test: tests/dock-import-page.cpp tests/check.hpp src/dock/import-page.h build/import-page.o build/code-page.o
	$(CXX) -arch $(ARCH) $(CXXFLAGS) $< build/import-page.o build/code-page.o -o $@

test-suite: build/dock-import-page-test build/reveal-state-test build/native-titles-test build/space-windows-test

.PHONY: test-status-tracking
build/popup-anchor-test: tests/popup-anchor.mm src/menubar/popup-anchor.h src/menubar/popup-place.h build/popup-anchor.o
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc $< build/popup-anchor.o -framework AppKit -o $@
.PHONY: test-popup-anchor
test-popup-anchor: build/popup-anchor-test
	./build/popup-anchor-test
test-suite: test-popup-anchor

test-status-tracking: build/menubar-status-test
	MAK4_PANEL_CHANNEL=test ./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --tracking-only

test-suite: test-status-tracking

test-suite: all build/mak4 test-panel-row build/task-applet-test build/panel-items-test build/app-activate-test build/panel-test build/panel-background-test build/backup-test build/wifi-events-test build/clock-test build/panel-appearance-test build/menubar-wifi-native-test build/menubar-events-test build/menubar-icon-host-test assets/panel/pieces.tsv assets/panel/solid/pieces.tsv
	./build/reveal-state-test
	./build/dock-import-page-test
	./build/space-windows-test
	MAK4_PANEL_CHANNEL=titles-fixture ./build/native-titles-test
	./build/task-applet-test "$(CURDIR)/assets/tasks"
	./build/panel-items-test
	./build/app-activate-test
	./build/panel-test
	./build/panel-background-test
	./build/wifi-events-test
	./build/clock-test
	./build/panel-appearance-test
	./build/menubar-wifi-native-test
	$(MAKE) test-native-events AUTO_INSTALL=0
	./build/menubar-icon-host-test
	./build/backup-test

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
test-live-inject: build/inject-smoke-target build/inject-smoke-runtime.dylib build/inject-smoke-loader build/mak4-inject build/dock-call build/dock-background.dylib build/menubar.dylib
	luajit tests/inject-smoke.lua

build/inject-smoke-target: tests/inject-smoke-target.c tests/inject-smoke-target.plist
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< -framework CoreFoundation -o $@
	codesign --force --sign - --entitlements tests/inject-smoke-target.plist $@
build/inject-smoke-runtime.dylib: tests/inject-smoke-runtime.c
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -dynamiclib $< -o $@
	codesign --force --sign - $@
build/inject-smoke-loader: tests/inject-smoke-loader.cpp src/inject/main.cpp src/inject/bootstrap.S src/inject/api.hpp src/inject/entitlements.plist build/inject-reclaim.o
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -DMAK4_INJECT_LIBRARY -Isrc/inject tests/inject-smoke-loader.cpp src/inject/main.cpp src/inject/bootstrap.S build/inject-reclaim.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

# Live, with the installed panel on: Mission Control fade without native outputs.
.PHONY: test-panel-fade
build/panel-fade-test: tests/panel-fade.c
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wno-deprecated-declarations -fblocks $< -framework ApplicationServices -framework CoreServices -o $@

test-panel-fade: build/panel-fade-test
	pgrep -fl 'panel-items panel'
	./build/panel-fade-test "$(PREFIX)/libexec/mak4"

# Live, with the installed panel on: Apple's menu bar produces no window.
.PHONY: test-panel-retirement
build/panel-retirement-test: tests/panel-retirement.c
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra $< -framework ApplicationServices -o $@

test-panel-retirement: build/panel-retirement-test
	./build/panel-retirement-test "$(PREFIX)/libexec/mak4"

.PHONY: test-panel-retirement-complete test-panel-command
test-panel-retirement-complete: build/panel-retirement-test
	./build/panel-retirement-test "$(PREFIX)/libexec/mak4" --complete

build/panel-command-test: tests/panel-command.c
	@mkdir -p build/probe
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< -o $@

test-panel-command: build/panel-command-test
	./build/panel-command-test "$(PREFIX)/bin/mak4"

.PHONY: test-panel-startup
test-panel-startup: build/panel-command-test
	./build/panel-command-test "$(PREFIX)/bin/mak4" 3 panel

clean:
	rm -rf build

# arm64e enables Apple's authenticated thread-state setters and pthread pointers.
build/inject-launch.o: src/inject/launch.c src/inject/launch.h
	@mkdir -p build
	$(CC) -arch arm64e -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/mak4-inject: src/inject/main.cpp src/inject/bootstrap.S src/inject/api.hpp src/inject/launch.h build/inject-launch.o src/inject/entitlements.plist
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) src/inject/main.cpp src/inject/bootstrap.S build/inject-launch.o build/inject-reclaim.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

build/inject-reclaim.o: src/inject/reclaim.c src/inject/reclaim.h src/inject/request.h src/process.h

build/mak4-reclaim: src/inject/reclaim-main.c build/inject-reclaim.o src/inject/entitlements.plist
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/inject-reclaim.o -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

build/mak4-inject build/window-buttons build/style-cache-test build/menubar-bar build/menubar-status: build/inject-reclaim.o build/mak4-reclaim src/inject/reclaim.h src/inject/request.h

build/inject-reclaim-probe: scripts/inject-reclaim-probe.c scripts/inject-reclaim-probe.plist src/inject/request.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< -o $@
	codesign --force --sign - --entitlements scripts/inject-reclaim-probe.plist $@

.PHONY: probe-inject-reclaim
build/inject-reclaim-fault.o: src/inject/reclaim.c src/inject/reclaim.h src/inject/request.h src/process.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -Dthread_terminate=mak4_probe_thread_terminate -c $< -o $@

build/inject-bootstrap-probe: scripts/inject-bootstrap-probe.c scripts/inject-reclaim-probe.plist src/inject/reclaim.h src/inject/request.h build/inject-reclaim-fault.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/inject-reclaim-fault.o -o $@
	codesign --force --sign - --entitlements scripts/inject-reclaim-probe.plist $@

probe-inject-reclaim: build/inject-reclaim-probe build/inject-bootstrap-probe build/mak4-reclaim
	@mkdir -p build/probe
	./build/inject-reclaim-probe > build/probe/inject-reclaim.txt
	cat build/probe/inject-reclaim.txt
	./build/inject-reclaim-probe --helper "$(CURDIR)/build/mak4-reclaim" > build/probe/inject-reclaim-helper.txt
	cat build/probe/inject-reclaim-helper.txt
	./build/inject-reclaim-probe --detach-helper "$(CURDIR)/build/mak4-reclaim" > build/probe/inject-reclaim-detached.txt
	cat build/probe/inject-reclaim-detached.txt
	./build/inject-bootstrap-probe "$(CURDIR)/build/mak4-reclaim" > build/probe/inject-bootstrap.txt
	cat build/probe/inject-bootstrap.txt


build/window-buttons: src/buttons/controller.mm src/inject/main.cpp src/inject/bootstrap.S src/inject/api.hpp src/inject/entitlements.plist build/owner-record.o build/menu-query.o src/menubar/owner-record.h
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc -DMAK4_INJECT_LIBRARY src/buttons/controller.mm src/inject/main.cpp src/inject/bootstrap.S build/inject-reclaim.o build/owner-record.o build/menu-query.o -framework ApplicationServices -framework AppKit -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

build/buttons-controller-test: tests/buttons-controller.mm tests/check.hpp src/buttons/controller.mm src/inject/api.hpp
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@

.PHONY: test-buttons-controller
test-buttons-controller: build/buttons-controller-test
	./build/buttons-controller-test
test-suite: test-buttons-controller


build/backup-test: tests/backup.cpp tests/check.hpp src/iconcache.hpp src/image.h
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< build/icon-bitmap.o $(CACHE_LIBS) -o $@

build/preview-test: tests/preview.cpp tests/check.hpp src/preview.hpp src/iconcache.hpp src/image.h build/mak4-thumbnail
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< build/icon-bitmap.o $(CACHE_LIBS) -framework QuickLook -framework CoreServices -o $@

build/preview-capture-test: tests/preview-capture.cpp tests/check.hpp src/preview.hpp src/iconcache.hpp src/image.h
	$(CXX) $(CXXFLAGS) $< build/icon-bitmap.o $(CACHE_LIBS) -framework QuickLook -framework CoreServices -o $@
.PHONY: test-preview-capture
test-preview-capture: build/preview-capture-test
	./build/preview-capture-test
test-suite: test-preview-capture

# System applets the panel draws from state (src/panel/tray-applets.c).
TRAY_APPLETS := build/tray-applets.o build/tray-battery.o build/tray-keyboard.o build/tray-playing.o build/tray-radios.o build/tray-sound.o build/tray-art.o build/battery-icon.o build/wifi-level.o
TRAY_APPLET_LIBS := -framework Carbon -framework CoreAudio -framework CoreText -framework CoreWLAN -framework Foundation -framework ImageIO -framework IOBluetooth -framework IOKit
# The panel side adds the Core Animation expander (src/panel/tray-expander.m).
PANEL_TRAY := $(TRAY_APPLETS) build/tray-expander.o build/status-record.o build/status-launch.o build/tray-grid.o build/tray-metrics.o build/status-order.o build/tray-layout.o build/tray-accessibility.o build/fade-sources.o build/window-query.o build/source-layout.o build/composition-cache.o build/menu-notice.o build/update-schedule.o build/owner-watch.o build/window-events.o build/status-notice.o

PANEL_TRAY += build/input-region.o build/launch-environment.o build/minimize-targets.o build/docking.o build/space-state.o build/space-fronts.o build/space-reveal.o build/reveal-events.o build/dock-session.o build/dock-call.o build/dock-badges.o build/menu-query.o build/native-overview.o build/remote-view.o
PANEL_TRAY += build/notification-owner.o build/notification-padding.o build/status-startup.o build/menu-actions.o build/ax-menu-view.o build/status-discovery.o

build/input-region.o: src/panel/input-region.c src/panel/input-region.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/panel-input-probe: scripts/panel-input-probe.m build/input-region.o
	$(CC) -arch $(ARCH) -fobjc-arc -O2 -Wall -Wextra $< build/input-region.o -framework AppKit -framework CoreGraphics -o $@

build/finder-animation-probe: scripts/finder-animation-probe.m
	@mkdir -p build
	$(CC) -arch $(ARCH) -fobjc-arc -O2 -Wall -Wextra $< -framework AppKit -framework ApplicationServices -o $@

build/window-drag-live: scripts/window-drag-live.m
	@mkdir -p build
	$(CC) -arch $(ARCH) -fobjc-arc -O2 -Wall -Wextra $< -framework AppKit -framework ApplicationServices -o $@

build/launch-environment.o: src/panel/launch-environment.c src/panel/launch-environment.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/reveal-events.o: src/panel/reveal-events.c src/panel/reveal-events.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks -c $< -o $@

build/reveal-events-test: tests/reveal-events.c build/reveal-events.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fblocks $< build/reveal-events.o -framework CoreFoundation -o $@

.PHONY: test-reveal-events
test-reveal-events: build/reveal-events-test
	./build/reveal-events-test

test-suite: test-reveal-events

build/space-fronts.o: src/panel/space-fronts.c src/panel/space-fronts.h src/panel/space-state.h src/panel/window-spaces.h src/menubar/spaces.h src/objc.h
build/window-spaces.o: src/panel/window-spaces.c src/panel/window-spaces.h src/menubar/skylight-build.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/space-fronts-test: tests/space-fronts.c src/panel/space-fronts.c src/panel/space-fronts.h build/space-state.o build/docking.o build/spaces.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/space-state.o build/docking.o build/spaces.o -framework AppKit -o $@

.PHONY: test-space-fronts
test-space-fronts: build/space-fronts-test
	./build/space-fronts-test
test-suite: test-space-fronts

build/space-state.o: src/panel/space-state.c src/panel/space-state.h src/panel/docking.h src/panel/space-reveal.h

build/space-state-test: tests/space-state.c build/space-state.o build/docking.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/space-state.o build/docking.o -framework CoreFoundation -o $@

.PHONY: test-space-state
test-space-state: build/space-state-test
	./build/space-state-test
test-suite: test-space-state

build/panel-items build/panel-host-test build/panel-fallback-model-test: src/panel/space-state.h

build/menu-query.o: src/panel/menu-query.c src/panel/menu-query.h

build/menu-actions.o: src/panel/menu-actions.c src/panel/menu-actions.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks -c $< -o $@
build/menu-actions-test: tests/menu-actions.c src/panel/menu-actions.c src/panel/menu-actions.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fblocks $< -framework ApplicationServices -o $@
.PHONY: test-menu-actions
test-menu-actions: build/menu-actions-test
	./build/menu-actions-test
test-suite: test-menu-actions

build/ax-menu-view.o: src/panel/ax-menu-view.m src/panel/ax-menu-view.h src/panel/menu-query.h src/panel/menu-actions.h src/menubar/remote.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc -c $< -o $@

build/panel-items build/panel-host-test build/panel-fallback-model-test: src/panel/ax-menu-view.h

build/menu-query-test: tests/menu-query.c build/menu-query.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fblocks $< build/menu-query.o -framework ApplicationServices -o $@

.PHONY: test-menu-query
test-menu-query: build/menu-query-test
	./build/menu-query-test
test-suite: test-menu-query

build/panel-items build/panel-host-test build/panel-fallback-model-test: src/panel/menu-query.h

build/dock-session.o: src/panel/dock-session.c src/panel/dock-session.h src/digest.h src/dock/call.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -Wno-deprecated-declarations -fblocks -c $< -o $@

build/dock-session-test: tests/dock-session.c build/dock-session.o build/dock-call.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fblocks $< build/dock-session.o build/dock-call.o -framework CoreFoundation -o $@

.PHONY: test-dock-session
test-dock-session: build/dock-session-test
	./build/dock-session-test
test-suite: test-dock-session

build/docking.o: src/panel/docking.c src/panel/docking.h

build/panel-items build/panel-host-test: build/docking.o src/panel/docking.h build/dock-session.o src/panel/dock-session.h

build/window-events.o: src/panel/window-events.c src/panel/window-events.h src/menubar/skylight-build.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks -c $< -o $@

build/window-events-test: tests/window-events.c src/panel/window-events.c src/panel/window-events.h src/menubar/skylight-build.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks $< -framework CoreFoundation -o $@
.PHONY: test-window-event-state
test-window-event-state: build/window-events-test
	./build/window-events-test

build/owner-watch.o: src/panel/owner-watch.c src/panel/owner-watch.h src/panel/status-record.h

build/status-notice.o: src/panel/status-notice.c src/panel/status-notice.h src/menubar/skylight-build.h

build/status-notice-test: tests/status-notice.c src/panel/status-notice.c src/panel/status-notice.h src/menubar/skylight-build.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks $< -framework CoreFoundation -o $@

.PHONY: test-status-notice
test-status-notice: build/status-notice-test
	./build/status-notice-test
test-suite: test-status-notice
build/owner-watch-fixture.o: src/panel/owner-watch.c src/panel/owner-watch.h src/panel/status-record.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fblocks -Dcalloc=fixture_calloc -Dfree=fixture_free -Dmak4_status_owner_birth=fixture_birth -c $< -o $@
build/owner-watch-test: tests/owner-watch.m build/owner-watch-fixture.o build/status-record.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $^ -framework Foundation -o $@
.PHONY: test-owner-watch
test-owner-watch: build/owner-watch-test
	./build/owner-watch-test
test-suite: test-owner-watch

build/update-schedule.o: src/panel/update-schedule.c src/panel/update-schedule.h
build/update-schedule-test: tests/update-schedule.c build/update-schedule.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $^ -o $@
.PHONY: test-update-schedule
test-update-schedule: build/update-schedule-test
	./build/update-schedule-test
test-suite: test-update-schedule

build/menu-notice.o: src/menubar/menu-notice.c src/menubar/menu-notice.h

build/source-layout-bridge.o: src/panel/source-layout.m src/panel/source-layout.h src/panel/source-layout-state.h src/panel/retired-keys.h

build/source-layout-state.o: src/panel/source-layout-state.c src/panel/source-layout-state.h

build/retired-keys.o: src/panel/retired-keys.c src/panel/retired-keys.h
build/retired-keys-test: tests/retired-keys.m src/panel/retired-keys.c src/panel/retired-keys.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< -framework Foundation -o $@
.PHONY: test-retired-keys
test-retired-keys: build/retired-keys-test
	./build/retired-keys-test
test-suite: test-retired-keys

build/source-layout.o: build/source-layout-bridge.o build/source-layout-state.o build/retired-keys.o
	ld -arch $(ARCH) -r -keep_private_externs $^ -o $@

build/composition-cache.o: src/panel/composition-cache.m src/panel/composition-cache.h src/panel/retired-keys.h

build/menubar-bar.dylib: build/menu-sources.o src/menubar/menu-sources.h

build/menu-sources.o: src/menubar/menu-sources.c src/menubar/menu-sources.h

build/menu-sources-test: tests/menu-sources.c build/menu-sources.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/menu-sources.o -framework CoreGraphics -o $@

.PHONY: test-menu-sources
test-menu-sources: build/menu-sources-test
	./build/menu-sources-test
test-suite: test-menu-sources

build/menu-notice-test: tests/menu-notice.c build/menu-notice.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/menu-notice.o -o $@

build/source-layout-test: tests/source-layout.m build/source-layout.o build/composition-cache.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/source-layout.o build/composition-cache.o -framework AppKit -o $@

.PHONY: test-menu-notice test-source-layout
test-menu-notice: build/menu-notice-test
	./build/menu-notice-test
build/source-layout-state-test: tests/source-layout-state.c src/panel/source-layout-state.c src/panel/source-layout-state.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< -framework CoreFoundation -o $@
test-source-layout: build/source-layout-test build/source-layout-state-test
	./build/source-layout-test
	./build/source-layout-state-test
test-suite: test-menu-notice test-source-layout

build/window-query.o: src/panel/window-query.c src/panel/window-query.h

build/window-query-test: tests/window-query.m build/window-query.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/window-query.o -framework AppKit -framework CoreGraphics -o $@

.PHONY: test-window-query
test-window-query: build/window-query-test
	./build/window-query-test
test-suite: test-window-query

build/fade-sources.o: src/panel/fade-sources.m src/panel/fade-sources.h src/panel/window-query.h

build/fade-sources-test: tests/fade-sources.m build/fade-sources.o build/window-query.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/fade-sources.o build/window-query.o -framework Foundation -framework CoreGraphics -o $@

.PHONY: test-fade-sources
test-fade-sources: build/fade-sources-test
	./build/fade-sources-test
test-suite: test-fade-sources

build/status-ax-target.o: src/menubar/status-ax-target.c src/menubar/status-ax-target.h

build/status-ax-target-test: tests/status-ax-target.c build/status-ax-target.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/status-ax-target.o -framework AppKit -o $@

.PHONY: test-status-ax-target
test-status-ax-target: build/status-ax-target-test
	./build/status-ax-target-test
test-suite: test-status-ax-target

build/status-accessibility.o: src/menubar/status-accessibility.c src/objc.h src/menubar/status-accessibility.h src/menubar/status-ax-target.h

build/tray-accessibility.o: src/panel/tray-accessibility.m src/panel/tray-accessibility.h

build/tray-accessibility-test: tests/tray-accessibility.m build/status-accessibility.o build/status-ax-target.o build/tray-accessibility.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/status-accessibility.o build/status-ax-target.o build/tray-accessibility.o -framework AppKit -o $@

.PHONY: test-tray-accessibility
test-tray-accessibility: build/tray-accessibility-test
	./build/tray-accessibility-test
test-suite: test-tray-accessibility

build/status-accessibility-runtime-test: tests/status-accessibility-runtime.m build/status-pixels.o build/tray-accessibility.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/status-pixels.o build/tray-accessibility.o -framework AppKit -framework IOSurface -lbsm -o $@

.PHONY: test-status-accessibility-runtime
test-status-accessibility-runtime: build/status-accessibility-runtime-test build/menubar-status-test.dylib
	./build/status-accessibility-runtime-test "$(CURDIR)/build/menubar-status-test.dylib"
test-suite: test-status-accessibility-runtime

build/tray-grid.o: src/panel/tray-grid.c src/panel/tray-grid.h

build/tray-layout.o: src/panel/tray-layout.m src/panel/tray-layout.h src/panel/tray-grid.h src/menubar/status-order.h

build/tray-grid-test: tests/tray-grid.c build/tray-grid.o build/tray-metrics.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/tray-grid.o build/tray-metrics.o -o $@

.PHONY: test-tray-grid
test-tray-grid: build/tray-grid-test
	./build/tray-grid-test
test-suite: test-tray-grid

build/status-record.o: src/panel/status-record.c src/panel/status-record.h src/process.h

build/status-record-test: tests/status-record.c build/status-record.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/status-record.o -o $@

.PHONY: test-status-record
test-status-record: build/status-record-test
	./build/status-record-test
test-suite: test-status-record
# Separate, configurable surface; opt-in preview until geometry/status parity is verified.
build/native-overview.o: src/menubar/native-overview.c src/menubar/native-overview.h src/objc.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks -c $< -o $@

MENU_PANEL_DEPS := src/menubar/popup-place.h src/menubar/remote.h src/panel/status-notice.h src/menubar/popup-anchor.h src/menubar/space-windows.hpp src/menubar/panel-geometry.h src/menubar/panel-background.hpp src/menubar/panel-appearance.h src/menubar/panel-image.hpp src/menubar/spaces.h src/menubar/skylight-build.h src/menubar/native-overview.h src/dock/frame.hpp src/iconcache.hpp src/image.h build/menu-panel.o build/reveal-state.o build/native-overview.o
build/remote-view.o: src/panel/remote-view.m src/panel/remote-view.h src/menubar/remote.h src/menubar/popup-anchor.h src/panel/tray-applets.h src/panel/tray-expander.h src/panel/tray-accessibility.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc -c $< -o $@

build/panel-items build/panel-host-test build/panel-fallback-model-test: src/panel/remote-view.h build/remote-view.o
# The Global Menu runtime: C only, so its image can unload from the owner.
BAR_OBJECTS := build/bar.o build/command-reply.o build/native-titles.o \
    build/appkit-method.o build/menu-panel.o build/weak-ivar.o \
    build/menu-accessibility.o build/menu-model.o build/menu-view.o \
    build/menu-session.o build/menu-input.o build/native-events.o \
    build/popup-menu.o build/popup-hold.o build/menu-sources.o \
    build/work-area.o build/notification-padding.o build/menu-control.o build/calls.o
build/menubar-bar.dylib: $(BAR_OBJECTS)
	@mkdir -p build
	$(CC) -arch $(ARCH) -dynamiclib -Wl,-S $(BAR_OBJECTS) $(CACHE_LIBS) -framework AppKit -framework QuartzCore -framework CoreText -framework ColorSync -o $@
build/bar.o: src/menubar/bar.c src/objc.h src/inject/calls.h src/inject/unload.h src/menubar/command-reply.h src/menubar/menu-accessibility.h src/menubar/menu-control.h src/menubar/menu-input.h src/menubar/menu-model.h src/menubar/menu-session.h src/menubar/menu-sources.h src/menubar/menu-view.h src/menubar/native-events.h src/menubar/native-titles.h src/menubar/panel-geometry.h src/menubar/panel-image.h src/menubar/popup-anchor.h src/menubar/popup-hold.h src/menubar/popup-menu.h src/menubar/remote.h src/menubar/spaces.h src/menubar/surface.h src/menubar/work-area.h src/panel/applet-hover.h
build/popup-anchor.o: src/menubar/popup-anchor.c src/objc.h src/menubar/popup-anchor.h src/menubar/popup-place.h
build/notification-padding.o: src/menubar/notification-padding.c src/menubar/notification-padding.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@
build/work-area.o: src/menubar/work-area.c src/objc.h src/menubar/work-area.h src/menubar/appkit-method.h src/menubar/notification-padding.h
build/work-area-test: tests/work-area.c tests/notification-padding.S build/work-area.o build/appkit-method.o build/notification-padding.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Werror $< tests/notification-padding.S build/work-area.o build/appkit-method.o build/notification-padding.o -framework AppKit -o $@
.PHONY: test-work-area
test-work-area: build/work-area-test
	./build/work-area-test
test-suite: test-work-area
build/applet-hover.o: src/panel/applet-hover.c src/objc.h src/panel/applet-hover.h src/panel/icon-highlight.h
build/menu-control.o: src/menubar/menu-control.c src/menubar/menu-control.h src/menubar/control-name.h

build/cache-publish.o: src/cache-publish.c src/cache-publish.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c src/cache-publish.c -o $@
build/cache-publish-test: tests/cache-publish.c src/cache-publish.c src/cache-publish.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement tests/cache-publish.c src/cache-publish.c -o $@
.PHONY: test-cache-publish
build/control-client.o: src/menubar/control-client.c src/menubar/control-client.h src/menubar/control-name.h


build/native-events.o build/status.o build/status-test.o build/status-lifecycle.o build/popup-hold.o build/appkit-method.o: src/objc-hook.h

build/control-client-test: tests/control-client.c src/menubar/control-client.c src/menubar/control-client.h src/menubar/control-name.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< -framework CoreFoundation -o $@

.PHONY: test-control-client
test-control-client: build/control-client-test build/menubar-control-port-test
	./build/control-client-test
	./build/menubar-control-port-test
test-suite: test-control-client

build/menubar-bar build/menubar-status build/style-cache-test build/menubar-control-port-test: build/control-client.o src/menubar/control-client.h

build/menubar-bar build/menubar-status build/style-cache-test: build/owner-record.o build/owner-batch.o build/owner-set.o build/menu-query.o src/menubar/owner-record.h
build/owner-record.o: src/menubar/owner-record.c src/menubar/owner-record.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/owner-record-test: tests/owner-record.c build/owner-record.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/owner-record.o -framework ApplicationServices -o $@
.PHONY: test-owner-record
test-owner-record: build/owner-record-test
	./build/owner-record-test
test-suite: test-owner-record

build/owner-batch.o: src/menubar/owner-batch.c src/menubar/owner-batch.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks -c $< -o $@
build/menubar-bar build/menubar-status build/style-cache-test: build/owner-batch.o src/menubar/owner-batch.h

build/owner-batch-test: tests/owner-batch.c build/owner-batch.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fblocks $< build/owner-batch.o -o $@
.PHONY: test-owner-batch
test-owner-batch: build/owner-batch-test
	./build/owner-batch-test
test-suite: test-owner-batch

build/owner-set.o: src/menubar/owner-set.c src/menubar/owner-set.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks -c $< -o $@
build/menubar-bar build/menubar-status build/style-cache-test: build/owner-set.o src/menubar/owner-set.h
build/owner-set-test: tests/owner-set.c build/owner-set.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fblocks $< build/owner-set.o -o $@
.PHONY: test-owner-set
test-owner-set: build/owner-set-test
	./build/owner-set-test
test-suite: test-owner-set

build/style-cache-test: tests/style-cache.mm src/menubar/title-controller.mm src/cache-publish.h build/cache-publish.o src/inject/main.cpp src/inject/bootstrap.S src/inject/api.hpp
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc -DMAK4_INJECT_LIBRARY tests/style-cache.mm src/inject/main.cpp src/inject/bootstrap.S build/inject-reclaim.o build/cache-publish.o build/control-client.o build/owner-record.o build/owner-batch.o build/owner-set.o build/menu-query.o build/panel-ready.o -framework ApplicationServices -framework AppKit -o $@
test-cache-publish: build/cache-publish-test build/style-cache-test
	./build/cache-publish-test
	./build/style-cache-test
test-suite: test-cache-publish

build/menubar-bar: src/menubar/title-controller.mm src/cache-publish.h build/cache-publish.o src/inject/main.cpp src/inject/bootstrap.S src/inject/api.hpp src/inject/entitlements.plist
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc -DMAK4_INJECT_LIBRARY -DMAK4_MENU_RUNTIME='"menubar-bar"' -DMAK4_MENU_ENTRY='"mak4_menubar_bar_call"' -DMAK4_MENU_STATE='"menu-bar"' -DMAK4_MENU_STYLE='"/config/menubar.json"' -DMAK4_MENU_STYLE_FILE='"bar.json"' src/menubar/title-controller.mm src/inject/main.cpp src/inject/bootstrap.S build/inject-reclaim.o build/cache-publish.o build/control-client.o build/owner-record.o build/owner-batch.o build/owner-set.o build/menu-query.o build/panel-ready.o -framework ApplicationServices -framework AppKit -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

# The status runtime: C only, so its image can unload from the owner. Each
# build names its button proxies after its own content.
STATUS_OBJECTS := build/status-navigation.o build/command-reply.o build/menu-panel.o build/status-input.o \
    build/work-area.o build/notification-padding.o build/appkit-method.o \
    build/native-events.o build/status-pixels.o build/status-transport.o \
    build/tray-metrics.o build/status-view.o build/status-canvas.o \
    build/status-entry.o build/status-views.o build/status-slot.o build/status-scene.o \
    build/hosted-panel.o build/weak-ivar.o build/status-registration.o \
    $(STATUS_MODELS) build/popup-place.o build/popup-material.o \
    build/menu-control.o build/calls.o
STATUS_SOURCES := src/menubar/status-canvas.h src/menubar/status-navigation.h src/menubar/status.c src/menubar/status-input.h src/objc.h src/inject/calls.h \
    src/menubar/work-area.h \
    src/inject/unload.h src/menubar/status-entry.h \
    src/menubar/status-lifecycle.h src/menubar/status-views.h \
    src/menubar/status-view.h src/menubar/status-transport.h src/menubar/status-scene.h \
    src/menubar/remote.h src/menubar/surface.h src/menubar/spaces.h \
    src/menubar/menu-control.h src/menubar/popup-anchor.h
build/status.o build/status-test.o: $(STATUS_SOURCES) build/objc-try.o | build/mak4-hash
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fexceptions -fblocks \
	    -DMAK4_STATUS_CLASS=$(if $(findstring test,$@),MAK4StatusTest,MAK4StatusView)_$$(build/mak4-hash -a 256 $(STATUS_SOURCES) | build/mak4-hash -a 256 | cut -c1-16) \
	    -c src/menubar/status.c -o $@.c.o
	ld -r -arch $(ARCH) $@.c.o build/objc-try.o -o $@
build/menubar-status.dylib: build/status.o $(STATUS_OBJECTS)
	@mkdir -p build
	$(CC) -arch $(ARCH) -dynamiclib -Wl,-S build/status.o $(STATUS_OBJECTS) $(CACHE_LIBS) -framework AppKit -framework QuartzCore -framework IOSurface -framework ColorSync -lbsm -o $@
build/menubar-status-test.dylib: build/status-test.o $(STATUS_OBJECTS)
	@mkdir -p build
	$(CC) -arch $(ARCH) -dynamiclib -Wl,-S build/status-test.o $(STATUS_OBJECTS) $(CACHE_LIBS) -framework AppKit -framework QuartzCore -framework IOSurface -framework ColorSync -lbsm -o $@

build/menubar-status: src/menubar/title-controller.mm src/cache-publish.h build/cache-publish.o src/inject/main.cpp src/inject/bootstrap.S src/inject/api.hpp src/inject/entitlements.plist
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc -DMAK4_STATUS_CAPABILITY -DMAK4_INJECT_LIBRARY -DMAK4_MENU_INCLUDE_ACCESSORY -DMAK4_MENU_SUPPORT_REFRESH -DMAK4_MENU_RUNTIME='"menubar-status"' -DMAK4_MENU_ENTRY='"mak4_menubar_status_call"' -DMAK4_MENU_STATE='"menu-status"' -DMAK4_MENU_STYLE='"/config/menubar.json"' -DMAK4_MENU_STYLE_FILE='"bar.json"' src/menubar/title-controller.mm src/inject/main.cpp src/inject/bootstrap.S build/inject-reclaim.o build/cache-publish.o build/status-offer.o build/control-client.o build/owner-record.o build/owner-batch.o build/owner-set.o build/menu-query.o build/panel-ready.o -framework Foundation -framework ApplicationServices -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

build/menubar-bar-test: tests/menubar-bar.m
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< -framework AppKit -o $@

.PHONY: probe-menu-null
probe-menu-null: build/image-uuid.o
	@mkdir -p build/probe/menu-null
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement scripts/menu-null-probe.c build/image-uuid.o -framework AppKit -o build/probe/menu-null/probe
	build/probe/menu-null/probe

.PHONY: probe-menu-creation
probe-menu-creation:
	@mkdir -p build/probe/menu-creation
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc scripts/menu-creation-probe.mm -framework AppKit -o build/probe/menu-creation/probe
	build/probe/menu-creation/probe

.PHONY: probe-menu-context
probe-companion-appearance: build/image-uuid.o build/code-page.o build/companion-policy.o
	@mkdir -p build/probe/companion-appearance
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra scripts/companion-appearance-probe.c build/image-uuid.o build/code-page.o build/companion-policy.o -framework CoreGraphics -o build/probe/companion-appearance/probe
	build/probe/companion-appearance/probe
.PHONY: probe-companion-appearance
probe-menu-context: build/image-uuid.o build/menu-context.o
	@mkdir -p build/probe/menu-context-test
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks scripts/menu-context-probe.c build/image-uuid.o build/menu-context.o -framework AppKit -o build/probe/menu-context-test/probe
	build/probe/menu-context-test/probe

MENU_PATCH_OBJECTS = build/image-uuid.o build/menu-output.o build/code-page.o build/companion-code.o build/companion-policy.o build/companions.o build/companion-trace.o build/reveal-state.o build/reveal-notice.o build/menu-visibility.o build/menu-status.o
MENU_PATCH_OBJECTS += build/menu-context.o
MENU_PATCH_OBJECTS += build/menu-status-code.o
MENU_PATCH_OBJECTS += $(SERVER_PATCH_OBJECTS)

.PHONY: probe-menu-gate
probe-menu-gate: $(MENU_PATCH_OBJECTS)
	@mkdir -p build/probe/menu-gate
	$(CC) -arch arm64e -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks scripts/menu-gate-probe.c $(MENU_PATCH_OBJECTS) -framework CoreGraphics -o build/probe/menu-gate/probe
	build/probe/menu-gate/probe

.PHONY: probe-menu-companions
probe-menu-companions: $(MENU_PATCH_OBJECTS)
	@mkdir -p build/probe/menu-companions
	$(CC) -arch arm64e -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks scripts/menu-companion-probe.c $(MENU_PATCH_OBJECTS) -framework CoreGraphics -o build/probe/menu-companions/probe
	build/probe/menu-companions/probe

.PHONY: probe-dock-menu
probe-dock-menu:
	@mkdir -p build/probe/dock-menu
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc scripts/dock-menu-probe.mm build/appkit-method.o build/image-uuid.o -framework AppKit -framework ApplicationServices -o build/probe/dock-menu/probe
	build/probe/dock-menu/probe

build/status-pixels.o: src/menubar/status-pixels.c src/menubar/status-pixels.h

build/status-transport.o: src/menubar/status-transport.c src/menubar/status-transport.h src/menubar/status-pixels.h src/process.h

build/status-offer.o: src/menubar/status-offer.c src/menubar/status-offer.h

build/status-transport-test: tests/status-transport.c build/status-transport.o build/status-offer.o build/status-pixels.o src/menubar/status-transport.h src/menubar/status-offer.h
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks $< build/status-transport.o build/status-offer.o build/status-pixels.o -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lbsm -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

.PHONY: test-status-transport
test-status-transport: build/status-transport-test
	./build/status-transport-test
test-suite: test-status-transport

build/status-transport-app-test: tests/status-transport-app.m build/status-transport.o build/status-offer.o build/status-pixels.o src/menubar/status-transport.h src/menubar/status-offer.h
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc -fblocks $< build/status-transport.o build/status-offer.o build/status-pixels.o -framework AppKit -framework IOSurface -framework CoreGraphics -lbsm -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

.PHONY: test-status-transport-app
test-status-transport-app: build/status-transport-app-test build/menubar-status-test.dylib
	./build/status-transport-app-test "$(CURDIR)/build/menubar-status-test.dylib"
test-suite: test-status-transport-app

build/menubar-status: build/status-offer.o src/menubar/status-offer.h
build/menubar-status.dylib build/menubar-status-test.dylib build/panel-items build/panel-host-test build/panel-fallback-model-test: build/status-transport.o src/menubar/status-transport.h

build/status-launch.o: src/panel/status-launch.m src/panel/status-launch.h src/panel/status-record.h src/panel/exit-wait.h

build/status-launch-fixture.o: src/panel/status-launch.m src/panel/status-launch.h src/panel/status-record.h src/panel/exit-wait.h
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc -Dproc_pidpath=fixture_proc_pidpath -c $< -o $@

build/status-launch-child: tests/status-launch-child.c
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra $< -o $@

build/status-launch-test: tests/status-launch.m build/status-launch-fixture.o build/status-record.o build/exit-wait.o build/status-launch-child
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/status-launch-fixture.o build/status-record.o build/exit-wait.o -framework Foundation -o $@
build/exit-wait.o: src/panel/exit-wait.c src/panel/exit-wait.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@
PANEL_TRAY += build/exit-wait.o
build/exit-wait-test: tests/exit-wait.c build/exit-wait.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/exit-wait.o -o $@

.PHONY: test-status-launch
test-status-launch: build/status-launch-test build/exit-wait-test
	./build/exit-wait-test
	luajit tests/time-budget.lua 0.10 test-status-launch -- ./build/status-launch-test

build/panel-items build/panel-host-test build/panel-fallback-model-test: build/status-pixels.o src/menubar/status-pixels.h src/panel/remote-view.h $(PANEL_TRAY) src/panel/tray-applets.h src/panel/tray-expander.h
build/menubar-status.dylib build/menubar-status-test.dylib: build/status-pixels.o build/status-view.o build/status-canvas.o build/status-entry.o build/status-views.o build/status-slot.o build/hosted-panel.o build/weak-ivar.o build/status-registration.o build/status-lifecycle.o build/popup-place.o src/menubar/popup-place.h src/menubar/status-views.h src/menubar/status-registration.h src/menubar/status-view.h src/menubar/status-pixels.h src/menubar/status-lifecycle.h src/menubar/status-contract.h src/menubar/status-order.h src/menubar/status-accessibility.h

build/status-lifecycle.o: src/menubar/status-lifecycle.c src/objc.h src/menubar/status-lifecycle.h src/menubar/status-contract.h src/menubar/status-model.h

build/status-lifecycle-test: tests/status-lifecycle.m $(STATUS_MODELS)
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc -fobjc-arc-exceptions $< $(STATUS_MODELS) -framework AppKit -o $@

.PHONY: test-status-lifecycle
test-status-lifecycle: build/status-lifecycle-test
	MAK4_PANEL_CHANNEL=lifecycle ./build/status-lifecycle-test
test-suite: test-status-lifecycle

build/status-created-test: tests/status-created.m build/status-pixels.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/status-pixels.o -framework AppKit -framework IOSurface -lbsm -o $@

.PHONY: test-status-created
test-status-created: build/status-created-test build/menubar-status-test.dylib
	MAK4_PANEL_CHANNEL=lifecycle-created ./build/status-created-test "$(CURDIR)/build/menubar-status-test.dylib"
	MAK4_PANEL_CHANNEL=lifecycle-subclass ./build/status-created-test "$(CURDIR)/build/menubar-status-test.dylib" subclass
test-suite: test-status-created

build/menubar-status.dylib build/menubar-status-test.dylib: $(STATUS_MODELS) build/popup-material.o src/menubar/popup-material.h

build/status-registration.o: src/menubar/status-registration.c src/objc.h src/menubar/status-registration.h

build/status-registration-test: tests/status-registration.m build/status-registration.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/status-registration.o -framework AppKit -o $@

.PHONY: test-status-registration
test-status-registration: build/status-registration-test
	./build/status-registration-test
test-suite: test-status-registration

build/status-views.o: src/menubar/status-views.c src/objc.h src/menubar/status-views.h src/menubar/status-model.h

build/status-views-test: tests/status-views.m build/status-views.o $(STATUS_MODELS)
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc -fobjc-arc-exceptions $< build/status-views.o $(STATUS_MODELS) -framework AppKit -o $@

.PHONY: test-status-views
test-status-views: build/status-views-test
	./build/status-views-test
test-suite: test-status-views

build/tray-art.o: src/panel/tray-art.c src/panel/tray-art.h src/image.h src/text-line.h

build/tray-battery.o: src/panel/tray-battery.c src/panel/tray-battery.h src/menubar/battery-icon.h

build/tray-sound.o: src/panel/tray-sound.c src/panel/tray-sound.h

build/tray-playing.o: src/panel/tray-playing.c src/panel/tray-playing.h

build/tray-keyboard.o: src/panel/tray-keyboard.c src/panel/tray-keyboard.h

build/tray-expander.o: src/panel/tray-expander.m src/panel/tray-expander.h src/panel/tray-art.h

build/tray-applets.o: src/panel/tray-applets.c src/panel/tray-applets.h src/panel/tray-art.h src/panel/tray-battery.h src/panel/tray-sound.h src/panel/tray-playing.h src/panel/tray-keyboard.h src/panel/tray-radios.h

build/tray-radios.o: src/panel/tray-radios.m src/panel/tray-radios.h src/menubar/wifi-level.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc -c $< -o $@

build/tray-battery-test: tests/tray-battery.c src/panel/tray-art.h src/panel/tray-battery.h build/tray-art.o build/icon-highlight.o build/tray-battery.o build/battery-icon.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/tray-art.o build/icon-highlight.o build/tray-battery.o build/battery-icon.o -framework CoreFoundation -framework CoreGraphics -framework CoreText -framework ImageIO -framework IOKit -o $@

.PHONY: test-tray-battery
test-tray-battery: build/tray-battery-test assets
	./build/tray-battery-test assets/tray
test-suite: test-tray-battery

build/tray-sound-test: tests/tray-sound.c src/panel/tray-sound.h build/tray-sound.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/tray-sound.o -framework CoreFoundation -framework CoreAudio -o $@

.PHONY: test-tray-sound
test-tray-sound: build/tray-sound-test
	./build/tray-sound-test
test-suite: test-tray-sound

build/tray-playing-test: tests/tray-playing.c src/panel/tray-playing.h build/tray-playing.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/tray-playing.o -framework CoreFoundation -o $@

.PHONY: test-tray-playing
test-tray-playing: build/tray-playing-test
	./build/tray-playing-test
test-suite: test-tray-playing

build/tray-keyboard-test: tests/tray-keyboard.c src/panel/tray-keyboard.h build/tray-keyboard.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/tray-keyboard.o -framework Carbon -o $@

.PHONY: test-tray-keyboard
test-tray-keyboard: build/tray-keyboard-test
	./build/tray-keyboard-test
test-suite: test-tray-keyboard

build/tray-applets-test: tests/tray-applets.c src/panel/tray-applets.h src/panel/tray-art.h $(TRAY_APPLETS) build/icon-highlight.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< $(TRAY_APPLETS) build/icon-highlight.o -framework CoreFoundation -framework CoreGraphics $(TRAY_APPLET_LIBS) -o $@

.PHONY: test-tray-applets
test-tray-applets: build/tray-applets-test assets
	./build/tray-applets-test assets/tray
test-suite: test-tray-applets

build/tray-expander-test: tests/tray-expander.m src/panel/tray-expander.h src/panel/tray-art.h build/tray-expander.o build/tray-art.o build/icon-highlight.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/tray-expander.o build/tray-art.o build/icon-highlight.o -framework QuartzCore -framework CoreGraphics -framework Foundation -framework CoreText -framework ImageIO -o $@

.PHONY: test-tray-expander
test-tray-expander: build/tray-expander-test assets
	./build/tray-expander-test assets/tray
test-suite: test-tray-expander

build/battery-icon.o: src/menubar/battery-icon.c src/menubar/battery-icon.h

build/battery-icon-test: tests/battery-icon.c src/menubar/battery-icon.h build/battery-icon.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/battery-icon.o -o $@

.PHONY: test-battery-icon
test-battery-icon: build/battery-icon-test
	./build/battery-icon-test
test-suite: test-battery-icon

build/popup-place.o: src/menubar/popup-place.c src/menubar/popup-place.h

build/status-canvas.o: src/menubar/status-canvas.c src/menubar/status-canvas.h src/menubar/status-pixels.h

build/status-view.o: src/menubar/status-view.c src/objc.h src/menubar/status-view.h src/menubar/status-pixels.h src/menubar/status-canvas.h

build/status-view.o build/tray-art.o: src/panel/tray-placement.h
build/status-scene.o: src/menubar/status-scene.c src/menubar/status-scene.h src/objc.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

.PHONY: test-status-view-exports
test-status-view-exports: build/status-view.o build/status-pixels.o
	luajit tests/status-view-exports.lua
test-suite: test-status-view-exports

build/status-window-input-test: tests/status-window-input.c build/status-pixels.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/status-pixels.o -framework AppKit -framework IOSurface -lbsm -o $@

.PHONY: test-status-window-input
test-status-window-input: build/status-window-input-test build/menubar-status-test.dylib
	MAK4_PANEL_CHANNEL=window-input ./build/status-window-input-test "$(CURDIR)/build/menubar-status-test.dylib"
test-suite: test-status-window-input

build/status-extended-input-test: tests/status-extended-input.m build/status-pixels.o
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/status-pixels.o -framework AppKit -framework IOSurface -lbsm -o $@

.PHONY: test-status-extended-input
test-status-extended-input: build/status-extended-input-test build/menubar-status-test.dylib
	MAK4_PANEL_CHANNEL=extended-input ./build/status-extended-input-test "$(CURDIR)/build/menubar-status-test.dylib"
test-suite: test-status-extended-input

build/voiceover-ax-probe: scripts/voiceover-ax-probe.c
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< -framework ApplicationServices -framework CoreFoundation -o $@

.PHONY: probe-status-swiftui-extended
build/status-ax-request: scripts/status-ax-request.c
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< -framework ApplicationServices -o $@

build/status-transition-state.o: scripts/status-transition-state.c src/menubar/status-pixels.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

probe-status-swiftui-extended: build/menubar-status-test.dylib build/status-pixels.o build/status-ax-request build/status-transition-state.o
	@mkdir -p build/probe/swiftui-extended
	scripts/rea-swiftc -target arm64e-apple-macos14.0 -parse-as-library scripts/status-swiftui-extended.swift build/status-pixels.o build/status-transition-state.o -framework ImageIO -framework IOSurface -lbsm -o build/probe/swiftui-extended/probe
	MAK4_PANEL_CHANNEL=swiftui-extended ./build/probe/swiftui-extended/probe "$(CURDIR)/build/menubar-status-test.dylib" "$(CURDIR)/build/status-ax-request"

.PHONY: probe-status-swiftui-fullscreen
probe-status-swiftui-fullscreen: probe-status-swiftui-extended
	pgrep -fl 'panel-items panel'
	MAK4_PANEL_CHANNEL=swiftui-fullscreen ./build/probe/swiftui-extended/probe "$(CURDIR)/build/menubar-status-test.dylib" "$(CURDIR)/build/status-ax-request" --fullscreen

.PHONY: probe-status-swiftui-display
probe-status-swiftui-display: probe-status-swiftui-extended build/display-mode-probe
	pgrep -fl 'panel-items panel'
	MAK4_PANEL_CHANNEL=swiftui-display ./build/probe/swiftui-extended/probe "$(PREFIX)/libexec/mak4/build/menubar-status.dylib" "$(CURDIR)/build/status-ax-request" --display

.PHONY: probe-status-swiftui-scale
probe-status-swiftui-scale: probe-status-swiftui-extended build/display-mode-probe
	pgrep -fl 'panel-items panel'
	MAK4_PANEL_CHANNEL=swiftui-scale ./build/probe/swiftui-extended/probe "$(PREFIX)/libexec/mak4/build/menubar-status.dylib" "$(CURDIR)/build/status-ax-request" --scale

.PHONY: probe-status-swiftui-repaint
probe-status-swiftui-repaint: probe-status-swiftui-extended
	MAK4_PANEL_CHANNEL=swiftui-repaint ./build/probe/swiftui-extended/probe "$(CURDIR)/build/menubar-status-test.dylib" "$(CURDIR)/build/status-ax-request" --repaint

.PHONY: probe-status-swiftui-topology
probe-status-swiftui-topology: probe-status-swiftui-extended
	MAK4_PANEL_CHANNEL=swiftui-topology ./build/probe/swiftui-extended/probe "$(CURDIR)/build/menubar-status-test.dylib" "$(CURDIR)/build/status-ax-request" --topology

build/popup-content-test: tests/popup-content.m build/popup-content.o build/popup-place.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/popup-content.o build/popup-place.o -framework AppKit -o $@

.PHONY: test-popup-content
test-popup-content: build/popup-content-test
	./build/popup-content-test
test-suite: test-popup-content

build/status-pixels-test: tests/status-pixels.c src/menubar/status-pixels.h build/status-pixels.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/status-pixels.o -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lbsm -o $@

.PHONY: test-status-pixels
test-status-pixels: build/status-pixels-test
	./build/status-pixels-test
test-suite: test-status-pixels

build/status-capability-probe: scripts/status-capability-probe.c src/menubar/status-pixels.h build/status-pixels.o
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/status-pixels.o -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lbsm -o $@

.PHONY: probe-status-capability
probe-status-capability: build/status-capability-probe
	./build/status-capability-probe

build/status-surface-probe: scripts/status-surface-probe.m src/menubar/status-pixels.h build/status-pixels.o
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/status-pixels.o -framework AppKit -framework IOSurface -framework QuartzCore -lbsm -o $@

.PHONY: probe-status-surface
probe-status-surface: build/status-surface-probe
	@pgrep -fl 'panel-items panel'; status=$$?; test "$$status" -le 1
	@mkdir -p build/probe/status-surface
	@if test -e build/probe/status-surface/result.json; then archive=$$(mktemp build/probe/status-surface/result.json.previous.XXXXXX); mv build/probe/status-surface/result.json "$$archive"; fi
	./build/status-surface-probe build/probe/status-surface/result.json
	@test -s build/probe/status-surface/result.json

build/status-baseline-probe: scripts/status-baseline-probe.m
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< -framework AppKit -o $@

.PHONY: probe-status-baseline
probe-status-baseline: build/status-baseline-probe
	bash tests/status-baseline.sh "$(PREFIX)/bin/mak4" build/probe/status-baseline/result.json

.PHONY: probe-status-lifecycle
probe-status-lifecycle:
	@mkdir -p build/probe/status-lifecycle
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc scripts/status-lifecycle-probe.mm build/appkit-method.o build/image-uuid.o -framework AppKit -framework ApplicationServices -o build/probe/status-lifecycle/probe
	pgrep -fl 'panel-items panel' || true
	build/probe/status-lifecycle/probe > build/probe/status-lifecycle/result.json

.PHONY: probe-status-window
probe-status-window:
	@mkdir -p build/probe/status-window
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc scripts/status-window-probe.mm build/appkit-method.o build/image-uuid.o -framework AppKit -framework ApplicationServices -o build/probe/status-window/probe
	pgrep -fl 'panel-items panel' || true
	build/probe/status-window/probe > build/probe/status-window/result.json

# Explicit-PID geometry/click probe in Control Center (scripts/controlcenter-probe).
CC_PROBE := build/probe/controlcenter-probe
$(CC_PROBE)/probe.dylib: scripts/controlcenter-probe.mm src/menubar/status-activation.h build/status-activation.o build/menu-control.o src/menubar/menu-control.h
	@mkdir -p $(@D)
	$(CXX) -arch arm64e -std=c++17 -O2 -fobjc-arc -dynamiclib $< build/status-activation.o build/menu-control.o -framework AppKit -framework QuartzCore -o $@
	codesign --force --sign - $@
$(CC_PROBE)/client: scripts/controlcenter-probe-client.mm src/inject/api.hpp src/inject/main.cpp src/inject/bootstrap.S src/inject/entitlements.plist build/control-client.o src/menubar/control-client.h build/inject-reclaim.o build/mak4-reclaim src/inject/request.h src/inject/reclaim.h
	@mkdir -p $(@D)
	$(CXX) -arch arm64e -std=c++17 -O2 -fobjc-arc -DMAK4_INJECT_LIBRARY $< src/inject/main.cpp src/inject/bootstrap.S build/inject-reclaim.o build/control-client.o -framework AppKit -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

# KWin's dual Kawase blur as Gaussian sigmas (blurSigma), and its edge difference.
.PHONY: kawase-sigma
kawase-sigma:
	@mkdir -p build/probe/kawase-sigma
	$(CXX) $(CXXFLAGS) scripts/kawase-sigma.cpp -o build/probe/kawase-sigma/kawase-sigma
	build/probe/kawase-sigma/kawase-sigma

# The Metal dual-Kawase port (KWin blur shaders) against the kawase.hpp CPU model.
.PHONY: probe-kawase-metal
probe-kawase-metal:
	@mkdir -p build/probe/kawase-metal
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -std=c++20 -fobjc-arc -Iscripts scripts/kawase-metal-probe.mm -framework Metal -framework Foundation -framework QuartzCore -o build/probe/kawase-metal/probe
	build/probe/kawase-metal/probe

# The WindowServer Kawase hook (kawase.c) in an own-process CARenderer, against KWin.
.PHONY: probe-kawase-hook
probe-kawase-hook: build/kawase-probe.o build/filter-chain.o build/calls.o build/code-page.o
	@mkdir -p build/probe/kawase-hook
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc -DMAK4_KAWASE_PROBE -Iscripts scripts/kawase-hook-probe.mm build/kawase-probe.o build/filter-chain.o build/calls.o build/code-page.o -framework Metal -framework Foundation -framework QuartzCore -framework CoreGraphics -o build/probe/kawase-hook/probe
	build/probe/kawase-hook/probe

# WindowServer's backdrop blur, set up as the panel's, against KWin's on an edge.
.PHONY: probe-backdrop-edge
probe-backdrop-edge:
	@mkdir -p build/probe/backdrop-edge
	$(CXX) $(CXXFLAGS) -fobjc-arc scripts/backdrop-edge-probe.mm -framework AppKit -framework QuartzCore -o build/probe/backdrop-edge/probe
	build/probe/backdrop-edge/probe

# Live: WindowServer's backdrops, with the Kawase hook, against KWin's blur of the same background,
# at strengths 1, 5, 10 and 15 (NoiseStrength 0); the panel's own settings come back afterwards.
.PHONY: probe-backdrop-kwin
probe-backdrop-kwin: build/panel-items
	@mkdir -p build/probe/backdrop-kwin
	$(CXX) $(CXXFLAGS) -fobjc-arc scripts/backdrop-kwin-probe.mm -framework AppKit -framework QuartzCore -o build/probe/backdrop-kwin/probe
	@status=0; for s in 1 5 10 15; do scripts/windowserver "kawase-on $$s 150 0" >/dev/null || exit 1; build/probe/backdrop-kwin/probe $$s 150 || status=1; done; \
	 config="$$HOME/Library/Application Support/mak4/panel.json"; [ -f "$$config" ] || config=config/panel.json; \
	 scripts/windowserver "kawase-on $$(MAK4_MENU_CONFIG="$$config" build/panel-items blur .)" >/dev/null; exit $$status

# Read-only: the live top panel against KWin's blur and contrast of the pixels below it.
.PHONY: probe-panel-kwin
probe-panel-kwin: build/menu-panel.o
	@mkdir -p build/probe/panel-kwin
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -std=c++20 -fobjc-arc scripts/panel-kwin-compare.mm build/menu-panel.o build/reveal-state.o -framework AppKit $(CACHE_LIBS) -o build/probe/panel-kwin/compare
	build/probe/panel-kwin/compare

# GPU cost of Core Animation's gaussianBlur and KWin's dual Kawase at equal width.
.PHONY: probe-blur-cost
probe-blur-cost:
	@mkdir -p build/probe/blur-cost
	$(CXX) $(CXXFLAGS) -fobjc-arc scripts/blur-cost-probe.mm -framework AppKit -framework Metal -framework QuartzCore -o build/probe/blur-cost/probe
	build/probe/blur-cost/probe

# Read-only: CoreWLANKit's signal bars against mak4's KDE Wi-Fi levels.
.PHONY: probe-wifi-scale
probe-wifi-scale:
	@mkdir -p build/probe/wifi-scale
	$(CXX) $(CXXFLAGS) scripts/wifi-scale.mm -framework Foundation -framework CoreWLAN -o build/probe/wifi-scale/probe
	build/probe/wifi-scale/probe


build/menubar-geometry: scripts/menubar-geometry.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@

build/status-probe: scripts/status-probe.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@

build/objc-symbols: scripts/objc-symbols.mm
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@

build/menu-event-probe: scripts/menu-event-probe.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@

build/menubar-events-test: tests/menubar-events.m src/menubar/native-events.h build/native-events.o
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc -fobjc-arc-exceptions $< build/native-events.o -framework AppKit -o $@

.PHONY: test-native-events
test-native-events: build/menubar-events-test
	./build/menubar-events-test


build/menubar-status-test: tests/menubar-status.mm build/hosted-panel.o build/weak-ivar.o build/remote.o
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc $< build/status-pixels.o build/status-view.o build/status-canvas.o build/hosted-panel.o build/weak-ivar.o build/remote.o -framework AppKit -framework IOSurface -framework QuartzCore -lbsm -o $@

build/menubar-status-test: build/status-pixels.o build/status-view.o build/status-canvas.o src/menubar/status-pixels.h src/menubar/status-view.h

.PHONY: test-status-drawing
test-status-drawing: build/menubar-status-test build/menubar-status-test.dylib
	./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --hidden-item-only
	MAK4_PANEL_CHANNEL=test ./build/menubar-status-test "$(CURDIR)/build/menubar-status-test.dylib" --windowless-tray-only


build/menubar-control-port-test: tests/menubar-control-port.c build/menu-control.o build/control-client.o src/menubar/menu-control.h src/menubar/control-name.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/menu-control.o build/control-client.o -framework Foundation -o $@



build/menubar-icon-host-test: tests/menubar-icon-host.mm src/menubar/icons.cpp src/menubar/battery-icon.h src/panel/tray-battery.h src/panel/tray-playing.h src/panel/tray-sound.h build/battery-icon.o build/tray-battery.o build/tray-sound.o build/tray-playing.o src/menubar/wifi-events.hpp src/dock/port.hpp src/inject/unload.h src/iconcache.hpp src/image.h
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -Wno-auto-var-id $< build/status-activation.o build/wifi-channel.o build/wifi-level.o build/clock-line.o build/clock-renderer.o build/clock-layout.o build/battery-icon.o build/tray-battery.o build/tray-sound.o build/tray-playing.o $(ICON_OWNER) build/calls.o $(CACHE_LIBS) -framework AppKit -framework CoreAudio -framework CoreText -framework IOKit -framework Carbon -framework QuartzCore build/icon-highlight.o build/tray-art.o -o $@

build/menubar-icon-host-test build/menubar-wifi-native-test: src/panel/clock-renderer.hpp


build/menubar-wifi-native-test: tests/menubar-wifi-native.mm src/menubar/icons.cpp src/menubar/wifi-events.hpp src/dock/port.hpp src/inject/unload.h src/iconcache.hpp src/image.h src/menubar/battery-icon.h src/panel/tray-battery.h src/panel/tray-playing.h src/panel/tray-sound.h build/battery-icon.o build/tray-battery.o build/tray-sound.o build/tray-playing.o
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -Wno-auto-var-id $< build/status-activation.o build/wifi-channel.o build/wifi-level.o build/clock-line.o build/clock-renderer.o build/clock-layout.o build/battery-icon.o build/tray-battery.o build/tray-sound.o build/tray-playing.o $(ICON_OWNER) build/calls.o $(CACHE_LIBS) -framework AppKit -framework CoreAudio -framework CoreText -framework IOKit -framework Carbon build/icon-highlight.o build/tray-art.o -o $@






# Independent panel task model: public LaunchServices/Workspace, no native Dock host.
TASK_APPLET_OBJECTS := build/window-spaces.o build/task-image.o build/app-menu.o build/badge-text.o build/task-geometry.o build/task-badge.o build/presentation-cache.o build/task-theme.o build/task-model.o build/preview-metrics.o build/dock-options.o build/app-activate.o
TASK_APPLET_DEPS := src/menubar/popup-anchor.h src/menubar/popup-place.h src/dock/app-menu.h src/panel/dock-options.h src/panel/app-activate.h src/panel/task-badge.h src/panel/clock-renderer.hpp src/panel/row-geometry.h build/task-applet.o src/panel/task-applet.h src/panel/icon-highlight.h src/panel/task-geometry.h src/dock/frame.hpp src/panel/badge-text.h $(TASK_APPLET_OBJECTS)

build/app-activate.o: src/panel/app-activate.c src/panel/app-activate.h src/panel/window-spaces.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/app-activate-test: tests/app-activate.c src/panel/app-activate.h build/app-activate.o build/window-spaces.o
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/app-activate.o build/window-spaces.o -framework CoreFoundation -framework CoreGraphics -framework ApplicationServices -o $@

build/dock-options.o: src/panel/dock-options.m src/panel/dock-options.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc -c $< -o $@

build/task-construction-probe: scripts/task-construction-probe.m build/frame-piece.o src/dock/frame-piece.h build/dock-items.o $(TASK_APPLET_DEPS) build/raster-cache.o build/icon-highlight.o build/launch-environment.o build/popup-anchor.o
	$(CC) -arch $(ARCH) -O2 -Wall -Wextra -fobjc-arc -fblocks $< build/frame-piece.o build/dock-items.o build/task-applet.o build/raster-cache.o build/launch-environment.o build/popup-anchor.o -framework AppKit -framework ApplicationServices -framework QuartzCore -framework UniformTypeIdentifiers $(filter-out -lobjc,$(CACHE_LIBS)) build/icon-highlight.o $(TASK_APPLET_OBJECTS) -lc++ -o $@
build/dock-items.o: src/panel/dock-items.m src/panel/dock-items.h src/panel/task-model.h src/dock/app-menu.h src/panel/dock-options.h src/panel/app-activate.h src/panel/launch-environment.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc -c $< -o $@

build/task-image.o: src/panel/task-image.cpp src/panel/task-image.h src/panel/task-theme.h src/panel/task-geometry.h src/dock/frame.hpp src/iconcache.hpp src/image.h
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -c $< -o $@

build/task-applet.o: src/panel/task-applet.m src/panel/task-applet.h src/panel/dock-items.h src/panel/task-image.h src/panel/task-geometry.h src/panel/task-badge.h src/panel/badge-text.h src/panel/presentation-cache.h src/panel/icon-highlight.h src/image.h src/menubar/popup-anchor.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc -fobjc-arc-exceptions -fblocks -fexceptions -c $< -o $@

build/panel-preview.o: src/panel/preview.m src/panel/preview.h src/panel/task-applet.h src/panel/dock-items.h src/panel/clock-line.h src/panel/clock-renderer.h src/panel/row-geometry.h src/panel/presentation-cache.h src/panel/preview-metrics.h src/menubar/panel-image.h src/menubar/panel-geometry.h src/menubar/surface.h src/menubar/spaces.h src/objc.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc -fblocks -fexceptions -c $< -o $@

# Signed for task ports of apps, which hold their Dock client ports (src/dock/app-menu.h).
build/server-settings.o: src/panel/server-settings.c src/panel/server-settings.h src/objc.h src/menubar/panel-geometry.h src/menubar/surface.h

.PHONY: test-server-settings
test-server-settings: build/panel-items
	luajit tests/server-settings.lua

build/server-settings-values.o: src/panel/server-settings.m src/panel/server-settings.h src/menubar/panel-geometry.h src/menubar/surface.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc -c $< -o $@

build/panel-items: src/panel/items-cli.mm build/server-settings-values.o src/panel/server-settings.h build/server-settings.o src/panel/panel-host.mm src/menubar/surface-config.hpp src/menubar/surface.h build/panel-preview.o src/panel/preview.h src/menubar/panel-image.hpp src/menubar/panel-geometry.h src/panel/applet-render.hpp build/dock-items.o src/panel/dock-items.h src/dock/fade-channel.h build/fade-channel.o $(TASK_APPLET_DEPS) $(MENU_PANEL_DEPS)
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc src/panel/items-cli.mm build/server-settings-values.o build/server-settings.o src/panel/panel-host.mm build/panel-preview.o build/dock-items.o build/fade-channel.o build/task-applet.o build/menu-panel.o build/reveal-state.o -framework AppKit -framework ApplicationServices -framework QuartzCore -framework UniformTypeIdentifiers $(filter-out -lobjc,$(CACHE_LIBS)) build/status-pixels.o build/status-transport.o $(PANEL_TRAY) build/panel-ready.o -framework IOSurface $(TRAY_APPLET_LIBS) -lbsm build/window-moves.o $(TASK_APPLET_OBJECTS) -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

build/panel-items-test: tests/panel-items.mm tests/check.hpp build/dock-items.o build/app-menu.o build/dock-options.o src/panel/dock-items.h build/task-model.o build/launch-environment.o build/app-activate.o build/window-spaces.o
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc tests/panel-items.mm build/dock-items.o build/app-menu.o build/dock-options.o build/task-model.o build/launch-environment.o build/app-activate.o build/window-spaces.o -framework AppKit -framework ApplicationServices -o $@

build/panel-host-test: tests/panel-host.mm tests/check.hpp src/panel/panel-host.mm build/panel-preview.o src/panel/preview.h src/menubar/surface-config.hpp src/menubar/surface.h build/dock-items.o src/dock/fade-channel.h build/fade-channel.o $(TASK_APPLET_DEPS) $(MENU_PANEL_DEPS)
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc tests/panel-host.mm build/panel-preview.o build/dock-items.o build/fade-channel.o build/task-applet.o build/menu-panel.o build/reveal-state.o -framework AppKit -framework ApplicationServices -framework QuartzCore -framework UniformTypeIdentifiers $(filter-out -lobjc,$(CACHE_LIBS)) build/status-pixels.o build/status-transport.o $(PANEL_TRAY) build/panel-ready.o -framework IOSurface $(TRAY_APPLET_LIBS) -lbsm build/window-moves.o $(TASK_APPLET_OBJECTS) -o $@

.PHONY: test-panel-host
test-panel-host: test-panel-integrated test-panel-fade

.PHONY: test-panel-state
test-panel-state: build/panel-host-test
	./build/panel-host-test "$(CURDIR)" --docking-state-only

.PHONY: test-panel-updates
test-panel-updates: build/panel-host-test
	./build/panel-host-test "$(CURDIR)" --update-schedule-only
test-suite: test-panel-updates

.PHONY: test-panel-owner-watch
test-panel-owner-watch: build/panel-host-test
	./build/panel-host-test "$(CURDIR)" --owner-watch-only
test-suite: test-panel-owner-watch

.PHONY: test-panel-status-startup
test-panel-status-startup: build/panel-host-test
	./build/panel-host-test "$(CURDIR)" --status-startup-only
test-suite: test-panel-status-startup

test-suite: test-panel-state

# Generated manuals must match their sources when the research directory and
# quire are present; a plain checkout only lints the committed pages.
.PHONY: test-manuals
test-manuals:
	mandoc -T lint -W warning man/man*/*
	@if command -v quire >/dev/null && test -d "$${MAK4_RESEARCH:-../mak4-research}/man"; then quire check; fi

.PHONY: test-panel-process
test-panel-process: build/panel-process-test build/panel-session build/panel-process-fixture
	./build/panel-process-test
	luajit tests/panel-guard.lua

.PHONY: test-status-owners
test-status-owners: build/top-windows
	luajit tests/status-owners.lua

test-suite: test-status-owners

.PHONY: test-runtime
test-runtime:
	luajit tests/runtime.lua

test-suite: test-runtime

build/panel-process-test: tests/panel-process.c src/panel/process.c src/panel/process.h src/panel/exit-wait.c src/panel/exit-wait.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra tests/panel-process.c src/panel/process.c src/panel/exit-wait.c -o $@

build/panel-process-fixture: tests/panel-process-child.c src/panel/ready.h build/panel-ready.o
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/panel-ready.o -o $@

build/menubar-bar build/menubar-status build/style-cache-test: src/panel/ready.h build/panel-ready.o
build/panel-items build/panel-host-test build/panel-fallback-model-test: src/panel/ready.h build/panel-ready.o

build/panel-ready.o: src/panel/ready.c src/panel/ready.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks -c $< -o $@
build/panel-ready-test: tests/panel-ready.c build/panel-ready.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/panel-ready.o -framework CoreFoundation -o $@
.PHONY: test-panel-ready
test-panel-ready: build/panel-ready-test
	./build/panel-ready-test
test-suite: test-panel-ready

build/status-startup.o: src/panel/status-startup.c src/panel/status-startup.h src/panel/status-record.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@
build/status-startup-test: tests/status-startup.c build/status-startup.o build/status-record.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/status-startup.o build/status-record.o -o $@
.PHONY: test-status-startup
test-status-startup: build/status-startup-test
	./build/status-startup-test
test-suite: test-status-startup
build/panel-items build/panel-host-test build/panel-fallback-model-test: src/panel/status-startup.h build/status-startup.o

build/mak4 build/mak4-cli-test build/mak4-lifecycle-test build/mak4-elevation-test build/theme-test build/mak4-icons-test: src/process.h


.PHONY: test-panel-fallback
build/panel-fallback-model-test: tests/panel-fallback-model.mm tests/check.hpp src/panel/panel-host.mm build/panel-preview.o src/panel/preview.h build/dock-items.o src/dock/fade-channel.h build/fade-channel.o $(TASK_APPLET_DEPS) $(MENU_PANEL_DEPS) src/panel/remote-view.h
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc tests/panel-fallback-model.mm build/panel-preview.o build/dock-items.o build/fade-channel.o build/task-applet.o build/menu-panel.o build/reveal-state.o -framework AppKit -framework ApplicationServices -framework QuartzCore -framework UniformTypeIdentifiers $(filter-out -lobjc,$(CACHE_LIBS)) build/status-pixels.o build/status-transport.o $(PANEL_TRAY) build/panel-ready.o -framework IOSurface $(TRAY_APPLET_LIBS) -lbsm build/window-moves.o $(TASK_APPLET_OBJECTS) -o $@
.PHONY: test-panel-fallback-model
test-panel-fallback-model: build/panel-fallback-model-test
	./build/panel-fallback-model-test
test-suite: test-panel-fallback-model

test-panel-fallback: build/panel-installed-test
	./build/panel-installed-test --fallback

# Oxygen Task.qml uses widgets/tasks FrameSvg, independently of the panel frame.
build/tasks-export: src/panel/tasks-export.cpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 $< $$(pkg-config --cflags --libs Qt6Svg Qt6Gui) "-Wl,-rpath,$$(pkg-config --variable=libdir Qt6Gui)" -o $@
assets/tasks/pieces.tsv: build/tasks-export build/theme.stamp | kde-sources
	QT_QPA_PLATFORM=offscreen ./build/tasks-export $(PLASMA_DIR)/widgets/tasks.svg assets/tasks
	QT_QPA_PLATFORM=offscreen ./build/tasks-export --frames $(PLASMA_DIR)/widgets/tasks.svg assets/tasks 16 96

build/task-applet-test: tests/task-applet.mm build/frame-piece.o src/dock/frame-piece.h tests/check.hpp build/dock-items.o src/panel/dock-items.h $(TASK_APPLET_DEPS) build/raster-cache.o build/icon-highlight.o build/launch-environment.o build/popup-anchor.o
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc tests/task-applet.mm build/frame-piece.o build/dock-items.o build/task-applet.o build/raster-cache.o build/launch-environment.o build/popup-anchor.o -framework AppKit -framework ApplicationServices -framework QuartzCore -framework UniformTypeIdentifiers $(filter-out -lobjc,$(CACHE_LIBS)) build/icon-highlight.o $(TASK_APPLET_OBJECTS) -o $@

# Foreground integration: only this signed windowless fixture is opened/terminated.
build/PanelReopen.app/Contents/MacOS/PanelReopen: tests/panel-reopen-fixture.mm
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@
	/usr/bin/plutil -create xml1 build/PanelReopen.app/Contents/Info.plist
	/usr/bin/plutil -insert CFBundleIdentifier -string org.mak4.test.panel-reopen build/PanelReopen.app/Contents/Info.plist
	/usr/bin/plutil -insert CFBundleExecutable -string PanelReopen build/PanelReopen.app/Contents/Info.plist
	/usr/bin/plutil -insert CFBundlePackageType -string APPL build/PanelReopen.app/Contents/Info.plist
	/usr/bin/codesign --force --sign - build/PanelReopen.app
build/panel-reopen-test: tests/panel-reopen.mm
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -framework ApplicationServices -o $@
.PHONY: test-panel-reopen
test-panel-reopen: build/PanelReopen.app/Contents/MacOS/PanelReopen build/panel-reopen-test
	pgrep -fl 'panel-items panel'
	@mkdir -p build/probe/panel-reopen
	./build/panel-reopen-test "$(CURDIR)/build/PanelReopen.app" "$(CURDIR)/build/probe/panel-reopen"

build/panel-session: src/panel/session.c
	@mkdir -p build
	$(CC) -std=c11 -O2 -Wall -Wextra $< -o $@

build/clock-line.o: src/panel/clock-line.c src/panel/clock-line.h src/text-line.h

build/text-line-test: tests/text-line.c src/text-line.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< -framework CoreFoundation -framework CoreGraphics -framework CoreText -o $@
.PHONY: test-text-line
test-text-line: build/text-line-test
	./build/text-line-test
test-suite: test-text-line

build/preview-metrics.o: src/panel/preview-metrics.c src/panel/preview-metrics.h

build/preview-metrics-test: tests/preview-metrics.c build/preview-metrics.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/preview-metrics.o -framework CoreText -framework CoreFoundation -o $@
.PHONY: test-preview-metrics
test-preview-metrics: build/preview-metrics-test
	./build/preview-metrics-test
test-suite: test-preview-metrics

build/clock-line-test: tests/clock-line.c src/panel/clock-line.h build/clock-line.o build/clock-renderer.o build/clock-layout.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/clock-line.o build/clock-renderer.o build/clock-layout.o -framework CoreText -framework CoreGraphics -framework CoreFoundation -o $@
.PHONY: test-clock-line
test-clock-line: build/clock-line-test
	./build/clock-line-test
test-suite: test-clock-line

build/row-geometry.o: src/panel/row-geometry.c src/panel/row-geometry.h

build/row-geometry-test: tests/row-geometry.c build/row-geometry.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/row-geometry.o -o $@
.PHONY: test-row-geometry
test-row-geometry: build/row-geometry-test
	./build/row-geometry-test
test-suite: test-row-geometry

.PHONY: test-panel-row test-panel-preview
test-panel-row: build/panel-row-test
	./build/panel-row-test
test-panel-preview: build/panel-preview-test
	./build/panel-preview-test "$(CURDIR)"

build/panel-row-test: tests/panel-row.mm tests/check.hpp src/panel/clock-renderer.hpp src/panel/row-geometry.h build/clock-line.o build/clock-renderer.o build/clock-layout.o build/row-geometry.o
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc $< build/clock-line.o build/clock-renderer.o build/clock-layout.o build/row-geometry.o build/tray-metrics.o -framework AppKit -framework CoreText -o $@

.PHONY: test-menu-layout
test-menu-layout: build/menubar-bar-test build/menubar-bar.dylib
	./build/menubar-bar-test "$(CURDIR)/build/menubar-bar.dylib"
test-suite: test-menu-layout

build/panel-preview-test: tests/panel-preview.mm tests/check.hpp build/panel-preview.o src/panel/preview.h src/menubar/surface-config.hpp src/menubar/surface.h src/menubar/panel-image.hpp src/menubar/panel-geometry.h build/dock-items.o src/panel/dock-items.h $(TASK_APPLET_DEPS) build/menu-panel.o build/launch-environment.o
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc tests/panel-preview.mm build/panel-preview.o build/dock-items.o build/task-applet.o build/menu-panel.o build/launch-environment.o -framework AppKit -framework ApplicationServices -framework QuartzCore -framework UniformTypeIdentifiers $(filter-out -lobjc,$(CACHE_LIBS)) $(TASK_APPLET_OBJECTS) -o $@

build/status-discovery.o: src/panel/status-discovery.m src/panel/status-discovery.h src/menubar/notification-owner.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc -c $< -o $@

build/top-windows: scripts/top-windows.c build/status-discovery.o build/notification-owner.o build/notification-padding.o
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $^ -framework AppKit -framework ApplicationServices -framework CoreGraphics -framework CoreFoundation -o $@

# Integrated panel, live: host + Global Menu runtime in the dedicated fixture only.
build/panel-installed-test: tests/panel-installed.c
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra $< -framework ApplicationServices -o $@
.PHONY: test-panel-integrated
test-panel-integrated: build/panel-installed-test
	./build/panel-installed-test
build/overview-probe: scripts/overview-probe.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@
build/appkit-selectors: scripts/appkit-selectors.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@
build/objc-address: scripts/objc-address.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@

build/status-owner-census: scripts/status-owner-census.c build/status-contract.o
	@mkdir -p build/probe/status-owner-census
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fblocks -DMAK4_STATUS_CENSUS_MAIN -DMAK4_STATUS_CENSUS_OUTPUT='"$(CURDIR)/build/probe/status-owner-census/own"' $< build/status-contract.o -framework AppKit -lobjc -o $@

build/status-owner-census.dylib: scripts/status-owner-census.c build/status-contract.o
	@mkdir -p build/probe/status-owner-census
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fblocks -dynamiclib -DMAK4_STATUS_CENSUS_OUTPUT='"$(CURDIR)/build/probe/status-owner-census/live"' $< build/status-contract.o -framework AppKit -lobjc -o $@

build/status-window-dispose-probe: scripts/status-window-dispose-probe.c build/status-contract.o build/status-model.o build/status-model-layout.o build/status-model-notify.o
	@mkdir -p build/probe/status-owner-census
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wno-deprecated-declarations $< build/status-contract.o build/status-model.o build/status-model-layout.o build/status-model-notify.o -framework AppKit -lobjc -o $@

build/status-swiftui-dispose-probe: scripts/status-swiftui-dispose-probe.c
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fblocks -DMAK4_SWIFT_STATUS_MAIN -DMAK4_SWIFT_STATUS_OUTPUT='"$(CURDIR)/build/probe/status-model-rebuild/swift.txt"' $< -framework AppKit -lobjc -o $@

build/status-swiftui-dispose-probe.dylib: scripts/status-swiftui-dispose-probe.c $(STATUS_MODELS) build/status-pixels.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fblocks -dynamiclib -DMAK4_SWIFT_STATUS_OUTPUT='"$(CURDIR)/build/probe/status-model-rebuild/swift.txt"' $< $(STATUS_MODELS) build/status-pixels.o -framework AppKit -framework IOSurface -lobjc -lbsm -o $@

.PHONY: probe-status-swiftui-model probe-status-swiftui-state probe-status-swiftui-popup probe-status-swiftui-input probe-status-swiftui-lifecycle probe-status-swiftui-runtime probe-status-swiftui-accessibility probe-status-swiftui-late-accessibility
probe-status-swiftui-runtime probe-status-swiftui-accessibility probe-status-swiftui-late-accessibility: build/menubar-status-test.dylib
probe-status-swiftui-model probe-status-swiftui-state probe-status-swiftui-popup probe-status-swiftui-input probe-status-swiftui-lifecycle probe-status-swiftui-runtime probe-status-swiftui-accessibility probe-status-swiftui-late-accessibility: build/status-swiftui-dispose-probe build/status-swiftui-dispose-probe.dylib
	@mkdir -p build/probe/status-model-rebuild/runtime
	fixture=$$(MAK4_CUSTOM_STATUS_BUILD_ONLY=1 scripts/custom-status-probe); \
	state=$${MAK4_SWIFT_STATUS_STATE-}; \
	popup=$${MAK4_SWIFT_STATUS_POPUP-}; input=$${MAK4_SWIFT_STATUS_INPUT-}; \
	lifecycle=$${MAK4_SWIFT_STATUS_LIFECYCLE-}; \
	runtime=$${MAK4_SWIFT_STATUS_RUNTIME-}; \
	ax=$${MAK4_SWIFT_STATUS_AX-}; \
	case "$@" in \
	probe-status-swiftui-state) state=attached;; \
	probe-status-swiftui-popup) state=attached; popup=1;; \
	probe-status-swiftui-input) state=attached; popup=1; input=1;; \
	probe-status-swiftui-lifecycle) state=attached; popup=1; input=1; lifecycle=1;; \
	probe-status-swiftui-runtime) state=attached; popup=1; input=1; lifecycle=1; runtime="$(CURDIR)/build/menubar-status-test.dylib";; \
	probe-status-swiftui-accessibility) state=attached; popup=1; input=1; lifecycle=1; runtime="$(CURDIR)/build/menubar-status-test.dylib"; ax=1;; \
	probe-status-swiftui-late-accessibility) state=attached; popup=1; input=1; lifecycle=1; runtime="$(CURDIR)/build/menubar-status-test.dylib"; ax=1; export MAK4_SWIFT_STATUS_LATE_AX=1;; \
	esac; \
	MAK4_SWIFT_STATUS_AX="$$ax" MAK4_SWIFT_STATUS_RUNTIME="$$runtime" MAK4_SWIFT_STATUS_STATE="$$state" MAK4_SWIFT_STATUS_POPUP="$$popup" MAK4_SWIFT_STATUS_INPUT="$$input" MAK4_SWIFT_STATUS_LIFECYCLE="$$lifecycle" MAK4_PANEL_CHANNEL=retirement-probe ./build/status-swiftui-dispose-probe "$(CURDIR)/build/status-swiftui-dispose-probe.dylib" "$$fixture" "$(CURDIR)/build/probe/status-model-rebuild/swift-fixture.json"

.PHONY: probe-status-owner-census probe-status-window-dispose
probe-status-owner-census: build/status-owner-census
	./build/status-owner-census

probe-status-window-dispose: build/status-window-dispose-probe
	./build/status-window-dispose-probe > build/probe/status-owner-census/dispose.txt
	cat build/probe/status-owner-census/dispose.txt

.PHONY: probe-status-custom-model
probe-status-custom-model: build/status-window-dispose-probe
	@mkdir -p build/probe/status-model-rebuild
	./build/status-window-dispose-probe --custom-model > build/probe/status-model-rebuild/custom-kvo.txt
	cat build/probe/status-model-rebuild/custom-kvo.txt

.PHONY: probe-status-custom-cycles
probe-status-custom-cycles: build/status-window-dispose-probe
	@mkdir -p build/probe/status-model-rebuild
	MAK4_PANEL_CHANNEL=retirement-probe ./build/status-window-dispose-probe --custom-cycles > build/probe/status-model-rebuild/custom-cycles.txt
	cat build/probe/status-model-rebuild/custom-cycles.txt

build/reveal-probe: scripts/reveal-probe.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@
build/app-windows: scripts/app-windows.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@

build/panel-reveal-live-test: tests/panel-reveal-live.m build/space-reveal.o src/panel/space-reveal.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc $< build/space-reveal.o -framework AppKit -o $@
.PHONY: test-panel-reveal test-panel-fullscreen
test-panel-reveal: build/panel-reveal-live-test
	pgrep -fl 'panel-items panel'
	luajit tests/time-budget.lua 2 test-panel-reveal -- env -u MAK4_PEAK -u MAK4_MENU_CONFIG -u MAK4_MENUBAR_RC -u MAK4_ICONS_RC -u MAK4_NO_RELAUNCH luajit tests/panel-reveal-live.lua
test-panel-fullscreen: test-panel-reveal
build/mc-probe: scripts/mc-probe.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -framework ApplicationServices -o $@
build/window-capture: scripts/window-capture.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@
build/svg-groups: scripts/svg-groups.cpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 $< $$(pkg-config --cflags --libs Qt6Svg Qt6Gui) "-Wl,-rpath,$$(pkg-config --variable=libdir Qt6Gui)" -o $@
build/overview-fade-check: scripts/overview-fade-check.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@
build/objc-ivars: scripts/objc-ivars.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@
build/ax-extras: scripts/ax-extras.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -framework ApplicationServices -o $@
build/ax-press: scripts/ax-press.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -framework ApplicationServices -o $@
build/ax-extra-press: scripts/ax-extra-press.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -framework ApplicationServices -o $@
build/click: scripts/click.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@

build/window-drag.o: src/menubar/window-drag.c src/menubar/window-drag.h src/menubar/code-page.h

.PHONY: probe-window-drag
probe-window-drag: build/window-drag.o
	@mkdir -p build/probe/window-drag
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra scripts/window-drag-probe.c build/window-drag.o -framework CoreFoundation -framework CoreGraphics -o build/probe/window-drag/probe
	build/probe/window-drag/probe

build/server-channel.o: src/menubar/server-channel.c src/menubar/server-channel.h src/inject/calls.h src/inject/unload.h

build/server-unload-test: tests/server-unload.c
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< -framework CoreFoundation -o $@

.PHONY: test-server-unload
test-server-unload: build/server-unload-test build/menubar.dylib
	./build/server-unload-test "$(CURDIR)/build/menubar.dylib"

.PHONY: test-resident-server-unload
test-resident-server-unload: build/server-unload-test build/menubar.dylib
	MAK4_TEST_RESIDENT=1 ./build/server-unload-test "$(CURDIR)/build/menubar.dylib"
test-suite: test-resident-server-unload

build/kawase-probe.o: src/menubar/kawase.c src/menubar/kawase.h src/menubar/filter-chain.h src/inject/calls.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -DMAK4_KAWASE_PROBE -c $< -o $@

build/probe/blur-damage-live: scripts/blur-damage-live.m
	@mkdir -p build/probe
	$(CC) -arch $(ARCH) -fobjc-arc -O2 -Wall -Wextra $< -framework AppKit -framework QuartzCore -o $@

.PHONY: probe-blur-damage
probe-blur-damage: build/probe/blur-damage-live
	pgrep -fl 'panel-items panel'
	build/probe/blur-damage-live

.PHONY: probe-kawase-unload
probe-kawase-unload: build/menubar.dylib build/code-page.o
	@mkdir -p build/probe/kawase-unload
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc -DMAK4_KAWASE_DYNAMIC -Iscripts scripts/kawase-hook-probe.mm build/code-page.o -framework Metal -framework Foundation -framework QuartzCore -framework CoreGraphics -o build/probe/kawase-unload/probe
	build/probe/kawase-unload/probe "$(CURDIR)/build/menubar.dylib"

build/minimize-latency-fixture: scripts/minimize-latency.m
	@mkdir -p build
	$(CC) -arch $(ARCH) -fobjc-arc -O2 -Wall -Wextra $< -framework AppKit -framework QuartzCore -o $@

.PHONY: test-minimize-latency-live
test-minimize-latency-live: build/minimize-latency-fixture build/dock-retirement-client
	luajit scripts/minimize-latency

build/minimize-target.o: src/dock/minimize-target.c src/dock/minimize-target.h src/menubar/code-page.h src/inject/calls.h

build/minimize-targets.o: src/panel/minimize-targets.c src/panel/minimize-targets.h src/dock/minimize-target.h src/objc.h

build/minimize-targets-test: tests/minimize-targets.m build/minimize-targets.o src/panel/minimize-targets.h src/dock/minimize-target.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/minimize-targets.o -framework AppKit -framework ApplicationServices -o $@
.PHONY: test-minimize-targets
test-minimize-targets: build/minimize-targets-test
	./build/minimize-targets-test
test-suite: test-minimize-targets

build/minimize-target-test: tests/minimize-target.c build/minimize-target-probe.o build/code-page.o build/calls.o
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/minimize-target-probe.o build/code-page.o build/calls.o -DMAK4_MINIMIZE_PROBE -framework Foundation -framework CoreGraphics -o $@

.PHONY: test-minimize-target
test-minimize-target: build/minimize-target-test
	./build/minimize-target-test
test-suite: test-minimize-target

build/dock-frame-service-test: tests/dock-frame-service.c build/frame-gate.o build/calls.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fblocks $< build/frame-gate.o build/calls.o -framework Foundation -o $@

.PHONY: test-dock-frame-service
test-dock-frame-service: build/dock-frame-service-test
	./build/dock-frame-service-test

test-suite: test-dock-frame-service

build/minimize-target-probe.o: src/dock/minimize-target.c src/dock/minimize-target.h src/menubar/code-page.h src/inject/calls.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -DMAK4_MINIMIZE_PROBE -c $< -o $@

build/icon-highlight.o: src/panel/icon-highlight.c src/panel/icon-highlight.h

build/tray-art.o: src/panel/icon-highlight.h

build/import-page.o build/calls.o build/dock-lifecycle.o build/frame-gate.o \
    build/filter-chain.o build/status-model.o build/status-order.o \
    build/status-contract.o build/module-icons.o build/menu-notice.o \
    build/status-ax-target.o build/tray-grid.o \
    build/status-record.o build/status-pixels.o build/tray-art.o \
    build/tray-battery.o build/tray-sound.o build/tray-playing.o \
    build/tray-keyboard.o build/tray-applets.o build/battery-icon.o \
    build/popup-place.o build/tray-metrics.o:
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/reveal-state.o build/companion-policy.o build/companion-code.o build/window-drag.o build/server-channel.o \
    build/minimize-target.o build/minimize-targets.o:
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/popup-material.o:
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks -c $< -o $@

build/popup-material-test: tests/popup-material.m build/popup-material.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/popup-material.o -framework AppKit -framework QuartzCore -o $@
.PHONY: test-popup-material
test-popup-material: build/popup-material-test
	./build/popup-material-test
test-suite: test-popup-material

build/source-layout-bridge.o build/composition-cache.o \
    build/fade-sources.o \
    build/tray-accessibility.o build/tray-layout.o build/status-launch.o \
    build/tray-expander.o:
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc -c $< -o $@

# Runtime modules moved from Objective-C to C: Cocoa may throw through them.
OBJC_C := build/space-fronts.o build/status-view.o build/status-slot.o build/status-registration.o build/popup-hold.o build/menu-model.o build/native-titles.o build/native-events.o build/menu-accessibility.o build/menu-view.o build/menu-session.o build/menu-input.o build/popup-menu.o build/hosted-panel.o build/status-views.o build/status-accessibility.o build/surface.o build/spaces.o build/remote.o build/bar.o build/popup-anchor.o build/work-area.o build/applet-hover.o build/menu-control.o build/status-lifecycle.o build/status-entry.o build/icon-owner.o
$(OBJC_C): build/objc-try.o
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fexceptions -fblocks -c $(filter %.c,$^) -o $@.c.o
	ld -r -arch $(ARCH) $@.c.o build/objc-try.o -o $@
	rm -f $@.c.o

build/objc-try.o: src/objc-try.cpp
	@mkdir -p build
	$(CXX) -arch $(ARCH) -O2 -Wall -Wextra -c $< -o $@

build/raster-stretch.o build/task-theme.o build/mask-image.o:
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fvisibility=hidden -c $< -o $@

build/presentation-cache.o build/task-model.o:
	@mkdir -p build
	$(CC) -arch $(ARCH) -fobjc-arc -O2 -Wall -Wextra -fvisibility=hidden -c $< -o $@

build/window-coverage.o build/inject-reclaim.o build/space-state.o \
    build/docking.o build/update-schedule.o \
    build/source-layout-state.o build/retired-keys.o build/menu-sources.o \
    build/control-client.o build/server-settings.o build/clock-line.o \
    build/preview-metrics.o build/row-geometry.o build/icon-highlight.o \
    build/clock-renderer.o build/clock-layout.o build/badge-text.o \
    build/task-geometry.o build/task-badge.o build/panel-appearance.o build/panel-theme.o:
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/menu-query.o build/owner-watch.o build/status-notice.o build/window-moves.o:
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks -c $< -o $@

build/window-query.o build/status-canvas.o:
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/status-transport.o build/status-offer.o:
	@mkdir -p build
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks -c $< -o $@

build/clock-renderer.o: src/panel/clock-renderer.c src/panel/clock-renderer.h src/panel/clock-line.h src/panel/clock-layout.h

build/clock-layout.o: src/panel/clock-layout.c src/panel/clock-layout.h

build/badge-text.o: src/panel/badge-text.c src/panel/badge-text.h

build/badge-text-test: tests/badge-text.c src/panel/badge-text.c src/panel/badge-text.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< -framework CoreFoundation -o $@

.PHONY: test-badge-text
test-badge-text: build/badge-text-test
	./build/badge-text-test
test-suite: test-badge-text

build/task-geometry.o: src/panel/task-geometry.c src/panel/task-geometry.h

build/task-badge.o: src/panel/task-badge.c src/panel/task-badge.h src/panel/task-geometry.h src/text-line.h

build/badge-render-test: tests/badge-render.c src/panel/task-badge.c src/panel/task-badge.h src/panel/task-geometry.h src/text-line.h build/task-geometry.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/task-geometry.o -framework CoreFoundation -framework CoreGraphics -framework CoreText -o $@

.PHONY: test-badge-render
test-badge-render: build/badge-render-test
	./build/badge-render-test
test-suite: test-badge-render

build/panel-appearance.o: src/menubar/panel-appearance.c src/menubar/panel-appearance.h
build/panel-theme.o: src/menubar/panel-theme.c src/menubar/panel-theme.h

build/panel-geometry.o: src/menubar/panel-geometry.c src/menubar/panel-geometry.h src/menubar/panel-appearance.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fvisibility=hidden -c $< -o $@

build/window-moves.o: src/panel/window-moves.c src/panel/window-moves.h

build/window-moves-test: tests/window-moves.c src/panel/window-moves.c src/panel/window-moves.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks $< -framework ApplicationServices -o $@

.PHONY: test-window-moves
test-window-moves: build/window-moves-test
	./build/window-moves-test
test-suite: test-window-moves

build/tray-metrics.o: src/panel/tray-metrics.c src/panel/tray-grid.h

build/reveal-state.o: src/menubar/reveal-state.c src/menubar/reveal-state.h

build/menu-model.o build/status-entry.o build/menu-view.o build/hosted-panel.o build/status-slot.o build/menu-accessibility.o build/status-views.o: src/objc-class.h

build/status-slot.o: src/menubar/status-slot.c src/objc.h src/menubar/status-slot.h

build/status-slot-test: tests/status-slot.m build/status-slot.o build/weak-ivar.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc $< build/status-slot.o build/weak-ivar.o -framework AppKit -o $@
.PHONY: test-status-slot
test-status-slot: build/status-slot-test
	./build/status-slot-test
test-suite: test-status-slot

build/menubar-bar.dylib: build/weak-ivar.o
build/hosted-panel.o: src/menubar/hosted-panel.c src/objc.h src/menubar/hosted-panel.h

build/hosted-panel-test: tests/hosted-panel.m build/hosted-panel.o build/weak-ivar.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc $< build/hosted-panel.o build/weak-ivar.o -framework AppKit -o $@
.PHONY: test-hosted-panel
test-hosted-panel: build/hosted-panel-test
	./build/hosted-panel-test
test-suite: test-hosted-panel
build/hosted-panel.o build/status-slot.o: src/menubar/weak-ivar.h
build/weak-ivar.o: src/menubar/weak-ivar.c src/menubar/weak-ivar.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fvisibility=hidden -c $< -o $@

build/menubar-bar.dylib: build/menu-accessibility.o
build/menu-accessibility.o: src/menubar/menu-accessibility.c src/objc.h src/inject/calls.h src/menubar/menu-accessibility.h src/menubar/weak-ivar.h

build/menu-accessibility-test: tests/menu-accessibility.m build/menu-accessibility.o build/calls.o build/weak-ivar.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc $< build/menu-accessibility.o build/calls.o build/weak-ivar.o -framework AppKit -o $@
.PHONY: test-menu-accessibility
test-menu-accessibility: build/menu-accessibility-test
	./build/menu-accessibility-test
test-suite: test-menu-accessibility

build/popup-menu.o: src/menubar/popup-menu.c src/objc.h src/menubar/popup-menu.h src/menubar/weak-ivar.h

build/popup-menu-test: tests/popup-menu.m build/popup-menu.o build/weak-ivar.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc -fobjc-arc-exceptions $< build/popup-menu.o build/weak-ivar.o -framework AppKit -o $@
.PHONY: test-popup-menu
test-popup-menu: build/popup-menu-test
	./build/popup-menu-test
test-suite: test-popup-menu

build/status-entry.o: src/menubar/status-entry.c src/objc.h src/menubar/status-entry.h src/menubar/status-canvas.h

build/status-lifecycle.o: src/menubar/status-entry.h src/menubar/status-canvas.h

build/status-canvas-test: tests/status-canvas.c build/status-canvas.o build/status-pixels.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/status-canvas.o build/status-pixels.o -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lbsm -o $@
.PHONY: test-status-canvas
test-status-canvas: build/status-canvas-test
	./build/status-canvas-test
test-suite: test-status-canvas

build/status-entry-test: tests/status-entry.m build/status-order-key.o build/status-entry.o build/status-canvas.o build/status-pixels.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc -fobjc-arc-exceptions $< build/status-order-key.o build/status-entry.o build/status-canvas.o build/status-pixels.o -framework AppKit -framework IOSurface -lbsm -o $@
.PHONY: test-status-entry
test-status-entry: build/status-entry-test
	./build/status-entry-test
test-suite: test-status-entry

build/menubar-bar.dylib: build/menu-model.o
build/menu-model.o: src/menubar/menu-model.c src/objc.h src/menubar/menu-model.h

build/menu-model-test: tests/menu-model.m build/menu-model.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc -fobjc-arc-exceptions $< build/menu-model.o -framework AppKit -framework CoreText -o $@
.PHONY: test-menu-model
test-menu-model: build/menu-model-test
	./build/menu-model-test
test-suite: test-menu-model

build/menubar-bar.dylib: build/menu-view.o
build/menu-view.o: src/menubar/menu-view.c src/objc.h src/menubar/menu-view.h src/menubar/menu-model.h src/menubar/menu-accessibility.h

build/menu-view-test: tests/menu-view.m build/menu-view.o build/menu-model.o build/menu-accessibility.o build/calls.o build/weak-ivar.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc -fobjc-arc-exceptions $< build/menu-view.o build/menu-model.o build/menu-accessibility.o build/calls.o build/weak-ivar.o -framework AppKit -framework CoreText -o $@
.PHONY: test-menu-view
test-menu-view: build/menu-view-test
	./build/menu-view-test
test-suite: test-menu-view

build/menubar-bar.dylib: build/popup-hold.o
build/popup-hold.o: src/menubar/popup-hold.c src/objc.h src/menubar/popup-hold.h

build/popup-hold-test: tests/popup-hold.m build/popup-hold.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc -fobjc-arc-exceptions $< build/popup-hold.o -framework AppKit -o $@
.PHONY: test-popup-hold
test-popup-hold: build/popup-hold-test
	./build/popup-hold-test
test-suite: test-popup-hold

build/menubar-bar.dylib: build/menu-session.o
build/menu-session.o: src/menubar/menu-session.c src/objc.h src/menubar/menu-session.h src/menubar/menu-view.h src/menubar/menu-model.h src/menubar/popup-hold.h

build/menu-session-test: tests/menu-session.m build/menu-session.o build/menu-input.o build/menu-sources.o build/native-events.o build/popup-menu.o build/menu-view.o build/menu-model.o build/menu-accessibility.o build/calls.o build/weak-ivar.o build/popup-hold.o
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc -fobjc-arc-exceptions $< build/menu-session.o build/menu-input.o build/menu-sources.o build/native-events.o build/popup-menu.o build/menu-view.o build/menu-model.o build/menu-accessibility.o build/calls.o build/weak-ivar.o build/popup-hold.o -framework AppKit -framework CoreText -o $@
.PHONY: test-menu-session
test-menu-session: build/menu-session-test
	./build/menu-session-test
test-suite: test-menu-session

build/native-events.o: src/menubar/native-events.c src/objc.h src/menubar/native-events.h

build/menubar-bar.dylib: build/menu-input.o
build/menu-input.o: src/menubar/menu-input.c src/objc.h src/menubar/menu-sources.h src/menubar/menu-input.h src/menubar/menu-session.h src/menubar/menu-model.h src/menubar/menu-view.h src/menubar/native-events.h src/menubar/popup-menu.h src/menubar/panel-geometry.h

build/command-reply.o: src/menubar/command-reply.c src/menubar/command-reply.h src/objc.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/command-reply-test: tests/command-reply.m build/command-reply.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc $< build/command-reply.o -framework Foundation -o $@

.PHONY: test-command-reply
test-command-reply: build/command-reply-test
	./build/command-reply-test
test-suite: test-command-reply

build/menubar-bar.dylib build/menubar-status.dylib build/menubar-status-test.dylib: build/command-reply.o src/menubar/command-reply.h

build/space-reveal.o: src/panel/space-reveal.c src/panel/space-reveal.h src/menubar/skylight-build.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/space-reveal-test: tests/space-reveal.c src/panel/space-reveal.c src/panel/space-reveal.h src/menubar/skylight-build.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< -o $@
.PHONY: test-space-reveal
test-space-reveal: build/space-reveal-test
	./build/space-reveal-test
test-suite: test-space-reveal

# Own-process registration, with the installed panel's discovery left alone.
build/status-notice-live-test: tests/status-notice-live.m build/status-notice.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc -fblocks $< build/status-notice.o -framework AppKit -o $@
.PHONY: test-status-notice-live
test-status-notice-live: build/status-notice-live-test
	MAK4_PANEL_CHANNEL=notice-fixture ./build/status-notice-live-test

build/native-titles.o: src/menubar/native-titles.c src/objc.h src/menubar/native-titles.h src/menubar/appkit-method.h

build/appkit-method.o: src/menubar/appkit-method.c src/menubar/appkit-method.h src/menubar/image-uuid.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

probe-dock-menu probe-status-lifecycle probe-status-window: build/appkit-method.o build/image-uuid.o

build/reveal-notice.o: src/menubar/reveal-notice.c src/menubar/reveal-notice.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/reveal-notice-test: tests/reveal-notice.c src/menubar/reveal-notice.c src/menubar/reveal-notice.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< -o $@
.PHONY: test-reveal-notice
test-reveal-notice: build/reveal-notice-test
	./build/reveal-notice-test
test-suite: test-reveal-notice
build/menubar.dylib: src/menubar/reveal-notice.h

build/companion-trace.o: src/menubar/companion-trace.c src/menubar/companion-trace.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/companion-trace-test: tests/companion-trace.c build/companion-trace.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/companion-trace.o -o $@
.PHONY: test-companion-trace
test-companion-trace: build/companion-trace-test
	./build/companion-trace-test
test-suite: test-companion-trace
build/menubar.dylib: src/menubar/companion-trace.h

build/companions.o: src/menubar/companions.c src/menubar/companions.h src/menubar/companion-trace.h src/menubar/reveal-state.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks -c $< -o $@
build/menubar.dylib: src/menubar/companions.h

build/menu-visibility.o: src/menubar/menu-visibility.c src/menubar/menu-visibility.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@
build/menubar.dylib: src/menubar/menu-visibility.h

build/menu-status.o: src/menubar/menu-status.c src/menubar/menu-status.h src/menubar/menu-context.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks -c $< -o $@
build/menubar.dylib: src/menubar/menu-status.h

build/menu-context.o: src/menubar/menu-context.c src/menubar/menu-context.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks -c $< -o $@
build/menubar.dylib: src/menubar/menu-context.h
build/menu-context-test: tests/menu-context.c build/menu-context.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fblocks $< build/menu-context.o -o $@
.PHONY: test-menu-context
test-menu-context: build/menu-context-test
	./build/menu-context-test
test-suite: test-menu-context

build/code-page.o: src/menubar/code-page.c src/menubar/code-page.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@
build/menubar.dylib: src/menubar/code-page.h
build/code-page-test: tests/code-page.c build/code-page.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/code-page.o -o $@
.PHONY: test-code-page
test-code-page: build/code-page-test
	./build/code-page-test
test-suite: test-code-page

build/menu-output.o: src/menubar/menu-output.c src/menubar/menu-output.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks -c $< -o $@
build/menubar.dylib: src/menubar/menu-output.h
build/menu-output-test: tests/menu-output.c build/menu-output.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks $< build/menu-output.o -o $@
.PHONY: test-menu-output
test-menu-output: build/menu-output-test
	./build/menu-output-test
test-suite: test-menu-output

build/image-uuid.o: src/menubar/image-uuid.c src/menubar/image-uuid.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@
build/menubar.dylib: src/menubar/image-uuid.h
build/image-uuid-test: tests/image-uuid.c build/image-uuid.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/image-uuid.o -o $@
.PHONY: test-image-uuid
test-image-uuid: build/image-uuid-test
	./build/image-uuid-test
test-suite: test-image-uuid

build/menu-status-test: tests/menu-status.c build/menu-status.o build/menu-context.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/menu-status.o build/menu-context.o -o $@
.PHONY: test-menu-status
test-menu-status: build/menu-status-test
	./build/menu-status-test
test-suite: test-menu-status

build/menu-visibility-test: tests/menu-visibility.c build/menu-visibility.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/menu-visibility.o -o $@
.PHONY: test-menu-visibility
test-menu-visibility: build/menu-visibility-test
	./build/menu-visibility-test
test-suite: test-menu-visibility

build/companions-test: tests/companions.c build/companions.o build/companion-trace.o build/reveal-state.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks $< build/companions.o build/companion-trace.o build/reveal-state.o -framework CoreGraphics -o $@
.PHONY: test-companions
test-companions: build/companions-test build/companion-code-test
	./build/companions-test
	./build/companion-code-test
build/companion-code-test: tests/companion-code.c build/companion-code.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/companion-code.o -o $@
test-suite: test-companions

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
build/reveal-recipient-probe: scripts/reveal-recipient-probe.c
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks $< -framework CoreGraphics -framework CoreFoundation -o $@

test-panel-new-space: build/panel-reveal-live-test build/reveal-recipient-probe
	pgrep -fl 'panel-items panel'
	./build/reveal-recipient-probe env -u MAK4_PEAK -u MAK4_MENU_CONFIG -u MAK4_MENUBAR_RC -u MAK4_ICONS_RC -u MAK4_NO_RELAUNCH luajit tests/panel-reveal-live.lua 3 --new-space

build/status-order-key.o: src/menubar/status-order-key.c src/menubar/status-order-key.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@
build/status-entry.o build/status-lifecycle.o: src/menubar/status-order-key.h

build/status-order-runtime-test: tests/status-order-runtime.m build/tray-layout.o build/tray-grid.o build/tray-metrics.o build/status-order.o build/status-pixels.o
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fobjc-arc $< build/tray-layout.o build/tray-grid.o build/tray-metrics.o build/status-order.o build/status-pixels.o -framework AppKit -framework IOSurface -lbsm -o $@
.PHONY: test-status-order-runtime
test-status-order-runtime: build/status-order-runtime-test build/menubar-status.dylib
	MAK4_PANEL_CHANNEL=order-fixture ./build/status-order-runtime-test "$(CURDIR)/build/menubar-status.dylib"
test-status-order-window-events: build/status-order-runtime-test build/menubar-status.dylib build/window-events-live-test build/window-events-test
	+luajit tests/time-budget.lua 2 "test-status-order-runtime test-window-events" -- $(MAKE) test-status-order-runtime test-window-events AUTO_INSTALL=0
test-suite: test-status-order-window-events

build/panel-theme-test: tests/panel-theme.c build/panel-theme.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/panel-theme.o -o $@
.PHONY: test-panel-theme
test-panel-theme: build/panel-theme-test
	./build/panel-theme-test
test-suite: test-panel-theme

.PHONY: test-icon-lookup
test-icon-lookup: build/icon-lookup
	luajit tests/icon-lookup.lua build/icon-lookup
test-suite: test-icon-lookup

build/probe-surface-inuse: scripts/probe-surface-inuse.c build/status-pixels.o
	$(CC) -arch $(ARCH) -O2 -Isrc/menubar $< build/status-pixels.o -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lbsm -o $@
.PHONY: probe-surface-inuse
probe-surface-inuse: build/probe-surface-inuse
	@mkdir -p build/probe
	./build/probe-surface-inuse > build/probe/surface-inuse.txt

# Runtime objects converted to C. dyld never unloads an image with Objective-C
# metadata, so these must stay free of it (optimization: per-app stale images).
OBJC_FREE := build/notification-padding.o build/image-uuid.o build/menu-output.o build/code-page.o build/command-reply.o build/popup-content.o build/popup-material.o \
    build/status-order-key.o build/status-model.o build/status-contract.o \
    build/status-order.o build/status-ax-target.o build/status-pixels.o \
    build/status-canvas.o build/status-transport.o build/status-offer.o \
    build/menu-sources.o build/control-client.o build/reveal-state.o \
    build/tray-metrics.o build/tray-grid.o build/popup-place.o \
    build/menu-status.o build/menu-status-code.o build/menu-context.o build/menu-visibility.o build/companions.o build/companion-trace.o build/reveal-notice.o build/kawase.o \
    build/filter-chain.o build/calls.o build/window-drag.o \
    build/server-channel.o build/companion-policy.o build/companion-code.o $(SERVER_PATCH_OBJECTS) build/server-runtime.o build/import-page.o build/exit-wait.o \
    build/dock-lifecycle.o build/dock-background.o build/background-layers.o build/frame-gate.o build/minimize-target.o \
    build/minimize-targets.o build/mask-image.o $(OBJC_C) build/objc-try.o build/status.o build/status-test.o
.PHONY: test-objc-free
test-objc-free: $(OBJC_FREE)
	luajit tests/objc-free.lua $(OBJC_FREE)
test-suite: test-objc-free

build/windowserver-replace-test: tests/windowserver-replace.c src/windowserver.c src/util.c src/util.h
	@mkdir -p build
	$(CC) -std=c99 -O2 -Wall -Wextra -Wno-deprecated-declarations $< src/util.c -o $@
.PHONY: test-windowserver-replace
test-windowserver-replace: build/windowserver-replace-test
	./build/windowserver-replace-test
test-suite: test-windowserver-replace

.PHONY: test-time-budget test-performance test-performance-live test-status-order-window-events
test-time-budget:
	luajit tests/time-budget-check.lua
test-suite: test-time-budget

test-performance: production build/runtime-unload-test build/server-unload-test build/folder-watch-test build/preview-test build/status-launch-test build/panel-process-fixture build/panel-preview-test build/status-order-runtime-test build/window-events-live-test build/window-events-test
	luajit tests/test-budgets.lua own

test-performance-live: production build/panel-reveal-live-test $(LIVE_FIXTURES)
	pgrep -fl 'panel-items panel'
	luajit tests/test-budgets.lua live

build/wifi-level.o: src/menubar/wifi-level.c src/menubar/wifi-level.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/wifi-level-test: tests/wifi-level.c build/wifi-level.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/wifi-level.o -o $@

.PHONY: test-wifi-level
test-wifi-level: build/wifi-level-test
	./build/wifi-level-test
test-suite: test-wifi-level

build/status-input.o: src/menubar/status-input.c src/menubar/status-input.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@
build/status-input-test: tests/status-input.c build/status-input.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/status-input.o -o $@
.PHONY: test-status-input
test-status-input: build/status-input-test
	./build/status-input-test
test-suite: test-status-input

build/status-activation.o: src/menubar/status-activation.c src/menubar/status-activation.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/status-activation-test: tests/status-activation.c build/status-activation.o src/menubar/status-activation.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/status-activation.o -framework Foundation -o $@
.PHONY: test-status-activation
test-status-activation: build/status-activation-test
	./build/status-activation-test
test-suite: test-status-activation

build/status-bitmap-test: tests/status-bitmap.m build/status-view.o build/status-canvas.o build/status-pixels.o build/status-scene.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $^ -framework AppKit -framework QuartzCore -framework IOSurface -lbsm -o $@
.PHONY: test-status-bitmap
test-status-bitmap: build/status-bitmap-test
	./build/status-bitmap-test
test-suite: test-status-bitmap

build/status-navigation.o: src/menubar/status-navigation.c src/menubar/status-navigation.h src/menubar/status-accessibility.h src/objc.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fblocks -c $< -o $@

build/status-navigation-test: tests/status-navigation.m build/status-navigation.o build/status-accessibility.o build/status-ax-target.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc -fblocks $< build/status-navigation.o build/status-accessibility.o build/status-ax-target.o -framework AppKit -o $@
.PHONY: test-status-navigation
test-status-navigation: build/status-navigation-test
	./build/status-navigation-test
test-suite: test-status-navigation

build/wifi-channel.o: src/menubar/wifi-channel.c src/menubar/wifi-channel.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@
build/menubar-icons.dylib build/menubar-icon-host-test build/menubar-wifi-native-test: build/wifi-channel.o src/menubar/wifi-channel.h

.PHONY: probe-status-swiftui-appearance
probe-status-swiftui-appearance: probe-status-swiftui-extended
	MAK4_PANEL_CHANNEL=swiftui-appearance ./build/probe/swiftui-extended/probe "$(CURDIR)/build/menubar-status-test.dylib" "$(CURDIR)/build/status-ax-request" --appearance

build/native-dock-geometry.o: src/dock/native-geometry.c src/dock/native-geometry.h src/menubar/skylight-build.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/native-dock-spaces.o: src/dock/native-spaces.c src/dock/native-spaces.h src/menubar/skylight-build.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/spring-preferences.o: src/dock/spring-preferences.c src/dock/spring-preferences.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/label-protocol.o: src/dock/label-protocol.c src/dock/label-protocol.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/label-protocol-test: tests/label-protocol.c build/label-protocol.o src/dock/label-protocol.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/label-protocol.o -framework CoreFoundation -o $@
.PHONY: test-label-protocol
test-label-protocol: build/label-protocol-test
	./build/label-protocol-test
test-suite: test-label-protocol

build/preference-protocol.o: src/dock/preference-protocol.c src/dock/preference-protocol.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/preference-protocol-test: tests/preference-protocol.c build/preference-protocol.o src/dock/preference-protocol.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/preference-protocol.o -o $@
.PHONY: test-preference-protocol
test-preference-protocol: build/preference-protocol-test
	./build/preference-protocol-test
test-suite: test-preference-protocol

build/registration-protocol.o: src/dock/registration-protocol.c src/dock/registration-protocol.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/app-menu.o: src/dock/app-menu.c src/dock/app-menu.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/fade-channel.o: src/dock/fade-channel.c src/dock/fade-channel.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/menubar-fade.o: src/dock/menubar-fade.c src/dock/menubar-fade.h src/dock/fade-channel.h src/dock/import-page.h src/inject/calls.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/folder-watch.o: src/finder/watch.c src/finder/watch.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/panel-blur.o: src/menubar/panel-blur.c src/menubar/panel-blur.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/space-topology-test: tests/space-topology.m build/spaces.o build/space-state.o build/space-reveal.o build/docking.o src/menubar/spaces.h src/panel/space-state.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc $< build/spaces.o build/space-state.o build/space-reveal.o build/docking.o -framework AppKit -framework ColorSync -o $@
.PHONY: test-space-topology
test-space-topology: build/space-topology-test
	./build/space-topology-test
test-suite: test-space-topology

build/probe/source-gate-probe: scripts/menu-source-gate-probe.c build/code-page.o src/menubar/code-page.h src/menubar/skylight-build.h
	@mkdir -p build/probe
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/code-page.o -framework CoreFoundation -framework CoreGraphics -o $@
.PHONY: probe-menu-source-gate
probe-menu-source-gate: build/probe/source-gate-probe
	./build/probe/source-gate-probe

build/registration-protocol-test: tests/registration-protocol.c build/registration-protocol.o src/dock/registration-protocol.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/registration-protocol.o -o $@
.PHONY: test-registration-protocol
test-registration-protocol: build/registration-protocol-test
	./build/registration-protocol-test
test-suite: test-registration-protocol

build/icon-bitmap.o: src/icon-bitmap.c src/icon-bitmap.h
	@mkdir -p build
	$(CC) -arch arm64 -arch arm64e -std=c99 -O2 -Wall -Wextra -c $< -o $@
build/folder-factory.o: src/finder/factory.c src/finder/factory.h src/objc.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/appicon-core build/foldericon-core build/backup-test build/preview-test build/preview-capture-test build/finder-preview.dylib build/folder-workers-test: build/icon-bitmap.o src/icon-bitmap.h
build/finder-preview.dylib build/folder-workers-test: build/folder-factory.o src/finder/factory.h

build/icon-bitmap-test: tests/icon-bitmap.c build/icon-bitmap.o src/icon-bitmap.h
	$(CC) -std=c99 -O2 -Wall -Wextra $< build/icon-bitmap.o -o $@
test-icon-bitmap: build/icon-bitmap-test
	./build/icon-bitmap-test
test-suite: test-icon-bitmap

build/finder-contract-probe: scripts/finder-contract-probe.c src/objc.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< -framework CoreFoundation -framework CoreGraphics -lobjc -o $@

build/finder-contract-test: tests/finder-contract.c build/folder-factory.o build/icon-bitmap.o src/finder/factory.h src/icon-bitmap.h src/objc.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/folder-factory.o build/icon-bitmap.o -framework CoreFoundation -framework CoreGraphics -lobjc -o $@
test-finder-contract: build/finder-contract-test
	./build/finder-contract-test
test-suite: test-finder-contract

build/finder-factory-probe.dylib: scripts/finder-factory-probe.c
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -dynamiclib $< -lobjc -o $@
	codesign --force --sign - $@
.PHONY: test-finder-contract test-icon-bitmap

build/overview-wallpaper.dylib: src/overview/overview-wallpaper.c build/menubar-fade.o build/fade-channel.o build/import-page.o build/code-page.o build/calls.o src/dock/menubar-fade.h src/inject/unload.h src/objc.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -dynamiclib -fno-vectorize -Wl,-S $< build/menubar-fade.o build/fade-channel.o build/import-page.o build/code-page.o build/calls.o -framework QuartzCore -framework Foundation -framework CoreGraphics -framework CoreFoundation -lobjc -o $@

build/overview-wallpaper-test: tests/overview-wallpaper.c src/overview/overview-wallpaper.c src/dock/menubar-fade.h build/menubar-fade.o build/fade-channel.o build/import-page.o build/code-page.o src/inject/unload.h src/objc.h build/calls.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/menubar-fade.o build/fade-channel.o build/import-page.o build/code-page.o build/calls.o -framework QuartzCore -framework Foundation -framework CoreGraphics -framework CoreFoundation -lobjc -o $@

build/menubar-fade-test: tests/menubar-fade.c src/dock/menubar-fade.c src/dock/menubar-fade.h src/dock/fade-channel.c src/dock/fade-channel.h src/dock/import-page.h build/import-page.o build/code-page.o build/calls.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/import-page.o build/code-page.o build/calls.o -framework CoreGraphics -framework CoreFoundation -o $@

build/menubar-fade-import-test: tests/menubar-fade-import.c src/dock/menubar-fade.c src/dock/menubar-fade.h src/dock/fade-channel.c src/dock/fade-channel.h src/dock/import-page.h build/import-page.o build/code-page.o build/calls.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement $< build/import-page.o build/code-page.o build/calls.o -framework CoreGraphics -framework CoreFoundation -F/System/Library/PrivateFrameworks -framework SkyLight -o $@

.PHONY: test-overview-wallpaper test-menubar-fade
test-overview-wallpaper: build/overview-wallpaper-test
	./build/overview-wallpaper-test
test-menubar-fade: build/menubar-fade-test build/menubar-fade-import-test
	./build/menubar-fade-test
	./build/menubar-fade-import-test
test-suite: test-overview-wallpaper test-menubar-fade

build/folder-image.o: src/finder/image.c src/finder/image.h src/finder/artwork.h src/objc.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/buttons-restore-old-sdk-probe: scripts/buttons-restore-probe.m
	clang -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -fobjc-arc -Wl,-platform_version,macos,11.0,15.5 $< -framework AppKit -framework QuartzCore -o $@

.PHONY: test-buttons-renderers
test-buttons-renderers: build/buttons-restore-probe build/buttons-restore-old-sdk-probe build/window-buttons.dylib
	./build/buttons-restore-probe "$(CURDIR)/build/window-buttons.dylib" "$(CURDIR)/assets/buttons"
	./build/buttons-restore-old-sdk-probe "$(CURDIR)/build/window-buttons.dylib" "$(CURDIR)/assets/buttons"

build/folder-image-test: tests/folder-image.c build/folder-image.o build/folder-artwork.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/folder-image.o build/folder-artwork.o -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -o $@
test-folder-image: build/folder-image-test
	./build/folder-image-test
test-suite: test-folder-image

build/notification-owner.o: src/menubar/notification-owner.c src/menubar/notification-owner.h src/menubar/notification-padding.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@
build/notification-owner-test: tests/notification-owner.c build/notification-owner.o build/notification-padding.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/notification-owner.o build/notification-padding.o -framework CoreFoundation -o $@
test-notification-owner: build/notification-owner-test
	./build/notification-owner-test /System/Library/CoreServices/NotificationCenter.app/Contents/MacOS/NotificationCenter
test-suite: test-notification-owner

build/buttons-provider-probe: scripts/buttons-provider-probe.c
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< -framework CoreFoundation -lobjc -o $@
build/finder-image-probe: scripts/finder-image-probe.c
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< -framework CoreFoundation -framework CoreGraphics -framework Foundation -framework ImageIO -lobjc -o $@
build/overview-context-probe.dylib: scripts/overview-context-probe.c
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -dynamiclib $< -framework CoreFoundation -framework QuartzCore -lobjc -o $@
	codesign --force --sign - $@
build/overview-context-probe-test: tests/overview-context-probe.c scripts/overview-context-probe.c
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< -framework CoreFoundation -framework QuartzCore -lobjc -o $@

build/status-tracking-input-test: tests/status-tracking-input.c build/status-transport.o build/status-pixels.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks $< build/status-transport.o build/status-pixels.o -framework IOSurface -framework CoreGraphics -framework CoreFoundation -lbsm -o $@
test-status-tracking-input: build/status-tracking-input-test
	./build/status-tracking-input-test
test-suite: test-status-tracking-input

build/dock-allocation-test: tests/dock-allocation.c src/dock/lifecycle.c build/import-page.o build/code-page.o build/calls.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/import-page.o build/code-page.o build/calls.o -framework CoreFoundation -framework CoreGraphics -lobjc -o $@
test-dock-allocation: build/dock-allocation-test
	./build/dock-allocation-test
test-suite: test-dock-allocation

build/panel-material-provider-probe: scripts/panel-material-provider-probe.c src/objc.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< -framework AppKit -framework QuartzCore -lobjc -o $@

build/backdrop-properties-probe: scripts/backdrop-properties-probe.c src/objc.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< -framework AppKit -framework QuartzCore -lobjc -o $@
build/panel-material-capture-probe: scripts/panel-material-capture-probe.c scripts/panel-material-provider-probe.c src/objc.h build/panel-material.o build/panel-blur.o build/image-uuid.o
	$(CC) -arch $(ARCH) -mmacosx-version-min=14.0 -std=c99 -O2 -Wall -Wextra -Wno-deprecated-declarations $< build/panel-material.o build/panel-blur.o build/image-uuid.o -framework AppKit -framework QuartzCore -framework ApplicationServices -lobjc -o $@

build/panel-material.o: src/menubar/panel-material.c src/menubar/panel-material.h src/menubar/panel-blur.h src/menubar/image-uuid.h src/objc.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -c $< -o $@

build/panel-material-test: tests/panel-material.c build/panel-material.o build/panel-blur.o build/image-uuid.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/panel-material.o build/panel-blur.o build/image-uuid.o -framework AppKit -framework QuartzCore -lobjc -o $@
test-panel-material: build/panel-material-test
	./build/panel-material-test
test-suite: test-panel-material

build/handoff-protocol.o: src/dock/handoff-protocol.c src/dock/handoff-protocol.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -c $< -o $@

build/server-handoff.o: src/dock/server-handoff.c src/dock/server-handoff.h src/dock/handoff-protocol.h
	@mkdir -p build
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra -Wdeclaration-after-statement -fblocks -c $< -o $@

build/handoff-protocol-test: tests/handoff-protocol.c build/handoff-protocol.o src/dock/handoff-protocol.h
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/handoff-protocol.o -o $@
.PHONY: test-handoff-protocol
test-handoff-protocol: build/handoff-protocol-test
	./build/handoff-protocol-test
test-suite: test-handoff-protocol

build/dock-source-probe: scripts/dock-source-probe.c build/handoff-protocol.o
	$(CC) -arch $(ARCH) -std=c99 -O2 -Wall -Wextra $< build/handoff-protocol.o -framework ApplicationServices -framework CoreFoundation -o $@
.PHONY: probe-dock-source
probe-dock-source: build/dock-source-probe
	@mkdir -p build/probe
	./build/dock-source-probe
