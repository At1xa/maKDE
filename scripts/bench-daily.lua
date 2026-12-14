#!/usr/bin/env luajit
local dir = debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.'
local proc = dofile(dir .. '/proc.lua')
local R = dofile(dir .. '/research.lua')
local root = assert(proc.realpath(dir .. '/..'))

local SYSTEM_PROCS = {
	'WindowServer',
	'ControlCenter',
	'MenuBarAgent',
	'SystemUIServer',
	'Dock',
	'WindowManager',
	'Finder',
	'distnoted',
}

local MAK4_PROCS = {
	'panel-items',
	'window-buttons',
	'menubar-bar',
	'mak4-dockd',
	'panel-session',
	'mak4-root',
}

local function usage()
	io.write(table.concat({
		'usage:',
		'  bench-daily.lua [--seconds N] [--label NAME] [--out PATH] [--interactive]',
		'  bench-daily.lua --compare FILEA FILEB',
		'',
		'options:',
		'  --seconds N        idle measurement window in seconds (default: 20)',
		'  --label NAME       snapshot label (default: auto-detect "mak4" or "native")',
		'  --out PATH         save JSON snapshot to PATH',
		'  --interactive      run available non-destructive latency probes in ./build',
		'  --compare A B      compare two saved JSON snapshots side-by-side',
		'  -h, --help         show this help',
	}, '\n') .. '\n')
end

local function die(msg)
	io.stderr:write('bench-daily.lua: ', msg, '\n')
	os.exit(1)
end

local function parse_args(argv)
	local opts = { seconds = 20, interactive = false }
	local i = 1
	while i <= #argv do
		local a = argv[i]
		if a == '-h' or a == '--help' then
			opts.help = true
			return opts
		elseif a == '--seconds' then
			i = i + 1
			local n = tonumber(argv[i])
			if not n or n % 1 ~= 0 or n < 1 then
				die('--seconds requires an integer >= 1')
			end
			opts.seconds = n
		elseif a == '--label' then
			i = i + 1
			if not argv[i] or argv[i] == '' then
				die('--label requires a non-empty name')
			end
			opts.label = argv[i]
		elseif a == '--out' then
			i = i + 1
			if not argv[i] or argv[i] == '' then
				die('--out requires a file path')
			end
			opts.out = argv[i]
		elseif a == '--interactive' then
			opts.interactive = true
		elseif a == '--compare' then
			if not argv[i + 1] or not argv[i + 2] then
				die('--compare requires two JSON snapshot paths: FILEA FILEB')
			end
			opts.compare = { argv[i + 1], argv[i + 2] }
			i = i + 2
		else
			die('unknown argument: ' .. a)
		end
		i = i + 1
	end
	if opts.compare and (opts.out or opts.label or opts.interactive) then
		die('--compare cannot be combined with capture options')
	end
	return opts
end

local function parse_ps_time(s)
	local d, h, m, sec = s:match('^(%d+)-(%d+):(%d+):([%d%.]+)$')
	if d then
		return tonumber(d) * 86400 + tonumber(h) * 3600 + tonumber(m) * 60 + tonumber(sec)
	end
	local m2, sec2 = s:match('^(%d+):([%d%.]+)$')
	if m2 then
		return tonumber(m2) * 60 + tonumber(sec2)
	end
	local h3, m3, sec3 = s:match('^(%d+):(%d+):([%d%.]+)$')
	if h3 then
		return tonumber(h3) * 3600 + tonumber(m3) * 60 + tonumber(sec3)
	end
	return 0
end

local function list_pids()
	local r = proc.run({ '/bin/ps', '-ax', '-o', 'pid=,uid=,rss=,time=,comm=' }, { capture_err = true })
	assert(r.ok, 'ps failed: ' .. r.err)
	local by_pid, by_name = {}, {}
	for line in r.out:gmatch('[^\n]+') do
		local pid_s, uid_s, rss_s, tm_s, comm = line:match('^%s*(%d+)%s+(%d+)%s+(%d+)%s+(%S+)%s+(.-)%s*$')
		if pid_s and comm then
			local pid = tonumber(pid_s)
			local base = comm:match('([^/]+)$') or comm
			local entry = {
				pid = pid,
				uid = tonumber(uid_s),
				rss_mib = tonumber(rss_s) / 1024.0,
				cpu_s = parse_ps_time(tm_s),
				name = base,
			}
			by_pid[pid] = entry
			local list = by_name[base]
			if not list then
				list = {}
				by_name[base] = list
			end
			list[#list + 1] = entry
		end
	end
	return by_pid, by_name
end

local function is_mak4_active()
	local r = proc.run({ '/bin/ps', '-ax', '-o', 'pid=,args=' }, { capture_err = true })
	if not r.ok then return false end
	local self_pid = proc.getpid()
	for line in r.out:gmatch('[^\n]+') do
		local pid_s, cmd = line:match('^%s*(%d+)%s+(.-)%s*$')
		if pid_s and tonumber(pid_s) ~= self_pid and cmd then
			local bin = cmd:match('^(%S+)')
			local base = bin and (bin:match('([^/]+)$') or bin) or ''
			if base == 'panel-items' and (cmd:match('%s+panel%s') or cmd:match('%s+panel$')) then
				return true
			end
		end
	end
	return false
end

local function parse_count_tok(tok)
	if not tok or tok == '-' or tok == 'N/A' then return 0 end
	local clean = tok:gsub('[+-]$', '')
	local num, unit = clean:match('^([+-]?[%d%.]+)([KMGkmg]?)$')
	if not num then return 0 end
	local v = tonumber(num) or 0
	unit = unit:upper()
	if unit == 'K' then return v * 1000 end
	if unit == 'M' then return v * 1000000 end
	if unit == 'G' then return v * 1000000000 end
	return v
end

local function sample_top(seconds)
	local r = proc.run({
		'/usr/bin/top', '-l', '2', '-s', tostring(seconds), '-c', 'd',
		'-stats', 'pid,cpu,th,csw,idlew',
	}, { capture_err = true, timeout_ms = (seconds + 30) * 1000 })
	assert(r.ok, r.timed_out and 'top timed out' or ('top failed: ' .. r.err))
	local blocks, cur, in_table = {}, nil, false
	for line in r.out:gmatch('[^\n]+') do
		if line:match('^%s*PID%s+%%CPU%s+#TH%s+CSW%s+IDLEW') then
			cur = {}
			blocks[#blocks + 1] = cur
			in_table = true
		elseif in_table then
			if line:match('^Processes:') then
				in_table = false
			elseif line:match('^%s*%d+') then
				local pid_s, cpu_s, th_s, csw_s, idlew_s = line:match('^%s*(%d+)%s+(%S+)%s+(%S+)%s+(%S+)%s+(%S+)')
				if pid_s then
					local clean_cpu = (cpu_s or ''):gsub('[+-]$', '')
					local th_num = (th_s or ''):match('^([+-]?%d+)')
					cur[tonumber(pid_s)] = {
						cpu = tonumber(clean_cpu) or 0,
						th = tonumber(th_num) or 0,
						csw = parse_count_tok(csw_s),
						idlew = parse_count_tok(idlew_s),
					}
				end
			end
		end
	end
	assert(#blocks >= 2, 'top returned fewer than 2 samples')
	return blocks[1], blocks[#blocks]
end

local function footprint_mib(pid, uid, my_uid)
	if my_uid ~= 0 and uid ~= my_uid then
		return nil
	end
	local r = proc.run({
		'/usr/bin/footprint', '-f', 'bytes', '--noCategories', '-p', tostring(pid),
	}, { capture_err = true })
	if not r.ok then
		return nil
	end
	local bytes = r.out:match('phys_footprint:%s*(%d+)')
	if not bytes then
		return nil
	end
	return tonumber(bytes) / (1024.0 * 1024.0)
end

local function collect_group(names, group_name, ps_before, ps_after_by_name, top1, top2, seconds, my_uid)
	local rows = {}
	local tot = {
		procs_present = 0,
		pids = 0,
		footprint_mib = 0,
		footprint_measured_pids = 0,
		rss_mib = 0,
		threads = 0,
		cpu_pct = 0,
		cpu_delta_s = 0,
		idlew_s = 0,
		csw_s = 0,
	}

	for _, name in ipairs(names) do
		local list = ps_after_by_name[name] or {}
		local row = {
			name = name,
			group = group_name,
			pids = #list,
			footprint_mib = (#list == 0) and 0 or R.null,
			footprint_measured = 0,
			rss_mib = 0,
			threads = 0,
			cpu_pct = 0,
			cpu_delta_s = 0,
			idlew_s = 0,
			csw_s = 0,
		}
		local fp_sum = 0
		for _, p in ipairs(list) do
			row.rss_mib = row.rss_mib + p.rss_mib
			local fp = footprint_mib(p.pid, p.uid, my_uid)
			if fp then
				fp_sum = fp_sum + fp
				row.footprint_measured = row.footprint_measured + 1
			end
			local b1 = ps_before[p.pid]
			if b1 then
				row.cpu_delta_s = row.cpu_delta_s + math.max(0, p.cpu_s - b1.cpu_s)
			end
			local t2 = top2[p.pid]
			if t2 then
				local t1 = top1[p.pid]
				row.threads = row.threads + math.max(0, (t1 and t1.th or 0) + t2.th)
				row.cpu_pct = row.cpu_pct + t2.cpu
				row.csw_s = row.csw_s + (math.max(0, t2.csw) / seconds)
				row.idlew_s = row.idlew_s + (math.max(0, t2.idlew) / seconds)
			end
		end
		if row.footprint_measured > 0 then
			row.footprint_mib = fp_sum
		end
		rows[#rows + 1] = row

		if row.pids > 0 then
			tot.procs_present = tot.procs_present + 1
		end
		tot.pids = tot.pids + row.pids
		tot.footprint_measured_pids = tot.footprint_measured_pids + row.footprint_measured
		if type(row.footprint_mib) == 'number' then
			tot.footprint_mib = tot.footprint_mib + row.footprint_mib
		end
		tot.rss_mib = tot.rss_mib + row.rss_mib
		tot.threads = tot.threads + row.threads
		tot.cpu_pct = tot.cpu_pct + row.cpu_pct
		tot.cpu_delta_s = tot.cpu_delta_s + row.cpu_delta_s
		tot.idlew_s = tot.idlew_s + row.idlew_s
		tot.csw_s = tot.csw_s + row.csw_s
	end

	return rows, tot
end

local function sum_totals(a, b)
	return {
		procs_present = a.procs_present + b.procs_present,
		pids = a.pids + b.pids,
		footprint_mib = a.footprint_mib + b.footprint_mib,
		footprint_measured_pids = a.footprint_measured_pids + b.footprint_measured_pids,
		rss_mib = a.rss_mib + b.rss_mib,
		threads = a.threads + b.threads,
		cpu_pct = a.cpu_pct + b.cpu_pct,
		cpu_delta_s = a.cpu_delta_s + b.cpu_delta_s,
		idlew_s = a.idlew_s + b.idlew_s,
		csw_s = a.csw_s + b.csw_s,
	}
end

local function summarize_samples(vals)
	local s = {}
	for _, v in ipairs(vals) do s[#s + 1] = v end
	table.sort(s)
	local sum = 0
	for _, v in ipairs(s) do sum = sum + v end
	local mid = math.floor(#s / 2)
	local med = (#s % 2 == 1) and s[mid + 1] or ((s[mid] + s[mid + 1]) / 2.0)
	return {
		count = #s,
		min_ms = s[1],
		median_ms = med,
		mean_ms = sum / #s,
		max_ms = s[#s],
	}
end

local function extract_probe_metrics(prefix, text, wall_ms)
	local buckets, order = {}, {}
	for key, val in text:gmatch('([%w_%-]+)=([%d%.]+)') do
		if key:match('ms$') or key == 'ms' or key:match('latency') then
			local num = tonumber(val)
			if num then
				local full = prefix .. '.' .. key
				if not buckets[full] then
					buckets[full] = {}
					order[#order + 1] = full
				end
				buckets[full][#buckets[full] + 1] = num
			end
		end
	end
	local out = {}
	for _, name in ipairs(order) do
		out[name] = summarize_samples(buckets[name])
	end
	out[prefix .. '.wall_ms'] = summarize_samples({ wall_ms })
	return out
end

local function run_interactive_probes(mak4_active)
	local results = {}
	local candidates = {
		{ name = 'minimize-latency', path = root .. '/build/minimize-latency' },
		{ name = 'focus-switch-latency', path = root .. '/build/focus-switch-latency' },
		{ name = 'focus-latency', path = root .. '/build/focus-latency' },
		{ name = 'menu-click-latency', path = root .. '/build/menu-click-latency' },
		{ name = 'menu-latency', path = root .. '/build/menu-latency' },
	}
	for _, c in ipairs(candidates) do
		if proc.is_exec(c.path) then
			local t0 = proc.now_ms()
			local r = proc.run({ c.path }, { cwd = root, capture_err = true, timeout_ms = 30000 })
			local wall = proc.now_ms() - t0
			if r.ok then
				local parsed = extract_probe_metrics(c.name, r.out .. '\n' .. r.err, wall)
				for k, v in pairs(parsed) do results[k] = v end
			else
				results[c.name .. '.error'] = string.format('exit %d', r.code or -1)
			end
		end
	end
	if not proc.is_exec(root .. '/build/minimize-latency')
		and mak4_active
		and proc.is_exec(root .. '/build/minimize-latency-fixture')
		and proc.is_exec(root .. '/build/dock-retirement-client')
		and proc.exists(dir .. '/minimize-latency.lua') then
		local t0 = proc.now_ms()
		local r = proc.run({ 'luajit', dir .. '/minimize-latency.lua' }, {
			cwd = root, capture_err = true, timeout_ms = 45000,
		})
		local wall = proc.now_ms() - t0
		if r.ok then
			local combined = { r.out, r.err }
			for _, lf in ipairs({
				root .. '/build/probe/minimize-latency-live/new.log',
				root .. '/build/probe/minimize-latency-live/existing.log',
			}) do
				if proc.exists(lf) then combined[#combined + 1] = proc.read_file(lf) end
			end
			local parsed = extract_probe_metrics('minimize-latency', table.concat(combined, '\n'), wall)
			for k, v in pairs(parsed) do results[k] = v end
		else
			results['minimize-latency.error'] = string.format('exit %d', r.code or -1)
		end
	end
	return results
end

local function is_num(v)
	return type(v) == 'number'
end

local function fmt_foot(row)
	if row.pids == 0 then return '0.0' end
	if not is_num(row.footprint_mib) then return 'n/a' end
	local s = string.format('%.1f', row.footprint_mib)
	if row.footprint_measured < row.pids then
		return string.format('%s*(%d/%d)', s, row.footprint_measured, row.pids)
	end
	return s
end

local function fmt_num(v, fmt)
	if not is_num(v) then return 'n/a' end
	return string.format(fmt or '%.1f', v)
end

local function fmt_delta_pct(a, b, fmt)
	if not is_num(a) or not is_num(b) then return 'n/a', 'n/a' end
	local d = b - a
	local ds = string.format('%+' .. (fmt or '.1f'), d)
	if a == 0 then
		return ds, (b == 0) and '0.0%' or 'n/a'
	end
	return ds, string.format('%+.1f%%', (d / a) * 100.0)
end

local function print_snapshot(snap)
	print(string.format('=== mak4 daily benchmark: %s (%ds idle window, wall %.2fs, %s) ===',
		snap.label, snap.seconds, snap.wall_s, snap.timestamp))
	print('')
	local hdr = string.format('%-16s %-4s %4s %14s %9s %5s %6s %7s %8s %9s',
		'Process', 'Grp', 'PIDs', 'Foot(MiB)', 'RSS(MiB)', 'Thr', '%CPU', 'CPU_ds', 'IdleW/s', 'CSW/s')
	local sep = string.rep('-', #hdr)
	print(hdr)
	print(sep)

	local function print_rows(rows)
		for _, r in ipairs(rows) do
			print(string.format('%-16s %-4s %4d %14s %9.1f %5d %6.1f %7.2f %8.1f %9.1f',
				r.name, r.group == 'system' and 'sys' or 'mak4', r.pids,
				fmt_foot(r), r.rss_mib, r.threads, r.cpu_pct, r.cpu_delta_s, r.idlew_s, r.csw_s))
		end
	end

	print_rows(snap.system_procs)
	print(sep)
	print_rows(snap.mak4_procs)
	print(sep)

	local function print_tot(label, t)
		local foot_str = string.format('%.1f (%d/%d)', t.footprint_mib, t.footprint_measured_pids, t.pids)
		print(string.format('%-16s %-4s %4d %14s %9.1f %5d %6.1f %7.2f %8.1f %9.1f',
			label, '', t.pids, foot_str, t.rss_mib, t.threads, t.cpu_pct, t.cpu_delta_s, t.idlew_s, t.csw_s))
	end

	print_tot('System UI total', snap.totals.system)
	print_tot('mak4 subtotal', snap.totals.mak4)
	print_tot('Combined total', snap.totals.combined)

	local comb = snap.totals.combined
	if comb.footprint_measured_pids < comb.pids then
		print('')
		print(string.format('Note: dirty footprint measured for %d/%d PIDs (root/other-UID PIDs show n/a or * without root); RSS covers all %d PIDs.',
			comb.footprint_measured_pids, comb.pids, comb.pids))
	end

	if snap.interactive and snap.interactive ~= R.null then
		print('')
		local keys = {}
		for k in pairs(snap.interactive) do keys[#keys + 1] = k end
		table.sort(keys)
		if #keys == 0 then
			print('Interactive probes: none built/available in ./build (skipped)')
		else
			print('Interactive probes:')
			print(string.format('  %-34s %5s %9s %9s %9s', 'Metric', 'N', 'Min(ms)', 'Med(ms)', 'Max(ms)'))
			for _, k in ipairs(keys) do
				local v = snap.interactive[k]
				if type(v) == 'table' then
					print(string.format('  %-34s %5d %9.2f %9.2f %9.2f',
						k, v.count, v.min_ms, v.median_ms, v.max_ms))
				else
					print(string.format('  %-34s %s', k, tostring(v)))
				end
			end
		end
	end
end

local function load_snapshot(path)
	assert(proc.exists(path), 'snapshot not found: ' .. path)
	local ok, data = pcall(R.decode, proc.read_file(path))
	assert(ok and type(data) == 'table' and data.totals and data.system_procs and data.mak4_procs,
		'invalid benchmark snapshot JSON: ' .. path)
	return data
end

local function index_by_name(rows)
	local map, order = {}, {}
	for _, r in ipairs(rows) do
		map[r.name] = r
		order[#order + 1] = r.name
	end
	return map, order
end

local function compare_snapshots(path_a, path_b)
	local a = load_snapshot(path_a)
	local b = load_snapshot(path_b)

	print(string.format('=== mak4 daily comparison: %s (%ds) -> %s (%ds) ===',
		a.label, a.seconds, b.label, b.seconds))
	print(string.format('  A: %s (%s)', path_a, a.timestamp or '?'))
	print(string.format('  B: %s (%s)', path_b, b.timestamp or '?'))
	print('')

	local ah = string.format('%-32s %12s %12s %12s %9s',
		'Aggregate Metric', a.label, b.label, 'Delta', '%')
	print(ah)
	print(string.rep('-', #ah))

	local metrics = {
		{ 'Total UI dirty footprint (MiB)', a.totals.combined.footprint_mib, b.totals.combined.footprint_mib, '.1f' },
		{ 'System UI dirty foot (MiB)', a.totals.system.footprint_mib, b.totals.system.footprint_mib, '.1f' },
		{ 'Additive mak4 footprint (MiB)', a.totals.mak4.footprint_mib, b.totals.mak4.footprint_mib, '.1f' },
		{ 'Total UI RSS (MiB)', a.totals.combined.rss_mib, b.totals.combined.rss_mib, '.1f' },
		{ 'System UI RSS (MiB)', a.totals.system.rss_mib, b.totals.system.rss_mib, '.1f' },
		{ 'Additive mak4 RSS (MiB)', a.totals.mak4.rss_mib, b.totals.mak4.rss_mib, '.1f' },
		{ 'Total PIDs', a.totals.combined.pids, b.totals.combined.pids, '.0f' },
		{ 'Total threads', a.totals.combined.threads, b.totals.combined.threads, '.0f' },
		{ 'Idle CPU (%)', a.totals.combined.cpu_pct, b.totals.combined.cpu_pct, '.1f' },
		{ 'mak4 idle CPU (%)', a.totals.mak4.cpu_pct, b.totals.mak4.cpu_pct, '.1f' },
		{ 'Idle wakeups (/s)', a.totals.combined.idlew_s, b.totals.combined.idlew_s, '.1f' },
		{ 'mak4 idle wakeups (/s)', a.totals.mak4.idlew_s, b.totals.mak4.idlew_s, '.1f' },
		{ 'Context switches (/s)', a.totals.combined.csw_s, b.totals.combined.csw_s, '.1f' },
	}

	for _, m in ipairs(metrics) do
		local ds, ps = fmt_delta_pct(m[2], m[3], m[4])
		print(string.format('%-32s %12s %12s %12s %9s',
			m[1], fmt_num(m[2], '%' .. m[4]), fmt_num(m[3], '%' .. m[4]), ds, ps))
	end

	local a_unmeasured = a.totals.combined.pids - a.totals.combined.footprint_measured_pids
	local b_unmeasured = b.totals.combined.pids - b.totals.combined.footprint_measured_pids
	if a.privileged ~= b.privileged or a_unmeasured ~= b_unmeasured then
		print(string.format(
			'Warning: footprint measurement parity mismatch (privileged: %s vs %s; unmeasured PIDs: %d vs %d).',
			tostring(a.privileged), tostring(b.privileged), a_unmeasured, b_unmeasured))
	end

	print('')
	local ph = string.format('%-16s %-4s %8s %8s %8s %7s %8s %8s %8s %6s %6s %7s %7s',
		'Process', 'Grp', 'FootA', 'FootB', 'dFoot', '%', 'RSS_A', 'RSS_B', 'dRSS', 'CPU_A', 'CPU_B', 'IdlW_A', 'IdlW_B')
	print(ph)
	print(string.rep('-', #ph))

	local function compare_group(group_key, tag)
		local amap, aord = index_by_name(a[group_key])
		local bmap, bord = index_by_name(b[group_key])
		local seen, names = {}, {}
		for _, n in ipairs(aord) do seen[n] = true; names[#names + 1] = n end
		for _, n in ipairs(bord) do if not seen[n] then names[#names + 1] = n end end
		for _, name in ipairs(names) do
			local ra = amap[name] or { footprint_mib = 0, rss_mib = 0, cpu_pct = 0, idlew_s = 0 }
			local rb = bmap[name] or { footprint_mib = 0, rss_mib = 0, cpu_pct = 0, idlew_s = 0 }
			local fa, fb = ra.footprint_mib, rb.footprint_mib
			local df, pf = fmt_delta_pct(fa, fb, '.1f')
			local drss = fmt_delta_pct(ra.rss_mib, rb.rss_mib, '.1f')
			print(string.format('%-16s %-4s %8s %8s %8s %7s %8.1f %8.1f %8s %6.1f %6.1f %7.1f %7.1f',
				name, tag, fmt_num(fa), fmt_num(fb), df, pf,
				ra.rss_mib, rb.rss_mib, drss, ra.cpu_pct, rb.cpu_pct, ra.idlew_s, rb.idlew_s))
		end
	end

	compare_group('system_procs', 'sys')
	print(string.rep('-', #ph))
	compare_group('mak4_procs', 'mak4')

	local ia = type(a.interactive) == 'table' and a.interactive or {}
	local ib = type(b.interactive) == 'table' and b.interactive or {}
	local ikeys, iseen = {}, {}
	for k, v in pairs(ia) do if type(v) == 'table' then iseen[k] = true; ikeys[#ikeys + 1] = k end end
	for k, v in pairs(ib) do if type(v) == 'table' and not iseen[k] then ikeys[#ikeys + 1] = k end end
	if #ikeys > 0 then
		table.sort(ikeys)
		print('')
		local ih = string.format('%-34s %10s %10s %10s %9s',
			'Interactive Latency (median ms)', a.label, b.label, 'Delta', '%')
		print(ih)
		print(string.rep('-', #ih))
		for _, k in ipairs(ikeys) do
			local va = ia[k] and ia[k].median_ms or nil
			local vb = ib[k] and ib[k].median_ms or nil
			local ds, ps = fmt_delta_pct(va, vb, '.2f')
			print(string.format('%-34s %10s %10s %10s %9s',
				k, fmt_num(va, '%.2f'), fmt_num(vb, '%.2f'), ds, ps))
		end
	end
end

local function main()
	local opts = parse_args(arg)
	if opts.help then
		usage()
		return
	end
	if opts.compare then
		compare_snapshots(opts.compare[1], opts.compare[2])
		return
	end

	local mak4_active = is_mak4_active()
	local label = opts.label or (mak4_active and 'mak4' or 'native')
	local my_uid = proc.getuid()

	local t0 = proc.now_ms()
	local ps_before = list_pids()
	local top1, top2 = sample_top(opts.seconds)
	local _, ps_after_by_name = list_pids()
	local wall_s = (proc.now_ms() - t0) / 1000.0

	local sys_rows, sys_tot = collect_group(
		SYSTEM_PROCS, 'system', ps_before, ps_after_by_name, top1, top2, opts.seconds, my_uid)
	local mak4_rows, mak4_tot = collect_group(
		MAK4_PROCS, 'mak4', ps_before, ps_after_by_name, top1, top2, opts.seconds, my_uid)
	local comb_tot = sum_totals(sys_tot, mak4_tot)

	local interactive = opts.interactive and run_interactive_probes(mak4_active) or R.null

	local snap = {
		version = 1,
		label = label,
		timestamp = os.date('!%Y-%m-%dT%H:%M:%SZ'),
		seconds = opts.seconds,
		wall_s = wall_s,
		uid = my_uid,
		privileged = (my_uid == 0),
		mak4_active = mak4_active,
		system_procs = R.array(sys_rows),
		mak4_procs = R.array(mak4_rows),
		totals = {
			system = sys_tot,
			mak4 = mak4_tot,
			combined = comb_tot,
		},
		interactive = interactive,
	}

	print_snapshot(snap)
	if opts.out then
		local parent = proc.dirname(opts.out)
		if parent and parent ~= '' and parent ~= '.' then
			proc.mkdir_p(parent)
		end
		R.json(opts.out, snap)
		print('')
		print('Saved snapshot: ' .. opts.out)
	end
end

main()
