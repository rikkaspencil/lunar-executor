#pragma once

// Public surface of the WebSocket and Drawing bridges.
//
// The two registration functions follow the same convention as RegisterSignalsBridge:
// the host passes a live engine lua_State and gets the names registered into the global
// table of that state. Calling them again on a fresh state tears down the sockets and
// drawing objects that belonged to the previous one.
//
// Nothing here includes Luau or ImGui headers.

#include <cstddef>

struct lua_State;
struct ImDrawList;

extern "C" void RegisterWSBridge(lua_State* L);
extern "C" void RegisterDrawingBridge(lua_State* L);

namespace EngineBridge
{
    // Closes every live socket and detaches its worker threads. Does not block.
    void TeardownWebSockets();

    // Drops every drawing object. Safe from any thread.
    void ClearDrawingObjects();
    std::size_t DrawingObjectCount();

    // Real ImGui rendering for the objects created by Drawing.new.
    // The caller owns the frame: pass ImGui::GetBackgroundDrawList() from a present
    // hook. Until a host calls this, drawing objects hold state but produce no pixels.
    void RenderDrawing(ImDrawList* DrawList);

    // True when the bridge installed its own public table in the last registration,
    // false when an existing implementation was left untouched.
    bool WebSocketBridgeInstalled();
    bool DrawingBridgeInstalled();
}
