#include "BridgeSurface.hpp"
#include "DrawingStore.hpp"

#include <imgui.h>

#include <algorithm>
#include <vector>

// ImGui side of the Drawing bridge.
//
// This is real drawing code, not a stub: every object that the Lua side marked Visible
// produces pixels here. The caller decides whether that happens, by calling
// EngineBridge::RenderDrawing(ImGui::GetBackgroundDrawList()) inside a present hook.
// Nothing in this file runs on its own, which is why the docs call the render path
// wired-but-unverified until a host installs that call.

namespace
{
    float Clamp01(float Value)
    {
        if (Value < 0.0f) return 0.0f;
        if (Value > 1.0f) return 1.0f;
        return Value;
    }

    ImU32 MakeColor(float R, float G, float B, float Transparency)
    {
        const int Red = static_cast<int>(Clamp01(R) * 255.0f + 0.5f);
        const int Green = static_cast<int>(Clamp01(G) * 255.0f + 0.5f);
        const int Blue = static_cast<int>(Clamp01(B) * 255.0f + 0.5f);
        const int Alpha = static_cast<int>(Clamp01(Transparency) * 255.0f + 0.5f);
        return IM_COL32(Red, Green, Blue, Alpha);
    }
}

void EngineBridge::RenderDrawing(ImDrawList* DrawList)
{
    if (!DrawList)
        return;

    std::vector<BridgeDraw::Snapshot> Items;
    BridgeDraw::TakeSnapshot(Items);
    if (Items.empty())
        return;

    std::stable_sort(Items.begin(), Items.end(),
        [](const BridgeDraw::Snapshot& A, const BridgeDraw::Snapshot& B) { return A.ZIndex < B.ZIndex; });

    ImGuiIO& Io = ImGui::GetIO();
    const int FontCount = Io.Fonts ? Io.Fonts->Fonts.Size : 0;
    ImFont* DefaultFont = FontCount > 0 ? Io.Fonts->Fonts[0] : nullptr;

    for (const BridgeDraw::Snapshot& Item : Items)
    {
        if (!Item.Visible || Item.Transparency <= 0.001f)
            continue;

        const ImU32 Color = MakeColor(Item.R, Item.G, Item.B, Item.Transparency);
        const float Thickness = Item.Thickness > 0.0f ? Item.Thickness : 1.0f;
        const ImVec2 Position(Item.PX, Item.PY);

        switch (Item.Type)
        {
        case BridgeDraw::DrawLine:
            DrawList->AddLine(Position, ImVec2(Item.SX, Item.SY), Color, Thickness);
            break;

        case BridgeDraw::DrawSquare:
        {
            const ImVec2 Min = Position;
            const ImVec2 Max(Item.PX + Item.SX, Item.PY + Item.SY);
            if (Item.Filled)
                DrawList->AddRectFilled(Min, Max, Color);
            else
                DrawList->AddRect(Min, Max, Color, 0.0f, 0, Thickness);
            break;
        }

        case BridgeDraw::DrawCircle:
        {
            const float Radius = Item.SX > 0.0f ? Item.SX : 1.0f;
            if (Item.Filled)
                DrawList->AddCircleFilled(Position, Radius, Color, 32);
            else
                DrawList->AddCircle(Position, Radius, Color, 32, Thickness);
            break;
        }

        case BridgeDraw::DrawTriangle:
        {
            const ImVec2 A = Position;
            const ImVec2 B(Item.BX, Item.BY);
            const ImVec2 C(Item.CX, Item.CY);
            if (Item.Filled)
                DrawList->AddTriangleFilled(A, B, C, Color);
            else
                DrawList->AddTriangle(A, B, C, Color, Thickness);
            break;
        }

        case BridgeDraw::DrawQuad:
        {
            const ImVec2 A = Position;
            const ImVec2 B(Item.BX, Item.BY);
            const ImVec2 C(Item.CX, Item.CY);
            const ImVec2 D(Item.DX, Item.DY);
            if (Item.Filled)
                DrawList->AddQuadFilled(A, B, C, D, Color);
            else
                DrawList->AddQuad(A, B, C, D, Color, Thickness);
            break;
        }

        case BridgeDraw::DrawText:
        {
            ImFont* Font = DefaultFont;
            if (FontCount > 0)
            {
                int Index = Item.Font;
                if (Index < 0)
                    Index = 0;
                if (Index >= FontCount)
                    Index = FontCount - 1;
                Font = Io.Fonts->Fonts[Index];
            }
            if (!Font || Item.Text.empty())
                break;
            const float Size = Item.SY >= 6.0f ? Item.SY : (Font->FontSize > 0.0f ? Font->FontSize : 13.0f);
            DrawList->AddText(Font, Size, Position, Color, Item.Text.c_str());
            break;
        }

        default:
            break;
        }
    }
}
