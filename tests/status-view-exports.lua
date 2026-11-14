local function exports(path, expected)
	local symbols = assert(io.popen('/usr/bin/nm -gjU ' .. path, 'r'))
	for name in symbols:lines() do
		assert(expected[name], 'unneeded status export: ' .. name)
		expected[name] = nil
	end
	assert(symbols:close(), 'nm failed')
	assert(not next(expected), 'missing tray export: ' .. path)
end
exports('build/status-view.o', {
	_mak4_status_content_origin = true,
	_mak4_status_content_place = true,
	_mak4_status_render_cached = true,
	_mak4_status_render_appearance = true,
})
exports('build/status-pixels.o', {
	_mak4_status_pixels_available = true,
	_mak4_status_pixels_close = true,
	_mak4_status_pixels_create = true,
	_mak4_status_pixels_highlight = true,
	_mak4_status_pixels_listen = true,
	_mak4_status_pixels_row = true,
	_mak4_status_publish_pixels = true,
	_mak4_status_publish_pixels_to = true,
	_mak4_status_receive_pixels = true,
	_mak4_status_send_pixels = true,
})
print('PASS: status exports provide tray placement, publication and transport')
