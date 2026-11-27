#include <Utilitys/Globals.hpp>
#include <Utilitys/Log.hpp>
#include <generated/opcode_table.inc>
#include <RBX/execution/execution.hpp>
#include <RBX/task_scheduler/task_scheduler.hpp>
#include <RBX/environment/hooks/hooks.hpp>

class BytecodeEncoder : public Luau::BytecodeEncoder
{
	inline void encode(uint32_t* data, size_t count) override
	{
		if (Shared::OpcodeEncodeDisabled)
			return;
		// Engine encoding for this build: stored = T[(canonical * 227) & 0xFF],
		// where T is the 256-byte encoder table at RVA 0x72C97B0 (the client's own
		// encoder at 0x4390290 does imul eax, r8d, -1Dh; byte [rcx+r11+72C97B0h]).
		// T2 at RVA 0x72C98B0 is the matching decoder (stored -> canonical).
		// The blob must carry SERIALIZED opcodes, not final runtime bytes: the engine
		// deserializer rewrites every instruction head with A[(uint8_t)(word & 0xFF)]
		// where A is the 256-byte table at RVA 0x72C97B0. The serialized form is
		// (uint8_t)(-29 * enum_op) == (enum_op * 227) & 0xFF (mod 256 inverse).
		// Writing A[serialized] here would make the loader scramble the opcode twice.
		for (size_t i = 0; i < count;)
		{
			const uint8_t Opcode = static_cast<uint8_t>(LUAU_INSN_OP(data[i]));
			const uint8_t Serialized = static_cast<uint8_t>((static_cast<unsigned int>(Opcode) * 227u) & 0xFFu);
			data[i] = (Serialized) | (data[i] & ~0xFF);
			i += Luau::getOpLength(static_cast<LuauOpcode>(Opcode));
		}
	}
};

std::string Execution::CompileScript(std::string Source)
{
	auto BytecodeEncoding = BytecodeEncoder();
	static const char* CommonGlobals[] = { "Game", "Workspace", "game", "plugin", "script", "shared", "workspace", "_G", "_ENV", nullptr };

	Luau::CompileOptions Options;
	Options.debugLevel = 2;
	Options.optimizationLevel = 1;
	Options.mutableGlobals = CommonGlobals;
	Options.vectorLib = "Vector3";
	Options.vectorCtor = "new";
	Options.vectorType = "Vector3";

	return Luau::compile(Source, Options, {}, &BytecodeEncoding);
}

void Execution::ExecuteScript(lua_State* L, std::string Script)
{
	if (!L || Script.empty())
		return;

	int OriginalTop = lua_gettop(L);
	lua_State* ExecutionThread = lua_newthread(L);
	lua_pop(L, 1);

	// make the hooks recognise this thread (and (re)patch the game metatable
	// before every run so game:HttpGet & co always resolve for our scripts)
	Shared::ExecutorThreads.insert(ExecutionThread);
	initialize_hooks(L);

	luaL_sandboxthread(ExecutionThread);
	task_scheduler::SetThreadCapabilities(ExecutionThread, 8, MaxCapabilities);

	std::string Bytecode = Execution::CompileScript(Script);
	LOGF("Execution", "execute: compiled %zu bytes", Bytecode.size());
	const int LoadStatus = luau_load(ExecutionThread, "", Bytecode.c_str(), Bytecode.length(), NULL);
	LOGF("Execution", "execute: luau_load status=%d", LoadStatus);
	if (LoadStatus != LUA_OK)
	{
		lua_pop(ExecutionThread, 1);
		lua_settop(L, OriginalTop);
		return;
	}

	Closure* Closure = clvalue(luaA_toobject(ExecutionThread, -1));
	task_scheduler::SetProtoCapabilities(Closure->l.p, &MaxCapabilities);

	// defer through the task scheduler so yields/waits inside the script
	// keep working; fall back to a direct call when task.defer is missing
	lua_getglobal(ExecutionThread, "task");
	lua_getfield(ExecutionThread, -1, "defer");
	if (lua_isfunction(ExecutionThread, -1))
	{
		lua_remove(ExecutionThread, -2);
		lua_insert(ExecutionThread, -2);

		if (lua_pcall(ExecutionThread, 1, 0, 0) != LUA_OK)
			lua_pop(ExecutionThread, 1);
	}
	else
	{
		// no task library in this state — run the chunk inline so the
		// script still executes instead of silently doing nothing
		lua_pop(ExecutionThread, 2);
		if (lua_pcall(ExecutionThread, 0, 0, 0) != LUA_OK)
			lua_pop(ExecutionThread, 1);
	}

	lua_settop(L, OriginalTop);
}