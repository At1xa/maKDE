-- Pure LuaJIT installer and locator for mak4 binary research tools
-- (Java and Ghidra). Node.js uses the system node on PATH.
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
		version = '12.1.4',
		url = 'https://github.com/NationalSecurityAgency/ghidra/releases/download/Ghidra_12.1.4_build/ghidra_12.1.4_PUBLIC_20260921.zip',
		sha256 = 'ddac49f903da9d5bac833e5cc79395098b9c33cfd3279be5f31bd00387d2d4db',
		archive = 'ghidra.zip',
		unpack = 'zip',
		check = 'Ghidra/Features/Decompiler/os/mac_arm_64/decompile',
	},
}

local function run_checked(argv, opts)
	local r = proc.run(argv, opts or {})
	if not r.ok then
		error((argv[1] or 'cmd') .. ' failed (' .. r.code .. '): ' .. (r.err ~= '' and r.err or r.out), 0)
	end
	return r
end

local function single_subdir(root)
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
		local src_root = single_subdir(stage)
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
	return dst
end

return M
