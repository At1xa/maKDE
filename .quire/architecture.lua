return {
	title = "mak4 Architecture",
	header = false,
	output = "assets/architecture.png",
	width = 1960,
	theme = {
		card_line_h = 25,
		font_sans = "'Noto Sans', -apple-system, BlinkMacSystemFont, sans-serif",
		font_mono = "'Hack', 'SFMono-Regular', Menlo, monospace",
		font_sans_file = "/System/Library/Fonts/SFNS.ttf",
		font_sans_semibold_file = "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
		font_sans_bold_file = "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
		font_mono_file = "/System/Library/Fonts/SFNSMono.ttf",
		sizes = {
			zone = 28,
			card_title = 21,
			body = 18,
			mono = 17,
			chip = 18,
			chip_mono = 17,
			arrow_label = 16,
			foundation_sub = 17,
		},
		weights = {
			title = 700,
			zone = 700,
			card_title = 600,
			body = 400,
		},
	},
	layers = {
		{
			title = "1. Control Plane & Tooling",
			tone = "blue",
			cards = {
				{
					title = "mak4 CLI",
					lines = {
						{ text = "src/mak4.c", mono = true },
						"Toggles & supervision",
					},
				},
				{
					title = "Theme Pipeline",
					lines = {
						{ text = "theme.c  kde-svg.c", mono = true },
						{ text = "kde-core.c  icon-theme.c", mono = true },
						"Atomic asset publish",
					},
				},
				{
					title = "Mach Injector",
					lines = {
						{ text = "src/inject/", mono = true },
						"arm64e PAC bootstrap",
					},
				},
				{
					title = "WS Control",
					lines = {
						{ text = "windowserver.c", mono = true },
						"Hashed dylib staging",
					},
				},
			},
		},
		{
			title = "2. Replacement Host & Compat Daemon",
			tone = "indigo",
			cards = {
				{
					title = "Plasma Panel Host",
					weight = 1.65,
					lines = {
						{ text = "panel-host.c  task-applet.c  tray-grid.c  session.c", mono = true },
						{ text = "remote-view.c  preview.c  space-state.c", mono = true },
						"Global Menu, Tray, Tasks & Clock per Space",
					},
				},
				{
					title = "mak4-dockd",
					weight = 1,
					lines = {
						{ text = "compat-daemon.c", mono = true },
						"com.apple.dock.server",
						"Badges & MIG forward",
					},
				},
			},
		},
		{
			title = "3. IPC & Fail-Closed Contract Layer",
			tone = "amber",
			cards = {
				{
					title = "Mach Transport",
					lines = {
						{ text = "status-transport.c", mono = true },
						"IOSurface & control",
					},
				},
				{
					title = "Dock MIG",
					lines = {
						{ text = "protocol.c", mono = true },
						"Receive-right handoff",
					},
				},
				{
					title = "Darwin Notify",
					lines = {
						{ text = "space-state.c", mono = true },
						"Reveal & fade sync",
					},
				},
				{
					title = "UUID / ARM64 Gate",
					lines = {
						{ text = "image-uuid.c", mono = true },
						"Fail-closed patching",
					},
				},
			},
		},
		{
			title = "4. Injected macOS System Runtimes",
			tone = "rose",
			cards = {
				{
					title = "WindowServer",
					weight = 1.32,
					lines = {
						{ text = "server-sky.c  menubar.dylib", mono = true },
						"Work area, blur & retire",
					},
				},
				{
					title = "WindowManager",
					weight = 1.25,
					lines = {
						{ text = "overview-wallpaper.dylib", mono = true },
						"Fade & tiling reserve",
					},
				},
				{
					title = "Dock",
					weight = 0.98,
					lines = {
						{ text = "dock-*.dylib", mono = true },
						"Quiesce & strip gate",
					},
				},
				{
					title = "Finder",
					weight = 1.00,
					lines = {
						{ text = "finder-preview.dylib", mono = true },
						"Folder previews",
					},
				},
				{
					title = "AppKit Owners",
					weight = 1.2,
					lines = {
						{ text = "menubar-*  buttons", mono = true },
						"Menus, popups & buttons",
					},
				},
			},
		},
	},
	arrows = {
		{ from = 1, to = 2, count = 2 },
		{ from = 2, to = 3, count = 3 },
		{ from = 3, to = 4, count = 3 },
	},
	sidebar = {
		title = "Offline / No-SIP Core",
		tone = "emerald",
		width = 430,
		gap = 10,
		cards = {
			{
				title = "Shared C99 Core",
				weight = 38,
				line_h = 25,
				lines = {
					{ text = "util.c  digest.h  objc.h", mono = true },
					{ text = "frame-piece.h  menu-model.c", mono = true },
					{ text = "wifi-level.h  surface.c", mono = true },
					"Pure-C models & hashing",
				},
			},
			{
				title = "Standalone Exporters",
				weight = 34,
				line_h = 25,
				lines = {
					{ text = "panel-export  tasks-export", mono = true },
					{ text = "buttons-export  aurorae-export", mono = true },
					{ text = "icon-export  svg-filter", mono = true },
					"Deterministic SVG/PNG",
				},
			},
			{
				title = "Unit & Policy Tests",
				weight = 28,
				line_h = 25,
				lines = {
					{ text = "make test AUTO_INSTALL=0", mono = true },
					{ text = "language-policy.lua", mono = true },
					"Zero shell/Ruby; no SIP changes",
				},
			},
		},
	},
	foundation = {
		title = "Platform Frameworks & Dependencies",
		tone = "slate",
		chips = {
			"AppKit",
			"CoreGraphics",
			"QuartzCore",
			"IOSurface",
			"ImageIO",
			"SkyLight",
			{ text = "libbsm", mono = true },
			{ text = "zlib", mono = true },
			{ text = "librsvg / cairo", mono = true },
			{ text = "LuaJIT", mono = true },
			"FFmpeg (opt)",
			"quire (opt)",
		},
	},
}
