#!/usr/bin/env luajit
-- Exports KDE icon themes and symbolic tray artwork into assets/icons and
-- assets/tray (or --out DIR) using build/icon-lookup, build/svg-filter,
-- rsvg-convert, and sips.

local function die(msg)
	io.stderr:write("theme-export: " .. msg .. "\n")
	os.exit(1)
end

local function quote(s)
	return "'" .. tostring(s):gsub("'", "'\\''") .. "'"
end

local function file_exists(path)
	if not path or path == "" then return false end
	local f = io.open(path, "r")
	if f then f:close(); return true end
	return false
end

local function dir_exists(path)
	if not path or path == "" then return false end
	return os.execute("test -d " .. quote(path)) == 0
end

local function read_all(path)
	local f = io.open(path, "rb")
	if not f then return nil end
	local s = f:read("*a")
	f:close()
	return s
end

local function trim(s)
	return (s:gsub("^%s+", ""):gsub("%s+$", ""))
end

local function dirname(path)
	return path:match("^(.*)/[^/]+$") or "."
end

local function abs_path(root, p)
	if not p or p == "" then return nil end
	if p:sub(1, 1) == "/" then return p end
	return root .. "/" .. p
end

local function capture_line(cmd)
	local p = io.popen(cmd)
	if not p then return nil end
	local line = p:read("*l")
	local ok = p:close()
	if ok == true or ok == 0 then return line end
	return nil
end

local function run(cmd)
	local rc = os.execute(cmd)
	return rc == true or rc == 0
end

local function default_root()
	local env = os.getenv("MAK4_ROOT")
	if env and env ~= "" then return env end
	local script = arg[0] or "src/theme-export.lua"
	local d = dirname(script)
	if d == "." or d == "src" then return "." end
	if d:match("/src$") then return d:sub(1, -5) end
	return "."
end

local function default_data_dir()
	local d = os.getenv("MAK4_DATA_DIR")
	if d and d ~= "" then return d end
	local xdg = os.getenv("XDG_DATA_HOME")
	if xdg and xdg ~= "" then return xdg .. "/mak4" end
	local home = os.getenv("HOME")
	if home and home ~= "" then return home .. "/.local/share/mak4" end
	return nil
end

local function read_ini_value(path, want_group, want_key)
	local text = read_all(path)
	if not text then return nil end
	local group = ""
	for line in text:gmatch("[^\r\n]+") do
		local g = line:match("^%[(.*)%]$")
		if g then
			group = g
		elseif group == want_group then
			local k, v = line:match("^([^=]+)=(.*)$")
			if k and trim(k) == want_key then
				return trim(v)
			end
		end
	end
	return nil
end

local function resolve_lnf(data_dir, lnf, group, key)
	if not data_dir or not lnf or lnf == "" then return nil end
	local p = data_dir .. "/plasma/look-and-feel/" .. lnf .. "/contents/defaults"
	return read_ini_value(p, group, key)
end

local function nonempty(s)
	return s and s ~= "" and s or nil
end

local function parse_args()
	local mode = nil
	local mak4_cs = nonempty(os.getenv("MAK4_COLOR_SCHEME"))
	local env_cs = nonempty(os.getenv("COLOR_SCHEME"))
	local opts = {
		root = default_root(),
		data_dir = default_data_dir(),
		theme = nonempty(os.getenv("MAK4_THEME")) or nonempty(os.getenv("PLASMA_THEME")),
		icon_theme = nonempty(os.getenv("MAK4_ICON_THEME")) or nonempty(os.getenv("ICON_THEME")),
		color_scheme = mak4_cs or env_cs,
		explicit_scheme = mak4_cs,
		env_color_scheme = env_cs,
		plasma_dir = nonempty(os.getenv("PLASMA_DIR")),
		icon_dir = nonempty(os.getenv("ICON_DIR")),
		cli_color_file = nil,
		env_color_file = nonempty(os.getenv("COLOR_FILE")),
		out = nil,
		items = {},
	}
	local i = 1
	while i <= #arg do
		local a = arg[i]
		if not mode and (a == "icons" or a == "tray" or a == "all") then
			mode = a
		elseif a == "--root" and i < #arg then
			i = i + 1; opts.root = arg[i]
		elseif a == "--data-dir" and i < #arg then
			i = i + 1; opts.data_dir = arg[i]
		elseif a == "--theme" and i < #arg then
			i = i + 1; opts.theme = arg[i]
		elseif a == "--icon-theme" and i < #arg then
			i = i + 1; opts.icon_theme = arg[i]
		elseif a == "--color-scheme" and i < #arg then
			i = i + 1; opts.color_scheme = arg[i]; opts.explicit_scheme = arg[i]
		elseif a == "--plasma-dir" and i < #arg then
			i = i + 1; opts.plasma_dir = arg[i]
		elseif a == "--icon-dir" and i < #arg then
			i = i + 1; opts.icon_dir = arg[i]
		elseif a == "--colors" and i < #arg then
			i = i + 1; opts.cli_color_file = arg[i]
		elseif a == "--out" and i < #arg then
			i = i + 1; opts.out = arg[i]
		elseif a == "-h" or a == "--help" then
			io.stdout:write("usage: luajit src/theme-export.lua {icons|tray|all} [options] [CATEGORY/NAME...]\n")
			os.exit(0)
		elseif a:sub(1, 2) == "--" then
			die("unknown option: " .. a)
		else
			opts.items[#opts.items + 1] = a
		end
		i = i + 1
	end
	if not mode then
		die("usage: luajit src/theme-export.lua {icons|tray|all} [options] [CATEGORY/NAME...]")
	end

	local lnf = os.getenv("MAK4_LOOK_AND_FEEL")
	if not opts.theme or opts.theme == "" then
		opts.theme = resolve_lnf(opts.data_dir, lnf, "plasmarc][Theme", "name") or "oxygen"
	end
	if not opts.icon_theme or opts.icon_theme == "" then
		opts.icon_theme = resolve_lnf(opts.data_dir, lnf, "kdeglobals][Icons", "Theme") or "oxygen"
	end
	if not opts.color_scheme or opts.color_scheme == "" then
		opts.color_scheme = resolve_lnf(opts.data_dir, lnf, "kdeglobals][General", "ColorScheme")
	end
	return mode, opts
end

local function ensure_tools(root)
	local lookup = root .. "/build/icon-lookup"
	local filter = root .. "/build/svg-filter"
	if os.execute("test -x " .. quote(lookup)) ~= 0 then
		if not run("make -s -C " .. quote(root) .. " build/icon-lookup") then
			die("missing build/icon-lookup")
		end
	end
	if os.execute("test -x " .. quote(filter)) ~= 0 then
		if not run("make -s -C " .. quote(root) .. " build/svg-filter") then
			die("missing build/svg-filter")
		end
	end
	if os.execute("command -v rsvg-convert >/dev/null 2>&1") ~= 0 then
		die("rsvg-convert is required (brew install librsvg)")
	end
	return lookup, filter
end

local function resolve_icon_dir(opts)
	if opts.icon_dir and opts.icon_dir ~= "" then
		local p = abs_path(opts.root, opts.icon_dir)
		if file_exists(p .. "/index.theme") then return p end
	end
	do
		local p = abs_path(opts.root, opts.icon_theme)
		if p and file_exists(p .. "/index.theme") then return p end
	end
	if opts.data_dir and opts.data_dir ~= "" then
		local p = opts.data_dir .. "/icons/" .. opts.icon_theme
		if file_exists(p .. "/index.theme") then return p end
	end
	local candidates = {
		opts.root .. "/vendor/" .. opts.icon_theme,
		opts.root .. "/" .. opts.icon_theme,
	}
	if opts.icon_theme == "oxygen" or opts.icon_theme == "oxygen-icons" then
		candidates[#candidates + 1] = opts.root .. "/vendor/oxygen-icons"
		candidates[#candidates + 1] = opts.root .. "/oxygen-icons"
	end
	for _, p in ipairs(candidates) do
		if file_exists(p .. "/index.theme") then return p end
	end
	die("icon theme not found: " .. opts.icon_theme)
end

local function lookup_basedirs(opts, icon_dir)
	local bases, seen = {}, {}
	local function add(d)
		if d and d ~= "" and not seen[d] and dir_exists(d) then
			seen[d] = true
			bases[#bases + 1] = d
		end
	end
	if opts.data_dir and opts.data_dir ~= "" then
		add(opts.data_dir .. "/icons")
	end
	add(dirname(icon_dir))
	return bases
end

local function lookup_cmd(lookup, bases, icon_dir, name, size)
	local parts = { quote(lookup) }
	for _, b in ipairs(bases) do
		parts[#parts + 1] = "-d"
		parts[#parts + 1] = quote(b)
	end
	parts[#parts + 1] = quote(icon_dir)
	parts[#parts + 1] = quote(name)
	parts[#parts + 1] = tostring(size)
	return table.concat(parts, " ") .. " 2>/dev/null"
end

local function resolve_colors_file(opts)
	if opts.cli_color_file and opts.cli_color_file ~= "" then
		local p = abs_path(opts.root, opts.cli_color_file)
		if not file_exists(p) then die("color file not found: " .. p) end
		return p
	end
	local function find_scheme(name)
		local direct = abs_path(opts.root, name)
		if direct and file_exists(direct) then return direct end
		local s_candidates = {}
		if opts.data_dir and opts.data_dir ~= "" then
			s_candidates[#s_candidates + 1] = opts.data_dir .. "/color-schemes/" .. name .. ".colors"
		end
		s_candidates[#s_candidates + 1] = opts.root .. "/vendor/oxygen/color-schemes/" .. name .. ".colors"
		s_candidates[#s_candidates + 1] = opts.root .. "/oxygen/color-schemes/" .. name .. ".colors"
		for _, p in ipairs(s_candidates) do
			if file_exists(p) then return p end
		end
		return nil
	end
	if opts.explicit_scheme and opts.explicit_scheme ~= "" then
		local p = find_scheme(opts.explicit_scheme)
		if p then return p end
		die("color scheme not found: " .. opts.explicit_scheme)
	end
	local candidates = {}
	if opts.plasma_dir and opts.plasma_dir ~= "" then
		candidates[#candidates + 1] = abs_path(opts.root, opts.plasma_dir) .. "/colors"
	else
		local p = abs_path(opts.root, opts.theme)
		if p and dir_exists(p) then
			candidates[#candidates + 1] = p .. "/colors"
		end
		if opts.data_dir and opts.data_dir ~= "" then
			candidates[#candidates + 1] = opts.data_dir .. "/plasma/desktoptheme/" .. opts.theme .. "/colors"
		end
		candidates[#candidates + 1] = opts.root .. "/vendor/oxygen/desktoptheme/" .. opts.theme .. "/colors"
		candidates[#candidates + 1] = opts.root .. "/vendor/libplasma/src/desktoptheme/" .. opts.theme .. "/colors"
		candidates[#candidates + 1] = opts.root .. "/oxygen/desktoptheme/" .. opts.theme .. "/colors"
		candidates[#candidates + 1] = opts.root .. "/libplasma/src/desktoptheme/" .. opts.theme .. "/colors"
	end
	for _, p in ipairs(candidates) do
		if file_exists(p) then return p end
	end
	if opts.env_color_file and opts.env_color_file ~= "" then
		local p = abs_path(opts.root, opts.env_color_file)
		if file_exists(p) then return p end
	end
	if opts.env_color_scheme and opts.env_color_scheme ~= "" then
		local p = find_scheme(opts.env_color_scheme)
		if p then return p end
	end
	if opts.color_scheme and opts.color_scheme ~= "" then
		local p = find_scheme(opts.color_scheme)
		if p then return p end
	end
	local fallbacks = {}
	if opts.data_dir and opts.data_dir ~= "" then
		fallbacks[#fallbacks + 1] = opts.data_dir .. "/plasma/desktoptheme/oxygen/colors"
	end
	fallbacks[#fallbacks + 1] = opts.root .. "/vendor/oxygen/desktoptheme/oxygen/colors"
	fallbacks[#fallbacks + 1] = opts.root .. "/oxygen/desktoptheme/oxygen/colors"
	for _, p in ipairs(fallbacks) do
		if file_exists(p) then return p end
	end
	return find_scheme("Oxygen")
end

local function rgb_to_hex(rgb, what)
	local r, g, b = rgb:match("^(%d+)%s*,%s*(%d+)%s*,%s*(%d+)$")
	if not r then die("bad " .. what .. ": " .. tostring(rgb)) end
	return string.format("#%02x%02x%02x", tonumber(r), tonumber(g), tonumber(b)),
	       string.format("%d,%d,%d", tonumber(r), tonumber(g), tonumber(b))
end

local function copy_license(icon_dir, out_dir)
	for _, name in ipairs({ "COPYING.LIB", "COPYING", "LICENSE" }) do
		local src = icon_dir .. "/" .. name
		if file_exists(src) then
			run("cp " .. quote(src) .. " " .. quote(out_dir .. "/COPYING"))
			return
		end
	end
end

local function first_svg(dir, name)
	for _, ext in ipairs({ ".svgz", ".svg" }) do
		local p = dir .. "/" .. name .. ext
		if file_exists(p) then return p end
	end
	return nil
end

local function export_icons(opts, lookup, filter)
	local icon_dir = resolve_icon_dir(opts)
	local bases = lookup_basedirs(opts, icon_dir)
	local out = opts.out or (opts.root .. "/assets/icons")
	local sizes = { 16, 22, 32, 48, 64, 128, 256, 512, 1024 }

	local list = opts.items
	if #list == 0 then
		local seen = {}
		list = {}
		local icon_name = opts.icon_theme:gsub("/+$", ""):match("([^/]+)$") or opts.icon_theme
		local table_path = opts.root .. "/themes/" .. icon_name .. ".tsv"
		if not file_exists(table_path) and opts.data_dir and opts.data_dir ~= "" then
			table_path = opts.data_dir .. "/themes/" .. icon_name .. ".tsv"
		end
		local cmd
		if file_exists(table_path) then
			cmd = "cat " .. quote(table_path)
		else
			cmd = "cat " .. quote(opts.root) .. "/themes/*.tsv"
		end
		local p = io.popen(cmd)
		if p then
			for line in p:lines() do
				if not line:match("^#") then
					local _, _, col3 = line:match("^([^\t]+)\t([^\t]+)\t([^\t\r\n]+)")
					if col3 and not seen[col3] then
						seen[col3] = true
						list[#list + 1] = col3
					end
				end
			end
			p:close()
		end
		table.sort(list)
	end

	local has_scalable = dir_exists(icon_dir .. "/scalable")
	local failed = false
	for _, item in ipairs(list) do
		local category, name = item:match("^([^/]+)/(.*)$")
		if not category then
			category = ""
			name = item
		end
		local dir = out .. "/" .. item
		run("rm -rf " .. quote(dir) .. " && mkdir -p " .. quote(dir))
		local tmp = dir .. "/.tmp.svg"
		local made = 0
		for _, size in ipairs(sizes) do
			local handled = false
			if has_scalable then
				local png = string.format("%s/%dx%d/%s/%s.png", icon_dir, size, size, category, name)
				if file_exists(png) then
					if run("cp " .. quote(png) .. " " .. quote(dir .. "/" .. size .. ".png")) then
						made = made + 1
					end
					handled = true
				else
					local src
					if size <= 64 then
						src = first_svg(string.format("%s/scalable/%s/small/%dx%d", icon_dir, category, size, size), name)
					elseif size >= 128 then
						src = first_svg(string.format("%s/scalable/%s/hidef", icon_dir, category), name)
					end
					if not src then
						src = first_svg(string.format("%s/scalable/%s", icon_dir, category), name)
					end
					if src then
						if run(quote(filter) .. " qt4 " .. quote(src) .. " >" .. quote(tmp)) and
						   run("rsvg-convert -w " .. size .. " -h " .. size .. " -o " .. quote(dir .. "/" .. size .. ".png") .. " " .. quote(tmp)) then
							made = made + 1
						end
						handled = true
					end
				end
			end
			if not handled then
				local src = capture_line(lookup_cmd(lookup, bases, icon_dir, name, size))
				if src and src ~= "" then
					if src:match("%.png$") then
						if run("sips -z " .. size .. " " .. size .. " " .. quote(src) .. " --out " .. quote(dir .. "/" .. size .. ".png") .. " >/dev/null") then
							made = made + 1
						end
					elseif run(quote(filter) .. " qt4 " .. quote(src) .. " >" .. quote(tmp)) and
					       run("rsvg-convert -w " .. size .. " -h " .. size .. " -o " .. quote(dir .. "/" .. size .. ".png") .. " " .. quote(tmp)) then
						made = made + 1
					end
				end
			end
		end
		os.remove(tmp)
		if made == 0 then
			run("rmdir " .. quote(dir) .. " 2>/dev/null || true")
			io.stderr:write("missing icon: " .. item .. "\n")
			failed = true
		else
			print(item .. ": " .. made .. " sizes")
		end
	end
	copy_license(icon_dir, out)
	local rev = capture_line("git -C " .. quote(icon_dir) .. " log -1 --format='%h' 2>/dev/null") or "unknown"
	local sf = assert(io.open(out .. "/SOURCE.txt", "w"))
	sf:write(string.format("Icons from KDE icon theme %s (%s); see COPYING.\n", opts.icon_theme, rev))
	sf:close()
	if failed then os.exit(1) end
end

local function export_tray(opts, lookup, filter)
	local icon_dir = resolve_icon_dir(opts)
	local bases = lookup_basedirs(opts, icon_dir)
	local out = opts.out or (opts.root .. "/assets/tray")
	local colors_file = resolve_colors_file(opts)

	local text_raw = (colors_file and read_ini_value(colors_file, "Colors:Window", "ForegroundNormal")) or "35,38,41"
	local bg_raw = (colors_file and read_ini_value(colors_file, "Colors:Window", "BackgroundNormal")) or "239,240,241"
	local hi_raw = (colors_file and read_ini_value(colors_file, "Colors:Selection", "BackgroundNormal")) or "61,174,233"

	local hex, text_norm = rgb_to_hex(text_raw, "[Colors:Window] ForegroundNormal")
	local _, bg_norm = rgb_to_hex(bg_raw, "[Colors:Window] BackgroundNormal")
	local _, hi_norm = rgb_to_hex(hi_raw, "[Colors:Selection] BackgroundNormal")

	local names = {
		"audio-volume-high", "audio-volume-medium", "audio-volume-low", "audio-volume-muted",
		"network-wireless-connected-00", "network-wireless-connected-25", "network-wireless-connected-50",
		"network-wireless-connected-75", "network-wireless-connected-100",
		"network-wireless-disconnected", "network-wireless-off",
		"network-bluetooth", "network-bluetooth-activated", "network-bluetooth-inactive",
		"battery-missing", "media-playback-playing", "media-playback-paused",
		"input-keyboard",
		"arrow-down", "arrow-up",
		"input-keyboard-virtual-on", "kdeconnect-tray", "brightness-high", "audio-headphones",
		"audio-input-microphone", "juk", "preferences-desktop-display", "user-desktop", "user-identity",
	}
	for pct = 0, 100, 10 do
		local lvl = string.format("%03d", pct)
		names[#names + 1] = "battery-" .. lvl
		names[#names + 1] = "battery-" .. lvl .. "-charging"
	end

	run("rm -rf " .. quote(out) .. " && mkdir -p " .. quote(out))
	for _, name in ipairs(names) do
		local src = capture_line(lookup_cmd(lookup, bases, icon_dir, name .. "-symbolic", 22))
		if not src or src == "" then
			die("missing " .. name .. "-symbolic in " .. icon_dir)
		end
		local dir = out .. "/" .. name
		run("mkdir -p " .. quote(dir))
		if src:match("%.png$") then
			for _, size in ipairs({ 22, 44 }) do
				local dst = dir .. "/" .. size .. ".png"
				if not run("sips -z " .. size .. " " .. size .. " " .. quote(src) .. " --out " .. quote(dst) .. " >/dev/null") then
					die("failed scaling " .. src)
				end
			end
		else
			local tmp = dir .. "/.tmp.svg"
			local ok = run(quote(filter) .. " color " .. quote(hex) .. " " .. quote(src) .. " >" .. quote(tmp) .. " 2>/dev/null")
			if not ok then
				ok = run(quote(filter) .. " qt4 " .. quote(src) .. " >" .. quote(tmp))
			end
			if not ok then
				os.remove(tmp)
				die("failed filtering " .. src)
			end
			for _, size in ipairs({ 22, 44 }) do
				local dst = dir .. "/" .. size .. ".png"
				if not run("rsvg-convert -w " .. size .. " -h " .. size .. " -o " .. quote(dst) .. " " .. quote(tmp)) then
					os.remove(tmp)
					die("failed rendering " .. src)
				end
			end
			os.remove(tmp)
		end
	end
	copy_license(icon_dir, out)
	local cf = assert(io.open(out .. "/colors", "w"))
	cf:write(string.format("text=%s\nbackground=%s\nhighlight=%s\n", text_norm, bg_norm, hi_norm))
	cf:close()

	local sf = assert(io.open(out .. "/SOURCE.txt", "w"))
	sf:write(string.format("Symbolic tray icons from KDE icon theme %s, coloured with %s (%s).\n", opts.icon_theme, opts.theme, hex))
	sf:close()
	print(#names .. " icons in " .. out .. " (text " .. hex .. ")")
end

local mode, opts = parse_args()
local lookup, filter = ensure_tools(opts.root)
if mode == "tray" or mode == "all" then
	export_tray(opts, lookup, filter)
end
if mode == "icons" or mode == "all" then
	export_icons(opts, lookup, filter)
end
