-- Pure LuaJIT installer and locator for mak4 binary research tools
-- (Java, Ghidra, ReVa and ipsw).
local dir = debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.'
local proc = dofile(dir .. '/proc.lua')

local M = {}

M.specs = {
	java = {
		version = '25.0.4.1',
		url = 'https://github.com/adoptium/temurin25-binaries/releases/download/jdk-25.0.4.1%2B1/OpenJDK25U-jdk_aarch64_mac_hotspot_25.0.4.1_1.tar.gz',
		sha256 = '61979887f7506a24a57439ff99adb8b3a7fc89977d9cfe3b8984f58a981b7b9d',
		archive = 'temurin25.tar.gz',
		unpack = 'tar_gz',
		check = 'Contents/Home/bin/java',
	},
	ghidra = {
		version = 'Ghidra_12.2_build',
		url = 'https://github.com/NationalSecurityAgency/ghidra/releases/download/Ghidra_12.2_build/ghidra_12.2_PUBLIC_20261016.zip',
		sha256 = '2c2cd776db3c1f6a097ba418922378ac3649cadd5e844a6f5f088ae628a7be67',
		archive = 'ghidra.zip',
		unpack = 'zip',
		check = 'Ghidra/Features/Decompiler/os/mac_arm_64/decompile',
	},
	ipsw = {
		version = 'v3.1.761',
		url = 'https://github.com/blacktop/ipsw/releases/download/v3.1.761/ipsw_3.1.761_macOS_arm64.tar.gz',
		sha256 = '5c2b714ac5dbb3f9487402766626a59304aa101d65c4ed1ded908f15bd55f816',
		archive = 'ipsw.tar.gz',
		unpack = 'tar_gz',
		check = 'ipsw',
	},
	reva = {
		version = 'v7.3.2',
		url = 'https://github.com/cyberkaida/reverse-engineering-assistant/releases/download/v7.3.2/ghidra_12.2_PUBLIC_20261113_reverse-engineering-assistant.zip',
		sha256 = '6ed8e3ac49e7cf7d5e3e019c18865f000e68c33f4f4fdd77182d59f2d3c508b6',
		archive = 'reva-12.2.zip',
		unpack = 'zip',
		check = 'lib/reverse-engineering-assistant.jar',
	},
}

local function run_checked(argv, opts)
	local r = proc.run(argv, opts or {})
	if not r.ok then
		error((argv[1] or 'cmd') .. ' failed (' .. r.code .. '): ' .. (r.err ~= '' and r.err or r.out), 0)
	end
	return r
end

local function single_subdir(root, check)
	if check and proc.exists(root .. '/' .. check) then return root end
	local entries = assert(proc.ls(root), 'cannot read ' .. root)
	local dirs = {}
	for _, name in ipairs(entries) do
		if proc.is_dir(root .. '/' .. name) then dirs[#dirs + 1] = name end
	end
	if #dirs == 1 then return root .. '/' .. dirs[1] end
	return root
end

function M.tool_dir(localdir, name)
	return localdir .. '/tools/' .. name
end

function M.ready(localdir, name)
	local spec = assert(M.specs[name], 'unknown research tool: ' .. tostring(name))
	local dst = M.tool_dir(localdir, name)
	local marker = dst .. '/.mak4-version'
	if not proc.exists(marker) or not proc.exists(dst .. '/' .. spec.check) then
		return false
	end
	return proc.read_file(marker):match('^%s*(.-)%s*$') == (spec.version .. ' ' .. spec.sha256)
end

function M.ensure(localdir, name)
	local spec = assert(M.specs[name], 'unknown research tool: ' .. tostring(name))
	local dst = M.tool_dir(localdir, name)
	if M.ready(localdir, name) then return dst end

	local downloads = localdir .. '/downloads'
	proc.mkdir_p(downloads)
	local archive = downloads .. '/' .. spec.archive
	local need_dl = true
	if proc.exists(archive) then
		if proc.sha256(proc.read_file(archive)) == spec.sha256 then
			need_dl = false
		else
			proc.rm_rf(archive)
		end
	end
	if need_dl then
		print('Downloading ' .. name .. ' ' .. spec.version .. '...')
		io.flush()
		run_checked({ '/usr/bin/curl', '-fsSL', '-o', archive, spec.url }, { inherit = true })
	end
	local actual = proc.sha256(proc.read_file(archive))
	assert(actual == spec.sha256,
		name .. ' checksum mismatch: expected ' .. spec.sha256 .. ', got ' .. actual)

	proc.mkdir_p(localdir .. '/tools')
	local stage = proc.mkdtemp(localdir .. '/tools/' .. name .. '-stage')
	local ok, err = pcall(function()
		if spec.unpack == 'tar_gz' then
			run_checked({ '/usr/bin/tar', '-xzf', archive, '-C', stage })
		elseif spec.unpack == 'tar_xz' then
			run_checked({ '/usr/bin/tar', '-xJf', archive, '-C', stage })
		elseif spec.unpack == 'zip' then
			run_checked({ '/usr/bin/unzip', '-q', archive, '-d', stage })
		else
			error('unsupported unpack mode: ' .. tostring(spec.unpack))
		end
		local src_root = single_subdir(stage, spec.check)
		if name == 'ghidra' then
			local cpp = src_root .. '/Ghidra/Features/Decompiler/src/decompile/cpp'
			run_checked({
				'make', '-j2', 'ghidra_opt', 'CXX=clang++ -std=c++11',
				'ARCH_TYPE=-arch arm64', 'ADDITIONAL_FLAGS=-mmacosx-version-min=14.0',
			}, { cwd = cpp, inherit = true })
			local native = src_root .. '/Ghidra/Features/Decompiler/os/mac_arm_64'
			proc.mkdir_p(native)
			proc.write_file(native .. '/decompile', proc.read_file(cpp .. '/ghidra_opt'))
			proc.chmod(native .. '/decompile', 493)
		elseif name == 'ipsw' and proc.exists(src_root .. '/ipsw') then
			proc.chmod(src_root .. '/ipsw', 493)
		end
		proc.rm_rf(dst)
		proc.mkdir_p(proc.dirname(dst))
		run_checked({ '/bin/mv', src_root, dst })
		proc.write_file(dst .. '/.mak4-version', spec.version .. ' ' .. spec.sha256 .. '\n')
	end)
	proc.rm_rf(stage)
	if not ok then error(err, 0) end
	return dst
end

function M.locate(localdir, name)
	local spec = assert(M.specs[name], 'unknown research tool: ' .. tostring(name))
	local dst = M.tool_dir(localdir, name)
	if proc.exists(dst .. '/' .. spec.check) then return dst end
	local home = os.getenv('MAK4_RESEARCH_TOOLS')
	if home and proc.exists(home .. '/' .. name .. '/' .. spec.check) then
		return home .. '/' .. name
	end
	if name == 'ipsw' then
		local bin = proc.which('ipsw')
		if bin then return proc.dirname(bin) end
	end
	return dst
end

function M.install_reva(localdir)
	local ghidra = M.locate(localdir, 'ghidra')
	local java = M.locate(localdir, 'java') .. '/Contents/Home/bin'
	local reva = M.locate(localdir, 'reva')
	local src = dir .. '/RevaHeadlessMain.java'
	assert(proc.exists(reva .. '/' .. M.specs.reva.check), 'ReVa is missing; run scripts/reverse setup')
	assert(proc.exists(src), 'Missing ReVa launcher source: ' .. src)
	local ext = ghidra .. '/Ghidra/Extensions/reverse-engineering-assistant'
	local jar = ext .. '/lib/mak4-reva-launcher.jar'
	local marker = ext .. '/.mak4-reva'
	local stamp = M.specs.reva.version .. ' ' .. M.specs.reva.sha256 .. ' ' .. proc.sha256(proc.read_file(src))
	if proc.exists(jar) and proc.exists(marker)
		and proc.read_file(marker):match('^%s*(.-)%s*$') == stamp then
		return ext
	end
	proc.rm_rf(ext)
	proc.mkdir_p(proc.dirname(ext))
	run_checked({ '/bin/cp', '-R', reva, ext })
	local build = proc.mkdtemp(localdir .. '/tools/reva-launcher')
	local ok, err = pcall(function()
		local cp = ghidra .. '/Ghidra/Framework/Utility/lib/Utility.jar:'
			.. ext .. '/lib/reverse-engineering-assistant.jar'
		run_checked({ java .. '/javac', '-cp', cp, '-d', build, src })
		run_checked({ java .. '/jar', 'cf', jar, '-C', build, 'RevaHeadlessMain.class' })
	end)
	proc.rm_rf(build)
	if not ok then error(err, 0) end
	proc.write_file(marker, stamp .. '\n')
	return ext
end

return M
