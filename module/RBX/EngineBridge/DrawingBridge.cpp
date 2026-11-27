#include "BridgeSupport.hpp"
#include "BridgeSurface.hpp"
#include "DrawingStore.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

// Drawing surface backed by real per-object state.
//
// What is real: the object exists, its supported properties are stored in C and read
// back through a metatable, Remove drops it, and DrawingRender.cpp can draw the shapes
// with ImGui once a host calls EngineBridge::RenderDrawing from a present hook.
// What is not real: nothing is rendered by this file, and object types that would need
// an image pipeline or fonts outside the overlay are rejected instead of faked.

namespace
{
    using bridge::TValue;

    constexpr const char* kInternalLib = "__ebdraw";
    constexpr const char* kRegistryName = "__ebdraw_reg";
    constexpr const char* kMetatableName = "__ebdraw_mt";

    enum DrawKind
    {
        KindLine = 0,
        KindSquare,
        KindCircle,
        KindTriangle,
        KindQuad,
        KindText,
        KindUnknown = -1,
        KindImage = -2
    };

    struct DrawObject
    {
        std::uint64_t Id = 0;
        int Type = KindLine;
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
        bool Removed = false;
    };

    std::recursive_mutex g_ObjectsMutex;
    std::unordered_map<std::uint64_t, std::shared_ptr<DrawObject>> g_Objects;
    std::atomic<std::uint64_t> g_NextId{ 1 };
    std::atomic<bool> g_Installed{ false };

    TValue MakeNil()
    {
        TValue Value{};
        Value.tt = rbxbridge::LuaTNil;
        return Value;
    }

    TValue MakeNumber(double Number)
    {
        TValue Value{};
        Value.tt = rbxbridge::LuaTNumber;
        std::memcpy(&Value.value, &Number, sizeof(Number));
        return Value;
    }

    const char* TypeName(int Type)
    {
        switch (Type)
        {
        case KindLine: return "Line";
        case KindSquare: return "Square";
        case KindCircle: return "Circle";
        case KindTriangle: return "Triangle";
        case KindQuad: return "Quad";
        case KindText: return "Text";
        default: return "Unknown";
        }
    }

    int ParseType(const std::string& Name)
    {
        if (Name == "Line") return KindLine;
        if (Name == "Square") return KindSquare;
        if (Name == "Circle") return KindCircle;
        if (Name == "Triangle") return KindTriangle;
        if (Name == "Quad") return KindQuad;
        if (Name == "Text") return KindText;
        if (Name == "Image") return KindImage;
        return KindUnknown;
    }

    std::shared_ptr<DrawObject> FindObject(std::uint64_t Id)
    {
        std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
        const auto Entry = g_Objects.find(Id);
        return Entry == g_Objects.end() ? nullptr : Entry->second;
    }

    std::uint64_t ObjectId(lua_State* L, const TValue& Self)
    {
        TValue Value;
        if (!bridge::GetFieldAny(L, Self, "_id", Value))
            return 0;
        return static_cast<std::uint64_t>(bridge::NumberValue(Value, 0.0));
    }

    float Clamp01(float Value)
    {
        if (Value < 0.0f) return 0.0f;
        if (Value > 1.0f) return 1.0f;
        return Value;
    }

    bool ReadVector2(lua_State* L, const TValue& Value, float& X, float& Y)
    {
        TValue Field;
        const bool HaveX = bridge::GetFieldAny(L, Value, "X", Field);
        if (HaveX)
            X = static_cast<float>(bridge::NumberValue(Field, 0.0));
        const bool HaveY = bridge::GetFieldAny(L, Value, "Y", Field);
        if (HaveY)
            Y = static_cast<float>(bridge::NumberValue(Field, 0.0));
        return HaveX || HaveY;
    }

    bool ReadColor(lua_State* L, const TValue& Value, float& R, float& G, float& B)
    {
        TValue Field;
        bool Any = false;
        if (bridge::GetFieldAny(L, Value, "R", Field))
        {
            R = static_cast<float>(bridge::NumberValue(Field, R));
            Any = true;
        }
        if (bridge::GetFieldAny(L, Value, "G", Field))
        {
            G = static_cast<float>(bridge::NumberValue(Field, G));
            Any = true;
        }
        if (bridge::GetFieldAny(L, Value, "B", Field))
        {
            B = static_cast<float>(bridge::NumberValue(Field, B));
            Any = true;
        }
        return Any;
    }

    bool PushVector2(lua_State* L, float X, float Y)
    {
        TValue Constructor;
        if (bridge::GetGlobalValue(L, "Vector2", Constructor) && bridge::IsTable(Constructor))
        {
            TValue NewFn;
            if (bridge::GetFieldAny(L, Constructor, "new", NewFn) && bridge::IsFunction(NewFn))
            {
                TValue Args[2] = { MakeNumber(X), MakeNumber(Y) };
                bool Ok = false;
                if (bridge::ProtectedCallPush(L, NewFn, Args, 2, Ok) && Ok)
                    return true;
            }
        }

        const std::ptrdiff_t Save = bridge::SavedTop(L);
        TValue Table;
        if (!bridge::MakeTable(L, Table))
        {
            bridge::RestoreTop(L, Save);
            return bridge::PushNil(L);
        }
        bridge::SetFieldNumber(L, Table.value, "X", X);
        bridge::SetFieldNumber(L, Table.value, "Y", Y);
        return true;
    }

    bool PushColor3(lua_State* L, float R, float G, float B)
    {
        TValue Constructor;
        if (bridge::GetGlobalValue(L, "Color3", Constructor) && bridge::IsTable(Constructor))
        {
            TValue NewFn;
            if (bridge::GetFieldAny(L, Constructor, "new", NewFn) && bridge::IsFunction(NewFn))
            {
                TValue Args[3] = { MakeNumber(R), MakeNumber(G), MakeNumber(B) };
                bool Ok = false;
                if (bridge::ProtectedCallPush(L, NewFn, Args, 3, Ok) && Ok)
                    return true;
            }
        }

        const std::ptrdiff_t Save = bridge::SavedTop(L);
        TValue Table;
        if (!bridge::MakeTable(L, Table))
        {
            bridge::RestoreTop(L, Save);
            return bridge::PushNil(L);
        }
        bridge::SetFieldNumber(L, Table.value, "R", R);
        bridge::SetFieldNumber(L, Table.value, "G", G);
        bridge::SetFieldNumber(L, Table.value, "B", B);
        return true;
    }

    bool EnsureRegistry(lua_State* L)
    {
        TValue Registry;
        if (bridge::GetGlobalValue(L, kRegistryName, Registry) && bridge::IsTable(Registry))
            return true;

        const std::ptrdiff_t Save = bridge::SavedTop(L);
        TValue Fresh;
        const bool Ok = bridge::MakeTable(L, Fresh) && bridge::SetGlobalValue(L, kRegistryName, Fresh);
        bridge::RestoreTop(L, Save);
        return Ok;
    }

    bool EnsureMetatable(lua_State* L, TValue& Out)
    {
        TValue Existing;
        if (bridge::GetGlobalValue(L, kMetatableName, Existing) && bridge::IsTable(Existing))
        {
            Out = Existing;
            return true;
        }

        TValue Api;
        if (!bridge::GetGlobalValue(L, kInternalLib, Api) || !bridge::IsTable(Api))
            return false;

        const std::ptrdiff_t Save = bridge::SavedTop(L);
        TValue Metatable;
        if (!bridge::MakeTable(L, Metatable))
        {
            bridge::RestoreTop(L, Save);
            return false;
        }

        TValue Function;
        if (bridge::GetFieldAny(L, Api, "index", Function) && bridge::IsFunction(Function))
            bridge::SetFieldValue(L, Metatable.value, "__index", Function);
        if (bridge::GetFieldAny(L, Api, "newindex", Function) && bridge::IsFunction(Function))
            bridge::SetFieldValue(L, Metatable.value, "__newindex", Function);
        if (bridge::GetFieldAny(L, Api, "tostring", Function) && bridge::IsFunction(Function))
            bridge::SetFieldValue(L, Metatable.value, "__tostring", Function);

        bridge::SetGlobalValue(L, kMetatableName, Metatable);
        Out = Metatable;
        bridge::RestoreTop(L, Save);
        return true;
    }

    int __cdecl DrawNew(lua_State* L)
    {
        TValue* TypeValue = rbxbridge::Argument(L, 1);
        const std::string Name = (TypeValue && bridge::IsString(*TypeValue)) ? bridge::StringValue(*TypeValue) : std::string();
        if (Name.empty())
        {
            bridge::PushNil(L);
            bridge::PushString(L, "Drawing.new(type): type must be a string");
            return 2;
        }

        const int Type = ParseType(Name);
        if (Type == KindImage)
        {
            bridge::PushNil(L);
            bridge::PushString(L, "Drawing.new: Image objects need a texture pipeline and are not provided by the engine bridge");
            return 2;
        }
        if (Type == KindUnknown)
        {
            bridge::PushNil(L);
            bridge::PushString(L, "Drawing.new: unknown object type, expected Line, Square, Circle, Triangle, Quad or Text");
            return 2;
        }

        if (!EnsureRegistry(L))
        {
            bridge::PushNil(L);
            bridge::PushString(L, "Drawing.new: the bridge registry is missing, call RegisterDrawingBridge first");
            return 2;
        }

        TValue Metatable;
        if (!EnsureMetatable(L, Metatable))
        {
            bridge::PushNil(L);
            bridge::PushString(L, "Drawing.new: the metatable could not be created");
            return 2;
        }

        auto Object = std::make_shared<DrawObject>();
        Object->Id = g_NextId.fetch_add(1);
        Object->Type = Type;

        const std::ptrdiff_t Save = bridge::SavedTop(L);
        TValue Table;
        if (!bridge::MakeTable(L, Table))
        {
            bridge::RestoreTop(L, Save);
            bridge::PushNil(L);
            bridge::PushString(L, "Drawing.new: out of stack space");
            return 2;
        }

        bridge::SetFieldInt(L, Table.value, "_id", static_cast<int>(Object->Id));
        bridge::SetFieldString(L, Table.value, "Type", TypeName(Type));

        TValue SetMetatable;
        if (!bridge::GetGlobalValue(L, "setmetatable", SetMetatable) || !bridge::IsFunction(SetMetatable))
        {
            bridge::RestoreTop(L, Save);
            bridge::PushNil(L);
            bridge::PushString(L, "Drawing.new: setmetatable is not available in this state");
            return 2;
        }

        TValue Args[2] = { Table, Metatable };
        bool Ok = false;
        TValue Result;
        if (!bridge::ProtectedCall(L, SetMetatable, Args, 2, Ok, Result) || !Ok)
        {
            bridge::RestoreTop(L, Save);
            bridge::PushNil(L);
            bridge::PushString(L, "Drawing.new: the object metatable could not be attached");
            return 2;
        }

        TValue Registry;
        if (bridge::GetGlobalValue(L, kRegistryName, Registry) && bridge::IsTable(Registry))
        {
            {
                std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
                g_Objects[Object->Id] = Object;
            }
            bridge::SetIndexValue(L, Registry.value, static_cast<int>(Object->Id), Table);
        }

        bridge::RestoreTop(L, Save);
        bridge::PushValueCopy(L, Table);
        return 1;
    }

    int __cdecl DrawIndex(lua_State* L)
    {
        TValue* Self = rbxbridge::Argument(L, 1);
        TValue* Key = rbxbridge::Argument(L, 2);
        if (!Self || !bridge::IsTable(*Self))
            return bridge::PushNil(L) ? 1 : 0;

        const std::string Name = (Key && bridge::IsString(*Key)) ? bridge::StringValue(*Key) : std::string();

        if (Name == "Remove" || Name == "Destroy")
        {
            TValue Api;
            TValue Function;
            if (bridge::GetGlobalValue(L, kInternalLib, Api) && bridge::IsTable(Api) &&
                bridge::GetFieldAny(L, Api, "remove", Function) && bridge::IsFunction(Function))
                return bridge::PushValueCopy(L, Function) ? 1 : 0;
            return bridge::PushNil(L) ? 1 : 0;
        }

        if (Name == "Type")
        {
            TValue Raw;
            if (bridge::GetFieldAny(L, *Self, "Type", Raw) && bridge::IsString(Raw))
            {
                bridge::PushString(L, bridge::StringValue(Raw));
                return 1;
            }
            return bridge::PushNil(L) ? 1 : 0;
        }

        const auto Object = FindObject(ObjectId(L, *Self));
        if (!Object)
            return bridge::PushNil(L) ? 1 : 0;

        if (Name == "Visible")
        {
            bridge::PushBool(L, Object->Visible);
            return 1;
        }
        if (Name == "Filled")
        {
            bridge::PushBool(L, Object->Filled);
            return 1;
        }
        if (Name == "Transparency")
        {
            bridge::PushNumber(L, Object->Transparency);
            return 1;
        }
        if (Name == "Thickness")
        {
            bridge::PushNumber(L, Object->Thickness);
            return 1;
        }
        if (Name == "Color")
        {
            return PushColor3(L, Object->R, Object->G, Object->B) ? 1 : 0;
        }
        if (Name == "Position" || Name == "From")
        {
            return PushVector2(L, Object->PX, Object->PY) ? 1 : 0;
        }
        if (Name == "Size" || Name == "To")
        {
            return PushVector2(L, Object->SX, Object->SY) ? 1 : 0;
        }
        if (Name == "PointB")
        {
            return PushVector2(L, Object->BX, Object->BY) ? 1 : 0;
        }
        if (Name == "PointC")
        {
            return PushVector2(L, Object->CX, Object->CY) ? 1 : 0;
        }
        if (Name == "PointD")
        {
            return PushVector2(L, Object->DX, Object->DY) ? 1 : 0;
        }
        if (Name == "Text")
        {
            bridge::PushString(L, Object->Text);
            return 1;
        }
        if (Name == "Font")
        {
            bridge::PushInteger(L, Object->Font);
            return 1;
        }
        if (Name == "ZIndex")
        {
            bridge::PushInteger(L, Object->ZIndex);
            return 1;
        }

        return bridge::PushNil(L) ? 1 : 0;
    }

    int __cdecl DrawNewIndex(lua_State* L)
    {
        TValue* Self = rbxbridge::Argument(L, 1);
        TValue* Key = rbxbridge::Argument(L, 2);
        TValue* Value = rbxbridge::Argument(L, 3);
        if (!Self || !bridge::IsTable(*Self) || !Key || !bridge::IsString(*Key) || !Value)
            return 0;

        const std::string Name = bridge::StringValue(*Key);
        const auto Object = FindObject(ObjectId(L, *Self));
        if (!Object)
            return 0;

        if (Name == "Visible")
        {
            std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
            Object->Visible = bridge::BoolValue(*Value, Object->Visible);
            return 0;
        }
        if (Name == "Filled")
        {
            std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
            Object->Filled = bridge::BoolValue(*Value, Object->Filled);
            return 0;
        }
        if (Name == "Transparency")
        {
            std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
            Object->Transparency = Clamp01(static_cast<float>(bridge::NumberValue(*Value, Object->Transparency)));
            return 0;
        }
        if (Name == "Thickness")
        {
            std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
            const float Thickness = static_cast<float>(bridge::NumberValue(*Value, Object->Thickness));
            Object->Thickness = Thickness > 0.0f ? Thickness : 1.0f;
            return 0;
        }
        if (Name == "Color")
        {
            float R = Object->R;
            float G = Object->G;
            float B = Object->B;
            if (ReadColor(L, *Value, R, G, B))
            {
                std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
                Object->R = Clamp01(R);
                Object->G = Clamp01(G);
                Object->B = Clamp01(B);
            }
            return 0;
        }
        if (Name == "Position" || Name == "From")
        {
            float X = Object->PX;
            float Y = Object->PY;
            if (ReadVector2(L, *Value, X, Y))
            {
                std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
                Object->PX = X;
                Object->PY = Y;
            }
            return 0;
        }
        if (Name == "Size" || Name == "To")
        {
            float X = Object->SX;
            float Y = Object->SY;
            if (ReadVector2(L, *Value, X, Y))
            {
                std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
                Object->SX = X;
                Object->SY = Y;
            }
            return 0;
        }
        if (Name == "PointB" || Name == "PointC" || Name == "PointD")
        {
            float X = 0.0f;
            float Y = 0.0f;
            if (ReadVector2(L, *Value, X, Y))
            {
                std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
                if (Name == "PointB")
                {
                    Object->BX = X;
                    Object->BY = Y;
                }
                else if (Name == "PointC")
                {
                    Object->CX = X;
                    Object->CY = Y;
                }
                else
                {
                    Object->DX = X;
                    Object->DY = Y;
                }
            }
            return 0;
        }
        if (Name == "Text")
        {
            std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
            Object->Text = bridge::StringValue(*Value);
            return 0;
        }
        if (Name == "Font")
        {
            std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
            Object->Font = static_cast<int>(bridge::NumberValue(*Value, Object->Font));
            return 0;
        }
        if (Name == "ZIndex")
        {
            std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
            Object->ZIndex = static_cast<int>(bridge::NumberValue(*Value, Object->ZIndex));
            return 0;
        }

        // Not backed by the renderer. Keep the value on the object so reads are honest
        // about what was stored, and never pretend that it affects drawing.
        TValue RawSet;
        if (bridge::GetGlobalValue(L, "rawset", RawSet) && bridge::IsFunction(RawSet))
        {
            TValue Args[3] = { *Self, *Key, *Value };
            bool Ok = false;
            TValue Error;
            bridge::ProtectedCall(L, RawSet, Args, 3, Ok, Error);
        }
        return 0;
    }

    int __cdecl DrawRemove(lua_State* L)
    {
        TValue* Self = rbxbridge::Argument(L, 1);
        if (!Self || !bridge::IsTable(*Self))
        {
            bridge::PushBool(L, false);
            return 1;
        }

        const std::uint64_t Id = ObjectId(L, *Self);
        if (!Id)
        {
            bridge::PushBool(L, false);
            return 1;
        }

        {
            std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
            const auto Entry = g_Objects.find(Id);
            if (Entry != g_Objects.end())
            {
                Entry->second->Removed = true;
                g_Objects.erase(Entry);
            }
        }

        TValue Registry;
        if (bridge::GetGlobalValue(L, kRegistryName, Registry) && bridge::IsTable(Registry))
            bridge::SetIndexValue(L, Registry.value, static_cast<int>(Id), MakeNil());

        bridge::PushBool(L, true);
        return 1;
    }

    int __cdecl DrawClear(lua_State* L)
    {
        EngineBridge::ClearDrawingObjects();
        TValue Registry;
        if (bridge::GetGlobalValue(L, kRegistryName, Registry) && bridge::IsTable(Registry))
        {
            const std::ptrdiff_t Save = bridge::SavedTop(L);
            TValue Fresh;
            if (bridge::MakeTable(L, Fresh))
                bridge::SetGlobalValue(L, kRegistryName, Fresh);
            bridge::RestoreTop(L, Save);
        }
        return 0;
    }

    int __cdecl DrawGetObjects(lua_State* L)
    {
        std::vector<std::uint64_t> Ids;
        {
            std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
            Ids.reserve(g_Objects.size());
            for (const auto& Entry : g_Objects)
                Ids.push_back(Entry.first);
        }

        TValue Registry;
        const bool HaveRegistry = bridge::GetGlobalValue(L, kRegistryName, Registry) && bridge::IsTable(Registry);

        const std::ptrdiff_t Save = bridge::SavedTop(L);
        TValue Array;
        if (!bridge::MakeTable(L, Array))
        {
            bridge::RestoreTop(L, Save);
            bridge::PushNil(L);
            return 1;
        }

        int Written = 0;
        for (std::uint64_t Id : Ids)
        {
            TValue Object;
            if (!HaveRegistry || !bridge::GetIndexAny(L, Registry, static_cast<int>(Id), Object) || !bridge::IsTable(Object))
                continue;
            bridge::SetIndexValue(L, Array.value, ++Written, Object);
        }

        return 1;
    }

    int __cdecl DrawToString(lua_State* L)
    {
        TValue* Self = rbxbridge::Argument(L, 1);
        std::string Name = "Drawing";
        if (Self && bridge::IsTable(*Self))
        {
            TValue Raw;
            if (bridge::GetFieldAny(L, *Self, "Type", Raw) && bridge::IsString(Raw))
                Name = "Drawing." + bridge::StringValue(Raw);
            else
                Name = "Drawing(removed)";
        }
        bridge::PushString(L, Name);
        return 1;
    }

    const rbxbridge::LuaReg kInternalRegs[] =
    {
        { "new", DrawNew },
        { "clear", DrawClear },
        { "getobjects", DrawGetObjects },
        { "index", DrawIndex },
        { "newindex", DrawNewIndex },
        { "remove", DrawRemove },
        { "tostring", DrawToString },
        { nullptr, nullptr }
    };

    const rbxbridge::LuaReg kPublicRegs[] =
    {
        { "new", DrawNew },
        { "clear", DrawClear },
        { "Clear", DrawClear },
        { "getobjects", DrawGetObjects },
        { "GetObjects", DrawGetObjects },
        { nullptr, nullptr }
    };
}

extern "C" void RegisterDrawingBridge(lua_State* L)
{
    if (!L)
        return;

    rbxbridge::Runtime& Runtime = rbxbridge::GetRuntime();
    if (!Runtime.ready)
        return;

    EngineBridge::ClearDrawingObjects();

    const std::ptrdiff_t Save = bridge::SavedTop(L);
    Runtime.luaL_register(L, kInternalLib, kInternalRegs);
    bridge::RestoreTop(L, Save);

    TValue Api;
    if (!bridge::GetGlobalValue(L, kInternalLib, Api) || !bridge::IsTable(Api))
        return;

    // A fresh registry per registration: stale object tables from a previous call must
    // not stay reachable.
    {
        const std::ptrdiff_t RegistrySave = bridge::SavedTop(L);
        TValue Fresh;
        if (bridge::MakeTable(L, Fresh))
            bridge::SetGlobalValue(L, kRegistryName, Fresh);
        bridge::RestoreTop(L, RegistrySave);
    }

    TValue Metatable;
    if (!EnsureMetatable(L, Metatable))
        return;

    TValue Existing;
    TValue ExistingNew;
    const bool HasDrawing = bridge::GetGlobalValue(L, "Drawing", Existing) && bridge::IsTable(Existing) &&
        bridge::GetFieldAny(L, Existing, "new", ExistingNew) && bridge::IsFunction(ExistingNew);

    if (!HasDrawing)
    {
        const std::ptrdiff_t PublicSave = bridge::SavedTop(L);
        Runtime.luaL_register(L, "Drawing", kPublicRegs);
        bridge::RestoreTop(L, PublicSave);

        TValue Installed;
        if (bridge::GetGlobalValue(L, "Drawing", Installed) && bridge::IsTable(Installed))
        {
            bridge::SetFieldBool(L, Installed.value, "_bridge", true);
            g_Installed = true;
        }
    }
    else
    {
        g_Installed = false;
    }

    // Always available under a distinct name so the bridge can be exercised even when
    // the module environment already installed its own Drawing.
    {
        const std::ptrdiff_t AltSave = bridge::SavedTop(L);
        Runtime.luaL_register(L, "EngineBridgeDrawing", kPublicRegs);
        bridge::RestoreTop(L, AltSave);
    }
}

namespace EngineBridge
{
    void ClearDrawingObjects()
    {
        std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
        g_Objects.clear();
    }

    std::size_t DrawingObjectCount()
    {
        std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
        return g_Objects.size();
    }

    bool DrawingBridgeInstalled()
    {
        return g_Installed.load();
    }
}

void BridgeDraw::TakeSnapshot(std::vector<Snapshot>& Out)
{
    Out.clear();
    std::lock_guard<std::recursive_mutex> Lock(g_ObjectsMutex);
    Out.reserve(g_Objects.size());
    for (const auto& Entry : g_Objects)
    {
        const DrawObject& Object = *Entry.second;
        if (Object.Removed)
            continue;
        Snapshot Item;
        Item.Type = Object.Type;
        Item.Visible = Object.Visible;
        Item.Filled = Object.Filled;
        Item.Transparency = Object.Transparency;
        Item.R = Object.R;
        Item.G = Object.G;
        Item.B = Object.B;
        Item.PX = Object.PX;
        Item.PY = Object.PY;
        Item.SX = Object.SX;
        Item.SY = Object.SY;
        Item.BX = Object.BX;
        Item.BY = Object.BY;
        Item.CX = Object.CX;
        Item.CY = Object.CY;
        Item.DX = Object.DX;
        Item.DY = Object.DY;
        Item.Thickness = Object.Thickness;
        Item.Font = Object.Font;
        Item.ZIndex = Object.ZIndex;
        Item.Text = Object.Text;
        Out.push_back(std::move(Item));
    }
}

