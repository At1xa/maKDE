#!/usr/bin/env luajit
-- Offline tests for `mak4 theme` (`src/theme-switch.lua`), runtime asset export
-- into $MAK4_DATA_DIR/assets with zero recompilation, panel.json preservation,
-- tarball fetch, reload hook behavior, and theme-export.lua TSV parsing.

local function quote(s) return "'" .. tostring(s):gsub("'", "'\\''") .. "'" end
local function run(cmd) local rc = os.execute(cmd); return rc == true or rc == 0 end

local tmp_base = os.getenv("TMPDIR")
if not tmp_base or tmp_base == "" then tmp_base = "/tmp" end
local root_p = assert(io.popen("mktemp -d " .. quote(tmp_base:gsub("/+$", "") .. "/mak4-theme-test.XXXXXX")))
local root = (root_p:read("*l") or ""):gsub("[\r\n]+$", "")
root_p:close()
assert(root ~= "" and run("test -d " .. quote(root)))

local cap_path = root .. "/.capture"
local function capture(cmd)
	local rc = os.execute("( " .. cmd .. " ) >" .. quote(cap_path))
	local f = io.open(cap_path, "rb")
	local s = f and f:read("*a") or ""
	if f then f:close() end
	os.remove(cap_path)
	return (rc == true or rc == 0), s
end

local function mkdir_p(p) assert(run("mkdir -p " .. quote(p))) end
local function write(rel, text)
	local full = rel:sub(1, 1) == "/" and rel or (root .. "/" .. rel)
	mkdir_p(full:match("^(.*)/[^/]+$") or root)
	local f = assert(io.open(full, "wb"))
	f:write(text or "")
	f:close()
end
local function read_all(path)
	local f = io.open(path, "rb")
	if not f then return nil end
	local s = f:read("*a")
	f:close()
	return s
end

local cap_out_path = root .. "/.capture.out"
local cap_err_path = root .. "/.capture.err"
local function capture_split(cmd)
	local rc = os.execute("( " .. cmd .. " ) >" .. quote(cap_out_path) .. " 2>" .. quote(cap_err_path))
	local out = read_all(cap_out_path) or ""
	local err = read_all(cap_err_path) or ""
	os.remove(cap_out_path)
	os.remove(cap_err_path)
	return (rc == true or rc == 0), out, err
end
local function count_lines(s)
	local n = 0
	for _ in s:gmatch("[^\n]+") do n = n + 1 end
	return n
end

local failed = 0
local function check(cond, msg)
	if cond then
		print("PASS: " .. msg)
	else
		print("FAIL: " .. msg)
		failed = 1
	end
end

local _, pwd = capture("pwd")
pwd = pwd:gsub("[\r\n]+$", "")

-- Build an isolated MAK4_ROOT without vendor/ so tests never depend on it.
local stage_root = root .. "/stage-root"
mkdir_p(stage_root)
for _, sub in ipairs({ "build", "src", "config", "themes" }) do
	assert(run("ln -s " .. quote(pwd .. "/" .. sub) .. " " .. quote(stage_root .. "/" .. sub)))
end

-- Poison make and cc in PATH to prove runtime theme switching never compiles.
local poison_bin = root .. "/poison-bin"
for _, tool in ipairs({ "make", "cc", "clang" }) do
	write(poison_bin .. "/" .. tool, "#!/bin/sh\necho POISON:" .. tool .. " >&2\nexit 99\n")
	assert(run("chmod +x " .. quote(poison_bin .. "/" .. tool)))
end
local base_path = poison_bin .. ":" .. (os.getenv("PATH") or "/usr/bin:/bin")

local data_dir = root .. "/data"
local kde_dir = data_dir .. "/kde"
local cfg_dir = root .. "/config"
local empty_home = root .. "/empty-home"
mkdir_p(empty_home)

-- Synthetic KDE fixtures (desktoptheme, look-and-feel, color-schemes, icons, aurorae).
local function panel_svg(solid)
	local op = solid and "1" or "0.7"
	return string.format([[<svg xmlns="http://www.w3.org/2000/svg" width="64" height="64">
<style id="current-color-scheme" type="text/css">
.ColorScheme-Background { color: #eff0f1; }
.ColorScheme-Text { color: #232629; }
</style>
<rect id="hint-tile-center" x="0" y="0" width="4" height="4" fill="none"/>
<rect id="hint-left-margin" x="0" y="0" width="4" height="4" fill="none"/>
<rect id="hint-right-margin" x="0" y="0" width="4" height="4" fill="none"/>
<rect id="hint-top-margin" x="0" y="0" width="4" height="4" fill="none"/>
<rect id="hint-bottom-margin" x="0" y="0" width="4" height="4" fill="none"/>
<rect id="hint-left-inset" x="0" y="0" width="2" height="2" fill="none"/>
<rect id="hint-right-inset" x="0" y="0" width="2" height="2" fill="none"/>
<rect id="hint-top-inset" x="0" y="0" width="2" height="2" fill="none"/>
<rect id="hint-bottom-inset" x="0" y="0" width="2" height="2" fill="none"/>
<rect id="center" x="10" y="10" width="20" height="20" class="ColorScheme-Background" fill="currentColor" fill-opacity="%s"/>
<rect id="top" x="10" y="6" width="20" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="bottom" x="10" y="30" width="20" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="left" x="6" y="10" width="4" height="20" class="ColorScheme-Background" fill="currentColor"/>
<rect id="right" x="30" y="10" width="4" height="20" class="ColorScheme-Background" fill="currentColor"/>
<rect id="topleft" x="6" y="6" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="topright" x="30" y="6" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="bottomleft" x="6" y="30" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="bottomright" x="30" y="30" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="mask-center" x="40" y="10" width="20" height="20" fill="#000"/>
<rect id="mask-top" x="40" y="6" width="20" height="4" fill="#000"/>
<rect id="mask-bottom" x="40" y="30" width="20" height="4" fill="#000"/>
<rect id="mask-left" x="36" y="10" width="4" height="20" fill="#000"/>
<rect id="mask-right" x="60" y="10" width="4" height="20" fill="#000"/>
<rect id="mask-topleft" x="36" y="6" width="4" height="4" fill="#000"/>
<rect id="mask-topright" x="60" y="6" width="4" height="4" fill="#000"/>
<rect id="mask-bottomleft" x="36" y="30" width="4" height="4" fill="#000"/>
<rect id="mask-bottomright" x="60" y="30" width="4" height="4" fill="#000"/>
<rect id="shadow-top" x="10" y="38" width="20" height="6" fill="#000" fill-opacity="0.25"/>
<rect id="shadow-bottom" x="10" y="54" width="20" height="6" fill="#000" fill-opacity="0.25"/>
<rect id="shadow-left" x="4" y="40" width="6" height="20" fill="#000" fill-opacity="0.25"/>
<rect id="shadow-right" x="30" y="40" width="6" height="20" fill="#000" fill-opacity="0.25"/>
<rect id="shadow-topleft" x="4" y="38" width="6" height="6" fill="#000" fill-opacity="0.25"/>
<rect id="shadow-topright" x="30" y="38" width="6" height="6" fill="#000" fill-opacity="0.25"/>
<rect id="shadow-bottomleft" x="4" y="54" width="6" height="6" fill="#000" fill-opacity="0.25"/>
<rect id="shadow-bottomright" x="30" y="54" width="6" height="6" fill="#000" fill-opacity="0.25"/>
</svg>]], op)
end

local tasks_svg = [[<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32">
<style id="current-color-scheme" type="text/css">
.ColorScheme-Background { color: #eff0f1; }
</style>
<rect id="normal-center" x="4" y="4" width="16" height="16" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-top" x="4" y="0" width="16" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-bottom" x="4" y="20" width="16" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-left" x="0" y="4" width="4" height="16" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-right" x="20" y="4" width="4" height="16" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-topleft" x="0" y="0" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-topright" x="20" y="0" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-bottomleft" x="0" y="20" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-bottomright" x="20" y="20" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
</svg>]]

local tray_names = {
	"audio-volume-high", "audio-volume-medium", "audio-volume-low", "audio-volume-muted",
	"network-wireless-connected-00", "network-wireless-connected-25",
	"network-wireless-connected-50", "network-wireless-connected-75",
	"network-wireless-connected-100", "network-wireless-disconnected",
	"network-wireless-off", "network-bluetooth", "network-bluetooth-activated",
	"network-bluetooth-inactive", "battery-missing", "media-playback-playing",
	"media-playback-paused", "input-keyboard", "arrow-down", "arrow-up",
	"input-keyboard-virtual-on", "kdeconnect-tray", "brightness-high",
	"audio-headphones", "audio-input-microphone", "juk",
	"preferences-desktop-display", "user-desktop", "user-identity"
}
for pct = 0, 100, 10 do
	local lvl = string.format("%03d", pct)
	tray_names[#tray_names + 1] = "battery-" .. lvl
	tray_names[#tray_names + 1] = "battery-" .. lvl .. "-charging"
end

local function seed_icon_dir(dir, name)
	local sym = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 22 22"><rect x="2" y="2" width="18" height="18" class="ColorScheme-Text" fill="currentColor"/></svg>'
	write(dir .. "/index.theme",
		"[Icon Theme]\nName=" .. name .. "\nDirectories=22x22/status,scalable/places,scalable/apps\n" ..
		"[22x22/status]\nSize=22\nType=Fixed\n" ..
		"[scalable/places]\nSize=48\nType=Scalable\nMinSize=16\nMaxSize=256\n" ..
		"[scalable/apps]\nSize=48\nType=Scalable\nMinSize=16\nMaxSize=256\n")
	for _, nm in ipairs(tray_names) do
		write(dir .. "/22x22/status/" .. nm .. "-symbolic.svg", sym)
	end
	write(dir .. "/scalable/places/folder.svg", sym)
	write(dir .. "/scalable/places/user-trash.svg", sym)
	write(dir .. "/scalable/places/user-trash-full.svg", sym)
	write(dir .. "/scalable/apps/kde.svg", sym)
end

write(kde_dir .. "/plasma/desktoptheme/synth/widgets/panel-background.svg", panel_svg(false))
write(kde_dir .. "/plasma/desktoptheme/synth/solid/widgets/panel-background.svg", panel_svg(true))
write(kde_dir .. "/plasma/desktoptheme/synth/widgets/tasks.svg", tasks_svg)
write(kde_dir .. "/plasma/desktoptheme/synth/colors",
	"[Colors:Window]\nForegroundNormal=17,34,51\nBackgroundNormal=204,221,238\n" ..
	"[Colors:Selection]\nBackgroundNormal=10,20,30\nForegroundNormal=240,245,250\n")
write(kde_dir .. "/plasma/desktoptheme/synth/plasmarc", "[BlurBehindEffect]\nenabled=true\n[SynthMarker]\nvalue=42\n")

write(kde_dir .. "/plasma/look-and-feel/org.example.synth/contents/defaults",
	"[plasmarc][Theme]\nname=synth\n[kdeglobals][General]\nColorScheme=SynthColor\n[kdeglobals][Icons]\nTheme=synth-icons\n")

write(kde_dir .. "/color-schemes/SynthColor.colors",
	"[Colors:Window]\nForegroundNormal=17,34,51\nBackgroundNormal=204,221,238\n" ..
	"[Colors:Selection]\nBackgroundNormal=10,20,30\nForegroundNormal=240,245,250\n")
write(kde_dir .. "/color-schemes/SynthAlt.colors",
	"[Colors:Window]\nForegroundNormal=250,10,20\nBackgroundNormal=12,34,56\n" ..
	"[Colors:Selection]\nBackgroundNormal=90,80,70\nForegroundNormal=255,255,255\n")

seed_icon_dir(kde_dir .. "/icons/synth-icons", "SynthIcons")

local function aurorae_svg(c1, c2)
	return string.format('<svg xmlns="http://www.w3.org/2000/svg" width="30" height="20">' ..
		'<rect id="active-center" x="0" y="0" width="30" height="20" fill="%s"/>' ..
		'<rect id="hover-center" x="0" y="0" width="30" height="20" fill="%s"/></svg>', c1, c2)
end
write(kde_dir .. "/aurorae/themes/synth-deco/synth-decorc", "[General]\nButtonWidth=30\nButtonHeight=20\n")
write(kde_dir .. "/aurorae/themes/synth-deco/close.svg", aurorae_svg("#cc1122", "#ff3344"))
write(kde_dir .. "/aurorae/themes/synth-deco/minimize.svg", aurorae_svg("#ddaa00", "#ffcc22"))
write(kde_dir .. "/aurorae/themes/synth-deco/maximize.svg", aurorae_svg("#11aa33", "#33dd55"))

local initial_panel_json = [[{
  "background": [0.9, 0.9, 0.9],
  "text": [0.1, 0.1, 0.1],
  "selection": [0.2, 0.4, 0.8],
  "selectionText": [1, 1, 1],
  "thickness": 52,
  "floating": true,
  "opacityMode": "translucent",
  "integrated": true,
  "clock": {
    "format": "HH:mm",
    "seconds": false
  },
  "fontSize": 14,
  "fullscreenReveal": true,
  "customViews": ["one", "two"],
  "blurStrength": 0.75,
  "customExtra": {
    "nested": [1, 2, 3],
    "flag": false
  }
}
]]
write(cfg_dir .. "/panel.json", initial_panel_json)

local function run_mak4(subargs, extra_env)
	local env = string.format(
		"env HOME=%s PATH=%s MAK4_ROOT=%s MAK4_DATA_DIR=%s MAK4_CONFIG_DIR=%s MAK4_VENDOR_DIR='' MAK4_TASKS_FRAME_MIN=24 MAK4_TASKS_FRAME_MAX=26 %s",
		quote(empty_home), quote(base_path), quote(stage_root),
		quote(data_dir), quote(cfg_dir), extra_env or "")
	return capture(env .. " " .. quote(stage_root .. "/build/mak4") .. " " .. subargs .. " 2>&1")
end

-- 1. Default status and list commands
local ok_def, out_def = run_mak4("theme")
local ok_st, out_st = run_mak4("theme status")
check(ok_def and
	out_def:match("Assets: .-%(bundled%)") ~= nil and
	count_lines(out_def) == 6 and
	out_def:match("Panel config:") == nil and
	out_def:match("  panel:") == nil,
	"mak4 theme defaults to compact status showing bundled assets")
check(ok_st and out_def == out_st, "mak4 theme status matches mak4 theme")

local ok_stv, out_stv = run_mak4("theme status --verbose")
local ok_stvs, out_stvs = run_mak4("theme -v status")
local ok_stve, out_stve = run_mak4("theme status", "MAK4_VERBOSE=1")
local ok_stv0, out_stv0 = run_mak4("theme status", "MAK4_VERBOSE=0")
check(ok_stv and ok_stvs and ok_stve and
	out_stv == out_stvs and out_stv == out_stve and
	out_stv:match("  panel: ") ~= nil and
	out_stv:match("Panel config: ") ~= nil and
	out_stv:match("  background: ") ~= nil and
	out_stv:match("  text: ") ~= nil and
	out_stv:match("  selection: ") ~= nil and
	out_stv:match("  selectionText: ") ~= nil and
	ok_stv0 and out_stv0 == out_st,
	"mak4 theme status --verbose/-v/MAK4_VERBOSE=1 shows full paths and panel colors; MAK4_VERBOSE=0 stays compact")

local ok_ls, out_ls = run_mak4("theme list")
check(ok_ls and
	count_lines(out_ls) == 5 and
	out_ls:match("%(none%)") == nil and
	out_ls:match("Presets: oxygen %[downloadable%], breeze %[downloadable%], breeze%-dark %[downloadable%]") ~= nil and
	out_ls:match("Look%-and%-Feel: org%.example%.synth") ~= nil and
	out_ls:match("Desktop themes: synth") ~= nil and
	out_ls:match("Color schemes: SynthAlt, SynthColor") ~= nil and
	out_ls:match("Aurorae decorations: synth%-deco") ~= nil,
	"mak4 theme list prints compact comma-separated presets, LNF, desktop themes, color schemes, and aurorae decorations")

local empty_data = root .. "/empty-data"
mkdir_p(empty_data)
local ok_lse, out_lse = capture(string.format(
	"env HOME=%s PATH=%s XDG_DATA_HOME='' MAK4_ROOT=%s MAK4_DATA_DIR=%s MAK4_CONFIG_DIR=%s MAK4_VENDOR_DIR='' %s theme list 2>&1",
	quote(empty_home), quote(base_path), quote(stage_root), quote(empty_data),
	quote(cfg_dir), quote(stage_root .. "/build/mak4")))
check(ok_lse and
	count_lines(out_lse) == 1 and
	out_lse:match("^Presets: ") ~= nil and
	out_lse:match("%(none%)") == nil,
	"mak4 theme list omits empty sections completely")

-- 2. Switch to Look-and-Feel with --no-reload and poisoned make/cc
local ok_sw, out_sw = run_mak4("theme org.example.synth --no-reload")
check(ok_sw and
	out_sw:match("POISON:") == nil and
	count_lines(out_sw) <= 3 and
	out_sw:match("Switched theme to org%.example%.synth%.") ~= nil and
	out_sw:match(": 9 sizes") == nil and
	out_sw:match("Exported four directional") == nil,
	"mak4 theme org.example.synth --no-reload succeeds concisely without invoking make, cc, or noisy exporter logs")

for _, rel in ipairs({
	"assets/panel/pieces.tsv",
	"assets/panel/solid/pieces.tsv",
	"assets/panel/plasmarc",
	"assets/dock/pieces.tsv",
	"assets/tasks/pieces.tsv",
	"assets/tasks/frames/normal-32x24@2.png",
	"assets/buttons/close_active@2x.png",
	"assets/tray/colors",
	"assets/icons/places/folder/256.png",
	"assets/icons/apps/kde/256.png",
}) do
	check(read_all(data_dir .. "/" .. rel) ~= nil, "exported runtime file " .. rel)
end
check((read_all(data_dir .. "/assets/panel/plasmarc") or ""):match("SynthMarker") ~= nil, "panel plasmarc copied from theme")
check((read_all(data_dir .. "/assets/tray/colors") or ""):match("text=17,34,51") ~= nil, "tray colors match active theme")

local pjson_after = read_all(cfg_dir .. "/panel.json") or ""
local function near_rgb(key, r, g, b)
	local a, c, d = pjson_after:match('"' .. key .. '"%s*:%s*%[%s*([%d%.eE+-]+)%s*,%s*([%d%.eE+-]+)%s*,%s*([%d%.eE+-]+)%s*%]')
	a, c, d = tonumber(a), tonumber(c), tonumber(d)
	return a and math.abs(a - r / 255) < 0.002 and math.abs(c - g / 255) < 0.002 and math.abs(d - b / 255) < 0.002
end
check(near_rgb("background", 204, 221, 238) and
	near_rgb("text", 17, 34, 51) and
	near_rgb("selection", 10, 20, 30) and
	near_rgb("selectionText", 240, 245, 250),
	"panel.json colors updated to SynthColor RGB values")
check(pjson_after:match('"thickness"%s*:%s*52') ~= nil and
	pjson_after:match('"floating"%s*:%s*true') ~= nil and
	pjson_after:match('"opacityMode"%s*:%s*"translucent"') ~= nil and
	pjson_after:match('"integrated"%s*:%s*true') ~= nil and
	pjson_after:match('"format"%s*:%s*"HH:mm"') ~= nil and
	pjson_after:match('"seconds"%s*:%s*false') ~= nil and
	pjson_after:match('"fontSize"%s*:%s*14') ~= nil and
	pjson_after:match('"fullscreenReveal"%s*:%s*true') ~= nil and
	pjson_after:match('"customViews"%s*:%s*%[%s*"one"%s*,%s*"two"%s*%]') ~= nil and
	pjson_after:match('"blurStrength"%s*:%s*0%.75') ~= nil and
	pjson_after:match('"flag"%s*:%s*false') ~= nil,
	"panel.json preserves every non-color key cleanly")

local ok_st2, out_st2 = run_mak4("theme status")
check(ok_st2 and
	count_lines(out_st2) == 6 and
	out_st2:match("Assets: " .. data_dir:gsub("[%(%)%.%%%+%-%*%?%[%]%^%$]", "%%%1") .. "/assets %(user%)") ~= nil and
	out_st2:match("Look%-and%-Feel: org%.example%.synth") ~= nil and
	out_st2:match("Plasma theme: synth") ~= nil and
	out_st2:match("Color scheme: SynthColor") ~= nil and
	out_st2:match("Icon theme: synth%-icons") ~= nil and
	out_st2:match("  panel:") == nil and
	out_st2:match("Panel config:") == nil,
	"mak4 theme status reports compact user asset dir and active theme metadata after switch")

local ok_st2v, out_st2v = run_mak4("theme status --verbose")
check(ok_st2v and
	out_st2v:match("  panel: ") ~= nil and
	out_st2v:match("Panel config: ") ~= nil,
	"mak4 theme status --verbose prints role paths and panel config after switch")

local ok_swv, out_swv = run_mak4("theme org.example.synth --no-reload --verbose")
check(ok_swv and
	out_swv:match("Exported four directional") ~= nil and
	out_swv:match(": 9 sizes") ~= nil and
	out_swv:match("Switched theme to org%.example%.synth %(") ~= nil,
	"mak4 theme org.example.synth --no-reload --verbose prints exporter output and asset path")

-- 3. Color-scheme-only switch updates panel.json and tray/colors while keeping non-color keys
local ok_alt = select(1, run_mak4("theme SynthAlt --no-reload"))
pjson_after = read_all(cfg_dir .. "/panel.json") or ""
check(ok_alt and
	near_rgb("background", 12, 34, 56) and
	near_rgb("text", 250, 10, 20) and
	near_rgb("selection", 90, 80, 70) and
	near_rgb("selectionText", 255, 255, 255) and
	pjson_after:match('"thickness"%s*:%s*52') ~= nil and
	(read_all(data_dir .. "/assets/tray/colors") or ""):match("text=250,10,20") ~= nil,
	"color-scheme-only switch updates panel.json and tray/colors while preserving non-color config")

-- 4. Aurorae decoration export generates all 80 PNGs
local ok_dec = select(1, run_mak4("theme synth --decoration synth-deco --no-reload"))
local btn_cnt = 0
for _, kind in ipairs({ "close", "minimize", "maximize", "restore" }) do
	for _, state in ipairs({ "active", "inactive", "hover", "pressed", "disabled" }) do
		for _, dark in ipairs({ "", "_dark" }) do
			for _, scale in ipairs({ "1x", "2x" }) do
				if read_all(string.format("%s/assets/buttons/%s_%s%s@%s.png", data_dir, kind, state, dark, scale)) then
					btn_cnt = btn_cnt + 1
				end
			end
		end
	end
end
check(ok_dec and btn_cnt == 80, "aurorae --decoration switch exports all 80 button PNGs")
local ok_stdec, out_stdec = run_mak4("theme status")
check(ok_stdec and count_lines(out_stdec) == 7 and out_stdec:match("Decoration: ") ~= nil and out_stdec:match("Panel config:") == nil,
	"mak4 theme status includes Decoration line when set while remaining compact")

-- 5. Reload hook via fake MAK4_SELF
local fake_log = root .. "/reload.log"
local fake_self = root .. "/fake-mak4"
write(fake_self, string.format("#!/bin/sh\necho \"noisy stdout $*\"\necho \"noisy stderr $*\" >&2\necho \"$*\" >> %s\n", quote(fake_log)))
assert(run("chmod +x " .. quote(fake_self)))

local function run_switch_script(args, extra_env)
	local env = string.format(
		"env HOME=%s PATH=%s MAK4_ROOT=%s MAK4_DATA_DIR=%s MAK4_CONFIG_DIR=%s MAK4_VENDOR_DIR='' MAK4_SELF=%s MAK4_TASKS_FRAME_MIN=24 MAK4_TASKS_FRAME_MAX=26 %s",
		quote(empty_home), quote(base_path), quote(stage_root),
		quote(data_dir), quote(cfg_dir), quote(fake_self), extra_env or "")
	return capture(env .. " luajit " .. quote(stage_root .. "/src/theme-switch.lua") .. " " .. args .. " 2>&1")
end

os.remove(fake_log)
local ok_rel, out_rel = run_switch_script("synth")
check(ok_rel and
	read_all(fake_log) == "off\non\n" and
	count_lines(out_rel) == 1 and
	out_rel:match("^Switched theme to synth %(reloaded%)%.\n?$") ~= nil and
	out_rel:match("noisy") == nil,
	"switch without --no-reload invokes mak4 off/on, suppresses reload noise, and prints concise reloaded line")

os.remove(fake_log)
local ok_nrel = select(1, run_switch_script("synth --no-reload"))
check(ok_nrel and read_all(fake_log) == nil, "switch with --no-reload skips mak4 off/on")

os.remove(fake_log)
local ok_enrel = select(1, run_switch_script("synth", "MAK4_THEME_NO_RELOAD=1"))
check(ok_enrel and read_all(fake_log) == nil, "switch with MAK4_THEME_NO_RELOAD=1 skips mak4 off/on")

local fail_off_self = root .. "/fail-off-mak4"
write(fail_off_self, "#!/bin/sh\necho \"RELOAD_OFF_DIAG\"\necho \"RELOAD_OFF_ERR\" >&2\nexit 1\n")
assert(run("chmod +x " .. quote(fail_off_self)))
local ok_fo, out_fo, err_fo = capture_split(string.format(
	"env HOME=%s PATH=%s MAK4_ROOT=%s MAK4_DATA_DIR=%s MAK4_CONFIG_DIR=%s MAK4_VENDOR_DIR='' MAK4_SELF=%s MAK4_TASKS_FRAME_MIN=24 MAK4_TASKS_FRAME_MAX=26 luajit %s synth",
	quote(empty_home), quote(base_path), quote(stage_root), quote(data_dir), quote(cfg_dir),
	quote(fail_off_self), quote(stage_root .. "/src/theme-switch.lua")))
check(not ok_fo and
	out_fo == "" and
	err_fo:match("RELOAD_OFF_DIAG") ~= nil and
	err_fo:match("RELOAD_OFF_ERR") ~= nil and
	err_fo:match("reload failed during mak4 off") ~= nil,
	"failing mak4 off surfaces captured diagnostic output on stderr")

local fail_on_self = root .. "/fail-on-mak4"
write(fail_on_self, "#!/bin/sh\nif [ \"$1\" = \"on\" ]; then echo \"RELOAD_ON_DIAG\" >&2; exit 1; fi\nexit 0\n")
assert(run("chmod +x " .. quote(fail_on_self)))
local ok_fon, out_fon, err_fon = capture_split(string.format(
	"env HOME=%s PATH=%s MAK4_ROOT=%s MAK4_DATA_DIR=%s MAK4_CONFIG_DIR=%s MAK4_VENDOR_DIR='' MAK4_SELF=%s MAK4_TASKS_FRAME_MIN=24 MAK4_TASKS_FRAME_MAX=26 luajit %s synth",
	quote(empty_home), quote(base_path), quote(stage_root), quote(data_dir), quote(cfg_dir),
	quote(fail_on_self), quote(stage_root .. "/src/theme-switch.lua")))
check(not ok_fon and
	out_fon == "" and
	err_fon:match("RELOAD_ON_DIAG") ~= nil and
	err_fon:match("reload failed during mak4 on") ~= nil,
	"failing mak4 on surfaces captured diagnostic output on stderr")

-- 6. Mock curl tarball fetch for breeze-dark (breeze tarball has colors/ only, no lookandfeel/)
local dl_pkg = root .. "/dl-pkg"
local dl_tar = root .. "/dl-tar"
mkdir_p(dl_tar)
write(dl_pkg .. "/libplasma-v6.4.6/src/desktoptheme/breeze/widgets/panel-background.svg", panel_svg(false))
write(dl_pkg .. "/libplasma-v6.4.6/src/desktoptheme/breeze/solid/widgets/panel-background.svg", panel_svg(true))
write(dl_pkg .. "/libplasma-v6.4.6/src/desktoptheme/breeze/widgets/tasks.svg", tasks_svg)
write(dl_pkg .. "/libplasma-v6.4.6/src/desktoptheme/breeze/plasmarc", "[BlurBehindEffect]\nenabled=true\n")
write(dl_pkg .. "/libplasma-v6.4.6/src/desktoptheme/breeze/colors",
	"[Colors:Window]\nForegroundNormal=35,38,41\nBackgroundNormal=239,240,241\n")
write(dl_pkg .. "/libplasma-v6.4.6/src/desktoptheme/breeze-dark/colors",
	"[Colors:Window]\nForegroundNormal=252,252,252\nBackgroundNormal=32,35,38\n[Colors:Selection]\nBackgroundNormal=61,174,233\n")
write(dl_pkg .. "/breeze-v6.4.6/colors/BreezeDark.colors",
	"[Colors:Window]\nForegroundNormal=252,252,252\nBackgroundNormal=32,35,38\n[Colors:Selection]\nBackgroundNormal=61,174,233\n")

local bi_top = dl_pkg .. "/breeze-icons-test"
write(bi_top .. "/COPYING-ICONS", "LGPL\n")
write(bi_top .. "/icons/breeze.theme.in", "[Icon Theme]\nName=Breeze\n")
write(bi_top .. "/icons/breeze-dark.theme.in", "[Icon Theme]\nName=Breeze Dark\nInherits=breeze,hicolor\n")
write(bi_top .. "/icons/commonthemeinfo.theme.in",
	"Directories=22x22/status,scalable/places,scalable/apps\n" ..
	"[22x22/status]\nSize=22\nType=Fixed\n" ..
	"[scalable/places]\nSize=48\nType=Scalable\nMinSize=16\nMaxSize=256\n" ..
	"[scalable/apps]\nSize=48\nType=Scalable\nMinSize=16\nMaxSize=256\n")
local sym = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 22 22"><rect x="2" y="2" width="18" height="18" class="ColorScheme-Text" fill="currentColor"/></svg>'
for _, nm in ipairs(tray_names) do
	write(bi_top .. "/icons/22x22/status/" .. nm .. "-symbolic.svg", sym)
end
write(bi_top .. "/icons/scalable/places/folder.svg", sym)
write(bi_top .. "/icons/scalable/places/user-trash.svg", sym)
write(bi_top .. "/icons/scalable/places/user-trash-full.svg", sym)
write(bi_top .. "/icons/scalable/apps/kde.svg", sym)

assert(run("tar -czf " .. quote(dl_tar .. "/libplasma.tar.gz") .. " -C " .. quote(dl_pkg) .. " libplasma-v6.4.6"))
assert(run("tar -czf " .. quote(dl_tar .. "/breeze.tar.gz") .. " -C " .. quote(dl_pkg) .. " breeze-v6.4.6"))
assert(run("tar -czf " .. quote(dl_tar .. "/breeze-icons.tar.gz") .. " -C " .. quote(dl_pkg) .. " breeze-icons-test"))

write(poison_bin .. "/curl", string.format([=[#!/bin/sh
out=""
url=""
while [ "$#" -gt 0 ]; do
	case "$1" in
	-o) out="$2"; shift 2 ;;
	http://*|https://*) url="$1"; shift ;;
	*) shift ;;
	esac
done
case "$url" in
*libplasma*) src=%s/libplasma.tar.gz ;;
*breeze-icons*) src=%s/breeze-icons.tar.gz ;;
*breeze*) src=%s/breeze.tar.gz ;;
*) echo "unexpected curl url: $url" >&2; exit 1 ;;
esac
cp "$src" "$out"
]=], quote(dl_tar), quote(dl_tar), quote(dl_tar)))
assert(run("chmod +x " .. quote(poison_bin .. "/curl")))

local dl_data = root .. "/dl-data"
local dl_cfg = root .. "/dl-cfg"
write(dl_cfg .. "/panel.json", initial_panel_json)
local ok_dl, out_dl = capture(string.format(
	"env HOME=%s PATH=%s MAK4_ROOT=%s MAK4_DATA_DIR=%s MAK4_CONFIG_DIR=%s MAK4_VENDOR_DIR='' MAK4_TASKS_FRAME_MIN=24 MAK4_TASKS_FRAME_MAX=26 %s theme breeze-dark --no-reload 2>&1",
	quote(empty_home), quote(base_path), quote(stage_root), quote(dl_data),
	quote(dl_cfg), quote(stage_root .. "/build/mak4")))
check(ok_dl and
	out_dl:match("Switched theme to breeze%-dark%.") ~= nil and
	read_all(dl_data .. "/kde/plasma/desktoptheme/breeze-dark/colors") ~= nil and
	read_all(dl_data .. "/kde/color-schemes/BreezeDark.colors") ~= nil and
	read_all(dl_data .. "/kde/icons/breeze-dark/index.theme") ~= nil and
	read_all(dl_data .. "/assets/panel/pieces.tsv") ~= nil and
	(read_all(dl_data .. "/assets/tray/colors") or ""):match("text=252,252,252") ~= nil and
	read_all(dl_data .. "/assets/icons/places/folder/256.png") ~= nil,
	"mock curl tarball download extracts breeze-dark into data_dir/kde and exports assets")

local ok_dlst, out_dlst = capture(string.format(
	"env HOME=%s PATH=%s MAK4_ROOT=%s MAK4_DATA_DIR=%s MAK4_CONFIG_DIR=%s MAK4_VENDOR_DIR='' %s theme status 2>&1",
	quote(empty_home), quote(base_path), quote(stage_root), quote(dl_data),
	quote(dl_cfg), quote(stage_root .. "/build/mak4")))
check(ok_dlst and
	out_dlst:match("Theme: breeze%-dark") ~= nil and
	out_dlst:match("Look%-and%-Feel: org%.kde%.breezedark%.desktop") ~= nil,
	"mak4 theme status succeeds cleanly on breeze-dark without look-and-feel directory")

local ok_dlls, out_dlls = capture(string.format(
	"env HOME=%s PATH=%s XDG_DATA_HOME='' MAK4_ROOT=%s MAK4_DATA_DIR=%s MAK4_CONFIG_DIR=%s MAK4_VENDOR_DIR='' %s theme list 2>&1",
	quote(empty_home), quote(base_path), quote(stage_root), quote(dl_data),
	quote(dl_cfg), quote(stage_root .. "/build/mak4")))
check(ok_dlls and
	out_dlls:match("breeze%-dark %[installed%]") ~= nil and
	out_dlls:match("Look%-and%-Feel:") == nil and
	out_dlls:match("Aurorae decorations:") == nil,
	"mak4 theme list shows breeze-dark [installed] and omits empty LNF/Aurorae sections")

write(poison_bin .. "/curl", "#!/bin/sh\necho \"POISON:curl $*\" >&2\nexit 99\n")
assert(run("chmod +x " .. quote(poison_bin .. "/curl")))

local ok_dl2, out_dl2 = capture(string.format(
	"env HOME=%s PATH=%s MAK4_ROOT=%s MAK4_DATA_DIR=%s MAK4_CONFIG_DIR=%s MAK4_VENDOR_DIR='' MAK4_TASKS_FRAME_MIN=24 MAK4_TASKS_FRAME_MAX=26 %s theme breeze-dark --no-reload 2>&1",
	quote(empty_home), quote(base_path), quote(stage_root), quote(dl_data),
	quote(dl_cfg), quote(stage_root .. "/build/mak4")))
check(ok_dl2 and
	out_dl2:match("POISON:curl") == nil and
	out_dl2:match("Downloading ") == nil and
	count_lines(out_dl2) == 1 and
	out_dl2:match("^Switched theme to breeze%-dark%.\n?$") ~= nil,
	"second breeze-dark switch succeeds offline with zero curl invocation and concise 1-line output")

-- 7. Unknown theme error preserves existing assets and panel.json
local snap_panel = read_all(cfg_dir .. "/panel.json")
local snap_tray = read_all(data_dir .. "/assets/tray/colors")
local ok_bad = select(1, run_mak4("theme nonexistent-theme-xyz --no-reload"))
check(not ok_bad and
	read_all(cfg_dir .. "/panel.json") == snap_panel and
	read_all(data_dir .. "/assets/tray/colors") == snap_tray,
	"unknown theme exits non-zero and leaves existing assets and panel.json unchanged")

-- 8. Regression test for src/theme-export.lua:295 (TSV 3rd-column match with no item args)
local tsv_root = root .. "/tsv-root"
mkdir_p(tsv_root)
assert(run("ln -s " .. quote(pwd .. "/build") .. " " .. quote(tsv_root .. "/build")))
assert(run("ln -s " .. quote(pwd .. "/src") .. " " .. quote(tsv_root .. "/src")))
write(tsv_root .. "/themes/synth-icons.tsv",
	"# comment line\n" ..
	"# col1\tcol2\tcol3\n" ..
	"app\tExampleApp\tplaces/folder\textra-col\n" ..
	"folder\t/Users/example\tplaces/user-trash\n")
local tsv_out = root .. "/tsv-out"
local ok_tsv, out_tsv = capture(string.format(
	"env HOME=%s MAK4_BUILT=1 MAK4_ROOT=%s MAK4_DATA_DIR=%s MAK4_VENDOR_DIR='' luajit %s icons --root %s --data-dir %s --icon-theme synth-icons --out %s 2>&1",
	quote(empty_home), quote(tsv_root), quote(data_dir),
	quote(tsv_root .. "/src/theme-export.lua"), quote(tsv_root), quote(data_dir), quote(tsv_out)))
check(ok_tsv and
	read_all(tsv_out .. "/places/folder/256.png") ~= nil and
	read_all(tsv_out .. "/places/user-trash/256.png") ~= nil,
	"theme-export.lua icons without positional args extracts col3 from TSV with comments and extra columns")

-- 9. Failing exporter surfaces captured error output on stderr and cleans up stage
local bad_root = root .. "/bad-root"
mkdir_p(bad_root .. "/build")
for _, sub in ipairs({ "src", "config", "themes" }) do
	assert(run("ln -s " .. quote(pwd .. "/" .. sub) .. " " .. quote(bad_root .. "/" .. sub)))
end
for _, bin_name in ipairs({ "mak4", "tasks-export", "buttons-export", "aurorae-export", "icon-lookup", "svg-filter" }) do
	assert(run("ln -s " .. quote(pwd .. "/build/" .. bin_name) .. " " .. quote(bad_root .. "/build/" .. bin_name)))
end
write(bad_root .. "/build/panel-export", "#!/bin/sh\necho \"EXPORTER_DIAG_BOOM\" >&2\nexit 1\n")
assert(run("chmod +x " .. quote(bad_root .. "/build/panel-export")))
local bad_data = root .. "/bad-data"
local bad_cfg = root .. "/bad-cfg"
mkdir_p(bad_data)
assert(run("ln -s " .. quote(kde_dir) .. " " .. quote(bad_data .. "/kde")))
write(bad_cfg .. "/panel.json", initial_panel_json)
local ok_bexp, out_bexp, err_bexp = capture_split(string.format(
	"env HOME=%s PATH=%s MAK4_ROOT=%s MAK4_DATA_DIR=%s MAK4_CONFIG_DIR=%s MAK4_VENDOR_DIR='' %s theme org.example.synth --no-reload",
	quote(empty_home), quote(base_path), quote(bad_root), quote(bad_data),
	quote(bad_cfg), quote(bad_root .. "/build/mak4")))
local _, st_left = capture("ls -A " .. quote(bad_data .. "/assets") .. " 2>/dev/null || true")
check(not ok_bexp and
	out_bexp == "" and
	err_bexp:match("EXPORTER_DIAG_BOOM") ~= nil and
	err_bexp:match("panel%-export failed") ~= nil and
	st_left:match("%.stage%.") == nil,
	"failing exporter surfaces captured stderr diagnostics and removes staging directory")

run("rm -rf " .. quote(root))
os.exit(failed)
