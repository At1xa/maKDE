# One build tree for every mak4 component. Outputs go to build/.
CXX := clang++
CXXFLAGS := -std=c++17 -O2 -Wall -Wextra
# Injected dylibs must be arm64e (boot-args -arm64e_preview_abi).
ARCH := $(shell uname -m | sed 's/^arm64$$/arm64e/')
DYLIB := -arch $(ARCH) -std=c++17 -g -O2 -Wall -Wextra -dynamiclib
CACHE_LIBS := -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -lz

CORES := build/appicon-core build/foldericon-core build/folderpreview-core build/dock-call build/mak4-inject build/window-buttons
DYLIBS := build/dock-tile.dylib build/dock-background.dylib build/menubar.dylib build/menubar-icons.dylib build/finder-preview.dylib build/window-buttons.dylib

.PHONY: all cores dylibs test clean
all: cores dylibs
cores: $(CORES)
dylibs: $(DYLIBS)

# --- icon-cache cores (client binaries, admin writes happen at run time) ---
build/folderpreview-core: LDLIBS += -framework QuickLook -framework CoreServices
build/%-core: src/%.cpp src/iconcache.hpp src/fit.hpp src/preview.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< $(CACHE_LIBS) $(LDLIBS) -o $@

# --- injected dylibs (native loads; LLDB for Finder launch-time loading) ---
build/dock-tile.dylib: src/dock/tile.cpp src/dock/image.hpp src/dock/port.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) $(DYLIB) $< $(CACHE_LIBS) -o $@

build/dock-background.dylib: src/dock/background.cpp src/dock/frame.hpp src/dock/port.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) $(DYLIB) $< $(CACHE_LIBS) -o $@

build/finder-preview.dylib: src/finder/preview.cpp src/preview.hpp src/dock/port.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) $(DYLIB) $< $(CACHE_LIBS) -framework QuickLook -framework CoreServices -o $@

build/window-buttons.dylib: src/buttons/runtime.cpp src/dock/port.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) $(DYLIB) $< $(CACHE_LIBS) -o $@

build/menubar.dylib: src/menubar/runtime.cpp src/dock/frame.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) $(DYLIB) $< $(CACHE_LIBS) -framework IOSurface -o $@

# Oxygen status icons, loaded into ControlCenter and TextInputMenuAgent.
build/menubar-icons.dylib: src/menubar/icons.cpp src/dock/port.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) $(DYLIB) $< $(CACHE_LIBS) -framework CoreAudio -framework CoreText -framework IOKit -framework Carbon -o $@

# Talks to the Dock runtimes once they are loaded (no lldb).
build/dock-call: src/dock/call.cpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< -framework CoreFoundation -o $@

# --- asset regeneration (needs Qt6Svg; writes assets/oxygen-panel) ---
build/panel-export: src/dock/export.cpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 $< $$(pkg-config --cflags --libs Qt6Svg Qt6Gui) -Wl,-rpath,/opt/homebrew/lib -o $@
.PHONY: panel-assets
panel-assets: build/panel-export
	./build/panel-export oxygen/desktoptheme/oxygen/widgets/panel-background.svg assets/oxygen-panel

# --- menu bar status icons (needs rsvg-convert; writes assets/oxygen-tray) ---
.PHONY: tray-assets
tray-assets:
	bash assets/build-tray.sh

# Pulls both KDE checkouts (oxygen = the Plasma theme and look-and-feel, oxygen-icons
# = the icon theme it uses) and regenerates what mak4 draws from them. The Qt-based
# exports run when Qt6 is installed.
.PHONY: update-oxygen
update-oxygen:
	git -C oxygen pull --ff-only
	git -C oxygen-icons pull --ff-only
	bash assets/build-tray.sh
	@if pkg-config --exists Qt6Svg Qt6Gui 2>/dev/null; then $(MAKE) panel-assets button-assets; \
	else echo 'Qt6 not found: panel and button assets not regenerated (make panel-assets button-assets).'; fi

# --- Oxygen window buttons (needs Qt6Gui; writes assets/oxygen-buttons) ---
build/buttons-export: src/buttons/export.cpp src/buttons/kde/kcolorutils.cpp src/buttons/kde/kcolorspaces.cpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Isrc/buttons/kde src/buttons/export.cpp src/buttons/kde/kcolorutils.cpp src/buttons/kde/kcolorspaces.cpp $$(pkg-config --cflags --libs Qt6Gui) -Wl,-rpath,/opt/homebrew/lib -o $@
.PHONY: button-assets
button-assets: build/buttons-export
	QT_QPA_PLATFORM=offscreen ./build/buttons-export assets/oxygen-buttons

# --- tests (no privileged writes) ---
build/sizing-test: tests/sizing.cpp src/appicon.cpp src/iconcache.hpp src/fit.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< $(CACHE_LIBS) -o $@

build/dock-frame-test: tests/dock-frame.cpp src/dock/frame.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< $(CACHE_LIBS) -o $@

test: all build/sizing-test build/dock-frame-test build/backup-test build/preview-test
	./build/backup-test
	./build/sizing-test
	./build/dock-frame-test
	./build/preview-test
	/bin/bash tests/runtime-state.sh
	bash tests/smoke.sh
	bash tests/foldericon-smoke.sh
	bash tests/folderpreview-smoke.sh
	@for script in mak4 src/inject.sh src/menubar/inject.sh src/buttons/service.sh; do bash -n "$$script" || exit; done

clean:
	rm -rf build

# arm64e enables Apple's authenticated thread-state setters and pthread pointers.
build/mak4-inject: src/inject/main.cpp src/inject/bootstrap.S src/inject/api.hpp src/inject/entitlements.plist
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) src/inject/main.cpp src/inject/bootstrap.S -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

.PHONY: test-inject
test-inject: build/mak4-inject
	bash tests/inject-smoke.sh

build/window-buttons: src/buttons/controller.mm src/inject/main.cpp src/inject/bootstrap.S src/inject/api.hpp src/inject/entitlements.plist
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc -DMAK4_INJECT_LIBRARY src/buttons/controller.mm src/inject/main.cpp src/inject/bootstrap.S -framework AppKit -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

.PHONY: benchmark-buttons
benchmark-buttons: build/window-buttons build/window-buttons.dylib
	python3 tests/buttons-benchmark.py

build/preview-benchmark: tests/preview-benchmark.cpp src/preview.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< $(CACHE_LIBS) -framework QuickLook -framework CoreServices -o $@

.PHONY: benchmark-previews
benchmark-previews: build/preview-benchmark
	python3 tests/preview-benchmark.py


build/backup-test: tests/backup.cpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< $(CACHE_LIBS) -o $@

build/preview-test: tests/preview.cpp src/preview.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< $(CACHE_LIBS) -framework QuickLook -framework CoreServices -o $@
