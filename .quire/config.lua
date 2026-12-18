man = "build/man"
todo = "docs/todo"
os = "mkd"
prefix = "mkd-"
sections = {
	Commands = 1,
	Library = 3,
	Overviews = 7,
	Tools = 8,
	Internals = 9,
}
upstream = {
	-- Default theme dependencies
	{ name = "oxygen", dir = "vendor/oxygen" },
	{ name = "oxygen-icons", dir = "vendor/oxygen-icons" },
	-- KDE reference clones (not runtime/build dependencies)
	{ name = "kguiaddons", dir = "vendor/kguiaddons" },
	{ name = "ksvg", dir = "vendor/ksvg" },
	{ name = "libplasma", dir = "vendor/libplasma" },
}
tools = {
	-- Binary research tools (upgraded explicitly via `quire deps upgrade -t`)
	{
		name = "ghidra",
		release = "NationalSecurityAgency/ghidra",
		asset = "^ghidra_.*_PUBLIC_.*%.zip$",
		file = "scripts/research-tools.lua",
		version_pattern = "ghidra = {.-version = '([^']+)'",
		url_pattern = "ghidra = {.-url = '([^']+)'",
		sha256_pattern = "ghidra = {.-sha256 = '([0-9a-f]+)'",
		after = "scripts/reverse.lua setup",
	},
	{
		name = "ipsw",
		release = "blacktop/ipsw",
		asset = "^ipsw_.*_macOS_arm64%.tar%.gz$",
		file = "scripts/research-tools.lua",
		version_pattern = "ipsw = {.-version = '([^']+)'",
		url_pattern = "ipsw = {.-url = '([^']+)'",
		sha256_pattern = "ipsw = {.-sha256 = '([0-9a-f]+)'",
		after = "scripts/reverse.lua setup",
	},
	{
		name = "reva",
		release = "cyberkaida/reverse-engineering-assistant",
		asset = "^ghidra_12%.2_PUBLIC_.*_reverse%-engineering%-assistant%.zip$",
		file = "scripts/research-tools.lua",
		version_pattern = "reva = {.-version = '([^']+)'",
		url_pattern = "reva = {.-url = '([^']+)'",
		sha256_pattern = "reva = {.-sha256 = '([0-9a-f]+)'",
		after = "scripts/reverse.lua setup",
	},
}
