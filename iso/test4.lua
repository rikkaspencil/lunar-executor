print('root', __iso_root())
local w = __iso_fs.write('a/probe.txt', 'hello', false)
print('write', tostring(w))
print('read', tostring(__iso_fs.read('a/probe.txt')))
