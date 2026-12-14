#!/usr/bin/env luajit
local dir = debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.'
local proc = dofile(dir .. '/proc.lua')

local mkd_bin = proc.which('mkd') or '/opt/homebrew/bin/mkd'

local tracked_native = {
	'WindowServer',
	'Dock',
	'ControlCenter',
	'SystemUIServer',
	'WindowManager',
	'MenuBarAgent',
	'DockHelper',
	'TextInputMenuAgent',
}

local tracked_mkd = {
	'panel-items',
	'menubar-bar',
	'window-buttons',
	'mkd-dockd',
	'panel-session',
	'mkd-root',
}

local function parse_mem_mb(s)
	if not s then return nil end
	local val, unit = s:match('([%d%.]+)%s*([KMGkmg])')
	if not val then return nil end
	local n = tonumber(val)
	unit = unit:upper()
	if unit == 'K' then return n / 1024.0 end
	if unit == 'M' then return n end
	if unit == 'G' then return n * 1024.0 end
	return nil
end

local function list_pids()
	local r = proc.run({ '/bin/ps', '-ax', '-o', 'pid=,uid=,rss=,time=,comm=' })
	assert(r.ok, 'ps failed: ' .. r.err)
	local by_name = {}
	for line in r.out:gmatch('[^\n]+') do
		local pid_s, uid_s, rss_s, cputime, comm = line:match('^%s*(%d+)%s+(%d+)%s+(%d+)%s+(%S+)%s+(.-)%s*$')
		if pid_s and comm then
			local base = comm:match('([^/]+)$') or comm
			local t = by_name[base]
			if not t then t = {}; by_name[base] = t end
			t[#t + 1] = {
				pid = tonumber(pid_s),
				uid = tonumber(uid_s),
				rss_mb = tonumber(rss_s) / 1024.0,
				cputime = cputime,
				name = base,
			}
		end
	end
	return by_name
end

local function vmmap_footprint_mb(pid, uid, have_sudo)
	local cmd = (uid ~= proc.getuid() and have_sudo)
		and { 'sudo', '-n', '/usr/bin/vmmap', '--summary', tostring(pid) }
		or { '/usr/bin/vmmap', '--summary', tostring(pid) }
	local r = proc.run(cmd, { capture_err = true })
	if not r.ok then return nil end
	local peak = r.out:match('Physical footprint %(peak%):%s*([^\n]+)')
	local cur = r.out:match('Physical footprint:%s*([^\n]+)')
	return parse_mem_mb(cur), parse_mem_mb(peak)
end

local function sample_top(samples, interval_s)
	local r = proc.run({
		'/usr/bin/top', '-l', tostring(samples), '-s', tostring(interval_s),
		'-stats', 'pid,cpu,idlew',
	}, { capture_err = true })
	assert(r.ok, 'top failed: ' .. r.err)
	local last_block = r.out:match('.*\nPID%s+%%CPU%s+IDLEW%s*\n(.*)') or r.out
	local stats = {}
	for line in last_block:gmatch('[^\n]+') do
		local pid_s, cpu_s, idlew_s = line:match('^%s*(%d+)%s+([%d%.]+)%s+(%d+)')
		if pid_s then
			stats[tonumber(pid_s)] = {
				cpu = tonumber(cpu_s),
				idlew = tonumber(idlew_s),
			}
		end
	end
	return stats
end

local function collect_snapshot(names, have_sudo, samples, interval_s)
	local top_stats = sample_top(samples, interval_s)
	local ps_map = list_pids()
	local rows = {}
	local tot = { procs = 0, rss = 0, foot = 0, foot_known = 0, cpu = 0, idlew = 0 }

	for _, name in ipairs(names) do
		local list = ps_map[name] or {}
		local agg = {
			name = name,
			count = #list,
			rss = 0,
			foot = 0,
			has_foot = (#list > 0),
			cpu = 0,
			idlew = 0,
		}
		for _, p in ipairs(list) do
			agg.rss = agg.rss + p.rss_mb
			local f = vmmap_footprint_mb(p.pid, p.uid, have_sudo)
			if f then agg.foot = agg.foot + f else agg.has_foot = false end
			local ts = top_stats[p.pid]
			if ts then
				agg.cpu = agg.cpu + ts.cpu
				agg.idlew = agg.idlew + ts.idlew
			end
		end
		rows[#rows + 1] = agg
		tot.procs = tot.procs + agg.count
		tot.rss = tot.rss + agg.rss
		tot.foot = tot.foot + (agg.has_foot and agg.foot or agg.rss)
		if agg.has_foot then tot.foot_known = tot.foot_known + 1 end
		tot.cpu = tot.cpu + agg.cpu
		tot.idlew = tot.idlew + agg.idlew
	end
	return rows, tot, ps_map
end

local function time_cmd(argv)
	local t0 = proc.now_ms()
	local r = proc.run(argv, { capture_err = true })
	local dt = proc.now_ms() - t0
	assert(r.ok, table.concat(argv, ' ') .. ' failed:\n' .. r.err .. r.out)
	return dt, r.out
end

local function fmt_mb(v, known)
	if known == false or not v then return 'n/a' end
	return string.format('%.1f', v)
end

local function main()
	local sudo_file = os.getenv('MKD_SUDO_FILE')
	if sudo_file and sudo_file ~= '' and proc.exists(sudo_file) then
		local r = proc.run({ 'sudo', '-S', '-v' }, {
			stdin = proc.read_file(sudo_file),
			capture_err = true,
		})
		assert(r.ok, 'sudo -S -v failed: ' .. r.err)
	end
	local have_sudo = proc.run({ 'sudo', '-n', 'true' }, { quiet = true }).ok
	assert(have_sudo, 'cached sudo required for mkd 0 / mkd 1 benchmark; run sudo -v or set MKD_SUDO_FILE')

	local timings = {}
	timings[#timings + 1] = { 'mkd 0 (restore native)', time_cmd({ mkd_bin, '0' }) }
	proc.sleep_ms(2500)
	local native_rows, native_tot = collect_snapshot(tracked_native, have_sudo, 3, 3)

	timings[#timings + 1] = { 'mkd 1 (start bottom panel)', time_cmd({ mkd_bin, '1' }) }
	proc.sleep_ms(2500)

	local all_mkd = {}
	for _, n in ipairs(tracked_native) do all_mkd[#all_mkd + 1] = n end
	for _, n in ipairs(tracked_mkd) do all_mkd[#all_mkd + 1] = n end
	local combined_rows, _, ps_map = collect_snapshot(all_mkd, have_sudo, 3, 3)

	timings[#timings + 1] = { 'mkd -p location top', time_cmd({ mkd_bin, '-p', 'location', 'top' }) }
	proc.sleep_ms(1000)
	timings[#timings + 1] = { 'mkd -p location bottom', time_cmd({ mkd_bin, '-p', 'location', 'bottom' }) }
	proc.sleep_ms(1500)

	local mkd_nat_rows, mkd_own_rows = {}, {}
	local mkd_nat_tot = { procs = 0, rss = 0, foot = 0, cpu = 0, idlew = 0 }
	local mkd_own_tot = { procs = 0, rss = 0, foot = 0, cpu = 0, idlew = 0 }
	local native_set = {}
	for _, n in ipairs(tracked_native) do native_set[n] = true end

	for _, r in ipairs(combined_rows) do
		local dest, dst_tot = native_set[r.name] and mkd_nat_rows or mkd_own_rows,
			native_set[r.name] and mkd_nat_tot or mkd_own_tot
		dest[#dest + 1] = r
		dst_tot.procs = dst_tot.procs + r.count
		dst_tot.rss = dst_tot.rss + r.rss
		dst_tot.foot = dst_tot.foot + (r.has_foot and r.foot or r.rss)
		dst_tot.cpu = dst_tot.cpu + r.cpu
		dst_tot.idlew = dst_tot.idlew + r.idlew
	end

	print('### 1. Control-Plane Toggle & Location-Switch Latency')
	print('')
	print('| Operation | Wall Time (ms) |')
	print('|---|---:|')
	for _, t in ipairs(timings) do
		print(string.format('| %s | %.1f |', t[1], t[2]))
	end
	print('')

	print('### 2. Per-Process Overhead (3 s idle sample window after 2.5 s settle)')
	print('')
	print('| Process | Group | Native Foot (MB) | Native %CPU | Native IDLEW | mkd Foot (MB) | mkd %CPU | mkd IDLEW | Count |')
	print('|---|---|---:|---:|---:|---:|---:|---:|---:|')
	local nat_map = {}
	for _, r in ipairs(native_rows) do nat_map[r.name] = r end
	for _, r in ipairs(mkd_nat_rows) do
		local b = nat_map[r.name]
		print(string.format('| %s | Native system | %s | %.1f | %d | %s | %.1f | %d | %d |',
			r.name,
			fmt_mb(b.has_foot and b.foot or b.rss, true), b.cpu, b.idlew,
			fmt_mb(r.has_foot and r.foot or r.rss, true), r.cpu, r.idlew, r.count))
	end
	for _, r in ipairs(mkd_own_rows) do
		print(string.format('| %s | mkd runtime | — | — | — | %s | %.1f | %d | %d |',
			r.name, fmt_mb(r.has_foot and r.foot or r.rss, true), r.cpu, r.idlew, r.count))
	end
	print('')

	local grand_foot = mkd_nat_tot.foot + mkd_own_tot.foot
	local grand_rss = mkd_nat_tot.rss + mkd_own_tot.rss
	local grand_cpu = mkd_nat_tot.cpu + mkd_own_tot.cpu
	local grand_idlew = mkd_nat_tot.idlew + mkd_own_tot.idlew
	print('### 3. Aggregate Resource Summary')
	print('')
	print('| Metric | Native (`mkd 0`) | Active (`mkd 1` total) | `mkd`-only | Native under `mkd` | Delta vs Native |')
	print('|---|---:|---:|---:|---:|---:|')
	print(string.format('| Footprint (MB) | %.1f | %.1f | %.1f | %.1f | %+.1f |',
		native_tot.foot, grand_foot, mkd_own_tot.foot, mkd_nat_tot.foot, grand_foot - native_tot.foot))
	print(string.format('| RSS (MB) | %.1f | %.1f | %.1f | %.1f | %+.1f |',
		native_tot.rss, grand_rss, mkd_own_tot.rss, mkd_nat_tot.rss, grand_rss - native_tot.rss))
	print(string.format('| Idle CPU (%%) | %.1f | %.1f | %.1f | %.1f | %+.1f |',
		native_tot.cpu, grand_cpu, mkd_own_tot.cpu, mkd_nat_tot.cpu, grand_cpu - native_tot.cpu))
	print(string.format('| Idle wakeups (3s IDLEW) | %d | %d | %d | %d | %+d |',
		native_tot.idlew, grand_idlew, mkd_own_tot.idlew, mkd_nat_tot.idlew, grand_idlew - native_tot.idlew))
	print(string.format('\nmkd-root daemon count: %d', #(ps_map['mkd-root'] or {})))
end

main()
