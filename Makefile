# One build tree for every mak4 component. Outputs go to build/.
CXX := clang++
CXXFLAGS := -std=c++17 -O2 -Wall -Wextra
# Injected dylibs must be arm64e (boot-args -arm64e_preview_abi).
ARCH := $(shell uname -m | sed 's/^arm64$$/arm64e/')
DYLIB := -arch $(ARCH) -std=c++17 -g -O2 -Wall -Wextra -dynamiclib
CACHE_LIBS := -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lobjc -lz

CORES := build/appicon-core build/foldericon-core build/folderpreview-core build/dock-call build/mak4-inject build/window-buttons build/menubar-titles
DYLIBS := build/dock-tile.dylib build/dock-background.dylib build/menubar.dylib build/menubar-icons.dylib build/finder-preview.dylib build/window-buttons.dylib build/menubar-titles.dylib

.PHONY: all cores dylibs test clean
all: cores dylibs assets
cores: $(CORES)
dylibs: $(DYLIBS)

# --- icon-cache cores (client binaries, admin writes happen at run time) ---
build/folderpreview-core: LDLIBS += -framework QuickLook -framework CoreServices
build/%-core: src/%.cpp src/iconcache.hpp src/fit.hpp src/preview.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< $(CACHE_LIBS) $(LDLIBS) -o $@

# --- injected dylibs (native loads; LLDB for Finder launch-time loading) ---
build/menubar-titles.dylib build/menubar-bar.dylib build/menubar-status.dylib build/menubar-status-test.dylib build/menubar-status-second.dylib build/menubar-titles build/menubar-bar build/menubar-status: src/menubar/control-port.hpp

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
build/menubar-icons.dylib: src/menubar/icons.cpp src/menubar/wifi-events.hpp src/dock/port.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) $(DYLIB) $< $(CACHE_LIBS) -framework CoreAudio -framework CoreText -framework IOKit -framework Carbon -o $@

# Talks to the Dock runtimes once they are loaded (no lldb).
build/dock-call: src/dock/call.cpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< -framework CoreFoundation -o $@

# Read-only native reservation diagnostic, admitted only for the analyzed SkyLight UUID.
build/dock-reservation-probe: research/tools/dock-reservation-probe.mm
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@

# --- KDE sources and the artwork made from them ---------------------------------
# Nothing KDE ships is kept in this repo: the three upstream checkouts are cloned
# beside the sources (gitignored), and every asset drawn from them is generated
# into assets/ (gitignored) when missing. Needs Qt6 (QtSvg, QtGui) and rsvg-convert.
#   oxygen        Plasma theme, colours, look-and-feel   (panel frame)
#   oxygen-icons  the icon theme                         (tray icons, folder icon)
#   kguiaddons    KColorUtils                            (window buttons)
KDE_SOURCES := oxygen=https://invent.kde.org/plasma/oxygen.git \
               oxygen-icons=https://invent.kde.org/frameworks/oxygen-icons.git \
               kguiaddons=https://invent.kde.org/frameworks/kguiaddons.git
.PHONY: kde-sources update-oxygen assets
kde-sources:
	@for s in $(KDE_SOURCES); do dir=$${s%%=*}; [ -d $$dir ] || git clone -q --depth 1 $${s#*=} $$dir; done
ASSETS := assets/oxygen-panel/pieces.tsv assets/oxygen-panel/solid/pieces.tsv \
          assets/oxygen-buttons/close_active@2x.png \
          assets/oxygen-tray/colors assets/oxygen/places/folder/256.png assets/oxygen-tasks/pieces.tsv
assets: $(ASSETS)
# Pulls every checkout and regenerates all the artwork from it.
update-oxygen: kde-sources
	@for s in $(KDE_SOURCES); do git -C $${s%%=*} pull -q --ff-only; done
	rm -f $(ASSETS)
	$(MAKE) assets

build/panel-export: src/dock/export.cpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 $< $$(pkg-config --cflags --libs Qt6Svg Qt6Gui) -Wl,-rpath,/opt/homebrew/lib -o $@
assets/oxygen-panel/pieces.tsv: build/panel-export | kde-sources
	./build/panel-export oxygen/desktoptheme/oxygen/widgets/panel-background.svg assets/oxygen-panel
# The opaque panel pixels Plasma cross-fades in as panelOpacity rises (Panel.qml:166-180):
# solid/widgets/panel-background.svg is the same frame without the themed 70% body opacity, and
# keeps the theme's solid/ override convention inside the panel assets directory.
assets/oxygen-panel/solid/pieces.tsv: build/panel-export | kde-sources
	./build/panel-export oxygen/desktoptheme/oxygen/solid/widgets/panel-background.svg assets/oxygen-panel/solid

KCOLORS := kguiaddons/src/colors
build/buttons-export: src/buttons/export.cpp src/buttons/kguiaddons_export.h | kde-sources
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Isrc/buttons -I$(KCOLORS) src/buttons/export.cpp $(KCOLORS)/kcolorutils.cpp $(KCOLORS)/kcolorspaces.cpp $$(pkg-config --cflags --libs Qt6Gui) -Wl,-rpath,/opt/homebrew/lib -o $@
assets/oxygen-buttons/close_active@2x.png: build/buttons-export
	QT_QPA_PLATFORM=offscreen ./build/buttons-export assets/oxygen-buttons

assets/oxygen-tray/colors: assets/build-tray.sh | kde-sources
	bash assets/build-tray.sh

assets/oxygen/places/folder/256.png: assets/build-oxygen.sh | kde-sources
	bash assets/build-oxygen.sh places/folder

# --- tests (no privileged writes) ---
build/sizing-test: tests/sizing.cpp src/appicon.cpp src/iconcache.hpp src/fit.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< $(CACHE_LIBS) -o $@

build/wifi-events-test: tests/wifi-events.cpp src/menubar/wifi-events.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< -o $@

build/clock-test: tests/clock.cpp src/menubar/clock.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< -o $@

build/panel-appearance-test: tests/panel-appearance.cpp src/menubar/panel-appearance.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< -o $@

build/dock-frame-test: tests/dock-frame.cpp src/dock/frame.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< $(CACHE_LIBS) -o $@

build/menu-panel.o: src/menubar/panel-image.cpp src/menubar/panel-image.hpp src/dock/frame.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fvisibility=hidden -fvisibility-inlines-hidden -c $< -o $@

build/panel-test: tests/panel.cpp build/menu-panel.o src/menubar/panel-geometry.hpp src/menubar/panel-image.hpp src/dock/frame.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) $< build/menu-panel.o $(CACHE_LIBS) -o $@


build/menu-background-test: tests/menu-background.mm src/menubar/panel-geometry.hpp src/menubar/panel-background.hpp src/menubar/panel-appearance.hpp src/menubar/panel-covered.hpp src/menubar/surface-config.hpp src/menubar/panel-image.hpp build/menu-panel.o
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc $< build/menu-panel.o $(filter-out -lobjc,$(CACHE_LIBS)) -framework AppKit -framework QuartzCore -o $@


# Fast checks: no foreground app, safe to run while working.
test: all build/panel-preview-test build/panel-row-test build/task-applet-test build/panel-items-test build/panel-test build/menu-background-test build/sizing-test build/dock-frame-test build/backup-test build/preview-test build/wifi-events-test build/clock-test build/panel-appearance-test build/menubar-wifi-native-test build/menubar-events-test build/menubar-icon-host-test build/menubar-layers-test build/menubar-control-port-test assets/oxygen-panel/pieces.tsv assets/oxygen-panel/solid/pieces.tsv
	./build/panel-preview-test "$(CURDIR)"
	./build/panel-row-test
	./build/task-applet-test "$(CURDIR)/assets/oxygen-tasks"
	./build/panel-items-test
	./build/panel-test
	./build/menu-background-test
	./build/wifi-events-test
	./build/clock-test
	./build/panel-appearance-test
	./build/menubar-wifi-native-test
	./build/menubar-events-test
	./build/menubar-icon-host-test
	./build/menubar-layers-test "$(CURDIR)/assets/oxygen-panel"
	python3 tests/menubar-control-port.py
	./build/backup-test
	./build/sizing-test
	./build/dock-frame-test
	./build/preview-test
	/bin/bash tests/runtime-state.sh
	bash tests/smoke.sh
	bash tests/foldericon-smoke.sh
	bash tests/folderpreview-smoke.sh

# Live checks: foreground windows, real menus and signed disposable owners. Run alone, with the
# native bar visible; multi-owner needs room in the native bar for two extra items.
.PHONY: test-live
test-live: build/mak4-inject build/menubar-bar.dylib build/menubar-bar build/menubar-bar-test build/menubar-status.dylib build/menubar-status build/menubar-status-test build/menubar-status-test.dylib build/menubar-status-second.dylib build/menubar-titles.dylib build/menubar-titles build/menubar-titles-test
	bash tests/inject-smoke.sh
	./build/menubar-bar-test "$(CURDIR)/build/menubar-bar.dylib"
	python3 tests/menubar-status.py
	python3 tests/menubar-status-native.py
	./build/menubar-titles-test "$(CURDIR)/build/menubar-titles.dylib"
	python3 tests/menubar-titles-native.py
	python3 tests/menubar-multi-owner.py

clean:
	rm -rf build

# arm64e enables Apple's authenticated thread-state setters and pthread pointers.
build/mak4-inject: src/inject/main.cpp src/inject/bootstrap.S src/inject/api.hpp src/inject/entitlements.plist
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) src/inject/main.cpp src/inject/bootstrap.S -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@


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

# Experimental menu-title renderer: menu actions stay in their owning app.
build/menubar-titles.dylib: src/menubar/titles.mm
	@mkdir -p build
	$(CXX) $(DYLIB) -fobjc-arc $< -framework AppKit -framework CoreText -o $@

build/menubar-titles: src/menubar/title-controller.mm src/inject/main.cpp src/inject/bootstrap.S src/inject/api.hpp src/inject/entitlements.plist
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc -DMAK4_INJECT_LIBRARY src/menubar/title-controller.mm src/inject/main.cpp src/inject/bootstrap.S -framework AppKit -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

# Separate, configurable surface; opt-in preview until geometry/status parity is verified.
MENU_PANEL_DEPS := src/menubar/panel-geometry.hpp src/menubar/panel-background.hpp src/menubar/panel-appearance.hpp src/menubar/panel-covered.hpp src/menubar/panel-image.hpp src/dock/frame.hpp src/iconcache.hpp build/menu-panel.o

build/menubar-bar.dylib: src/menubar/bar.mm src/menubar/clock.hpp src/panel/clock-renderer.hpp src/panel/row-geometry.hpp src/menubar/native-events.hpp src/menubar/surface-config.hpp $(MENU_PANEL_DEPS)
	@mkdir -p build
	$(CXX) $(DYLIB) -fobjc-arc -DMAK4_BAR_VIEW=MAK4BarView_$$(shasum -a 256 $^ | shasum -a 256 | cut -c1-16) $< build/menu-panel.o $(filter-out -lobjc,$(CACHE_LIBS)) -framework AppKit -framework QuartzCore -framework CoreText -o $@

build/menubar-bar: src/menubar/title-controller.mm src/inject/main.cpp src/inject/bootstrap.S src/inject/api.hpp src/inject/entitlements.plist
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc -DMAK4_INJECT_LIBRARY -DMAK4_MENU_RUNTIME='"menubar-bar"' -DMAK4_MENU_ENTRY='"mak4_menubar_bar_call"' -DMAK4_MENU_STATE='"menu-bar"' -DMAK4_MENU_STYLE='"/config/menubar.json"' -DMAK4_MENU_STYLE_FILE='"bar.json"' src/menubar/title-controller.mm src/inject/main.cpp src/inject/bootstrap.S -framework AppKit -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

build/menubar-status.dylib: src/menubar/status.mm src/menubar/surface-config.hpp $(MENU_PANEL_DEPS)
	@mkdir -p build
	$(CXX) $(DYLIB) -fobjc-arc -DMAK4_STATUS_CLASS=MAK4StatusView_$$(shasum -a 256 $^ | shasum -a 256 | cut -c1-16) $< build/menu-panel.o $(filter-out -lobjc,$(CACHE_LIBS)) -framework AppKit -framework QuartzCore -o $@

build/menubar-status: src/menubar/title-controller.mm src/inject/main.cpp src/inject/bootstrap.S src/inject/api.hpp src/inject/entitlements.plist
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc -DMAK4_INJECT_LIBRARY -DMAK4_MENU_INCLUDE_ACCESSORY -DMAK4_MENU_SUPPORT_REFRESH -DMAK4_MENU_RUNTIME='"menubar-status"' -DMAK4_MENU_ENTRY='"mak4_menubar_status_call"' -DMAK4_MENU_STATE='"menu-status"' -DMAK4_MENU_STYLE='"/config/menubar.json"' -DMAK4_MENU_STYLE_FILE='"bar.json"' src/menubar/title-controller.mm src/inject/main.cpp src/inject/bootstrap.S -framework AppKit -o $@
	codesign --force --sign - --entitlements src/inject/entitlements.plist $@

build/menubar-bar-test: tests/menubar-bar.mm
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@


build/menubar-geometry: tests/menubar-geometry.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@

build/status-probe: research/tools/status-probe.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@

build/objc-symbols: research/tools/objc-symbols.mm
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@

build/menu-event-probe: research/tools/menu-event-probe.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@

build/menubar-events-test: tests/menubar-events.mm src/menubar/native-events.hpp
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@


build/menubar-status-test: tests/menubar-status.mm
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@

build/menubar-status-test.dylib: src/menubar/status.mm src/menubar/surface-config.hpp $(MENU_PANEL_DEPS)
	@mkdir -p build
	$(CXX) $(DYLIB) -fobjc-arc -DMAK4_STATUS_CLASS=MAK4StatusTest_$$(shasum -a 256 $^ | shasum -a 256 | cut -c1-16) $< build/menu-panel.o $(filter-out -lobjc,$(CACHE_LIBS)) -framework AppKit -framework QuartzCore -o $@

# A second build with its own class names, as after an update while one is still loaded.
build/menubar-status-second.dylib: src/menubar/status.mm src/menubar/surface-config.hpp $(MENU_PANEL_DEPS)
	@mkdir -p build
	$(CXX) $(DYLIB) -fobjc-arc -DMAK4_STATUS_CLASS=MAK4StatusSecond_$$(shasum -a 256 $^ | shasum -a 256 | cut -c1-16) $< build/menu-panel.o $(filter-out -lobjc,$(CACHE_LIBS)) -framework AppKit -framework QuartzCore -o $@



build/menubar-control-port-test: tests/menubar-control-port.mm src/menubar/control-port.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework Foundation -o $@



build/menubar-icon-host-test: tests/menubar-icon-host.mm src/menubar/icons.cpp src/menubar/wifi-events.hpp src/dock/port.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -Wno-auto-var-id $< $(CACHE_LIBS) -framework AppKit -framework CoreAudio -framework CoreText -framework IOKit -framework Carbon -o $@


build/menubar-wifi-native-test: tests/menubar-wifi-native.mm src/menubar/icons.cpp src/menubar/wifi-events.hpp src/dock/port.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -Wno-auto-var-id $< $(CACHE_LIBS) -framework Foundation -framework CoreAudio -framework CoreText -framework IOKit -framework Carbon -o $@


build/menubar-titles-test: tests/menubar-titles.mm
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@



build/menubar-layers-test: tests/menubar-layers.mm src/menubar/runtime.cpp src/dock/frame.hpp src/iconcache.hpp
	@mkdir -p build
	$(CXX) -arch arm64e $(CXXFLAGS) -Wno-auto-var-id $< $(CACHE_LIBS) -framework Foundation -framework QuartzCore -framework IOSurface -o $@


# Independent panel task model: public LaunchServices/Workspace, no native Dock host.
TASK_APPLET_DEPS := src/panel/clock-renderer.hpp src/panel/row-geometry.hpp src/panel/task-applet.mm src/panel/task-applet.hpp src/panel/task-image.hpp src/panel/task-geometry.hpp src/dock/frame.hpp
build/panel-items: src/panel/items-cli.mm src/panel/preview.mm src/panel/preview.hpp src/menubar/panel-image.hpp src/menubar/panel-geometry.hpp src/panel/applet-render.hpp src/panel/dock-items.mm src/panel/dock-items.hpp $(TASK_APPLET_DEPS) build/menu-panel.o
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc src/panel/items-cli.mm src/panel/preview.mm src/panel/dock-items.mm src/panel/task-applet.mm build/menu-panel.o -framework AppKit -framework UniformTypeIdentifiers $(filter-out -lobjc,$(CACHE_LIBS)) -o $@

build/panel-items-test: tests/panel-items.mm src/panel/dock-items.mm src/panel/dock-items.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc tests/panel-items.mm src/panel/dock-items.mm -framework AppKit -o $@

# Oxygen Task.qml uses widgets/tasks FrameSvg, independently of the panel frame.
build/tasks-export: src/panel/tasks-export.cpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 $< $$(pkg-config --cflags --libs Qt6Svg Qt6Gui) -Wl,-rpath,/opt/homebrew/lib -o $@
assets/oxygen-tasks/pieces.tsv: build/tasks-export | kde-sources
	QT_QPA_PLATFORM=offscreen ./build/tasks-export oxygen/desktoptheme/oxygen/widgets/tasks.svg assets/oxygen-tasks

build/task-applet-test: tests/task-applet.mm src/panel/dock-items.mm src/panel/dock-items.hpp $(TASK_APPLET_DEPS)
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc tests/task-applet.mm src/panel/dock-items.mm src/panel/task-applet.mm -framework AppKit -framework UniformTypeIdentifiers $(filter-out -lobjc,$(CACHE_LIBS)) -o $@

# Foreground integration: only this signed windowless fixture is opened/terminated.
build/PanelReopen.app/Contents/MacOS/PanelReopen: tests/panel-reopen-fixture.mm
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -o $@
	/usr/bin/plutil -create xml1 build/PanelReopen.app/Contents/Info.plist
	/usr/bin/plutil -insert CFBundleIdentifier -string org.mak4.test.panel-reopen build/PanelReopen.app/Contents/Info.plist
	/usr/bin/plutil -insert CFBundleExecutable -string PanelReopen build/PanelReopen.app/Contents/Info.plist
	/usr/bin/plutil -insert CFBundlePackageType -string APPL build/PanelReopen.app/Contents/Info.plist
	/usr/bin/codesign --force --sign - build/PanelReopen.app
build/panel-reopen-test: tests/panel-reopen.mm src/panel/dock-items.mm src/panel/dock-items.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc tests/panel-reopen.mm src/panel/dock-items.mm -framework AppKit -framework ApplicationServices -o $@
.PHONY: test-panel-reopen
test-panel-reopen: build/PanelReopen.app/Contents/MacOS/PanelReopen build/panel-reopen-test
	@mkdir -p research/local/panel-reopen
	./build/panel-reopen-test "$(CURDIR)/build/PanelReopen.app" "$(CURDIR)/research/local/panel-reopen"

build/panel-row-test: tests/panel-row.mm src/panel/clock-renderer.hpp src/panel/row-geometry.hpp src/menubar/clock.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -framework CoreText -o $@

.PHONY: test-menu-layout
test-menu-layout: build/PanelReopen.app/Contents/MacOS/PanelReopen build/panel-reopen-test build/menubar-bar-test build/menubar-bar.dylib
	@mkdir -p research/local/menu-layout
	./build/panel-reopen-test "$(CURDIR)/build/PanelReopen.app" "$(CURDIR)/research/local/menu-layout" "$(CURDIR)/build/menubar-bar-test" "$(CURDIR)/build/menubar-bar.dylib"

build/panel-preview-test: tests/panel-preview.mm src/panel/preview.mm src/panel/preview.hpp src/menubar/panel-image.hpp src/menubar/panel-geometry.hpp src/panel/dock-items.mm src/panel/dock-items.hpp $(TASK_APPLET_DEPS) build/menu-panel.o
	@mkdir -p build
	$(CXX) -arch $(ARCH) $(CXXFLAGS) -fobjc-arc tests/panel-preview.mm src/panel/preview.mm src/panel/dock-items.mm src/panel/task-applet.mm build/menu-panel.o -framework AppKit -framework UniformTypeIdentifiers $(filter-out -lobjc,$(CACHE_LIBS)) -o $@

build/panel-preview-live-test: tests/panel-preview-live.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $< -framework AppKit -framework ApplicationServices -o $@

.PHONY: test-panel-preview
test-panel-preview: build/panel-items build/panel-preview-test build/panel-preview-live-test build/PanelReopen.app/Contents/MacOS/PanelReopen assets/oxygen-tasks/pieces.tsv assets/oxygen-panel/pieces.tsv
	./build/panel-preview-test "$(CURDIR)"
	@mkdir -p research/local/panel-preview
	./build/panel-preview-live-test "$(CURDIR)/build/panel-items" "$(CURDIR)" "$(CURDIR)/build/PanelReopen.app" "$(CURDIR)/research/local/panel-preview" > research/local/panel-preview/live-result.json
