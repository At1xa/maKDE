man = "man"
os = "mak4"
prefix = "mak4-"
sections = {
	Commands = 1,
	Library = 3,
	Overviews = 7,
	Tools = 8,
	Internals = 9,
}
upstream = {
	-- Research tool
	{
		name = "rea",
		url = "https://github.com/morluto/rea",
		file = "scripts/rea",
		pattern = "local revision = '([0-9a-f]+)'",
		after = "scripts/rea setup",
	},
	-- Default theme dependencies
	{ name = "oxygen", dir = "vendor/oxygen" },
	{ name = "oxygen-icons", dir = "vendor/oxygen-icons" },
	-- KDE reference clones (not runtime/build dependencies)
	{ name = "kguiaddons", dir = "vendor/kguiaddons" },
	{ name = "ksvg", dir = "vendor/ksvg" },
	{ name = "libplasma", dir = "vendor/libplasma" },
}
