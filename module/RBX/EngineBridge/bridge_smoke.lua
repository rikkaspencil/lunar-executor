-- EngineBridge live smoke test.
-- Run it inside the client after RegisterWSBridge/RegisterDrawingBridge have been called:
--   executor-workbench exec module/RBX/EngineBridge/bridge_smoke.lua
-- It prints what is installed, exercises the Drawing property surface, opens a real
-- WebSocket connection to the Postman echo endpoint and closes it again.

print("[bridge] WebSocket:", type(WebSocket), type(WebSocket and WebSocket.connect))
print("[bridge] EngineBridgeWebSocket:", type(EngineBridgeWebSocket and EngineBridgeWebSocket.connect))
print("[bridge] Drawing:", type(Drawing), type(Drawing and Drawing.new))
print("[bridge] EngineBridgeDrawing:", type(EngineBridgeDrawing and EngineBridgeDrawing.new))
print("[bridge] pump:", type(__ebws_pump))

if __ebws and type(__ebws.info) == "function" then
    local ok, info = pcall(__ebws.info)
    if ok then print("[bridge] info:", info) end
end

local DrawingApi = nil
if EngineBridgeDrawing and type(EngineBridgeDrawing.new) == "function" then
    DrawingApi = EngineBridgeDrawing
elseif Drawing and type(Drawing.new) == "function" then
    DrawingApi = Drawing
end

if DrawingApi then
    local square = DrawingApi.new("Square")
    if square then
        square.Visible = true
        square.Position = Vector2.new(100, 100)
        square.Size = Vector2.new(120, 60)
        square.Color = Color3.fromRGB(255, 64, 64)
        square.Transparency = 1
        print("[bridge] square:", tostring(square), square.Visible, square.Transparency)
        print("[bridge] color:", square.Color.R, square.Color.G, square.Color.B)
        print("[bridge] position:", square.Position.X, square.Position.Y)
        local before = DrawingApi.getobjects()
        print("[bridge] objects before remove:", #before)
        square:Remove()
        local after = DrawingApi.getobjects()
        print("[bridge] objects after remove:", #after)
    else
        print("[bridge] Drawing.new returned nil")
    end

    local text = DrawingApi.new("Text")
    if text then
        text.Visible = true
        text.Position = Vector2.new(100, 180)
        text.Text = "engine bridge"
        text.Font = 0
        print("[bridge] text:", tostring(text), text.Text)
        text:Remove()
    end
else
    print("[bridge] no Drawing surface is installed")
end

local Api = EngineBridgeWebSocket or WebSocket
if not Api or type(Api.connect) ~= "function" then
    print("[bridge] no WebSocket surface is installed")
    return
end

local socket = Api.connect("wss://ws.postman-echo.com/raw")
if not socket then
    print("[bridge] WebSocket.connect failed")
    return
end

print("[bridge] socket created, ReadyState:", socket.ReadyState)

socket.OnOpen:Connect(function()
    print("[bridge] open")
    local ok, err = socket:Send("hello from the engine bridge")
    print("[bridge] send:", ok, err)
end)

socket.OnMessage:Connect(function(message)
    print("[bridge] message:", message)
    socket:Close()
end)

socket.OnClose:Connect(function()
    print("[bridge] closed")
end)

socket.OnError:Connect(function(err)
    print("[bridge] error:", err)
end)

-- The pump is a scheduled task; give it time to dispatch open/message/close.
task.wait(10)

print("[bridge] ready state after wait:", socket.ReadyState)
if __ebws and type(__ebws.info) == "function" then
    local ok, info = pcall(__ebws.info)
    if ok then print("[bridge] final info:", info) end
end
