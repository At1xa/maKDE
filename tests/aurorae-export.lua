-- aurorae-export on a disposable Aurorae theme: every runtime file, the
-- state fallbacks and the button size fitted into the 22 pt square.
local proc = dofile((debug.getinfo(1, "S").source:sub(2):match("^(.*)/") or ".") .. "/../scripts/proc.lua")
local tool = arg[1] or "build/aurorae-export"
local root = proc.mkdtemp("/tmp/mak4-aurorae")
local theme, out = root .. "/fixture", root .. "/out"
proc.mkdir_p(theme)

local function write(path, text)
	proc.write_file(path, text)
end

-- A 30 x 20 button: each state a full rectangle of its own colour.
local function svg(states)
	local parts = {}
	for id, colour in pairs(states) do
		parts[#parts + 1] = string.format('<rect id="%s" x="0" y="0" width="30" height="20" fill="%s"/>', id, colour)
	end
	return '<svg xmlns="http://www.w3.org/2000/svg" width="30" height="20">' .. table.concat(parts) .. "</svg>"
end
write(theme .. "/fixturerc", "[General]\nButtonWidth=30\nButtonHeight=20\n")
write(theme .. "/close.svg", svg{["active-center"] = "#ff0000", ["hover-center"] = "#00ff00",
	["inactive-center"] = "#0000ff", ["deactivated-center"] = "#808080"})
write(theme .. "/minimize.svg", svg{["active-center"] = "#ff0000"})
write(theme .. "/maximize.svg", svg{["active-center"] = "#ff0000", ["pressed-center"] = "#ffff00"})

local failed = 0
local function check(ok, what)
	print((ok and "PASS: " or "FAIL: ") .. what)
	if not ok then failed = 1 end
end
local function read(name)
	local f = io.open(out .. "/" .. name, "rb")
	if not f then return nil end
	local s = f:read("*a")
	f:close()
	return s
end
check(proc.run({tool, theme, out}, {quiet = true}).ok, "the exporter succeeds")
local count = 0
for _, kind in ipairs{"close", "minimize", "maximize", "restore"} do
	for _, state in ipairs{"active", "inactive", "hover", "pressed", "disabled"} do
		for _, dark in ipairs{"", "_dark"} do
			for _, scale in ipairs{"1x", "2x"} do
				if read(kind .. "_" .. state .. dark .. "@" .. scale .. ".png") then count = count + 1 end
			end
		end
	end
end
check(count == 80, "all 80 files the window-button runtime loads exist")
check(read("close_hover@2x.png") ~= read("close_active@2x.png"), "a theme's hover artwork is used")
check(read("close_pressed@2x.png") == read("close_hover@2x.png"), "pressed falls back to hover")
check(read("minimize_inactive@2x.png") == read("minimize_active@2x.png"), "inactive falls back to active")
check(read("close_disabled@2x.png") ~= read("close_inactive@2x.png"), "deactivated-center draws disabled")
check(read("restore_pressed@2x.png") == read("maximize_pressed@2x.png"), "restore falls back to maximize")
check(read("close_active_dark@1x.png") == read("close_active@1x.png"), "dark files repeat the artwork")
-- 30 x 20 fitted into 44 x 44 at 2x: 44 x 29.33, centred, so the top rows stay clear.
local sres = proc.run({"sips", "-g", "pixelWidth", "-g", "pixelHeight", out .. "/close_active@2x.png"})
local info = sres.out
check(info:match("pixelWidth: 44") and info:match("pixelHeight: 44"), "the 2x canvas is 44 x 44 pixels")
local uncompressed_close = read("close_active@2x.png")
assert(proc.run({"gzip", "-c", theme .. "/close.svg"}, {out_path = theme .. "/close.svgz"}).ok)
os.remove(theme .. "/close.svg")
check(proc.run({tool, theme, out}, {quiet = true}).ok, "svgz Aurorae button export succeeds")
check(read("close_active@2x.png") == uncompressed_close, "svgz button renders identically to svg")
os.remove(theme .. "/close.svgz")
-- Unclosed <style id="current-color-scheme"> with [COLORS] must fail cleanly without hanging
write(theme .. "/close.svg", '<svg xmlns="http://www.w3.org/2000/svg" width="30" height="20"><style id="current-color-scheme">.ColorScheme-Text{color:#000;}<rect id="active-center" width="30" height="20"/></svg>')
write(root .. "/test.colors", "[Colors:Window]\nForegroundNormal=255,0,0\n")
check(not proc.run({tool, theme, out, root .. "/test.colors"}, {quiet = true}).ok, "unclosed current-color-scheme style fails cleanly without hanging")
os.remove(theme .. "/close.svg")
check(not proc.run({tool, theme, out}, {quiet = true}).ok, "a theme without a close button fails")
proc.rm_rf(root)
os.exit(failed)
