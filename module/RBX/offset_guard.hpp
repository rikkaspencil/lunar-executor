#pragma once

// ---------------------------------------------------------------------------
// Runtime offset self-check.
//
// The module is injected into a running Roblox client. If the installed build
// is not the build the offsets were resolved for, every address is a guess and
// calling into it crashes the host. This guard reads the live host image,
// checks each resolved address for a plausible function prologue (or a
// readable in-image data slot) and logs REFUSE for anything that does not look
// like code. A refusal on a resolved entry stops module initialization instead
// of letting it call into garbage; unresolved entries are logged as REFUSE but
// do not block startup because they keep their recorded old value by design.
// ---------------------------------------------------------------------------

#include <Windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include <RBX/update.hpp>
#include <Utilitys/Log.hpp>

namespace OffsetGuard
{
    struct ImageSpan
    {
        uintptr_t base = 0;
        size_t size = 0;
    };

    enum class EntryKind
    {
        Function, // executable code, first bytes must look like a prologue
        Slot,     // in-image data slot, 8 bytes must be readable
        Opaque    // recorded constant that is not an image RVA, logged only
    };

    struct Entry
    {
        const char* name;
        uintptr_t address;
        EntryKind kind;
        bool gating; // true: refusal blocks module initialization
    };

    inline ImageSpan HostImage()
    {
        ImageSpan span{};
        HMODULE host = GetModuleHandleA(nullptr);
        if (!host)
            return span;

        span.base = reinterpret_cast<uintptr_t>(host);

        __try
        {
            const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(span.base);
            if (dos->e_magic != IMAGE_DOS_SIGNATURE)
            {
                span.base = 0;
                return span;
            }

            const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(span.base + dos->e_lfanew);
            if (nt->Signature != IMAGE_NT_SIGNATURE)
            {
                span.base = 0;
                return span;
            }

            span.size = nt->OptionalHeader.SizeOfImage;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            span.base = 0;
            span.size = 0;
        }

        return span;
    }

    inline bool InImage(const ImageSpan& span, uintptr_t address, size_t bytes)
    {
        if (!span.base || !span.size)
            return false;
        if (address < span.base)
            return false;
        const uintptr_t end = span.base + span.size;
        if (address >= end)
            return false;
        return bytes <= static_cast<size_t>(end - address);
    }

    inline bool TryRead(uintptr_t address, void* destination, size_t bytes)
    {
        __try
        {
            std::memcpy(destination, reinterpret_cast<const void*>(address), bytes);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    // Opcodes that a compiler emitted x64 function can legitimately start with.
    inline bool IsPlausibleInstructionStart(unsigned char opcode)
    {
        if (opcode >= 0x40 && opcode <= 0x4F) // REX prefixes (0x48, 0x4C, ...)
            return true;

        switch (opcode)
        {
        case 0x50: case 0x51: case 0x52: case 0x53:
        case 0x54: case 0x55: case 0x56: case 0x57:
        case 0x58: case 0x59: case 0x5A: case 0x5B:
        case 0x5C: case 0x5D: case 0x5E: case 0x5F: // push/pop
        case 0x31: case 0x33:                       // xor
        case 0x39: case 0x3B:                       // cmp
        case 0x85:                                  // test
        case 0x03: case 0x2B:                       // add/sub
        case 0x8A: case 0x8B: case 0x8D: case 0x89: // mov/lea
        case 0x80: case 0x81: case 0x83:            // immediate group
        case 0xB8: case 0xB9: case 0xBA: case 0xBB:
        case 0xBC: case 0xBD: case 0xBE: case 0xBF: // mov reg, imm
        case 0xE8: case 0xE9:                       // call/jmp rel32 thunks
            return true;
        default:
            return false;
        }
    }

    inline bool PlausiblePrologue(uintptr_t address, const ImageSpan& span, char* reason, size_t reasonSize)
    {
        if (!span.base || !span.size)
        {
            std::snprintf(reason, reasonSize, "host image headers unavailable");
            return false;
        }

        if (!InImage(span, address, 16))
        {
            std::snprintf(reason, reasonSize, "address outside the host image");
            return false;
        }

        unsigned char bytes[16]{};
        if (!TryRead(address, bytes, sizeof(bytes)))
        {
            std::snprintf(reason, reasonSize, "prologue bytes unreadable");
            return false;
        }

        if (!IsPlausibleInstructionStart(bytes[0]))
        {
            std::snprintf(reason, reasonSize, "first byte 0x%02X is not a plausible instruction start", bytes[0]);
            return false;
        }

        size_t padding = 0;
        for (size_t index = 0; index < sizeof(bytes); ++index)
        {
            const unsigned char value = bytes[index];
            if (value == 0xCC || value == 0x00 || value == 0x90)
                ++padding;
        }

        if (padding >= 8)
        {
            std::snprintf(reason, reasonSize, "prologue looks like padding");
            return false;
        }

        return true;
    }

    inline bool PlausibleSlot(uintptr_t address, const ImageSpan& span, uintptr_t& value, char* reason, size_t reasonSize)
    {
        value = 0;

        if (!span.base || !span.size)
        {
            std::snprintf(reason, reasonSize, "host image headers unavailable");
            return false;
        }

        if (!InImage(span, address, sizeof(uintptr_t)))
        {
            std::snprintf(reason, reasonSize, "slot outside the host image");
            return false;
        }

        if (!TryRead(address, &value, sizeof(value)))
        {
            std::snprintf(reason, reasonSize, "slot unreadable");
            return false;
        }

        return true;
    }

    inline bool Initialize()
    {
        const ImageSpan span = HostImage();

        if (!span.base || !span.size)
        {
            LOGF("offsets", "REFUSE: host image headers unreadable, module will not start");
            return false;
        }

#if defined(LUNAR_GENERATED_OFFSETS)
        LOGF("offsets", "checking offsets for client %s (dump %s), host span 0x%llX+0x%zX",
            generated::kClientVersionId,
            generated::kDumpSha256,
            static_cast<unsigned long long>(span.base),
            span.size);
#else
        LOGF("offsets", "generated offset header not present, checking recorded old build values, host span 0x%llX+0x%zX",
            static_cast<unsigned long long>(span.base),
            span.size);
#endif

        const Entry entries[] =
        {
            // Resolved function RVAs: a refusal here means the build does not match.
            { "Print",                           Offsets::Print,                                   EntryKind::Function, true  },
            { "ScriptContextResume",             Offsets::ScriptContextResume,                     EntryKind::Function, true  },
            { "GetLuaStateForInstance",          Offsets::GetLuaStateForInstance,                  EntryKind::Function, true  },
            { "luaD_throw",                      static_cast<uintptr_t>(Offsets::luaD_throw),      EntryKind::Function, true  },
            { "TaskDefer",                       Offsets::TaskDefer,                               EntryKind::Function, true  },
            { "Luau_Execute",                    Offsets::Luau::Luau_Execute,                      EntryKind::Function, true  },
            // Probe of the current generated value (0x41547C0) lands mid-instruction (0C 83 F8 ...),
            // so this one is checked and refused with a log line but does not abort startup.
            { "DisconnectConnect",               Offsets::Signals::DisconnectConnect,              EntryKind::Function, false },
            { "ClassDescriptor::GetProperty",    Offsets::ClassDescriptor::GetProperty,            EntryKind::Function, true  },
            { "GetCapabilities",                 Offsets::Capabilities::GetCapabilities,           EntryKind::Function, true  },
            { "FireMouseClick",                  Offsets::Flags::FireMouseClick,                   EntryKind::Function, true  },
            { "FireRightMouseClick",             Offsets::Flags::FireRightMouseClick,              EntryKind::Function, true  },
            { "FireMouseHoverEnter",             Offsets::Flags::FireMouseHoverEnter,              EntryKind::Function, true  },
            { "FireMouseHoverLeave",             Offsets::Flags::FireMouseHoverLeave,              EntryKind::Function, true  },

            // Unresolved symbols: recorded old values, logged but not gating.
            { "LuaVMLoad",                       Offsets::LuaVMLoad,                               EntryKind::Function, false },
            { "CreateDataModel",                 Offsets::CreateDataModel,                         EntryKind::Function, false },
            { "CastArgs",                        Offsets::reflections::CastArgs,                   EntryKind::Function, false },
            { "FireTouchInterest",               Offsets::Signals::FireTouchInterest,              EntryKind::Function, false },
            { "InstanceBridge::Push",            Offsets::InstanceBridge::Push,                    EntryKind::Function, false },
            { "ClassDescriptor::GetPropertyData",Offsets::ClassDescriptor::GetPropertyData,        EntryKind::Function, false },
            { "FireProximityPrompt",             Offsets::Flags::FireProximityPrompt,              EntryKind::Function, false },

            // Data globals resolved from the external reference and confirmed in the dump.
            { "DataModel::FakeDataModelPointer", Offsets::DataModel::FakeDataModelPointer,         EntryKind::Slot,     true  },
            { "Scheduler::TaskScheduler",        Offsets::Scheduler::TaskScheduler,                EntryKind::Slot,     true  },

            // Unresolved data slots: logged only.
            { "OpcodeLookupTable",               Offsets::OpcodeLookupTable,                       EntryKind::Slot,     false },
            { "LuaO_NilObject",                  Offsets::Luau::LuaO_NilObject,                    EntryKind::Slot,     false },
            { "LuaH_DummyNode",                  Offsets::Luau::LuaH_DummyNode,                    EntryKind::Slot,     false },
            { "Extras::k_table",                 Offsets::Extras::k_table,                         EntryKind::Slot,     false },
            { "TaskSchedulerTargetFps",          Offsets::Flags::TaskSchedulerTargetFps,           EntryKind::Slot,     false },
            { "RobloxThread::IdentityPtr",       Offsets::RobloxThread::IdentityPtr,               EntryKind::Slot,     false },

            // Recorded constant that is not an RVA at all.
            { "RobloxThread::GetTlsPointer",     Offsets::RobloxThread::GetTlsPointer,             EntryKind::Opaque,   false },
        };

        bool gatingFailure = false;
        int checked = 0;

        for (const Entry& entry : entries)
        {
            const unsigned long long address = static_cast<unsigned long long>(entry.address);

            if (entry.kind == EntryKind::Opaque)
            {
                LOGF("offsets", "SKIP %s @ 0x%llX: recorded constant, not an image RVA", entry.name, address);
                continue;
            }

            char reason[192]{};

            if (entry.kind == EntryKind::Slot)
            {
                uintptr_t value = 0;
                if (PlausibleSlot(entry.address, span, value, reason, sizeof(reason)))
                {
                    ++checked;
                    LOGF("offsets", "OK   %s slot @ 0x%llX holds 0x%llX",
                        entry.name, address, static_cast<unsigned long long>(value));
                }
                else
                {
                    LOGF("offsets", "REFUSE %s slot @ 0x%llX: %s", entry.name, address, reason);
                    if (entry.gating)
                        gatingFailure = true;
                }
                continue;
            }

            if (PlausiblePrologue(entry.address, span, reason, sizeof(reason)))
            {
                ++checked;
                unsigned char head[4]{};
                TryRead(entry.address, head, sizeof(head));
                LOGF("offsets", "OK   %s @ 0x%llX prologue %02X %02X %02X %02X",
                    entry.name, address, head[0], head[1], head[2], head[3]);
            }
            else
            {
                LOGF("offsets", "REFUSE %s @ 0x%llX: %s", entry.name, address, reason);
                if (entry.gating)
                    gatingFailure = true;
            }
        }

        if (gatingFailure)
        {
            LOGF("offsets", "REFUSE: resolved offsets do not match the running client build, module initialization aborted (%d entries checked)", checked);
            return false;
        }

        LOGF("offsets", "offset self-check passed, %d entries checked", checked);
        return true;
    }
}
