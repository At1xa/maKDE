#!/usr/bin/env luajit
-- Switch, list, or inspect KDE Plasma themes and export runtime assets into
-- $XDG_DATA_HOME/mak4/assets (default ~/.local/share/mak4/assets) with zero
-- recompilation.

local bit = require("bit")
local ffi = require("ffi")
ffi.cdef[[int getpid(void);]]

local function die(msg)
	io.stderr:write("mak4 theme: " .. tostring(msg) .. "\n")
	os.exit(1)
end

local function quote(s) return "'" .. tostring(s):gsub("'", "'\\''") .. "'" end
local function nonempty(s) return s and s ~= "" and s or nil end
local function trim(s) return (tostring(s):gsub("^%s+", ""):gsub("%s+$", "")) end
local function dirname(p) return p:match("^(.*)/[^/]+$") or "." end
local function basename(p) return p:match("([^/]+)$") or p end
local function run(cmd) local rc = os.execute(cmd); return rc == true or rc == 0 end
local function dir_exists(p) return nonempty(p) ~= nil and run("test -d " .. quote(p)) end
local function exe_exists(p) return nonempty(p) ~= nil and run("test -x " .. quote(p)) end
local function file_exists(p)
	local f = nonempty(p) and io.open(p, "r")
	if not f then return false end
	f:close()
	return true
end
local function read_all(p)
	local f = nonempty(p) and io.open(p, "rb")
	if not f then return nil end
	local s = f:read("*a")
	f:close()
	return s
end
local function run_logged(cmd, log_path, verbose)
	if verbose then return run(cmd) end
	local ok = run("( " .. cmd .. " ) >" .. quote(log_path) .. " 2>&1")
	if not ok then
		local out = read_all(log_path)
		if nonempty(out) then
			io.stderr:write(out)
			if out:sub(-1) ~= "\n" then io.stderr:write("\n") end
		end
	end
	return ok
end
local function capture_line(cmd)
	local p = io.popen(cmd)
	if not p then return nil end
	local l, ok = p:read("*l"), p:close()
	return (ok == true or ok == 0) and l or nil
end
local function capture_lines(cmd)
	local out, p = {}, io.popen(cmd)
	if not p then return out end
	for l in p:lines() do out[#out + 1] = l end
	p:close()
	return out
end
local function mkdir_p(p) return run("mkdir -p " .. quote(p)) end
local function write_atomic(path, text)
	mkdir_p(dirname(path))
	local tmp = path .. ".tmp." .. tostring(ffi.C.getpid())
	local f, err = io.open(tmp, "wb")
	if not f then die("cannot write " .. path .. ": " .. tostring(err)) end
	local ok, werr = f:write(text)
	f:close()
	if not ok then os.remove(tmp); die("cannot write " .. path .. ": " .. tostring(werr)) end
	local rok, rerr = os.rename(tmp, path)
	if not rok then os.remove(tmp); die("cannot replace " .. path .. ": " .. tostring(rerr)) end
end

local function abs_path(root, p)
	if not nonempty(p) then return nil end
	return p:sub(1, 1) == "/" and p or (root .. "/" .. p)
end

local function default_root()
	local env = nonempty(os.getenv("MAK4_ROOT"))
	if env then return env end
	local d = dirname(arg[0] or "src/theme-switch.lua")
	return (d == "." or d == "src") and "." or d:match("/src$") and d:sub(1, -5) or "."
end

local function default_data_dir()
	local env = nonempty(os.getenv("MAK4_DATA_DIR"))
	local xdg = nonempty(os.getenv("XDG_DATA_HOME"))
	local home = nonempty(os.getenv("HOME"))
	return env or (xdg and (xdg .. "/mak4")) or (home and (home .. "/.local/share/mak4")) or nil
end

local function default_config_dir()
	local env = nonempty(os.getenv("MAK4_CONFIG_DIR"))
	local home = nonempty(os.getenv("HOME"))
	return env or (home and (home .. "/Library/Application Support/mak4")) or nil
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

local function kde_search_dirs(root, data_dir)
	local dirs, seen = {}, {}
	local function add(d)
		if nonempty(d) and not seen[d] then seen[d] = true; dirs[#dirs + 1] = d end
	end
	if nonempty(data_dir) then
		add(data_dir .. "/kde")
		add(data_dir)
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
	local installed_share = root .. "/../../share/mak4"
	if dir_exists(installed_share) then add(installed_share) end
	return dirs
end

-- --- INI helpers -------------------------------------------------------------

local function read_ini(path)
	local text = read_all(path)
	if not text then return nil end
	local data, group = {}, ""
	for line in text:gmatch("[^\r\n]+") do
		local s = trim(line)
		if s ~= "" and s:sub(1, 1) ~= "#" and s:sub(1, 1) ~= ";" then
			local g = s:match("^%[(.*)%]$")
			if g then
				group = g
				if not data[group] then data[group] = {} end
			else
				local k, v = s:match("^([^=]+)=(.*)$")
				if k then
					if not data[group] then data[group] = {} end
					data[group][trim(k)] = trim(v)
				end
			end
		end
	end
	return data
end

local function ini_get(ini, group, key)
	return ini and ini[group] and nonempty(ini[group][key]) or nil
end

-- --- Minimal RFC 8259 JSON parser & serializer -------------------------------

local JSON_NULL = {}
local ARRAY_MT = {}
local OBJ_ORDER = setmetatable({}, { __mode = "k" })

local function json_array(t) return setmetatable(t or {}, ARRAY_MT) end

local function json_object(t, order)
	local o = t or {}
	if order then OBJ_ORDER[o] = order end
	return o
end

local function json_set(obj, k, v)
	if obj[k] == nil then
		local ord = OBJ_ORDER[obj]
		if not ord then
			ord = {}
			for key in pairs(obj) do ord[#ord + 1] = key end
			OBJ_ORDER[obj] = ord
		end
		ord[#ord + 1] = k
	end
	obj[k] = v
end

local function utf8_char(cp)
	if cp < 0x80 then return string.char(cp)
	elseif cp < 0x800 then
		return string.char(0xc0 + bit.rshift(cp, 6), 0x80 + bit.band(cp, 0x3f))
	elseif cp < 0x10000 then
		return string.char(0xe0 + bit.rshift(cp, 12), 0x80 + bit.band(bit.rshift(cp, 6), 0x3f), 0x80 + bit.band(cp, 0x3f))
	else
		return string.char(0xf0 + bit.rshift(cp, 18), 0x80 + bit.band(bit.rshift(cp, 12), 0x3f),
			0x80 + bit.band(bit.rshift(cp, 6), 0x3f), 0x80 + bit.band(cp, 0x3f))
	end
end

local function json_decode(str)
	local i, n = 1, #str
	local function skip()
		local _, e = str:find("^[ \t\r\n]+", i)
		if e then i = e + 1 end
	end
	local parse_value
	local function parse_string()
		i = i + 1
		local out = {}
		while i <= n do
			local c = str:sub(i, i)
			if c == '"' then i = i + 1; return table.concat(out) end
			if c == "\\" then
				i = i + 1
				local esc = str:sub(i, i)
				local map = { ['"'] = '"', ["\\"] = "\\", ["/"] = "/", b = "\b", f = "\f", n = "\n", r = "\r", t = "\t" }
				if map[esc] then
					out[#out + 1] = map[esc]; i = i + 1
				elseif esc == "u" then
					local hex = str:sub(i + 1, i + 4)
					local cp = tonumber(hex, 16)
					assert(cp and #hex == 4, "bad \\u escape")
					i = i + 5
					if cp >= 0xd800 and cp <= 0xdbff and str:sub(i, i + 1) == "\\u" then
						local lo = tonumber(str:sub(i + 2, i + 5), 16)
						if lo and lo >= 0xdc00 and lo <= 0xdfff then
							cp = 0x10000 + (cp - 0xd800) * 0x400 + (lo - 0xdc00)
							i = i + 6
						end
					end
					out[#out + 1] = utf8_char(cp)
				else
					error("bad JSON escape: \\" .. esc)
				end
			else
				local s = str:find('[\\"]', i)
				local e = s and (s - 1) or n
				out[#out + 1] = str:sub(i, e)
				i = e + 1
			end
		end
		error("unterminated JSON string")
	end
	local function parse_array()
		i = i + 1; skip()
		local arr = json_array()
		if str:sub(i, i) == "]" then i = i + 1; return arr end
		while i <= n do
			arr[#arr + 1] = parse_value()
			skip()
			local ch = str:sub(i, i)
			if ch == "]" then i = i + 1; return arr end
			assert(ch == ",", "expected ',' or ']' in JSON array")
			i = i + 1; skip()
		end
		error("unterminated JSON array")
	end
	local function parse_object()
		i = i + 1; skip()
		local obj, order = {}, {}
		if str:sub(i, i) == "}" then i = i + 1; return json_object(obj, order) end
		while i <= n do
			skip()
			assert(str:sub(i, i) == '"', "expected JSON object key")
			local k = parse_string()
			skip()
			assert(str:sub(i, i) == ":", "expected ':' in JSON object")
			i = i + 1
			local v = parse_value()
			if obj[k] == nil then order[#order + 1] = k end
			obj[k] = v
			skip()
			local ch = str:sub(i, i)
			if ch == "}" then i = i + 1; return json_object(obj, order) end
			assert(ch == ",", "expected ',' or '}' in JSON object")
			i = i + 1
		end
		error("unterminated JSON object")
	end
	parse_value = function()
		skip()
		assert(i <= n, "unexpected end of JSON")
		local c = str:sub(i, i)
		if c == '"' then return parse_string()
		elseif c == "{" then return parse_object()
		elseif c == "[" then return parse_array()
		elseif str:sub(i, i + 3) == "true" then i = i + 4; return true
		elseif str:sub(i, i + 4) == "false" then i = i + 5; return false
		elseif str:sub(i, i + 3) == "null" then i = i + 4; return JSON_NULL
		else
			local num = str:match("^-?%d+%.?%d*[eE]?[+-]?%d*", i)
			assert(num and tonumber(num), "invalid JSON token at " .. i)
			i = i + #num
			return tonumber(num)
		end
	end
	local val = parse_value()
	skip()
	assert(i > n, "trailing JSON content")
	return val
end

local function json_escape(s)
	return '"' .. s:gsub('[\\"\b\f\n\r\t]', {
		['\\'] = '\\\\', ['"'] = '\\"', ['\b'] = '\\b',
		['\f'] = '\\f', ['\n'] = '\\n', ['\r'] = '\\r', ['\t'] = '\\t',
	}) .. '"'
end

local function json_encode(val, indent)
	indent = indent or 0
	if val == JSON_NULL or val == nil then return "null" end
	local t = type(val)
	if t == "boolean" then return val and "true" or "false" end
	if t == "number" then
		if math.floor(val) == val and math.abs(val) < 1e15 then return string.format("%.0f", val) end
		return string.format("%.16g", val)
	end
	if t == "string" then return json_escape(val) end
	assert(t == "table", "unsupported JSON value: " .. t)
	local pad = string.rep("  ", indent)
	local inner = string.rep("  ", indent + 1)
	if getmetatable(val) == ARRAY_MT then
		if #val == 0 then return "[]" end
		local simple = true
		for _, v in ipairs(val) do
			if type(v) == "table" and v ~= JSON_NULL then simple = false; break end
		end
		if simple and #val <= 4 then
			local parts = {}
			for idx, v in ipairs(val) do parts[idx] = json_encode(v, 0) end
			return "[" .. table.concat(parts, ", ") .. "]"
		end
		local parts = {}
		for idx, v in ipairs(val) do parts[idx] = inner .. json_encode(v, indent + 1) end
		return "[\n" .. table.concat(parts, ",\n") .. "\n" .. pad .. "]"
	end
	local keys = OBJ_ORDER[val]
	if not keys then
		keys = {}
		for k in pairs(val) do keys[#keys + 1] = tostring(k) end
		table.sort(keys)
	end
	if #keys == 0 then return "{}" end
	local parts = {}
	for _, k in ipairs(keys) do
		if val[k] ~= nil then
			parts[#parts + 1] = inner .. json_escape(k) .. ": " .. json_encode(val[k], indent + 1)
		end
	end
	return "{\n" .. table.concat(parts, ",\n") .. "\n" .. pad .. "}"
end

-- --- Presets & KDE lookup ----------------------------------------------------

local TARBALLS = {
	oxygen = "https://invent.kde.org/plasma/oxygen/-/archive/4ac6bae59ccc4140cad2dc585f2946aa78f99b7f/oxygen-4ac6bae59ccc4140cad2dc585f2946aa78f99b7f.tar.gz",
	["oxygen-icons"] = "https://invent.kde.org/frameworks/oxygen-icons/-/archive/acf76c74a1ab863a6cdf31d36ec29bbc710eed58/oxygen-icons-acf76c74a1ab863a6cdf31d36ec29bbc710eed58.tar.gz",
	libplasma = "https://invent.kde.org/plasma/libplasma/-/archive/v6.4.6/libplasma-v6.4.6.tar.gz",
	breeze = "https://invent.kde.org/plasma/breeze/-/archive/v6.4.6/breeze-v6.4.6.tar.gz",
	["breeze-icons"] = "https://invent.kde.org/frameworks/breeze-icons/-/archive/9274dda26167c5f90c6892d50601a355721aa792/breeze-icons-9274dda26167c5f90c6892d50601a355721aa792.tar.gz",
}

local PRESETS = {
	oxygen = {
		name = "oxygen",
		lnf = "org.kde.oxygen",
		plasma = "oxygen",
		scheme = "OxygenDark",
		light_scheme = "Oxygen",
		icons = "oxygen",
		sources = { "oxygen", "oxygen-icons", "libplasma" },
	},
	breeze = {
		name = "breeze",
		lnf = "org.kde.breeze.desktop",
		plasma = "breeze-light",
		scheme = "BreezeLight",
		icons = "breeze",
		sources = { "libplasma", "breeze", "breeze-icons" },
	},
	["breeze-dark"] = {
		name = "breeze-dark",
		lnf = "org.kde.breezedark.desktop",
		plasma = "breeze-dark",
		scheme = "BreezeDark",
		icons = "breeze-dark",
		sources = { "libplasma", "breeze", "breeze-icons" },
	},
}
local PRESET_ORDER = { "oxygen", "breeze", "breeze-dark" }

local function is_plasma_theme_dir(dir)
	if not dir_exists(dir) then return false end
	return dir_exists(dir .. "/widgets") or dir_exists(dir .. "/solid") or
		file_exists(dir .. "/colors") or file_exists(dir .. "/plasmarc")
end

local function is_aurorae_dir(dir)
	return dir_exists(dir) and (file_exists(dir .. "/close.svg") or file_exists(dir .. "/close.svgz"))
end

local function find_plasma_dir(name, ctx)
	if not nonempty(name) then return nil end
	local p = abs_path(ctx.root, name)
	if is_plasma_theme_dir(p) then return p end
	for _, d in ipairs(ctx.search_dirs) do
		local c = d .. "/plasma/desktoptheme/" .. name
		if is_plasma_theme_dir(c) then return c end
	end
	if ctx.vendor then
		for _, c in ipairs({
			ctx.vendor .. "/oxygen/desktoptheme/" .. name,
			ctx.vendor .. "/libplasma/src/desktoptheme/" .. name,
		}) do
			if is_plasma_theme_dir(c) then return c end
		end
	end
	return nil
end

local function find_lnf_dir(name, ctx)
	if not nonempty(name) then return nil end
	for _, d in ipairs(ctx.search_dirs) do
		local c = d .. "/plasma/look-and-feel/" .. name
		if file_exists(c .. "/contents/defaults") then return c end
	end
	if ctx.vendor then
		local c = ctx.vendor .. "/oxygen/lookandfeel/" .. name
		if file_exists(c .. "/contents/defaults") then return c end
	end
	return nil
end

local function find_color_file(name, ctx)
	if not nonempty(name) then return nil end
	local p = abs_path(ctx.root, name)
	if file_exists(p) then return p end
	for _, d in ipairs(ctx.search_dirs) do
		local c = d .. "/color-schemes/" .. name .. ".colors"
		if file_exists(c) then return c end
	end
	if ctx.vendor then
		local c = ctx.vendor .. "/oxygen/color-schemes/" .. name .. ".colors"
		if file_exists(c) then return c end
	end
	return nil
end

local function find_icon_dir(name, ctx)
	if not nonempty(name) then return nil end
	local p = abs_path(ctx.root, name)
	if file_exists(p .. "/index.theme") then return p end
	local oxy = (name == "oxygen" or name == "oxygen-icons")
	for _, d in ipairs(ctx.search_dirs) do
		if file_exists(d .. "/icons/" .. name .. "/index.theme") then return d .. "/icons/" .. name end
		if oxy and file_exists(d .. "/icons/oxygen/index.theme") then return d .. "/icons/oxygen" end
	end
	if ctx.vendor then
		for _, c in ipairs({
			ctx.vendor .. "/" .. name,
			ctx.vendor .. "/icons/" .. name,
			oxy and (ctx.vendor .. "/oxygen-icons") or nil,
		}) do
			if c and file_exists(c .. "/index.theme") then return c end
		end
	end
	return nil
end

local function find_aurorae_dir(name, ctx)
	if not nonempty(name) then return nil end
	local p = abs_path(ctx.root, name)
	if is_aurorae_dir(p) then return p end
	for _, d in ipairs(ctx.search_dirs) do
		for _, sub in ipairs({ "/aurorae/themes/" .. name, "/aurorae/" .. name }) do
			if is_aurorae_dir(d .. sub) then return d .. sub end
		end
	end
	return nil
end

local function stage_breeze_icons(src_icons_dir, src_dark_dir, copy_src, kde_dir)
	local bdir = kde_dir .. "/icons/breeze"
	local ddir = kde_dir .. "/icons/breeze-dark"
	mkdir_p(bdir)
	mkdir_p(ddir)
	local common = read_all(src_icons_dir .. "/commonthemeinfo.theme.in") or ""
	local bhead = read_all(src_icons_dir .. "/breeze.theme.in")
	local dhead = read_all(src_icons_dir .. "/breeze-dark.theme.in")
	if bhead then
		write_atomic(bdir .. "/index.theme", bhead .. "\n" .. common)
	elseif file_exists(src_icons_dir .. "/index.theme") then
		run("cp -f " .. quote(src_icons_dir .. "/index.theme") .. " " .. quote(bdir .. "/index.theme"))
	end
	if dhead then
		write_atomic(ddir .. "/index.theme", dhead .. "\n" .. common)
	elseif src_dark_dir and file_exists(src_dark_dir .. "/index.theme") then
		run("cp -f " .. quote(src_dark_dir .. "/index.theme") .. " " .. quote(ddir .. "/index.theme"))
	end
	for _, entry in ipairs(capture_lines("ls -A " .. quote(src_icons_dir))) do
		local sp = src_icons_dir .. "/" .. entry
		if dir_exists(sp) then
			run("cp -R " .. quote(sp) .. " " .. quote(bdir .. "/"))
		end
	end
	if src_dark_dir and dir_exists(src_dark_dir) then
		run("cp -R " .. quote(src_dark_dir .. "/.") .. " " .. quote(ddir .. "/"))
	end
	for _, lic in ipairs({ "COPYING.LIB", "COPYING", "COPYING-ICONS", "LICENSE" }) do
		for _, base in ipairs({ copy_src, src_icons_dir }) do
			if file_exists(base .. "/" .. lic) then
				run("cp -f " .. quote(base .. "/" .. lic) .. " " .. quote(bdir .. "/"))
				run("cp -f " .. quote(base .. "/" .. lic) .. " " .. quote(ddir .. "/"))
			end
		end
	end
end

local function install_extracted_source(name, top, kde_dir)
	if name == "libplasma" then
		local src = dir_exists(top .. "/src/desktoptheme") and (top .. "/src/desktoptheme") or (top .. "/desktoptheme")
		if not dir_exists(src) then return false end
		mkdir_p(kde_dir .. "/plasma/desktoptheme")
		for _, d in ipairs(capture_lines("ls -A " .. quote(src))) do
			local full = src .. "/" .. d
			if is_plasma_theme_dir(full) then
				run("rm -rf " .. quote(kde_dir .. "/plasma/desktoptheme/" .. d))
				run("cp -R " .. quote(full) .. " " .. quote(kde_dir .. "/plasma/desktoptheme/"))
			end
		end
		return true
	elseif name == "breeze" then
		if dir_exists(top .. "/colors") then
			mkdir_p(kde_dir .. "/color-schemes")
			for _, f in ipairs(capture_lines("ls -A " .. quote(top .. "/colors"))) do
				if f:match("%.colors$") then
					run("cp -f " .. quote(top .. "/colors/" .. f) .. " " .. quote(kde_dir .. "/color-schemes/"))
				end
			end
		end
		if dir_exists(top .. "/lookandfeel") then
			mkdir_p(kde_dir .. "/plasma/look-and-feel")
			for _, d in ipairs(capture_lines("ls -A " .. quote(top .. "/lookandfeel"))) do
				local full = top .. "/lookandfeel/" .. d
				if dir_exists(full) then
					local id = d:match("%.desktop$") and d or (d .. ".desktop")
					run("rm -rf " .. quote(kde_dir .. "/plasma/look-and-feel/" .. id))
					run("cp -R " .. quote(full) .. " " .. quote(kde_dir .. "/plasma/look-and-feel/" .. id))
				end
			end
		end
		if dir_exists(top .. "/desktoptheme") then
			mkdir_p(kde_dir .. "/plasma/desktoptheme")
			for _, d in ipairs(capture_lines("ls -A " .. quote(top .. "/desktoptheme"))) do
				local full = top .. "/desktoptheme/" .. d
				if is_plasma_theme_dir(full) then
					run("rm -rf " .. quote(kde_dir .. "/plasma/desktoptheme/" .. d))
					run("cp -R " .. quote(full) .. " " .. quote(kde_dir .. "/plasma/desktoptheme/"))
				end
			end
		end
		return true
	elseif name == "breeze-icons" then
		local src = dir_exists(top .. "/icons") and (top .. "/icons") or top
		if not file_exists(src .. "/breeze.theme.in") and not file_exists(src .. "/index.theme") then return false end
		local dsrc = dir_exists(top .. "/icons-dark") and (top .. "/icons-dark") or nil
		stage_breeze_icons(src, dsrc, top, kde_dir)
		return true
	elseif name == "oxygen" then
		if dir_exists(top .. "/desktoptheme") then
			mkdir_p(kde_dir .. "/plasma/desktoptheme")
			for _, d in ipairs(capture_lines("ls -A " .. quote(top .. "/desktoptheme"))) do
				local full = top .. "/desktoptheme/" .. d
				if is_plasma_theme_dir(full) then
					run("rm -rf " .. quote(kde_dir .. "/plasma/desktoptheme/" .. d))
					run("cp -R " .. quote(full) .. " " .. quote(kde_dir .. "/plasma/desktoptheme/"))
				end
			end
		end
		if dir_exists(top .. "/lookandfeel") then
			mkdir_p(kde_dir .. "/plasma/look-and-feel")
			for _, d in ipairs(capture_lines("ls -A " .. quote(top .. "/lookandfeel"))) do
				local full = top .. "/lookandfeel/" .. d
				if dir_exists(full) then
					run("rm -rf " .. quote(kde_dir .. "/plasma/look-and-feel/" .. d))
					run("cp -R " .. quote(full) .. " " .. quote(kde_dir .. "/plasma/look-and-feel/"))
				end
			end
		end
		if dir_exists(top .. "/color-schemes") then
			mkdir_p(kde_dir .. "/color-schemes")
			for _, f in ipairs(capture_lines("ls -A " .. quote(top .. "/color-schemes"))) do
				if f:match("%.colors$") then
					run("cp -f " .. quote(top .. "/color-schemes/" .. f) .. " " .. quote(kde_dir .. "/color-schemes/"))
				end
			end
		end
		return true
	elseif name == "oxygen-icons" then
		mkdir_p(kde_dir .. "/icons/oxygen")
		for _, entry in ipairs(capture_lines("ls -A " .. quote(top))) do
			if entry ~= ".git" and entry ~= "autotests" and entry ~= "CMakeLists.txt" then
				run("cp -R " .. quote(top .. "/" .. entry) .. " " .. quote(kde_dir .. "/icons/oxygen/"))
			end
		end
		return true
	end
	return false
end

local function fetch_kde_source(name, kde_dir)
	local url = TARBALLS[name]
	if not url then die("no download source for " .. name) end
	if not kde_dir then die("cannot locate data directory (HOME and MAK4_DATA_DIR unset)") end
	if not run("command -v curl >/dev/null 2>&1") then die("curl is required to download KDE theme " .. name) end
	local tmp_base = (nonempty(os.getenv("TMPDIR")) or "/tmp"):gsub("/+$", "")
	local stage = tmp_base .. "/mak4-dl-" .. name .. "-" .. tostring(ffi.C.getpid())
	local tgz = stage .. "/archive.tar.gz"
	local ext = stage .. "/extract"
	mkdir_p(ext)
	io.stderr:write("Downloading " .. name .. " from KDE...\n")
	if not run("curl -fsSL -o " .. quote(tgz) .. " " .. quote(url)) then
		run("rm -rf " .. quote(stage))
		die("failed to download " .. url)
	end
	if not run("tar -xzf " .. quote(tgz) .. " -C " .. quote(ext)) then
		run("rm -rf " .. quote(stage))
		die("failed to extract " .. name .. " archive")
	end
	local top = ext
	local entries = capture_lines("ls -A " .. quote(ext))
	if #entries == 1 and dir_exists(ext .. "/" .. entries[1]) then
		top = ext .. "/" .. entries[1]
	end
	local ok = install_extracted_source(name, top, kde_dir)
	run("rm -rf " .. quote(stage))
	if not ok then die("unexpected archive layout for " .. name) end
end

local function ensure_preset_sources(preset, ctx)
	if ctx.vendor and (preset.name == "breeze" or preset.name == "breeze-dark") and
	   not find_icon_dir(preset.icons, ctx) and
	   file_exists(ctx.vendor .. "/breeze-icons-src/icons/breeze.theme.in") then
		if not ctx.kde_dir then die("cannot locate data directory (HOME and MAK4_DATA_DIR unset)") end
		local dsrc = dir_exists(ctx.vendor .. "/breeze-icons-src/icons-dark")
			and (ctx.vendor .. "/breeze-icons-src/icons-dark") or nil
		stage_breeze_icons(ctx.vendor .. "/breeze-icons-src/icons", dsrc,
			ctx.vendor .. "/breeze-icons-src", ctx.kde_dir)
	end
	if preset.name == "oxygen" then
		local need_ox_plasma = not find_plasma_dir("oxygen", ctx)
		local need_ox_scheme = not find_color_file(preset.scheme, ctx)
		local need_ox_lnf = not find_lnf_dir(preset.lnf, ctx)
		if need_ox_plasma or need_ox_scheme or need_ox_lnf then
			fetch_kde_source("oxygen", ctx.kde_dir)
		end
		if not find_icon_dir(preset.icons, ctx) then fetch_kde_source("oxygen-icons", ctx.kde_dir) end
		if not find_plasma_dir("breeze", ctx) then fetch_kde_source("libplasma", ctx.kde_dir) end
	else
		if not find_plasma_dir("breeze", ctx) or not find_plasma_dir(preset.plasma, ctx) then
			fetch_kde_source("libplasma", ctx.kde_dir)
		end
		if not find_color_file(preset.scheme, ctx) then
			fetch_kde_source("breeze", ctx.kde_dir)
		end
		if not find_icon_dir(preset.icons, ctx) then
			fetch_kde_source("breeze-icons", ctx.kde_dir)
		end
	end
end

-- --- Context & Commands ------------------------------------------------------

local function build_ctx(opts)
	local root = opts.root or default_root()
	local data_dir = opts.data_dir or default_data_dir()
	local cfg_dir = default_config_dir()
	local self_bin = nonempty(os.getenv("MAK4_SELF"))
	if not self_bin then
		if exe_exists(root .. "/mak4") then self_bin = root .. "/mak4"
		elseif exe_exists(root .. "/build/mak4") then self_bin = root .. "/build/mak4"
		else self_bin = "mak4" end
	end
	return {
		root = root,
		self_bin = self_bin,
		data_dir = data_dir,
		kde_dir = data_dir and (data_dir .. "/kde") or nil,
		assets_dir = data_dir and (data_dir .. "/assets") or nil,
		state_file = data_dir and (data_dir .. "/theme") or nil,
		config_dir = cfg_dir,
		panel_json = nonempty(os.getenv("MAK4_MENU_CONFIG")) or (cfg_dir and (cfg_dir .. "/panel.json")) or nil,
		vendor = find_vendor(root),
		search_dirs = kde_search_dirs(root, data_dir),
		decoration = opts.decoration,
		no_reload = opts.no_reload,
		verbose = opts.verbose,
	}
end

local function fmt_color(arr)
	if type(arr) ~= "table" then return "unset" end
	local out = {}
	for i = 1, 3 do
		if type(arr[i]) ~= "number" then return "unset" end
		out[i] = string.format("%.4g", arr[i])
	end
	return "[" .. table.concat(out, ", ") .. "]"
end

local function cmd_status(ctx)
	local st = read_ini(ctx.state_file)
	local name = ini_get(st, "Theme", "name")
	local lnf = nonempty(os.getenv("MAK4_LOOK_AND_FEEL")) or ini_get(st, "Theme", "look_and_feel") or "org.kde.oxygen"
	local lnf_dir = find_lnf_dir(lnf, ctx)
	local lnf_ini = lnf_dir and read_ini(lnf_dir .. "/contents/defaults") or nil
	local plasma = nonempty(os.getenv("MAK4_THEME")) or ini_get(st, "Theme", "plasma_theme") or
		ini_get(lnf_ini, "plasmarc][Theme", "name") or "oxygen"
	local scheme = nonempty(os.getenv("MAK4_COLOR_SCHEME")) or ini_get(st, "Theme", "color_scheme") or
		ini_get(lnf_ini, "kdeglobals][General", "ColorScheme") or "OxygenDark"
	local icons = nonempty(os.getenv("MAK4_ICON_THEME")) or ini_get(st, "Theme", "icon_theme") or
		ini_get(lnf_ini, "kdeglobals][Icons", "Theme") or "oxygen"
	local deco = ini_get(st, "Theme", "decoration")

	local roles = { "panel", "dock", "tasks", "buttons", "tray", "icons" }
	local role_paths, any_user, all_user = {}, false, true
	for _, r in ipairs(roles) do
		local u = ctx.assets_dir and (ctx.assets_dir .. "/" .. r) or nil
		if u and dir_exists(u) then
			role_paths[r] = u .. " (user)"
			any_user = true
		else
			role_paths[r] = ctx.root .. "/assets/" .. r .. " (bundled)"
			all_user = false
		end
	end
	local top_assets = any_user
		and (ctx.assets_dir .. (all_user and " (user)" or " (user, mixed)"))
		or (ctx.root .. "/assets (bundled)")

	print("Theme: " .. (name or plasma))
	print("Look-and-Feel: " .. lnf)
	print("Plasma theme: " .. plasma)
	print("Color scheme: " .. scheme)
	print("Icon theme: " .. icons)
	if deco then print("Decoration: " .. deco) end
	print("Assets: " .. top_assets)
	if ctx.verbose then
		local cfg_path = (ctx.panel_json and file_exists(ctx.panel_json)) and ctx.panel_json or (ctx.root .. "/config/panel.json")
		local cfg_raw = read_all(cfg_path)
		local cfg = cfg_raw and select(2, pcall(json_decode, cfg_raw)) or nil
		if type(cfg) ~= "table" then cfg = {} end

		for _, r in ipairs(roles) do print("  " .. r .. ": " .. role_paths[r]) end
		print("Panel config: " .. cfg_path)
		for _, k in ipairs({ "background", "text", "selection", "selectionText" }) do
			print("  " .. k .. ": " .. fmt_color(cfg[k]))
		end
	end
	return 0
end

local function sorted_keys(set)
	local out = {}
	for k in pairs(set) do out[#out + 1] = k end
	table.sort(out)
	return out
end

local function list_subdirs(dir, pred, set)
	if not dir_exists(dir) then return end
	for _, e in ipairs(capture_lines("ls -A " .. quote(dir))) do
		local full = dir .. "/" .. e
		if not pred or pred(full, e) then set[e] = true end
	end
end

local function cmd_list(ctx)
	local desktop, lnf, schemes, aurorae = {}, {}, {}, {}
	for _, d in ipairs(ctx.search_dirs) do
		list_subdirs(d .. "/plasma/desktoptheme", function(p) return is_plasma_theme_dir(p) end, desktop)
		list_subdirs(d .. "/plasma/look-and-feel", function(p) return file_exists(p .. "/contents/defaults") or file_exists(p .. "/metadata.json") or file_exists(p .. "/metadata.desktop") end, lnf)
		if dir_exists(d .. "/color-schemes") then
			for _, f in ipairs(capture_lines("ls -A " .. quote(d .. "/color-schemes"))) do
				local n = f:match("^(.*)%.colors$")
				if n then schemes[n] = true end
			end
		end
		list_subdirs(d .. "/aurorae/themes", function(p) return is_aurorae_dir(p) end, aurorae)
		list_subdirs(d .. "/aurorae", function(p, e) return e ~= "themes" and is_aurorae_dir(p) end, aurorae)
	end
	if ctx.vendor then
		list_subdirs(ctx.vendor .. "/oxygen/desktoptheme", function(p) return is_plasma_theme_dir(p) end, desktop)
		list_subdirs(ctx.vendor .. "/libplasma/src/desktoptheme", function(p) return is_plasma_theme_dir(p) end, desktop)
		list_subdirs(ctx.vendor .. "/oxygen/lookandfeel", function(p) return file_exists(p .. "/contents/defaults") end, lnf)
		if dir_exists(ctx.vendor .. "/oxygen/color-schemes") then
			for _, f in ipairs(capture_lines("ls -A " .. quote(ctx.vendor .. "/oxygen/color-schemes"))) do
				local n = f:match("^(.*)%.colors$")
				if n then schemes[n] = true end
			end
		end
	end

	local preset_items = {}
	for _, p in ipairs(PRESET_ORDER) do
		local pr = PRESETS[p]
		local inst = find_plasma_dir("breeze", ctx) ~= nil
			and find_plasma_dir(pr.plasma, ctx) ~= nil
			and find_icon_dir(pr.icons, ctx) ~= nil
			and find_color_file(pr.scheme, ctx) ~= nil
		preset_items[#preset_items + 1] = { name = p, state = inst and "installed" or "downloadable" }
	end
	local sections = {
		{ "Look-and-Feel", sorted_keys(lnf) },
		{ "Desktop themes", sorted_keys(desktop) },
		{ "Color schemes", sorted_keys(schemes) },
		{ "Aurorae decorations", sorted_keys(aurorae) },
	}
	if ctx.verbose then
		print("Presets:")
		for _, item in ipairs(preset_items) do
			print(string.format("  %-14s [%s]", item.name, item.state))
		end
		for _, s in ipairs(sections) do
			print(s[1] .. ":")
			if #s[2] == 0 then print("  (none)")
			else for _, item in ipairs(s[2]) do print("  " .. item) end end
		end
	else
		local p_parts = {}
		for _, item in ipairs(preset_items) do
			p_parts[#p_parts + 1] = item.name .. " [" .. item.state .. "]"
		end
		print("Presets: " .. table.concat(p_parts, ", "))
		for _, s in ipairs(sections) do
			if #s[2] > 0 then
				print(s[1] .. ": " .. table.concat(s[2], ", "))
			end
		end
	end
	return 0
end

local function parse_rgb(val)
	if not val then return nil end
	local r, g, b = val:match("^(%d+)%s*,%s*(%d+)%s*,%s*(%d+)$")
	if not r then return nil end
	r, g, b = tonumber(r), tonumber(g), tonumber(b)
	if not r or r > 255 or g > 255 or b > 255 then return nil end
	return { r / 255, g / 255, b / 255 }
end

local function ini_rgb(inis, group, key)
	for _, ini in ipairs(inis) do
		local c = parse_rgb(ini_get(ini, group, key))
		if c then return c end
	end
	return nil
end

local function update_panel_json(ctx, spec)
	if not ctx.panel_json then die("cannot locate panel.json (HOME and MAK4_CONFIG_DIR unset)") end
	local src_path = file_exists(ctx.panel_json) and ctx.panel_json or (ctx.root .. "/config/panel.json")
	local raw = read_all(src_path)
	if not raw then die("missing panel config: " .. src_path) end
	local ok, cfg = pcall(json_decode, raw)
	if not ok or type(cfg) ~= "table" then die("invalid JSON in " .. src_path) end

	local inis = {}
	local first = spec.scheme_only and spec.color_file or spec.plasma_colors
	local second = spec.scheme_only and spec.plasma_colors or spec.color_file
	if first then local i = read_ini(first); if i then inis[#inis + 1] = i end end
	if second and second ~= first then
		local i = read_ini(second); if i then inis[#inis + 1] = i end
	end
	if #inis == 0 then return end

	local bg = ini_rgb(inis, "Colors:Window", "BackgroundNormal") or ini_rgb(inis, "Colors:View", "BackgroundNormal")
	local fg = ini_rgb(inis, "Colors:Window", "ForegroundNormal") or ini_rgb(inis, "Colors:View", "ForegroundNormal")
	local sel = ini_rgb(inis, "Colors:Selection", "BackgroundNormal")
		or ini_rgb(inis, "Colors:Selection", "BackgroundAlternate")
		or ini_rgb(inis, "Colors:Window", "DecorationFocus")
		or ini_rgb(inis, "WM", "activeBackground")
		or ini_rgb(inis, "Colors:Window", "ForegroundLink")
	local sel_fg = ini_rgb(inis, "Colors:Selection", "ForegroundNormal") or fg

	if bg then json_set(cfg, "background", json_array(bg)) end
	if fg then json_set(cfg, "text", json_array(fg)) end
	if sel then json_set(cfg, "selection", json_array(sel)) end
	if sel_fg then json_set(cfg, "selectionText", json_array(sel_fg)) end

	write_atomic(ctx.panel_json, json_encode(cfg) .. "\n")
end

local function resolve_theme_spec(name, ctx)
	local spec = { name = name }
	local preset = PRESETS[name]
	if preset then
		spec.preset = preset
		ensure_preset_sources(preset, ctx)
		spec.look_and_feel = preset.lnf
		spec.plasma_theme = preset.plasma
		spec.color_scheme = preset.scheme
		spec.icon_theme = preset.icons
		spec.plasma_dir = find_plasma_dir(preset.plasma, ctx)
		spec.color_file = find_color_file(preset.scheme, ctx)
		if preset.light_scheme then
			local lf = find_color_file(preset.light_scheme, ctx)
			if lf then spec.dark_color_file = spec.color_file; spec.color_file = lf end
		end
		spec.icon_dir = find_icon_dir(preset.icons, ctx)
	else
		local lnf_dir = find_lnf_dir(name, ctx)
		if lnf_dir then
			local lnf = read_ini(lnf_dir .. "/contents/defaults")
			spec.look_and_feel = name
			spec.plasma_theme = ini_get(lnf, "plasmarc][Theme", "name") or name
			spec.color_scheme = ini_get(lnf, "kdeglobals][General", "ColorScheme")
			spec.icon_theme = ini_get(lnf, "kdeglobals][Icons", "Theme")
			spec.plasma_dir = find_plasma_dir(spec.plasma_theme, ctx)
			spec.color_file = find_color_file(spec.color_scheme, ctx)
			spec.icon_dir = find_icon_dir(spec.icon_theme, ctx)
			local dec = ini_get(lnf, "kwinrc][org.kde.kdecoration2", "theme")
			if dec then spec.decoration = find_aurorae_dir(dec, ctx) end
		else
			local pdir = find_plasma_dir(name, ctx)
			if pdir then
				spec.plasma_theme = name
				spec.plasma_dir = pdir
				spec.color_file = find_color_file(name, ctx)
				if spec.color_file then spec.color_scheme = name end
				spec.icon_theme = find_icon_dir(name, ctx) and name or (find_icon_dir("oxygen", ctx) and "oxygen" or nil)
				spec.icon_dir = find_icon_dir(spec.icon_theme, ctx)
				spec.decoration = find_aurorae_dir(name, ctx)
			else
				local cf = find_color_file(name, ctx)
				if not cf then return nil end
				local cur = read_ini(ctx.state_file)
				spec.scheme_only = true
				spec.color_scheme = name
				spec.color_file = cf
				spec.plasma_theme = ini_get(cur, "Theme", "plasma_theme") or "oxygen"
				spec.plasma_dir = find_plasma_dir(spec.plasma_theme, ctx)
				spec.icon_theme = ini_get(cur, "Theme", "icon_theme") or (find_icon_dir("oxygen", ctx) and "oxygen" or nil)
				spec.icon_dir = find_icon_dir(spec.icon_theme, ctx)
			end
		end
	end
	if ctx.decoration then
		local dec = find_aurorae_dir(ctx.decoration, ctx)
		if not dec then die("aurorae decoration not found: " .. ctx.decoration) end
		spec.decoration = dec
	elseif not spec.decoration and spec.plasma_theme then
		spec.decoration = find_aurorae_dir(spec.plasma_theme, ctx)
	end
	if spec.plasma_dir and file_exists(spec.plasma_dir .. "/colors") then
		spec.plasma_colors = spec.plasma_dir .. "/colors"
	end
	return spec
end

local function collect_theme_icons(ctx, spec, icon_lookup)
	local candidates, seen = { "places/folder", "apps/kde", "places/user-trash", "places/user-trash-full" }, {}
	for _, c in ipairs(candidates) do seen[c] = true end
	local iname = spec.icon_theme and basename(spec.icon_theme) or nil
	local tsv = iname and (file_exists(ctx.root .. "/themes/" .. iname .. ".tsv") and (ctx.root .. "/themes/" .. iname .. ".tsv") or nil)
	if not tsv then
		for _, d in ipairs(ctx.search_dirs) do
			local p = iname and (d .. "/themes/" .. iname .. ".tsv") or nil
			if p and file_exists(p) then tsv = p; break end
		end
	end
	local read_tsv = tsv or (file_exists(ctx.root .. "/themes/oxygen.tsv") and (ctx.root .. "/themes/oxygen.tsv") or nil)
	if read_tsv then
		local text = read_all(read_tsv) or ""
		for line in text:gmatch("[^\r\n]+") do
			local col3 = not line:match("^#") and line:match("^[^\t]+\t[^\t]+\t([^\t\r\n]+)") or nil
			if col3 and not seen[col3] then seen[col3] = true; candidates[#candidates + 1] = col3 end
		end
	end
	local has_scalable = dir_exists(spec.icon_dir .. "/scalable")
	local bases, bseen = {}, {}
	local function add_base(b) if #bases < 7 and nonempty(b) and not bseen[b] and dir_exists(b) then bseen[b] = true; bases[#bases + 1] = b end end
	add_base(dirname(spec.icon_dir))
	for _, d in ipairs(ctx.search_dirs) do add_base(d .. "/icons") end
	if ctx.vendor then add_base(ctx.vendor) end
	local base_args = {}
	for _, b in ipairs(bases) do base_args[#base_args + 1] = "-d"; base_args[#base_args + 1] = quote(b) end
	local bstr = table.concat(base_args, " ")
	local matched = {}
	for _, item in ipairs(candidates) do
		local cat, nm = item:match("^([^/]+)/(.*)$")
		if not cat then cat, nm = "", item end
		local ok = false
		if has_scalable then
			for _, sz in ipairs({ 256, 128, 64, 48, 32, 16 }) do
				if file_exists(string.format("%s/%dx%d/%s/%s.png", spec.icon_dir, sz, sz, cat, nm)) or
				   file_exists(string.format("%s/scalable/%s/%s.svg", spec.icon_dir, cat, nm)) or
				   file_exists(string.format("%s/scalable/%s/%s.svgz", spec.icon_dir, cat, nm)) then
					ok = true; break
				end
			end
		end
		if not ok then
			local p = capture_line(quote(icon_lookup) .. " " .. bstr .. " " .. quote(spec.icon_dir) .. " " .. quote(nm) .. " 64 2>/dev/null")
			ok = nonempty(p) ~= nil
		end
		if ok then matched[#matched + 1] = item end
	end
	return matched
end

local function copy_plasmarc(ctx, spec, dst_dir)
	local candidates = {}
	if spec.plasma_dir then candidates[#candidates + 1] = spec.plasma_dir .. "/plasmarc" end
	for _, d in ipairs(ctx.search_dirs) do
		candidates[#candidates + 1] = d .. "/plasma/desktoptheme/breeze/plasmarc"
	end
	if ctx.vendor then
		candidates[#candidates + 1] = ctx.vendor .. "/libplasma/src/desktoptheme/breeze/plasmarc"
		candidates[#candidates + 1] = ctx.vendor .. "/oxygen/desktoptheme/oxygen/plasmarc"
	end
	for _, c in ipairs(candidates) do
		if file_exists(c) then
			if not run("cp -f " .. quote(c) .. " " .. quote(dst_dir .. "/plasmarc")) then
				die("failed to copy plasmarc")
			end
			return
		end
	end
	write_atomic(dst_dir .. "/plasmarc", "[BlurBehindEffect]\nenabled=true\n")
end

local function exporter_env(ctx)
	local parts = {
		"env",
		"-u", "MAK4_LOOK_AND_FEEL",
		"-u", "MAK4_THEME",
		"-u", "MAK4_COLOR_SCHEME",
		"-u", "MAK4_ICON_THEME",
		"MAK4_BUILT=1",
		"MAK4_ROOT=" .. quote(ctx.root),
		"MAK4_DATA_DIR=" .. quote(ctx.data_dir),
	}
	if ctx.vendor then
		parts[#parts + 1] = "MAK4_VENDOR_DIR=" .. quote(ctx.vendor)
	elseif os.getenv("MAK4_VENDOR_DIR") ~= nil then
		parts[#parts + 1] = "MAK4_VENDOR_DIR=''"
	end
	return table.concat(parts, " ")
end

local function export_assets(ctx, spec)
	if not ctx.assets_dir then die("cannot locate data directory (HOME and MAK4_DATA_DIR unset)") end
	local tools = { "panel-export", "tasks-export", "buttons-export", "aurorae-export", "icon-lookup", "svg-filter" }
	local bin = {}
	for _, t in ipairs(tools) do
		local p = ctx.root .. "/build/" .. t
		if not exe_exists(p) then die("missing shipped exporter: " .. p) end
		bin[t] = p
	end
	local theme_export = ctx.root .. "/src/theme-export.lua"
	if not file_exists(theme_export) then die("missing " .. theme_export) end

	local plasma_in = spec.plasma_dir or spec.plasma_theme
	if not plasma_in then die("no Plasma desktop theme resolved for " .. spec.name) end
	local svg_colors = spec.scheme_only and spec.color_file or (spec.plasma_colors or spec.color_file)
	local env_pfx = exporter_env(ctx)
	local stage = ctx.assets_dir .. "/.stage." .. tostring(ffi.C.getpid())
	local log_path = stage .. "/.export.log"
	run("rm -rf " .. quote(stage))
	mkdir_p(stage)

	local function fail(msg)
		os.remove(log_path)
		run("rm -rf " .. quote(stage))
		die(msg)
	end

	local c_arg = svg_colors and (" --colors " .. quote(svg_colors)) or ""
	local d_arg = " --data-dir " .. quote(ctx.data_dir)
	if not run_logged(env_pfx .. " " .. quote(bin["panel-export"]) .. d_arg .. c_arg .. " " .. quote(plasma_in) .. " " .. quote(stage .. "/panel"), log_path, ctx.verbose) then
		fail("panel-export failed for " .. spec.name)
	end
	local solid_cmd = env_pfx .. " " .. quote(bin["panel-export"]) .. " --solid" .. d_arg .. c_arg .. " " .. quote(plasma_in) .. " " .. quote(stage .. "/panel/solid")
	local solid_ok = ctx.verbose
		and run(solid_cmd .. " 2>/dev/null")
		or run("( " .. solid_cmd .. " ) >" .. quote(log_path) .. " 2>&1")
	if not solid_ok then
		os.remove(log_path)
		if not run_logged(env_pfx .. " " .. quote(bin["panel-export"]) .. d_arg .. c_arg .. " " .. quote(plasma_in) .. " " .. quote(stage .. "/panel/solid"), log_path, ctx.verbose) then
			fail("panel-export solid failed for " .. spec.name)
		end
	end
	copy_plasmarc(ctx, spec, stage .. "/panel")

	mkdir_p(stage .. "/dock")
	if not run("cp -R " .. quote(stage .. "/panel/.") .. " " .. quote(stage .. "/dock/")) then
		fail("failed staging dock assets")
	end

	if not run_logged(env_pfx .. " " .. quote(bin["tasks-export"]) .. d_arg .. c_arg .. " " .. quote(plasma_in) .. " " .. quote(stage .. "/tasks"), log_path, ctx.verbose) then
		fail("tasks-export failed for " .. spec.name)
	end
	local hmin = tonumber(os.getenv("MAK4_TASKS_FRAME_MIN")) or 16
	local hmax = tonumber(os.getenv("MAK4_TASKS_FRAME_MAX")) or 96
	if not run_logged(env_pfx .. " " .. quote(bin["tasks-export"]) .. " --frames" .. d_arg .. c_arg .. " " .. quote(plasma_in) .. " " .. quote(stage .. "/tasks") .. " " .. hmin .. " " .. hmax, log_path, ctx.verbose) then
		fail("tasks-export --frames failed for " .. spec.name)
	end

	if spec.decoration then
		local bcmd = env_pfx .. " " .. quote(bin["aurorae-export"]) .. " " .. quote(spec.decoration) .. " " .. quote(stage .. "/buttons")
		if svg_colors then bcmd = bcmd .. " " .. quote(svg_colors) end
		if not run_logged(bcmd, log_path, ctx.verbose) then fail("aurorae-export failed for " .. spec.decoration) end
	else
		local light_c = spec.color_file or spec.plasma_colors
		local bcmd = env_pfx .. " " .. quote(bin["buttons-export"]) .. " " .. quote(stage .. "/buttons")
		if light_c then bcmd = bcmd .. " " .. quote(light_c) end
		if spec.dark_color_file then bcmd = bcmd .. " " .. quote(spec.dark_color_file) end
		if not run_logged(bcmd, log_path, ctx.verbose) then fail("buttons-export failed for " .. spec.name) end
	end

	local exported_roles = { "panel", "dock", "tasks", "buttons" }
	if spec.icon_dir then
		local tcmd = env_pfx .. " luajit " .. quote(theme_export) .. " tray --root " .. quote(ctx.root) ..
			" --data-dir " .. quote(ctx.data_dir) .. " --theme " .. quote(spec.plasma_theme) ..
			" --icon-theme " .. quote(spec.icon_dir) .. " --out " .. quote(stage .. "/tray")
		if svg_colors then tcmd = tcmd .. " --colors " .. quote(svg_colors) end
		if not run_logged(tcmd, log_path, ctx.verbose) then fail("tray export failed for " .. spec.name) end
		exported_roles[#exported_roles + 1] = "tray"

		local items = collect_theme_icons(ctx, spec, bin["icon-lookup"])
		if #items > 0 then
			local qitems = {}
			for idx, it in ipairs(items) do qitems[idx] = quote(it) end
			local icmd = env_pfx .. " luajit " .. quote(theme_export) .. " icons --root " .. quote(ctx.root) ..
				" --data-dir " .. quote(ctx.data_dir) .. " --theme " .. quote(spec.plasma_theme) ..
				" --icon-theme " .. quote(spec.icon_dir) .. " --out " .. quote(stage .. "/icons") ..
				" " .. table.concat(qitems, " ")
			if not run_logged(icmd, log_path, ctx.verbose) then fail("icon export failed for " .. spec.name) end
			exported_roles[#exported_roles + 1] = "icons"
		end
	end

	for _, role in ipairs(exported_roles) do
		local dst = ctx.assets_dir .. "/" .. role
		local old = dst .. ".old"
		run("rm -rf " .. quote(old))
		if dir_exists(dst) then
			local ok, rerr = os.rename(dst, old)
			if not ok then fail("cannot rotate " .. dst .. ": " .. tostring(rerr)) end
		end
		local ok, rerr = os.rename(stage .. "/" .. role, dst)
		if not ok then
			if dir_exists(old) then os.rename(old, dst) end
			fail("cannot install " .. dst .. ": " .. tostring(rerr))
		end
		run("rm -rf " .. quote(old))
	end
	os.remove(log_path)
	run("rm -rf " .. quote(stage))
end

local function write_theme_state(ctx, spec)
	local lines = {
		"[Theme]",
		"name=" .. (spec.name or ""),
		"look_and_feel=" .. (spec.look_and_feel or ""),
		"plasma_theme=" .. (spec.plasma_theme or ""),
		"color_scheme=" .. (spec.color_scheme or ""),
		"color_file=" .. (spec.color_file or spec.plasma_colors or ""),
		"icon_theme=" .. (spec.icon_theme or ""),
		"decoration=" .. (spec.decoration or ""),
	}
	write_atomic(ctx.state_file, table.concat(lines, "\n") .. "\n")
end

local function cmd_switch(name, ctx)
	local spec = resolve_theme_spec(name, ctx)
	if not spec then die("unknown theme: " .. name) end
	export_assets(ctx, spec)
	update_panel_json(ctx, spec)
	write_theme_state(ctx, spec)
	local no_reload_env = nonempty(os.getenv("MAK4_THEME_NO_RELOAD"))
	local reloaded = false
	if not ctx.no_reload and (not no_reload_env or no_reload_env == "0") then
		local tmp_base = (nonempty(os.getenv("TMPDIR")) or "/tmp"):gsub("/+$", "")
		local reload_log = tmp_base .. "/mak4-theme-reload-" .. tostring(ffi.C.getpid()) .. ".log"
		if not run_logged(quote(ctx.self_bin) .. " off", reload_log, ctx.verbose) then
			os.remove(reload_log)
			die("reload failed during mak4 off")
		end
		if not run_logged(quote(ctx.self_bin) .. " on", reload_log, ctx.verbose) then
			os.remove(reload_log)
			die("reload failed during mak4 on")
		end
		os.remove(reload_log)
		reloaded = true
	end
	if ctx.verbose then
		print("Switched theme to " .. spec.name .. " (" .. ctx.assets_dir .. ")")
	else
		print("Switched theme to " .. spec.name .. (reloaded and " (reloaded)." or "."))
	end
	return 0
end

local function usage(out)
	out:write("usage: mak4 theme [-v | --verbose] [status | list | <name>] [--no-reload]\n")
end

local function parse_args()
	local env_nr = nonempty(os.getenv("MAK4_THEME_NO_RELOAD"))
	local env_v = nonempty(os.getenv("MAK4_VERBOSE"))
	local opts = {
		no_reload = env_nr ~= nil and env_nr ~= "0",
		verbose = env_v ~= nil and env_v ~= "0",
	}
	local pos, i = {}, 1
	while i <= #arg do
		local a = arg[i]
		if a == "-h" or a == "--help" then
			usage(io.stdout); os.exit(0)
		elseif a == "-v" or a == "--verbose" then
			opts.verbose = true
		elseif a == "--no-reload" then
			opts.no_reload = true
		elseif a == "--root" or a == "--data-dir" or a == "--decoration" then
			if i >= #arg then
				io.stderr:write("mak4 theme: missing value for '" .. a .. "'\n")
				os.exit(2)
			end
			i = i + 1
			opts[a:sub(3):gsub("-", "_")] = arg[i]
		elseif a:sub(1, 2) == "--" or (a:sub(1, 1) == "-" and #a > 1) then
			io.stderr:write("mak4 theme: unknown option '" .. a .. "'\n")
			os.exit(2)
		else
			pos[#pos + 1] = a
		end
		i = i + 1
	end
	if #pos > 1 then
		io.stderr:write("mak4 theme: unexpected argument '" .. pos[2] .. "'\n")
		os.exit(2)
	end
	return pos[1] or "status", opts
end

local target, opts = parse_args()
local ctx = build_ctx(opts)
if target == "status" then os.exit(cmd_status(ctx))
elseif target == "list" then os.exit(cmd_list(ctx))
else os.exit(cmd_switch(target, ctx)) end
