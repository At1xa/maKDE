# Mak4

| Page | Description |
| --- | --- |
| [Mak4](Commands/Mak4.md) | Turn a macOS desktop into KDE with the selected Plasma theme |
| [Code Page](Library/Code-Page.md) | Replace one executable code page while preserving its neighbours |
| [Composition Cache](Library/Composition-Cache.md) | Child views, tray state and popup geometry kept on the panel's views |
| [Dock Geometry](Library/Dock-Geometry.md) | Read the native published Dock rectangle |
| [Dock Label](Library/Dock-Label.md) | Decode native process-label messages |
| [Dock Workspaces](Library/Dock-Workspaces.md) | Validate and count published ordinary desktops |
| [Fade Sources](Library/Fade-Sources.md) | The hosted tray windows that fade with the panel |
| [Frame Piece](Library/Frame-Piece.md) | Classify a frame center as a uniform sRGB colour |
| [Hosted Panel](Library/Hosted-Panel.md) | Hosted menu and tray panel input and lifetime |
| [Image UUID](Library/Image-UUID.md) | Admit loaded native images by Mach-O UUID |
| [Menu Accessibility](Library/Menu-Accessibility.md) | Menu accessibility identity and deferred actions |
| [Menu Actions](Library/Menu-Actions.md) | Dispatch and cancel fallback accessibility menu actions |
| [Menu Control](Library/Menu-Control.md) | Commands between a controller and a loaded menu runtime |
| [Menu Input](Library/Menu-Input.md) | Route popup events to replacement menu titles |
| [Menu Model](Library/Menu-Model.md) | Immutable menu titles, text lines and geometry |
| [Menu Output](Library/Menu-Output.md) | Count menu outputs and request Space output recreation |
| [Menu Session](Library/Menu-Session.md) | Coordinate popup tracking and title presses |
| [Menu Status](Library/Menu-Status.md) | Update status assignment after a retired menu-output rebuild |
| [Menu View](Library/Menu-View.md) | Menu drawing, tracking and accessibility view lifecycle |
| [Native Events](Library/Native-Events.md) | Scope native menu event hooks to popup tracking |
| [Notification Owner](Library/Notification-Owner.md) | Discover the native notification padding owner |
| [Overview Wallpaper](Library/Overview-Wallpaper.md) | WindowManager panel fade runtime lifecycle |
| [Owner Record](Library/Owner-Record.md) | Store and verify runtime owner lifetimes |
| [Owner Set](Library/Owner-Set.md) | Track menu owner arrivals and departures |
| [Owner Watch](Library/Owner-Watch.md) | Call a block when an owner process exits |
| [Popup Hold](Library/Popup-Hold.md) | Preserve popup windows across a menu switch and retire hooks |
| [Popup Menu](Library/Popup-Menu.md) | Independent popup menus with original actions and delegates |
| [Retired Keys](Library/Retired-Keys.md) | List the keys of a cache that are not current |
| [Source Layout](Library/Source-Layout.md) | Send each owner the frames of its sources once |
| [Space Fronts](Library/Space-Fronts.md) | Seed unvisited Space owners from native window order |
| [Space State](Library/Space-State.md) | Retain panel owners and docking poses for live Spaces |
| [Spring Preferences](Library/Spring-Preferences.md) | Maintain native spring-loading preference state |
| [Status Accessibility](Library/Status-Accessibility.md) | Forward public status-item accessibility actions |
| [Status Entry](Library/Status-Entry.md) | Typed status-item storage and resource ownership |
| [Status Input](Library/Status-Input.md) | Decode forwarded status-item input |
| [Status Launch](Library/Status-Launch.md) | Own status-injection subprocesses through panel shutdown |
| [Status Model Notify](Library/Status-Model-Notify.md) | Deliver callbacks through a retained view snapshot |
| [Status Notice](Library/Status-Notice.md) | Watch and coalesce status registration notices |
| [Status Slot](Library/Status-Slot.md) | Hosted tray hit testing and dynamic slot class lifetime |
| [Status Transport](Library/Status-Transport.md) | Authenticated tray control and pixel transport |
| [Update Schedule](Library/Update-Schedule.md) | Queue one measure and one frame update at a time |
| [WiFi Channel](Library/WiFi-Channel.md) | Coalesce wireless reports across monitoring sessions |
| [WiFi Level](Library/WiFi-Level.md) | Classify CoreWLAN signal strength for the tray |
| [Window Coverage](Library/Window-Coverage.md) | Tell whether a window covers a region of the screen |
| [Window Events](Library/Window-Events.md) | Observe coverage windows without native menu outputs |
| [Blur](Overviews/Blur.md) | KWin backdrop rendering and validation |
| [Dock](Overviews/Dock.md) | Dock production and service compatibility |
| [Getting Started](Overviews/Getting-Started.md) | Build, test and navigate mak4 |
| [Implementation](Overviews/Implementation.md) | Implementation map and ownership |
| [Menu Ownership](Overviews/Menu-Ownership.md) | What mak4 retires from Apple's menu bar and what remains native |
| [Panel](Overviews/Panel.md) | The panel host |
| [Panel Rasters](Overviews/Panel-Rasters.md) | Compact blur masks, GPU nine-slice composition and raster bounds |
| [Performance](Overviews/Performance.md) | Performance constraints and measurement commands |
| [Research](Overviews/Research.md) | Exact-build native analysis and project-owned REA wrappers |
| [Research Index](Overviews/Research-Index.md) | Current architecture, native contracts and analysis tools |
| [Runtime Failures](Overviews/Runtime-Failures.md) | Panel and menu-bar failure recovery contracts |
| [Server Retirement](Overviews/Server-Retirement.md) | Draining and unloading rebuilt WindowServer runtimes |
| [Spaces](Overviews/Spaces.md) | Native menu-Space ownership, publication, reveal and fade contracts |
| [Status Discovery](Overviews/Status-Discovery.md) | Logical status-item identity and server-window ownership |
| [Status Items](Overviews/Status-Items.md) | Remaining status-item retirement stages and verification gates |
| [Terms](Overviews/Terms.md) | Words the mak4 manuals use |
| [Themes](Overviews/Themes.md) | Plasma themes, icon themes, folder artwork and panel configuration |
| [Tray](Overviews/Tray.md) | Tray rendering and interaction |
| [Window Buttons](Overviews/Window-Buttons.md) | Oxygen close, minimize and zoom buttons in AppKit windows |
| [Display Mode Probe](Tools/Display-Mode-Probe.md) | Run a command under a temporary display mode |
| [Inject Reclaim Probe](Tools/Inject-Reclaim-Probe.md) | Test mapping reclamation after worker exit |
| [Raster Stretch Bench](Tools/Raster-Stretch-Bench.md) | Measure compact mask construction |
| [Reclaim](Tools/Reclaim.md) | Release injection mappings after native worker exit |
| [Reveal Recipient](Tools/Reveal-Recipient.md) | Check fullscreen reveal delivery outside a tile |
| [Source Audit](Tools/Source-Audit.md) | Count production code and locate repeated source fragments |
| [Task Construction Probe](Tools/Task-Construction-Probe.md) | Measure task-view construction without windows |
| [Tests](Tools/Tests.md) | Run and write the tests |
| [Dock Allocation](Internals/Dock-Allocation.md) | Refuse native strip objects before allocation |
| [Dock Minimize](Internals/Dock-Minimize.md) | Animate windows toward replacement panel icons |
| [Finder Icons](Internals/Finder-Icons.md) | Finder folder icon factories and bitmap records |
| [Menu Companions](Internals/Menu-Companions.md) | Fullscreen title-bar placement while menu outputs are retired |
| [Menu Outputs](Internals/Menu-Outputs.md) | WindowServer menu-bar output production and its gate |
| [Menu Visibility](Internals/Menu-Visibility.md) | The WindowServer answer for the visibility of a menu bar |
| [Status Lifecycle](Internals/Status-Lifecycle.md) | Native status-item registration, windows and wake |
| [Window Drag](Internals/Window-Drag.md) | WindowServer drag exclusion under the replacement panel |
