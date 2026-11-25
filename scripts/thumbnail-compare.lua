-- Compares build/mak4-thumbnail with the ffprobe and ffmpeg commands it
-- replaces, on disposable fixtures made with ffmpeg. Reports per fixture the
-- dimensions, the largest and mean channel difference, wall time and peak
-- RSS. Usage: luajit scripts/thumbnail-compare.lua [build/mak4-thumbnail]
local helper = arg[1] or "build/mak4-thumbnail"
local ff, probe = "/opt/homebrew/bin/ffmpeg", "/opt/homebrew/bin/ffprobe"
local dir = os.tmpname()
os.remove(dir)
assert(os.execute("mkdir -p " .. dir))
local max = 256

local function sh(cmd)
	local p = assert(io.popen(cmd .. " 2>/dev/null"))
	local out = p:read("*a")
	p:close()
	return out
end

local function make(name, args)
	os.execute(ff .. " -v error -y " .. args .. " " .. dir .. "/" .. name .. " 2>/dev/null")
	return dir .. "/" .. name
end

local src = "-f lavfi -i testsrc2=size=640x360:rate=25:duration=6"
local fixtures = {
	{"h264.mkv", make("h264.mkv", src .. " -c:v libx264 -pix_fmt yuv420p")},
	{"vp9.webm", make("vp9.webm", src .. " -c:v libvpx-vp9 -b:v 300k")},
	{"rotated.mp4", make("rotated.mp4", "-display_rotation 90 " .. src .. " -c:v libx264 -pix_fmt yuv420p")},
	{"hdr10.mkv", make("hdr10.mkv", src .. " -c:v libx265 -pix_fmt yuv420p10le -x265-params log-level=none -color_primaries bt2020 -color_trc smpte2084 -colorspace bt2020nc")},
	{"fullrange.mkv", make("fullrange.mkv", src .. " -c:v libx264 -pix_fmt yuvj420p -color_range pc")},
	{"av1.webm", make("av1.webm", src .. " -c:v libsvtav1 -pix_fmt yuv420p10le")},
	{"odd.mkv", make("odd.mkv", "-f lavfi -i testsrc2=size=333x101:rate=10:duration=3 -c:v libx264 -pix_fmt yuv420p")},
	{"cover.opus", (function()
		local png = make("cover.png", "-f lavfi -i testsrc2=size=300x300 -frames:v 1")
		return make("cover.mka", "-f lavfi -i sine=duration=2 -i " .. png .. " -map 0 -map 1 -c:a libopus -c:v png -disposition:v attached_pic")
	end)(), cover = true},
	{"nocover.opus", make("nocover.opus", "-f lavfi -i sine=duration=2 -c:a libopus"), cover = true},
}
local truncated = dir .. "/truncated.mkv"
os.execute("head -c 40000 " .. fixtures[1][2] .. " > " .. truncated)
fixtures[#fixtures + 1] = {"truncated.mkv", truncated}
local junk = dir .. "/junk.mkv"
os.execute("head -c 20000 /dev/urandom > " .. junk)
fixtures[#fixtures + 1] = {"junk.mkv", junk}

-- Old path: the same commands as src/finder/preview.c, rendered to raw BGRA.
local function old(f)
	local scale = "thumbnail=20,scale=" .. max .. ":" .. max .. ":force_original_aspect_ratio=decrease"
	if f.cover then
		return ff .. " -v error -i " .. f[2] .. " -map 0:v:0 -frames:v 1 -f rawvideo -pix_fmt bgra -"
	end
	local d = tonumber(sh(probe .. " -v error -show_entries format=duration -of csv=p=0 " .. f[2])) or 0
	return ff .. " -v error -ss " .. d * 0.2 .. " -i " .. f[2] .. " -frames:v 1 -vf " .. scale .. " -f rawvideo -pix_fmt bgra -"
end

local function read(path)
	local f = io.open(path, "rb")
	if not f then return "" end
	local s = f:read("*a")
	f:close()
	return s
end

local function timed(cmd, out)
	os.execute("/usr/bin/time -l sh -c '" .. cmd .. " > " .. out .. " 2>/dev/null' 2> " .. dir .. "/time")
	local t = read(dir .. "/time")
	local real = tonumber(t:match("([%d%.]+) real")) or 0
	local rss = tonumber(t:match("(%d+)%s+maximum resident set size")) or 0
	return real, rss / 1048576
end


print(string.format("%-14s %-10s %-10s %8s %8s %13s %13s", "fixture", "old", "new", "maxdiff", "meandiff", "old s/MB", "new s/MB"))
for _, f in ipairs(fixtures) do
	local po, pn = dir .. "/old.raw", dir .. "/new.raw"
	-- The probe's time counts toward the old path.
	local t0 = os.clock()
	local to, ro = timed(old(f) .. (f.cover and "" or ""), po)
	if not f.cover then
		local tp = timed(probe .. " -v error -show_entries format=duration -of csv=p=0 " .. f[2], "/dev/null")
		to = to + tp
	end
	local tn, rn = timed(helper .. (f.cover and " -c " or " ") .. f[2] .. " " .. max, pn)
	local a, b = read(po), read(pn)
	local w, h, header = b:match("^mak4%-thumbnail (%d+) (%d+)\n()")
	local newsize, oldsize = w and (w .. "x" .. h) or "none", #a > 0 and (#a .. "B") or "none"
	local maxd, mean = "-", "-"
	if w and #a == w * h * 4 then
		oldsize = w .. "x" .. h
		local pix = b:sub(header)
		local m, sum = 0, 0
		for i = 1, #a do
			local d = math.abs(a:byte(i) - pix:byte(i))
			if d > m then m = d end
			sum = sum + d
		end
		maxd, mean = tostring(m), string.format("%.2f", sum / #a)
	end
	print(string.format("%-14s %-10s %-10s %8s %8s %6.3f/%-6.1f %6.3f/%-6.1f", f[1], oldsize, newsize, maxd, mean, to, ro, tn, rn))
	_ = t0
end
os.execute("rm -r " .. dir)
