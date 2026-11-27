local t = 10
function target() return t end
function hook() return 42 end
print('hook result', tostring(__iso_hookclosure(target, hook)))
print('call target now', target())
