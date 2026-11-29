#!/usr/bin/env luajit
-- Exports KDE icon themes and symbolic tray artwork into assets/icons and
-- assets/tray (or --out DIR) using build/icon-lookup, build/svg-filter,
-- rsvg-convert, and sips.

local function die(msg) io.stderr:write("theme-export: " .. msg .. "\n"); os.exit(1) end
local function quote(s) return "'" .. tostring(s):gsub("'", "'\\''") .. "'" end
local function nonempty(s) return s and s ~= "" and s or nil end
local function trim(s) return (s:gsub("^%s+", ""):gsub("%s+$", "")) end
local function dirname(path) return path:match("^(.*)/[^/]+$") or "." end
local function run(cmd) local rc = os.execute(cmd); return rc == true or rc == 0 end
local function dir_exists(p) return nonempty(p) ~= nil and run("test -d " .. quote(p)) end
local function abs_path(root, p) return nonempty(p) and (p:sub(1, 1) == "/" and p or (root .. "/" .. p)) or nil end
local function file_exists(path) local f = nonempty(path) and io.open(path, "r"); if f then f:close(); return true end; return false end
local function read_all(path) local f = io.open(path, "rb"); if not f then return nil end; local s = f:read("*a"); f:close(); return s end
local function write_text(path, text) local f = assert(io.open(path, "w")); f:write(text); f:close() end
local function capture_line(cmd) local p = io.popen(cmd); if not p then return nil end; local l, ok = p:read("*l"), p:close(); return (ok == true or ok == 0) and l or nil end

local function first_existing_sfx(suffix, ...)
	for i = 1, select("#", ...) do
		local p = select(i, ...)
		if p and file_exists(suffix and (p .. suffix) or p) then return p end
	end
end
local function first_existing(...) return first_existing_sfx(nil, ...) end

local function first_existing_list(suffix, list)
	for _, p in ipairs(list) do
		if p and file_exists(suffix and (p .. suffix) or p) then return p end
	end
end

local function default_root()
	local env = nonempty(os.getenv("MAK4_ROOT"))
	if env then return env end
	local d = dirname(arg[0] or "src/theme-export.lua")
	return (d == "." or d == "src") and "." or d:match("/src$") and d:sub(1, -5) or "."
end

local function default_data_dir()
	local env, xdg, home = nonempty(os.getenv("MAK4_DATA_DIR")), nonempty(os.getenv("XDG_DATA_HOME")), nonempty(os.getenv("HOME"))
	return env or (xdg and (xdg .. "/mak4")) or (home and (home .. "/.local/share/mak4")) or nil
end

local function find_vendor(root)
	local env = os.getenv("MAK4_VENDOR_DIR")
	if env ~= nil then
		return (env ~= "" and env ~= "none" and dir_exists(env)) and env or nil
	end
	local local_vendor = root .. "/vendor"
	if dir_exists(local_vendor) then return local_vendor end
	local cmd = "cd " .. quote(root) ..
		" && c=$(git rev-parse --git-common-dir 2>/dev/null)" ..
		" && [ -n \"$c\" ] && [ -d \"$c/../vendor\" ]" ..
		" && printf '%s/vendor\\n' \"$(cd \"$c/..\" && pwd)\""
	local p = capture_line(cmd)
	return dir_exists(p) and p or nil
end

local function kde_search_dirs(opts)
	local dirs, seen = {}, {}
	local function add(d)
		if nonempty(d) and not seen[d] then
			seen[d] = true
			dirs[#dirs + 1] = d
		end
	end
	if nonempty(opts.data_dir) then
		add(opts.data_dir .. "/kde")
		add(opts.data_dir)
	end
	local xdg = nonempty(os.getenv("XDG_DATA_HOME"))
	local home = nonempty(os.getenv("HOME"))
	local base = xdg or (home and (home .. "/.local/share"))
	if base then
		add(base .. "/mak4/kde")
		add(base .. "/mak4")
		add(base)
	end
	add("/opt/homebrew/share")
	add("/usr/local/share")
	local installed_share = opts.root .. "/../../share/mak4"
	if dir_exists(installed_share) then add(installed_share) end
	return dirs
end

local function read_ini_value(path, want_group, want_key)
	local text, group = read_all(path), ""
	if not text then return nil end
	for line in text:gmatch("[^\r\n]+") do
		local g = line:match("^%[(.*)%]$")
		if g then group = g
		elseif group == want_group then
			local k, v = line:match("^([^=]+)=(.*)$")
			if k and trim(k) == want_key then return trim(v) end
		end
	end
end

local function resolve_lnf(search_dirs, vendor, lnf, group, key)
	if not nonempty(lnf) then return nil end
	for _, d in ipairs(search_dirs) do
		local v = read_ini_value(d .. "/plasma/look-and-feel/" .. lnf .. "/contents/defaults", group, key)
		if v then return v end
	end
	if vendor then
		local v = read_ini_value(vendor .. "/oxygen/lookandfeel/" .. lnf .. "/contents/defaults", group, key)
		if v then return v end
	end
	return nil
end

local function parse_args()
	local flag_map = {
		["--root"] = "root", ["--data-dir"] = "data_dir", ["--theme"] = "theme", ["--icon-theme"] = "icon_theme",
		["--color-scheme"] = "color_scheme", ["--plasma-dir"] = "plasma_dir", ["--icon-dir"] = "icon_dir",
		["--colors"] = "cli_color_file", ["--out"] = "out",
	}
	local mak4_cs, env_cs = nonempty(os.getenv("MAK4_COLOR_SCHEME")), nonempty(os.getenv("COLOR_SCHEME"))
	local opts = {
		root = default_root(), data_dir = default_data_dir(),
		theme = nonempty(os.getenv("MAK4_THEME")) or nonempty(os.getenv("PLASMA_THEME")),
		icon_theme = nonempty(os.getenv("MAK4_ICON_THEME")) or nonempty(os.getenv("ICON_THEME")),
		color_scheme = mak4_cs or env_cs, explicit_scheme = mak4_cs, env_color_scheme = env_cs,
		plasma_dir = nonempty(os.getenv("PLASMA_DIR")), icon_dir = nonempty(os.getenv("ICON_DIR")),
		env_color_file = nonempty(os.getenv("COLOR_FILE")), items = {},
	}
	local mode, i = nil, 1
	while i <= #arg do
		local a = arg[i]
		if not mode and (a == "icons" or a == "tray" or a == "all") then mode = a
		elseif flag_map[a] and i < #arg then
			i = i + 1; opts[flag_map[a]] = arg[i]
			if a == "--color-scheme" then opts.explicit_scheme = arg[i] end
		elseif a == "-h" or a == "--help" then
			io.stdout:write("usage: luajit src/theme-export.lua {icons|tray|all} [options] [CATEGORY/NAME...]\n"); os.exit(0)
		elseif a:sub(1, 2) == "--" then die("unknown option: " .. a)
		else opts.items[#opts.items + 1] = a end
		i = i + 1
	end
	if not mode then die("usage: luajit src/theme-export.lua {icons|tray|all} [options] [CATEGORY/NAME...]") end
	opts.vendor = find_vendor(opts.root)
	opts.search_dirs = kde_search_dirs(opts)
	local lnf = os.getenv("MAK4_LOOK_AND_FEEL")
	opts.theme = nonempty(opts.theme) or resolve_lnf(opts.search_dirs, opts.vendor, lnf, "plasmarc][Theme", "name") or "oxygen"
	opts.icon_theme = nonempty(opts.icon_theme) or resolve_lnf(opts.search_dirs, opts.vendor, lnf, "kdeglobals][Icons", "Theme") or "oxygen"
	opts.color_scheme = nonempty(opts.color_scheme) or resolve_lnf(opts.search_dirs, opts.vendor, lnf, "kdeglobals][General", "ColorScheme")
	return mode, opts
end

local function ensure_tools(root)
	local built = nonempty(os.getenv("MAK4_BUILT")) or file_exists(root .. "/.installed")
	for _, name in ipairs({ "icon-lookup", "svg-filter" }) do
		local bin = root .. "/build/" .. name
		if not run("test -x " .. quote(bin)) then
			if built or not run("make -s -C " .. quote(root) .. " build/" .. name) then
				die("missing build/" .. name)
			end
		end
	end
	if not run("command -v rsvg-convert >/dev/null 2>&1") then die("rsvg-convert is required (brew install librsvg)") end
	return root .. "/build/icon-lookup", root .. "/build/svg-filter"
end

local function resolve_icon_dir(opts)
	local oxy = (opts.icon_theme == "oxygen" or opts.icon_theme == "oxygen-icons")
	local cands = {}
	local function add(p) if p then cands[#cands + 1] = p end end
	add(abs_path(opts.root, opts.icon_dir))
	add(abs_path(opts.root, opts.icon_theme))
	for _, d in ipairs(opts.search_dirs) do
		add(d .. "/icons/" .. opts.icon_theme)
		if oxy then add(d .. "/icons/oxygen") end
	end
	if opts.vendor then
		add(opts.vendor .. "/" .. opts.icon_theme)
		add(opts.vendor .. "/icons/" .. opts.icon_theme)
		if oxy then add(opts.vendor .. "/oxygen-icons") end
	end
	add(opts.root .. "/" .. opts.icon_theme)
	if oxy then add(opts.root .. "/oxygen-icons") end
	return first_existing_list("/index.theme", cands) or die("icon theme not found: " .. opts.icon_theme)
end

local function lookup_basedirs(opts, icon_dir)
	local bases, seen = {}, {}
	local function add(d)
		if #bases < 7 and nonempty(d) and not seen[d] and dir_exists(d) then
			seen[d] = true
			bases[#bases + 1] = d
		end
	end
	if nonempty(opts.data_dir) then
		add(opts.data_dir .. "/kde/icons")
		add(opts.data_dir .. "/icons")
	end
	add(dirname(icon_dir))
	for _, d in ipairs(opts.search_dirs) do add(d .. "/icons") end
	if opts.vendor then add(opts.vendor) end
	return bases
end

local function lookup_cmd(lookup, bases, icon_dir, name, size)
	local parts = { quote(lookup) }
	for _, b in ipairs(bases) do parts[#parts + 1] = "-d"; parts[#parts + 1] = quote(b) end
	parts[#parts + 1] = quote(icon_dir); parts[#parts + 1] = quote(name); parts[#parts + 1] = tostring(size)
	return table.concat(parts, " ") .. " 2>/dev/null"
end

local function resolve_colors_file(opts)
	local function find_scheme(name)
		local cands = { abs_path(opts.root, name) }
		for _, d in ipairs(opts.search_dirs) do
			cands[#cands + 1] = d .. "/color-schemes/" .. name .. ".colors"
		end
		if opts.vendor then
			cands[#cands + 1] = opts.vendor .. "/oxygen/color-schemes/" .. name .. ".colors"
		end
		cands[#cands + 1] = opts.root .. "/oxygen/color-schemes/" .. name .. ".colors"
		return first_existing_list(nil, cands)
	end
	if nonempty(opts.cli_color_file) then
		return find_scheme(opts.cli_color_file) or die("color file not found: " .. opts.cli_color_file)
	end
	if nonempty(opts.explicit_scheme) then return find_scheme(opts.explicit_scheme) or die("color scheme not found: " .. opts.explicit_scheme) end
	local found
	if nonempty(opts.plasma_dir) then
		found = first_existing(abs_path(opts.root, opts.plasma_dir) .. "/colors")
	else
		local p = abs_path(opts.root, opts.theme)
		local cands = {}
		if p and dir_exists(p) then cands[#cands + 1] = p .. "/colors" end
		for _, d in ipairs(opts.search_dirs) do
			cands[#cands + 1] = d .. "/plasma/desktoptheme/" .. opts.theme .. "/colors"
		end
		if opts.vendor then
			cands[#cands + 1] = opts.vendor .. "/oxygen/desktoptheme/" .. opts.theme .. "/colors"
			cands[#cands + 1] = opts.vendor .. "/libplasma/src/desktoptheme/" .. opts.theme .. "/colors"
		end
		cands[#cands + 1] = opts.root .. "/oxygen/desktoptheme/" .. opts.theme .. "/colors"
		cands[#cands + 1] = opts.root .. "/libplasma/src/desktoptheme/" .. opts.theme .. "/colors"
		found = first_existing_list(nil, cands)
	end
	if found then return found end
	if nonempty(opts.env_color_file) then
		local ef = first_existing(abs_path(opts.root, opts.env_color_file))
		if ef then return ef end
	end
	if nonempty(opts.env_color_scheme) then
		local es = find_scheme(opts.env_color_scheme)
		if es then return es end
	end
	if nonempty(opts.color_scheme) then
		local cs = find_scheme(opts.color_scheme)
		if cs then return cs end
	end
	local ox_cands = {}
	for _, d in ipairs(opts.search_dirs) do
		ox_cands[#ox_cands + 1] = d .. "/plasma/desktoptheme/oxygen/colors"
	end
	if opts.vendor then ox_cands[#ox_cands + 1] = opts.vendor .. "/oxygen/desktoptheme/oxygen/colors" end
	ox_cands[#ox_cands + 1] = opts.root .. "/oxygen/desktoptheme/oxygen/colors"
	return first_existing_list(nil, ox_cands) or find_scheme("Oxygen")
end

local function rgb_to_hex(rgb, what)
	local r, g, b = rgb:match("^(%d+)%s*,%s*(%d+)%s*,%s*(%d+)$")
	if not r then die("bad " .. what .. ": " .. tostring(rgb)) end
	return string.format("#%02x%02x%02x", tonumber(r), tonumber(g), tonumber(b)), string.format("%d,%d,%d", tonumber(r), tonumber(g), tonumber(b))
end

local function copy_license(icon_dir, out_dir)
	local p = first_existing(icon_dir .. "/COPYING.LIB", icon_dir .. "/COPYING", icon_dir .. "/LICENSE")
	if p then run("cp " .. quote(p) .. " " .. quote(out_dir .. "/COPYING")) end
end
local function first_svg(dir, name) return first_existing(dir .. "/" .. name .. ".svgz", dir .. "/" .. name .. ".svg") end
local function render_svg(filter, src, tmp, dst, size)
	return run(quote(filter) .. " qt4 " .. quote(src) .. " >" .. quote(tmp)) and
	       run("rsvg-convert -w " .. size .. " -h " .. size .. " -o " .. quote(dst) .. " " .. quote(tmp))
end
local function scale_png(src, dst, size) return run("sips -z " .. size .. " " .. size .. " " .. quote(src) .. " --out " .. quote(dst) .. " >/dev/null") end

local function export_icons(opts, lookup, filter)
	local icon_dir = resolve_icon_dir(opts)
	local bases, out, list = lookup_basedirs(opts, icon_dir), opts.out or (opts.root .. "/assets/icons"), opts.items
	if #list == 0 then
		local seen, icon_name = {}, opts.icon_theme:gsub("/+$", ""):match("([^/]+)$") or opts.icon_theme
		list = {}
		local tcands = { opts.root .. "/themes/" .. icon_name .. ".tsv" }
		for _, d in ipairs(opts.search_dirs) do
			tcands[#tcands + 1] = d .. "/themes/" .. icon_name .. ".tsv"
		end
		local tp = first_existing_list(nil, tcands)
		local p = io.popen(tp and ("cat " .. quote(tp)) or ("cat " .. quote(opts.root) .. "/themes/*.tsv"))
		if p then
			for line in p:lines() do
				local col3 = not line:match("^#") and line:match("^[^\t]+\t[^\t]+\t([^\t\r\n]+)") or nil
				if col3 and not seen[col3] then seen[col3] = true; list[#list + 1] = col3 end
			end
			p:close()
		end
		table.sort(list)
	end
	local has_scalable, failed = dir_exists(icon_dir .. "/scalable"), false
	for _, item in ipairs(list) do
		local category, name = item:match("^([^/]+)/(.*)$")
		if not category then category, name = "", item end
		local dir = out .. "/" .. item
		run("rm -rf " .. quote(dir) .. " && mkdir -p " .. quote(dir))
		local tmp, made = dir .. "/.tmp.svg", 0
		for _, size in ipairs({ 16, 22, 32, 48, 64, 128, 256, 512, 1024 }) do
			local handled, dst = false, dir .. "/" .. size .. ".png"
			if has_scalable then
				local png = string.format("%s/%dx%d/%s/%s.png", icon_dir, size, size, category, name)
				if file_exists(png) then
					if run("cp " .. quote(png) .. " " .. quote(dst)) then made = made + 1 end; handled = true
				else
					local sub = size <= 64 and string.format("%s/scalable/%s/small/%dx%d", icon_dir, category, size, size)
						or size >= 128 and string.format("%s/scalable/%s/hidef", icon_dir, category) or nil
					local src = (sub and first_svg(sub, name)) or first_svg(string.format("%s/scalable/%s", icon_dir, category), name)
					if src then if render_svg(filter, src, tmp, dst, size) then made = made + 1 end; handled = true end
				end
			end
			if not handled then
				local src = capture_line(lookup_cmd(lookup, bases, icon_dir, name, size))
				if nonempty(src) and ((src:match("%.png$") and scale_png(src, dst, size)) or
				   (not src:match("%.png$") and render_svg(filter, src, tmp, dst, size))) then made = made + 1 end
			end
		end
		os.remove(tmp)
		if made == 0 then run("rmdir " .. quote(dir) .. " 2>/dev/null || true"); io.stderr:write("missing icon: " .. item .. "\n"); failed = true
		else print(item .. ": " .. made .. " sizes") end
	end
	copy_license(icon_dir, out)
	local rev = capture_line("git -C " .. quote(icon_dir) .. " log -1 --format='%h' 2>/dev/null") or "unknown"
	write_text(out .. "/SOURCE.txt", string.format("Icons from KDE icon theme %s (%s); see COPYING.\n", opts.icon_theme, rev))
	if failed then os.exit(1) end
end

local function export_tray(opts, lookup, filter)
	local icon_dir = resolve_icon_dir(opts)
	local bases, out, cf = lookup_basedirs(opts, icon_dir), opts.out or (opts.root .. "/assets/tray"), resolve_colors_file(opts)
	local hex, text_norm = rgb_to_hex((cf and read_ini_value(cf, "Colors:Window", "ForegroundNormal")) or "35,38,41", "[Colors:Window] ForegroundNormal")
	local _, bg_norm = rgb_to_hex((cf and read_ini_value(cf, "Colors:Window", "BackgroundNormal")) or "239,240,241", "[Colors:Window] BackgroundNormal")
	local _, hi_norm = rgb_to_hex((cf and read_ini_value(cf, "Colors:Selection", "BackgroundNormal")) or "61,174,233", "[Colors:Selection] BackgroundNormal")
	local names = { "audio-volume-high", "audio-volume-medium", "audio-volume-low", "audio-volume-muted", "network-wireless-connected-00",
		"network-wireless-connected-25", "network-wireless-connected-50", "network-wireless-connected-75", "network-wireless-connected-100",
		"network-wireless-disconnected", "network-wireless-off", "network-bluetooth", "network-bluetooth-activated", "network-bluetooth-inactive",
		"battery-missing", "media-playback-playing", "media-playback-paused", "input-keyboard", "arrow-down", "arrow-up",
		"input-keyboard-virtual-on", "kdeconnect-tray", "brightness-high", "audio-headphones", "audio-input-microphone", "juk",
		"preferences-desktop-display", "user-desktop", "user-identity" }
	for pct = 0, 100, 10 do local lvl = string.format("%03d", pct); names[#names + 1], names[#names + 2] = "battery-" .. lvl, "battery-" .. lvl .. "-charging" end
	run("rm -rf " .. quote(out) .. " && mkdir -p " .. quote(out))
	for _, name in ipairs(names) do
		local src = capture_line(lookup_cmd(lookup, bases, icon_dir, name .. "-symbolic", 22))
		if not nonempty(src) then die("missing " .. name .. "-symbolic in " .. icon_dir) end
		local dir = out .. "/" .. name; run("mkdir -p " .. quote(dir))
		if src:match("%.png$") then
			for _, size in ipairs({ 22, 44 }) do if not scale_png(src, dir .. "/" .. size .. ".png", size) then die("failed scaling " .. src) end end
		else
			local tmp = dir .. "/.tmp.svg"
			if not (run(quote(filter) .. " color " .. quote(hex) .. " " .. quote(src) .. " >" .. quote(tmp) .. " 2>/dev/null") or
			        run(quote(filter) .. " qt4 " .. quote(src) .. " >" .. quote(tmp))) then os.remove(tmp); die("failed filtering " .. src) end
			for _, size in ipairs({ 22, 44 }) do
				if not run("rsvg-convert -w " .. size .. " -h " .. size .. " -o " .. quote(dir .. "/" .. size .. ".png") .. " " .. quote(tmp)) then
					os.remove(tmp); die("failed rendering " .. src) end
			end
			os.remove(tmp)
		end
	end
	copy_license(icon_dir, out)
	write_text(out .. "/colors", string.format("text=%s\nbackground=%s\nhighlight=%s\n", text_norm, bg_norm, hi_norm))
	write_text(out .. "/SOURCE.txt", string.format("Symbolic tray icons from KDE icon theme %s, coloured with %s (%s).\n", opts.icon_theme, opts.theme, hex))
	print(#names .. " icons in " .. out .. " (text " .. hex .. ")")
end

local mode, opts = parse_args()
local lookup, filter = ensure_tools(opts.root)
if mode == "tray" or mode == "all" then export_tray(opts, lookup, filter) end
if mode == "icons" or mode == "all" then export_icons(opts, lookup, filter) end
