#include <RBX/EngineBridge/ClosureBridge.hpp>

#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace closurebridge
{
    namespace
    {
        constexpr int kMaxClosureHooks = 64;
        constexpr int kMaxMetamethodHooks = 128;
        constexpr int kMaxUpvalues = 16;
        constexpr int kMaxMetamethodName = 47;

        struct ClosureRecord
        {
            bool active;
            bool isC;
            void* closure;
            void* savedProto;
            void* savedCFunc;
            std::uint8_t savedStackSize;
            std::uint8_t upvalueCount;
            void* cloneClosure;
            TValue upvalues[kMaxUpvalues];
        };

        struct MetamethodRecord
        {
            bool active;
            void* metatable;
            char name[kMaxMetamethodName + 1];
            TValue original;
        };

        ClosureRecord g_closureRecords[kMaxClosureHooks];
        MetamethodRecord g_metamethodRecords[kMaxMetamethodHooks];
        SRWLOCK g_closureLock = SRWLOCK_INIT;
        SRWLOCK g_metamethodLock = SRWLOCK_INIT;

        ClosureRecord* FindClosureRecord(void* closure)
        {
            for (int i = 0; i < kMaxClosureHooks; ++i)
            {
                if (g_closureRecords[i].active && g_closureRecords[i].closure == closure)
                    return &g_closureRecords[i];
            }
            return nullptr;
        }

        MetamethodRecord* FindMetamethodRecord(void* metatable, const char* name)
        {
            for (int i = 0; i < kMaxMetamethodHooks; ++i)
            {
                MetamethodRecord& record = g_metamethodRecords[i];
                if (!record.active || record.metatable != metatable)
                    continue;
                if (name && std::strcmp(record.name, name) != 0)
                    continue;
                return &record;
            }
            return nullptr;
        }

        bool ReserveClosureRecord(ClosureRecord** out)
        {
            for (int i = 0; i < kMaxClosureHooks; ++i)
            {
                if (!g_closureRecords[i].active)
                {
                    *out = &g_closureRecords[i];
                    return true;
                }
            }
            return false;
        }

        bool ReserveMetamethodRecord(MetamethodRecord** out)
        {
            for (int i = 0; i < kMaxMetamethodHooks; ++i)
            {
                if (!g_metamethodRecords[i].active)
                {
                    *out = &g_metamethodRecords[i];
                    return true;
                }
            }
            return false;
        }

        // Raw node walk over a table's hash part. Metatables are small, so a linear scan is
        // cheaper than rebuilding the engine hash. The key tag shares its dword with the 28
        // bit chain offset, hence the 0x0F mask (node reads at 0x259D5CE and 0x256D3B0).
        bool RawStringLookup(void* table, const char* key, std::uint32_t length, TValue* out, void** valueSlot)
        {
            if (!table || !key)
                return false;

            std::uint8_t lsizenode = 0;
            if (!ReadByte(table, Off::TableLsizenode, &lsizenode))
                return false;

            void* node = nullptr;
            if (!ReadField(table, Off::TableNode, &node, sizeof(node)) || !node)
                return false;

            const std::uint32_t count = 1u << (lsizenode & 0x1F);
            for (std::uint32_t i = 0; i < count; ++i)
            {
                const std::uintptr_t slot = reinterpret_cast<std::uintptr_t>(node) + static_cast<std::uintptr_t>(i) * 32;
                std::uint32_t keyType = 0;
                if (!ReadField(reinterpret_cast<const void*>(slot + 0x10), 0x0C, &keyType, sizeof(keyType)))
                    return false;
                if ((keyType & 0x0F) != TagString)
                    continue;

                std::uint64_t text = 0;
                if (!ReadField(reinterpret_cast<const void*>(slot + 0x10), 0, &text, sizeof(text)) || !text)
                    continue;

                std::uint32_t textLength = 0;
                if (!ReadField(reinterpret_cast<const void*>(text), Off::StringLen, &textLength, sizeof(textLength)))
                    continue;
                if (textLength != length)
                    continue;

                std::uint8_t buffer[64];
                if (length >= sizeof(buffer))
                    continue;
                if (!rbxbridge::ReadMemory(reinterpret_cast<const void*>(text + Off::StringData), buffer, length))
                    continue;
                if (std::memcmp(buffer, key, length) != 0)
                    continue;

                if (valueSlot)
                    *valueSlot = reinterpret_cast<void*>(slot);
                if (out)
                    return ReadField(reinterpret_cast<const void*>(slot), 0, out, sizeof(TValue));
                return true;
            }
            return false;
        }

        bool RestoreClosureRecord(ClosureRecord& record)
        {
            bool ok = true;
            if (record.isC)
            {
                if (record.savedCFunc)
                    ok = WriteField(record.closure, Off::ClosureCFunc, &record.savedCFunc, sizeof(void*)) && ok;
            }
            else if (record.savedProto)
            {
                ok = WriteField(record.closure, Off::ClosureProto, &record.savedProto, sizeof(void*)) && ok;
            }

            WriteByte(record.closure, Off::ClosureStackSize, record.savedStackSize);

            for (int i = 0; i < record.upvalueCount; ++i)
                WriteClosureUpvalue(record.closure, record.isC, i + 1, record.upvalues[i]);

            record.active = false;
            record.closure = nullptr;
            return ok;
        }

        bool RestoreMetamethodRecord(MetamethodRecord& record)
        {
            TValue metatable{};
            metatable.value = reinterpret_cast<std::uint64_t>(record.metatable);
            metatable.tt = TagTable;

            const bool ok = MetatableWrite(nullptr, metatable, record.name, record.original);
            record.active = false;
            record.metatable = nullptr;
            return ok;
        }
    }

    TValue* Argument(lua_State* L, int index)
    {
        if (!L || index < 1)
            return nullptr;
        return StackBasePointer(L) + (index - 1);
    }

    int ArgumentCount(lua_State* L)
    {
        if (!L)
            return 0;
        const std::ptrdiff_t bytes = reinterpret_cast<char*>(StackTopPointer(L)) - reinterpret_cast<char*>(StackBasePointer(L));
        if (bytes <= 0)
            return 0;
        return static_cast<int>(bytes / static_cast<std::ptrdiff_t>(sizeof(TValue)));
    }

    TValue* StackBasePointer(lua_State* L)
    {
        return *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + Off::LBase);
    }

    TValue* StackTopPointer(lua_State* L)
    {
        return *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + Off::LTop);
    }

    bool ReadField(const void* base, std::size_t offset, void* out, std::size_t size)
    {
        if (!base || !out)
            return false;
        return rbxbridge::ReadMemory(reinterpret_cast<const char*>(base) + offset, out, size);
    }

    bool WriteField(void* base, std::size_t offset, const void* value, std::size_t size)
    {
        if (!base || !value)
            return false;
        void* target = reinterpret_cast<char*>(base) + offset;

        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(target, &info, sizeof(info)) != sizeof(info))
            return false;
        if (info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0)
            return false;
        if ((info.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY |
                             PAGE_EXECUTE_WRITECOPY)) == 0)
            return false;

        __try
        {
            std::memcpy(target, value, size);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    bool ReadByte(const void* base, std::size_t offset, std::uint8_t* out)
    {
        if (!out)
            return false;
        return ReadField(base, offset, out, sizeof(std::uint8_t));
    }

    bool WriteByte(void* base, std::size_t offset, std::uint8_t value)
    {
        return WriteField(base, offset, &value, sizeof(value));
    }

    void* UserdataMetatable(const TValue& object)
    {
        if (object.tt != TagUserdata || !object.value)
            return nullptr;

        const std::uintptr_t payload = static_cast<std::uintptr_t>(object.value);
        const std::uintptr_t slot = payload - 0x08;
        std::int64_t encoded = 0;
        if (!ReadField(reinterpret_cast<const void*>(slot), 0, &encoded, sizeof(encoded)))
            return nullptr;
        if (encoded == 0)
            return nullptr;
        const std::int64_t decoded = static_cast<std::int64_t>(slot) + encoded;
        if (decoded <= 0)
            return nullptr;
        return reinterpret_cast<void*>(static_cast<std::uintptr_t>(decoded));
    }

    bool ResolveMetatable(lua_State* L, const TValue& object, TValue* out)
    {
        (void)L;
        if (!out)
            return false;
        out->value = 0;
        out->extra = 0;
        out->tt = TagNil;

        void* metatable = nullptr;
        if (object.tt == TagTable)
        {
            if (!object.value)
                return false;
            std::uint64_t value = 0;
            if (!ReadField(reinterpret_cast<const void*>(object.value), Off::TableMetatable, &value, sizeof(value)))
                return false;
            metatable = reinterpret_cast<void*>(value);
        }
        else if (object.tt == TagUserdata)
        {
            metatable = UserdataMetatable(object);
        }
        else
        {
            return false;
        }

        if (!metatable)
            return false;

        out->value = reinterpret_cast<std::uint64_t>(metatable);
        out->tt = TagTable;
        return true;
    }

    bool MetatableRead(lua_State* L, const TValue& metatable, const char* name, TValue* out)
    {
        (void)L;
        if (!metatable.value || !name || !out)
            return false;
        const std::uint32_t length = static_cast<std::uint32_t>(std::strlen(name));
        return RawStringLookup(reinterpret_cast<void*>(metatable.value), name, length, out, nullptr);
    }

    bool MetatableWrite(lua_State* L, const TValue& metatable, const char* name, const TValue& value)
    {
        if (!metatable.value || !name)
            return false;

        std::uint8_t readonly = 0;
        const bool wasReadonly =
            ReadByte(reinterpret_cast<const void*>(metatable.value), Off::TableReadonly, &readonly) && readonly != 0;
        if (wasReadonly)
            WriteByte(reinterpret_cast<void*>(metatable.value), Off::TableReadonly, 0);

        bool written = false;
        if (L)
        {
            written = rbxbridge::SetField(L, metatable.value, name, &value);
        }
        else
        {
            // Restore path: the key already exists, so the node value is rewritten in place.
            void* slot = nullptr;
            const std::uint32_t length = static_cast<std::uint32_t>(std::strlen(name));
            if (RawStringLookup(reinterpret_cast<void*>(metatable.value), name, length, nullptr, &slot) && slot)
                written = WriteField(slot, 0, &value, sizeof(TValue));
        }

        if (wasReadonly)
            WriteByte(reinterpret_cast<void*>(metatable.value), Off::TableReadonly, readonly);

        if (written)
        {
            // Drop only the negative-cache bit for this event. The engine caches "event is
            // absent" per metamethod bit; leaving a stale bit would keep the lookup on the
            // absent fast path and silently ignore the hook.
            const std::uint8_t bit = MetamethodCacheBit(name);
            if (bit != 0)
            {
                std::uint8_t cache = 0;
                if (ReadByte(reinterpret_cast<const void*>(metatable.value), Off::TableTmcache, &cache))
                    WriteByte(reinterpret_cast<void*>(metatable.value), Off::TableTmcache,
                              static_cast<std::uint8_t>(cache & ~bit));
            }
        }

        return written;
    }

    bool ReadClosureUpvalue(void* closure, bool isC, int index, TValue* out)
    {
        if (!closure || !out || index < 1)
            return false;

        std::uint8_t count = 0;
        if (!ReadByte(closure, Off::ClosureNupvalues, &count) || index > static_cast<int>(count))
            return false;

        const std::size_t stride = static_cast<std::size_t>(index - 1) * Off::ClosureUpvalueStride;

        if (isC)
            return ReadField(closure, Off::ClosureCUpvals + stride, out, sizeof(TValue));

        TValue reference{};
        if (!ReadField(closure, Off::ClosureUpRefs + stride, &reference, sizeof(TValue)))
            return false;

        if (reference.tt == TagUpvalue && reference.value)
        {
            const std::uintptr_t upvalue = static_cast<std::uintptr_t>(reference.value);
            std::uint64_t pointer = 0;
            if (ReadField(reinterpret_cast<const void*>(upvalue), Off::UpValValuePtr, &pointer, sizeof(pointer)) && pointer)
            {
                if (rbxbridge::ReadMemory(reinterpret_cast<const void*>(pointer), out, sizeof(TValue)))
                    return true;
            }
            if (ReadField(reinterpret_cast<const void*>(upvalue), Off::UpValValue, out, sizeof(TValue)))
                return true;
        }

        *out = reference;
        return true;
    }

    bool WriteClosureUpvalue(void* closure, bool isC, int index, const TValue& value)
    {
        if (!closure || index < 1)
            return false;

        std::uint8_t count = 0;
        if (!ReadByte(closure, Off::ClosureNupvalues, &count) || index > static_cast<int>(count))
            return false;

        const std::size_t stride = static_cast<std::size_t>(index - 1) * Off::ClosureUpvalueStride;

        if (isC)
            return WriteField(closure, Off::ClosureCUpvals + stride, &value, sizeof(TValue));

        TValue reference{};
        if (!ReadField(closure, Off::ClosureUpRefs + stride, &reference, sizeof(TValue)))
            return false;

        if (reference.tt == TagUpvalue && reference.value)
        {
            const std::uintptr_t upvalue = static_cast<std::uintptr_t>(reference.value);
            std::uint64_t pointer = 0;
            if (ReadField(reinterpret_cast<const void*>(upvalue), Off::UpValValuePtr, &pointer, sizeof(pointer)) && pointer)
            {
                if (WriteField(reinterpret_cast<void*>(pointer), 0, &value, sizeof(TValue)))
                    return true;
            }
            if (WriteField(reinterpret_cast<void*>(upvalue), Off::UpValValue, &value, sizeof(TValue)))
                return true;
        }

        return WriteField(closure, Off::ClosureUpRefs + stride, &value, sizeof(TValue));
    }

    void Raise(lua_State* L, const char* format, ...)
    {
        char message[512];
        message[0] = '\0';

        va_list args;
        va_start(args, format);
        std::vsnprintf(message, sizeof(message), format, args);
        va_end(args);
        message[sizeof(message) - 1] = '\0';

        if (!L)
            return;

        using RunError = void(__cdecl*)(lua_State*, const char*, ...);
        const std::uintptr_t base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        if (!base)
            return;
        RunError raise = reinterpret_cast<RunError>(base + RvaLuaGRunError);
        raise(L, "%s", message);
    }

    namespace
    {
        bool PushHandle(lua_State* L, const void* pointer)
        {
            TValue handle{};
            handle.value = reinterpret_cast<std::uint64_t>(pointer);
            handle.tt = TagLightUserdata;
            return rbxbridge::PushValue(L, handle);
        }
    }

    int __cdecl HookFunction(lua_State* L)
    {
        if (ArgumentCount(L) < 2)
            Raise(L, "hookfunction: two functions expected, got %d value(s)", ArgumentCount(L));

        const TValue* target = Argument(L, 1);
        const TValue* replacement = Argument(L, 2);
        if (!target || target->tt != TagFunction || !replacement || replacement->tt != TagFunction)
            Raise(L, "hookfunction: both arguments must be functions");

        void* targetClosure = reinterpret_cast<void*>(target->value);
        void* replacementClosure = reinterpret_cast<void*>(replacement->value);
        if (!targetClosure || !replacementClosure)
            Raise(L, "hookfunction: closure argument is null");

        std::uint8_t targetIsC = 0;
        std::uint8_t replacementIsC = 0;
        std::uint8_t targetUpvalues = 0;
        std::uint8_t savedStackSize = 0;

        if (!ReadByte(targetClosure, Off::ClosureIsC, &targetIsC) ||
            !ReadByte(replacementClosure, Off::ClosureIsC, &replacementIsC))
        {
            Raise(L, "hookfunction: closure header unreadable, layout check failed");
        }

        if ((targetIsC != 0) != (replacementIsC != 0))
            Raise(L, "hookfunction: a %s closure cannot be hooked with a %s closure",
                  targetIsC ? "C" : "Lua", replacementIsC ? "C" : "Lua");

        ReadByte(targetClosure, Off::ClosureNupvalues, &targetUpvalues);
        ReadByte(targetClosure, Off::ClosureStackSize, &savedStackSize);

        if (targetUpvalues > kMaxUpvalues)
            Raise(L, "hookfunction: closure has %u upvalues, at most %d are supported", targetUpvalues, kMaxUpvalues);

        // Phase 1: validate every shape before touching the closure, so that a rejected
        // hook leaves the target exactly as it was found.
        bool targetIsCFlag = targetIsC != 0;
        void* targetProto = nullptr;
        void* replacementProto = nullptr;
        void* targetFunction = nullptr;
        void* replacementFunction = nullptr;
        std::uint8_t replacementUpvalues = 0;
        std::uint8_t replacementNups = 0;
        std::uint8_t replacementStackSize = 0;

        if (targetIsCFlag)
        {
            if (!ReadField(targetClosure, Off::ClosureCFunc, &targetFunction, sizeof(void*)) ||
                !ReadField(replacementClosure, Off::ClosureCFunc, &replacementFunction, sizeof(void*)) ||
                !replacementFunction)
                Raise(L, "hookfunction: C function pointer unreadable");

            ReadByte(replacementClosure, Off::ClosureNupvalues, &replacementUpvalues);
            if (replacementUpvalues > targetUpvalues)
                Raise(L, "hookfunction: replacement needs %u upvalues, target has %u",
                      replacementUpvalues, targetUpvalues);
        }
        else
        {
            if (!ReadField(targetClosure, Off::ClosureProto, &targetProto, sizeof(void*)) ||
                !ReadField(replacementClosure, Off::ClosureProto, &replacementProto, sizeof(void*)) ||
                !targetProto || !replacementProto)
                Raise(L, "hookfunction: Proto pointer unreadable");

            if (!ReadByte(replacementProto, Off::ProtoNups, &replacementNups))
                Raise(L, "hookfunction: replacement Proto is unreadable");
            if (replacementNups > targetUpvalues)
                Raise(L, "hookfunction: replacement Proto declares %u upvalues, target closure only owns %u",
                      replacementNups, targetUpvalues);
            ReadByte(replacementProto, Off::ProtoMaxStackSize, &replacementStackSize);
        }

        // Phase 2: reserve the record and apply the swap. No Lua error may be raised while
        // the lock is held, so every failure path releases first.
        AcquireSRWLockExclusive(&g_closureLock);

        if (FindClosureRecord(targetClosure) != nullptr)
        {
            ReleaseSRWLockExclusive(&g_closureLock);
            Raise(L, "hookfunction: this closure is already hooked, call restorefunction first");
        }

        ClosureRecord* record = nullptr;
        if (!ReserveClosureRecord(&record))
        {
            ReleaseSRWLockExclusive(&g_closureLock);
            Raise(L, "hookfunction: hook table is full (%d records)", kMaxClosureHooks);
        }

        std::memset(record, 0, sizeof(*record));
        record->closure = targetClosure;
        record->isC = targetIsCFlag;
        record->savedStackSize = savedStackSize;
        record->upvalueCount = targetUpvalues;

        for (int i = 0; i < targetUpvalues; ++i)
            ReadClosureUpvalue(targetClosure, record->isC, i + 1, &record->upvalues[i]);

        bool applied = false;
        if (record->isC)
        {
            for (int i = 0; i < replacementUpvalues; ++i)
            {
                TValue value{};
                if (ReadClosureUpvalue(replacementClosure, true, i + 1, &value))
                    WriteClosureUpvalue(targetClosure, true, i + 1, value);
            }
            record->savedCFunc = targetFunction;
            applied = WriteField(targetClosure, Off::ClosureCFunc, &replacementFunction, sizeof(void*));
        }
        else
        {
            for (int i = 0; i < replacementNups; ++i)
            {
                TValue value{};
                if (ReadClosureUpvalue(replacementClosure, false, i + 1, &value))
                    WriteClosureUpvalue(targetClosure, false, i + 1, value);
            }
            record->savedProto = targetProto;
            applied = WriteField(targetClosure, Off::ClosureProto, &replacementProto, sizeof(void*));

            // The closure caches its Proto frame size at +0x03 and luaD_call sizes ci->top
            // from that byte. Refresh it so the replacement never runs on a short frame.
            if (applied && replacementStackSize > savedStackSize)
                WriteByte(targetClosure, Off::ClosureStackSize, replacementStackSize);
        }

        if (!applied)
        {
            RestoreClosureRecord(*record);
            ReleaseSRWLockExclusive(&g_closureLock);
            Raise(L, "hookfunction: %s pointer is not writable", targetIsCFlag ? "C function" : "Proto");
        }

        const TValue* cloneArgument = ArgumentCount(L) >= 3 ? Argument(L, 3) : nullptr;
        const bool cloneWanted = !targetIsCFlag && targetUpvalues == 0 && cloneArgument &&
            cloneArgument->tt == TagFunction && cloneArgument->value != 0;
        if (cloneWanted)
        {
            void* cloneClosure = reinterpret_cast<void*>(cloneArgument->value);
            std::uint8_t cloneIsC = 1;
            std::uint8_t cloneUpvalues = 1;
            std::uint8_t cloneStackSize = 0;
            void* targetEnv = nullptr;
            std::uint8_t savedMaxStack = 0;
            if (ReadByte(cloneClosure, Off::ClosureIsC, &cloneIsC) && cloneIsC == 0 &&
                ReadByte(cloneClosure, Off::ClosureNupvalues, &cloneUpvalues) && cloneUpvalues == 0 &&
                ReadByte(cloneClosure, Off::ClosureStackSize, &cloneStackSize) &&
                ReadField(targetClosure, Off::ClosureEnv, &targetEnv, sizeof(void*)) && targetEnv &&
                WriteField(cloneClosure, Off::ClosureProto, &targetProto, sizeof(void*)) &&
                WriteField(cloneClosure, Off::ClosureEnv, &targetEnv, sizeof(void*)))
            {
                if (ReadByte(targetClosure, Off::ProtoMaxStackSize, &savedMaxStack))
                    WriteByte(cloneClosure, Off::ProtoMaxStackSize, savedMaxStack);
                if (savedStackSize > cloneStackSize)
                    WriteByte(cloneClosure, Off::ClosureStackSize, savedStackSize);
                record->cloneClosure = cloneClosure;
                TValue cloneValue{};
                cloneValue.value = reinterpret_cast<std::uint64_t>(cloneClosure);
                cloneValue.tt = TagFunction;
                ReleaseSRWLockExclusive(&g_closureLock);
                rbxbridge::PushValue(L, cloneValue);
                return 1;
            }
        }

        record->active = true;
        void* handle = record;
        ReleaseSRWLockExclusive(&g_closureLock);

        PushHandle(L, handle);
        return 1;
    }

    int __cdecl RestoreFunction(lua_State* L)
    {
        if (ArgumentCount(L) < 1)
            Raise(L, "restorefunction: a handle, closure or object is required");

        const TValue* value = Argument(L, 1);
        if (!value)
            Raise(L, "restorefunction: argument missing");

        bool restored = false;

        if (value->tt == TagLightUserdata && value->value)
        {
            void* pointer = reinterpret_cast<void*>(value->value);
            const std::uintptr_t address = reinterpret_cast<std::uintptr_t>(pointer);
            const std::uintptr_t closureFirst = reinterpret_cast<std::uintptr_t>(&g_closureRecords[0]);
            const std::uintptr_t metamethodFirst = reinterpret_cast<std::uintptr_t>(&g_metamethodRecords[0]);

            if (address >= closureFirst && address < closureFirst + sizeof(g_closureRecords))
            {
                ClosureRecord* record = reinterpret_cast<ClosureRecord*>(pointer);
                if ((address - closureFirst) % sizeof(ClosureRecord) != 0)
                    Raise(L, "restorefunction: handle is not a hook record");
                AcquireSRWLockExclusive(&g_closureLock);
                if (record->active)
                    restored = RestoreClosureRecord(*record);
                ReleaseSRWLockExclusive(&g_closureLock);
                if (!restored)
                    Raise(L, "restorefunction: handle refers to a hook that is not active");
                rbxbridge::PushBoolean(L, true);
                return 1;
            }

            if (address >= metamethodFirst && address < metamethodFirst + sizeof(g_metamethodRecords))
            {
                MetamethodRecord* record = reinterpret_cast<MetamethodRecord*>(pointer);
                if ((address - metamethodFirst) % sizeof(MetamethodRecord) != 0)
                    Raise(L, "restorefunction: handle is not a hook record");
                AcquireSRWLockExclusive(&g_metamethodLock);
                if (record->active)
                    restored = RestoreMetamethodRecord(*record);
                ReleaseSRWLockExclusive(&g_metamethodLock);
                if (!restored)
                    Raise(L, "restorefunction: handle refers to a hook that is not active");
                rbxbridge::PushBoolean(L, true);
                return 1;
            }

            Raise(L, "restorefunction: handle does not belong to the closure bridge");
        }

        if (value->tt == TagFunction && value->value)
        {
            AcquireSRWLockExclusive(&g_closureLock);
            ClosureRecord* record = FindClosureRecord(reinterpret_cast<void*>(value->value));
            if (record)
                restored = RestoreClosureRecord(*record);
            ReleaseSRWLockExclusive(&g_closureLock);
            if (!restored)
                Raise(L, "restorefunction: this closure is not hooked");
            rbxbridge::PushBoolean(L, true);
            return 1;
        }

        if (value->tt == TagTable || value->tt == TagUserdata)
        {
            TValue metatable{};
            if (!ResolveMetatable(L, *value, &metatable))
                Raise(L, "restorefunction: object has no metatable");

            AcquireSRWLockExclusive(&g_metamethodLock);
            bool any = false;
            for (int i = 0; i < kMaxMetamethodHooks; ++i)
            {
                MetamethodRecord& record = g_metamethodRecords[i];
                if (record.active && record.metatable == reinterpret_cast<void*>(metatable.value))
                {
                    RestoreMetamethodRecord(record);
                    any = true;
                }
            }
            ReleaseSRWLockExclusive(&g_metamethodLock);

            if (!any)
                Raise(L, "restorefunction: no metamethod hook is active for this metatable");
            rbxbridge::PushBoolean(L, true);
            return 1;
        }

        Raise(L, "restorefunction: unsupported argument type");
        return 0;
    }

    int __cdecl IsFunctionHooked(lua_State* L)
    {
        const TValue* value = Argument(L, 1);
        if (!value || value->tt != TagFunction || !value->value)
        {
            rbxbridge::PushBoolean(L, false);
            return 1;
        }

        AcquireSRWLockShared(&g_closureLock);
        const bool hooked = FindClosureRecord(reinterpret_cast<void*>(value->value)) != nullptr;
        ReleaseSRWLockShared(&g_closureLock);

        rbxbridge::PushBoolean(L, hooked);
        return 1;
    }

    int __cdecl GetRawMetatable(lua_State* L)
    {
        const TValue* value = Argument(L, 1);
        if (!value)
            Raise(L, "getrawmetatable: one value expected");

        TValue metatable{};
        if (!ResolveMetatable(L, *value, &metatable))
        {
            TValue nil{};
            nil.tt = TagNil;
            rbxbridge::PushValue(L, nil);
            return 1;
        }

        rbxbridge::PushValue(L, metatable);
        return 1;
    }

    int __cdecl HookMetamethod(lua_State* L)
    {
        if (ArgumentCount(L) < 3)
            Raise(L, "hookmetamethod: object, metamethod name and function expected");

        const TValue* object = Argument(L, 1);
        const TValue* nameValue = Argument(L, 2);
        const TValue* hook = Argument(L, 3);

        if (!nameValue || nameValue->tt != TagString || !nameValue->value)
            Raise(L, "hookmetamethod: metamethod name must be a string");
        if (!hook || hook->tt != TagFunction)
            Raise(L, "hookmetamethod: third argument must be a function");

        char name[kMaxMetamethodName + 1];
        std::uint32_t length = 0;
        if (!ReadField(reinterpret_cast<const void*>(nameValue->value), Off::StringLen, &length, sizeof(length)))
            Raise(L, "hookmetamethod: metamethod name is unreadable");
        if (length == 0 || length > kMaxMetamethodName)
            Raise(L, "hookmetamethod: metamethod name length %u is out of range", length);
        if (!rbxbridge::ReadMemory(reinterpret_cast<const void*>(nameValue->value + Off::StringData), name, length))
            Raise(L, "hookmetamethod: metamethod name is unreadable");
        name[length] = '\0';

        TValue metatable{};
        if (!ResolveMetatable(L, *object, &metatable))
            Raise(L, "hookmetamethod: object has no metatable");

        // The original may be a function, a table (very common for a class __index) or any
        // other callable value the script know how to forward to. Only an absent field is a
        // refusal, because patching a field nothing consults would be a silent no-op.
        TValue original{};
        if (!MetatableRead(L, metatable, name, &original) || original.tt == TagNil)
            Raise(L, "hookmetamethod: metamethod '%s' does not exist on this metatable", name);

        if (!MetatableWrite(L, metatable, name, *hook))
            Raise(L, "hookmetamethod: metamethod '%s' could not be written", name);

        void* handle = nullptr;

        AcquireSRWLockExclusive(&g_metamethodLock);
        MetamethodRecord* record = FindMetamethodRecord(reinterpret_cast<void*>(metatable.value), name);
        if (record == nullptr)
        {
            if (!ReserveMetamethodRecord(&record))
            {
                ReleaseSRWLockExclusive(&g_metamethodLock);
                MetatableWrite(L, metatable, name, original);
                Raise(L, "hookmetamethod: hook table is full (%d records)", kMaxMetamethodHooks);
            }
            std::memset(record, 0, sizeof(*record));
            record->metatable = reinterpret_cast<void*>(metatable.value);
            std::memcpy(record->name, name, static_cast<std::size_t>(length) + 1);
            record->original = original;
        }
        record->active = true;
        handle = record;
        ReleaseSRWLockExclusive(&g_metamethodLock);

        rbxbridge::PushValue(L, original);
        PushHandle(L, handle);
        return 2;
    }

    const LuaReg kClosureRegs[] =
    {
        { "hookfunction", HookFunction },
        { "hookfunc", HookFunction },
        { "replaceclosure", HookFunction },
        { "restorefunction", RestoreFunction },
        { "isfunctionhooked", IsFunctionHooked },
        { "hookmetamethod", HookMetamethod },
        { "getrawmetatable", GetRawMetatable },
        { nullptr, nullptr }
    };
}
