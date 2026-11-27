print('PRELUDE_TEST')
print('identify', identifyexecutor())
writefile('t/probe.txt', 'hello')
print('readfile', readfile('t/probe.txt'))
print('isfile', isfile('t/probe.txt'), 'listcount', #listfiles('t'))
local r = request({Url='https://raw.githubusercontent.com/EnhancedUNC/eUNC/main/README.md', Method='GET'})
print('http status', r and r.StatusCode, 'len', r and #r.Body)
print('b64', base64_encode('abc'), base64_decode('YWJj'))
print('hash', hash('abc', 'sha256'))
print('game', type(game), game and game:GetService('Players') and 'service ok')
local p = Instance.new('Part')
p.Name = 'TestPart'
p.Parent = workspace
print('instance', p.Name, #workspace:GetChildren(), p.Parent == workspace)