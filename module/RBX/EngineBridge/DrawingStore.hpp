#pragma once

// Snapshot hand-off between DrawingBridge.cpp (Lua thread, owns the objects) and
// DrawingRender.cpp (present hook thread, only reads).

#include <string>
#include <vector>

namespace BridgeDraw
{
    enum DrawType
    {
        DrawLine = 0,
        DrawSquare,
        DrawCircle,
        DrawTriangle,
        DrawQuad,
        DrawText
    };

    struct Snapshot
    {
        int Type = DrawLine;
        bool Visible = false;
        bool Filled = false;
        float Transparency = 1.0f;
        float R = 1.0f;
        float G = 1.0f;
        float B = 1.0f;
        float PX = 0.0f;
        float PY = 0.0f;
        float SX = 0.0f;
        float SY = 0.0f;
        float BX = 0.0f;
        float BY = 0.0f;
        float CX = 0.0f;
        float CY = 0.0f;
        float DX = 0.0f;
        float DY = 0.0f;
        float Thickness = 1.0f;
        int Font = 0;
        int ZIndex = 0;
        std::string Text;
    };

    void TakeSnapshot(std::vector<Snapshot>& Out);
}
