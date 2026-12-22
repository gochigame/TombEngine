#pragma once

#include <string>

struct lua_State;

// Optional sandbox for the scripts of a level package. It's enforced if the file "Scripts/Sandbox.txt" exists in the
// game directory or if the engine is started with the "-sandbox" argument.

namespace TEN::Scripting::Sandbox
{
	constexpr auto MARKER_FILENAME = "Scripts/Sandbox.txt";

	void Initialize(const std::string& gameDir, bool force);
	bool IsEnabled();

	// Check if file may be accessed by a script-provided path. Always true if sandbox is disabled.
	bool IsPathAllowed(const std::string& path);

	// Set up a new Lua state with a safe subset of standard libraries.
	void OpenLibraries(lua_State* state);

	// Protect metatables and class tables of all registered engine types. Must be called before any script is executed.
	void LockEngineTypes(lua_State* state);

	// Forget all modules loaded with require().
	void ResetModules(lua_State* state);

	// Called by standard library containers on out-of-bounds access (see framework.h).
	void OnContainerViolation(const char* message);
}
