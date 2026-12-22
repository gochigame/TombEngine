#include "framework.h"
#include "Scripting/Internal/ScriptSandbox.h"

#include <cstdlib>
#include <filesystem>

namespace TEN::Scripting::Sandbox
{
	constexpr auto SOL_STORAGE_KEY	   = "__sol.storage";
	constexpr auto SOL_CLASS_CHECK_KEY = "class_check";
	constexpr auto SOL_CLASS_CAST_KEY  = "class_cast";

	static const char MODULES_KEY = 0; // Address is used as registry key.

	static bool		   Enabled = false;
	static std::string GameDir = {};

	void Initialize(const std::string& gameDir, bool force)
	{
		auto errorCode = std::error_code{};

		GameDir = gameDir;
		Enabled = force || std::filesystem::exists(gameDir + MARKER_FILENAME, errorCode);

		if (Enabled)
			TENLog("Script sandbox is enabled.", LogLevel::Info);
	}

	bool IsEnabled()
	{
		return Enabled;
	}

	// Path must be relative and stay below its base directory, no matter how Windows normalizes it.
	static bool IsRelativePathSafe(const std::string& path)
	{
		if (path.empty() || path.front() == '/' || path.front() == '\\')
			return false;

		for (unsigned char character : path)
		{
			// Colon is used by drive letters and alternate data streams.
			if (character < ' ' || character == ':')
				return false;
		}

		size_t start = 0;
		while (start <= path.size())
		{
			size_t end = std::min(path.find_first_of("/\\", start), path.size());
			auto component = path.substr(start, end - start);

			// Windows ignores trailing dots and spaces, therefore ".. " is a parent directory as well.
			if (component.size() > 1 && component.find_first_not_of(". ") == std::string::npos)
				return false;

			start = end + 1;
		}

		return true;
	}

	bool IsPathAllowed(const std::string& path)
	{
		if (!Enabled)
			return true;

		bool hasGameDir = !GameDir.empty() && path.compare(0, GameDir.size(), GameDir) == 0;
		if (IsRelativePathSafe(hasGameDir ? path.substr(GameDir.size()) : path))
			return true;

		TENLog("Script sandbox blocked access to a file outside of the game directory: " + path, LogLevel::Warning);
		return false;
	}

	void OnContainerViolation(const char* message)
	{
		if (!Enabled)
			return;

		// Avoid recursion if logging is affected too.
		static bool isReported = false;
		if (!isReported)
		{
			isReported = true;
			TENLog(std::string("Script sandbox stopped the game because of an invalid memory access: ") + message, LogLevel::Error);
			ShutdownTENLog();
		}

		std::abort();
	}

	// NOTE: lua_error() doesn't return. Functions below must not have live C++ objects when they call it.

	static bool HasRawField(lua_State* state, int index, const char* key)
	{
		index = lua_absindex(state, index);
		lua_pushstring(state, key);
		bool result = lua_rawget(state, index) != LUA_TNIL;
		lua_pop(state, 1);

		return result;
	}

	static void SetRawFunction(lua_State* state, int index, const char* key, lua_CFunction function)
	{
		index = lua_absindex(state, index);
		lua_pushstring(state, key);
		lua_pushcfunction(state, function);
		lua_rawset(state, index);
	}

	static bool LoadModule(lua_State* state, const char* name, size_t length)
	{
		auto path = std::string(name, length);
		std::replace(path.begin(), path.end(), '.', '/');

		if (!IsRelativePathSafe(path))
		{
			lua_pushfstring(state, "invalid module name '%s'", name);
			return false;
		}

		path = GameDir + "Scripts/" + path + ".lua";

		auto errorCode = std::error_code{};
		if (!std::filesystem::is_regular_file(path, errorCode))
		{
			lua_pushfstring(state, "module '%s' not found: no file '%s'", name, path.c_str());
			return false;
		}

		return luaL_loadfilex(state, path.c_str(), "t") == LUA_OK;
	}

	static int Require(lua_State* state)
	{
		size_t length = 0;
		const char* name = luaL_checklstring(state, 1, &length);
		lua_settop(state, 1);

		lua_rawgetp(state, LUA_REGISTRYINDEX, &MODULES_KEY);
		lua_pushvalue(state, 1);
		if (lua_rawget(state, 2) != LUA_TNIL)
			return 1;

		lua_pop(state, 1);

		if (!LoadModule(state, name, length))
			return lua_error(state);

		lua_pushvalue(state, 1);
		lua_call(state, 1, 1);

		if (lua_isnil(state, -1))
		{
			lua_pop(state, 1);
			lua_pushboolean(state, true);
		}

		lua_pushvalue(state, 1);
		lua_pushvalue(state, -2);
		lua_rawset(state, 2);
		return 1;
	}

	// Precompiled chunks can corrupt memory, therefore only source code is accepted.
	static int LoadText(lua_State* state)
	{
		if (lua_gettop(state) < 3)
			lua_settop(state, 3);

		lua_pushliteral(state, "t");
		lua_replace(state, 3);

		lua_pushvalue(state, lua_upvalueindex(1));
		lua_insert(state, 1);
		lua_call(state, lua_gettop(state) - 1, LUA_MULTRET);
		return lua_gettop(state);
	}

	// Metatables of engine objects contain destructors, only return a name which can be compared.
	static int GetMetatable(lua_State* state)
	{
		luaL_checkany(state, 1);

		if (!lua_isuserdata(state, 1))
		{
			if (!lua_getmetatable(state, 1))
			{
				lua_pushnil(state);
				return 1;
			}

			lua_pushliteral(state, "__metatable");
			if (lua_rawget(state, -2) == LUA_TNIL)
				lua_pop(state, 1);

			return 1;
		}

		if (!lua_getmetatable(state, 1))
		{
			lua_pushnil(state);
			return 1;
		}

		lua_pushliteral(state, "__name");
		if (lua_rawget(state, -2) != LUA_TSTRING)
			lua_pushliteral(state, "userdata");

		return 1;
	}

	// Engine and its Lua modules use debug.getmetatable() to read enums.
	static int GetEnumMetatable(lua_State* state)
	{
		if (lua_istable(state, 1) && lua_getmetatable(state, 1))
		{
			lua_pushliteral(state, "__type");
			lua_rawget(state, -2);

			bool isEnum = lua_type(state, -1) == LUA_TSTRING && strcmp(lua_tostring(state, -1), "readonly") == 0;
			lua_pop(state, 1);

			if (isEnum)
				return 1;

			lua_pop(state, 1);
		}

		return GetMetatable(state);
	}

	// Finalizers would run at any time, also in the middle of an engine function.
	static int SetMetatable(lua_State* state)
	{
		if (lua_istable(state, 2) && HasRawField(state, 2, "__gc"))
			return luaL_error(state, "metatables with a '__gc' field are not available in the sandbox");

		lua_pushvalue(state, lua_upvalueindex(1));
		lua_insert(state, 1);
		lua_call(state, lua_gettop(state) - 1, LUA_MULTRET);
		return lua_gettop(state);
	}

	static int CollectGarbage(lua_State* state)
	{
		static const char* const options[] = { "collect", "count", nullptr };

		if (luaL_checkoption(state, 1, "collect", options) == 0)
		{
			lua_pushinteger(state, lua_gc(state, LUA_GCCOLLECT, 0));
			return 1;
		}

		lua_pushnumber(state, (lua_Number)lua_gc(state, LUA_GCCOUNT, 0) + ((lua_Number)lua_gc(state, LUA_GCCOUNTB, 0) / 1024));
		return 1;
	}

	static void WrapGlobal(lua_State* state, const char* name, lua_CFunction function)
	{
		lua_getglobal(state, name);
		lua_pushcclosure(state, function, 1);
		lua_setglobal(state, name);
	}

	void OpenLibraries(lua_State* state)
	{
		static const luaL_Reg libraries[] =
		{
			{ "_G",				luaopen_base },
			{ LUA_COLIBNAME,	luaopen_coroutine },
			{ LUA_TABLIBNAME,	luaopen_table },
			{ LUA_STRLIBNAME,	luaopen_string },
			{ LUA_MATHLIBNAME,	luaopen_math }
		};

		for (const auto& library : libraries)
		{
			luaL_requiref(state, library.name, library.func, true);
			lua_pop(state, 1);
		}

		for (const char* name : { "dofile", "loadfile" })
		{
			lua_pushnil(state);
			lua_setglobal(state, name);
		}

		lua_getglobal(state, LUA_STRLIBNAME);
		lua_pushnil(state);
		lua_setfield(state, -2, "dump");
		lua_pop(state, 1);

		WrapGlobal(state, "load", LoadText);
		WrapGlobal(state, "setmetatable", SetMetatable);
		lua_register(state, "collectgarbage", CollectGarbage);
		lua_register(state, "getmetatable", GetMetatable);
		lua_register(state, "require", Require);

		// Only keep harmless functions of debug library. Original table isn't stored anywhere.
		lua_createtable(state, 0, 2);
		lua_pushcfunction(state, luaopen_debug);
		lua_call(state, 0, 1);
		lua_getfield(state, -1, "traceback");
		lua_setfield(state, -3, "traceback");
		lua_pop(state, 1);
		SetRawFunction(state, -1, "getmetatable", GetEnumMetatable);
		lua_setglobal(state, LUA_DBLIBNAME);

		ResetModules(state);
	}

	void ResetModules(lua_State* state)
	{
		lua_newtable(state);
		lua_rawsetp(state, LUA_REGISTRYINDEX, &MODULES_KEY);
	}

	// Internal fields of sol metatables contain destructors and raw function pointers.
	static bool IsInternalKey(lua_State* state, int index)
	{
		if (lua_type(state, index) != LUA_TSTRING)
			return false;

		const char* key = lua_tostring(state, index);
		if (strcmp(key, "__type") == 0)
			return false;

		return strncmp(key, "__", 2) == 0 || strcmp(key, SOL_CLASS_CHECK_KEY) == 0 || strcmp(key, SOL_CLASS_CAST_KEY) == 0;
	}

	static int IndexEngineType(lua_State* state)
	{
		lua_settop(state, 2);
		if (IsInternalKey(state, 2))
			return 0;

		// Types without fields use a table instead of a function.
		if (lua_istable(state, lua_upvalueindex(1)))
		{
			lua_pushvalue(state, 2);
			lua_rawget(state, lua_upvalueindex(1));
			return 1;
		}

		lua_pushvalue(state, lua_upvalueindex(1));
		lua_pushvalue(state, 1);
		lua_pushvalue(state, 2);
		lua_call(state, 2, 1);

		// Fields are returned as pointers into the parent object, therefore they must keep it alive.
		if (lua_type(state, 1) == LUA_TUSERDATA && lua_type(state, -1) == LUA_TUSERDATA)
		{
			lua_pushvalue(state, 1);
			lua_setuservalue(state, -2);
		}

		return 1;
	}

	static int NewIndexEngineType(lua_State* state)
	{
		return luaL_error(state, "engine types can't be modified in the sandbox");
	}

	// Expects metatable on top of the stack.
	static void WrapIndex(lua_State* state)
	{
		lua_pushliteral(state, "__index");
		lua_pushliteral(state, "__index");
		lua_rawget(state, -3);

		if (lua_tocfunction(state, -1) == IndexEngineType)
		{
			lua_pop(state, 2);
			return;
		}

		lua_pushcclosure(state, IndexEngineType, 1);
		lua_rawset(state, -3);
	}

	// Lock class table on top of the stack, i.e. a table with constructors and methods of an engine type.
	static bool LockClassTable(lua_State* state)
	{
		if (!lua_getmetatable(state, -1))
			return false;

		if (!HasRawField(state, -1, SOL_STORAGE_KEY))
		{
			lua_pop(state, 1);
			return false;
		}

		WrapIndex(state);
		SetRawFunction(state, -1, "__newindex", NewIndexEngineType);
		lua_pushliteral(state, "__metatable");
		lua_pushliteral(state, "engine type");
		lua_rawset(state, -3);
		lua_pop(state, 1);

		for (const char* key : { "__index", "__newindex" })
		{
			lua_pushstring(state, key);
			lua_pushnil(state);
			lua_rawset(state, -3);
		}

		return true;
	}

	static void LockClassTables(lua_State* state)
	{
		luaL_checkstack(state, 8, nullptr);

		lua_pushnil(state);
		while (lua_next(state, -2) != 0)
		{
			if (lua_istable(state, -1) && !LockClassTable(state) && !lua_rawequal(state, -1, -3))
			{
				// Tables with a metatable are enums and don't contain types.
				if (lua_getmetatable(state, -1))
					lua_pop(state, 1);
				else
					LockClassTables(state);
			}

			lua_pop(state, 1);
		}
	}

	void LockEngineTypes(lua_State* state)
	{
		// Collect metatables first because registry can't be changed while it's traversed.
		lua_newtable(state);
		int metatables = lua_gettop(state);
		int count = 0;

		lua_pushnil(state);
		while (lua_next(state, LUA_REGISTRYINDEX) != 0)
		{
			if (lua_istable(state, -1) && HasRawField(state, -1, SOL_CLASS_CHECK_KEY) && !HasRawField(state, -1, SOL_STORAGE_KEY))
				lua_rawseti(state, metatables, ++count);
			else
				lua_pop(state, 1);
		}

		for (int i = 1; i <= count; i++)
		{
			lua_rawgeti(state, metatables, i);
			WrapIndex(state);
			lua_pop(state, 1);
		}

		lua_pop(state, 1);

		lua_getglobal(state, "TEN");
		LockClassTables(state);
		lua_pop(state, 1);
	}
}
