#pragma once

// ================
// PLATFORM DEFINES
// ================

#if defined(_WIN64) || defined(__x86_64__) || defined(__aarch64__) || defined(__ppc64__)
	#define PLATFORM_64BIT 1
#else
	#define PLATFORM_64BIT 0
#endif

// ================
// CONTAINER CHECKS
// ================

// Let MSVC standard library check container indices. Handler only stops the game if script sandbox is enabled, otherwise
// invalid access is ignored as before. Debug builds always check them.
#if defined(_MSC_VER) && !defined(_DEBUG)
	namespace TEN::Scripting::Sandbox { void OnContainerViolation(const char* message); }

	#define _MSVC_STL_HARDENING 1
	#define _MSVC_STL_DOOM_FUNCTION(message) ::TEN::Scripting::Sandbox::OnContainerViolation(message)
#endif

// =========
// LIBRARIES
// =========

// Standard
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <climits>
#include <cstdint>
#include <ctime>
#include <chrono>
#include <deque>
#include <execution>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <locale>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <regex>
#include <set>
#include <sstream>
#include <stack>
#include <stdexcept>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <tuple>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// BASS
#include <bass.h>
#include <bass_fx.h>

// Discord
#include <discord_rpc.h>

// DXTK
#include <SimpleMath.h>

using namespace DirectX;
using namespace DirectX::SimpleMath;

// SDL3
#include <SDL3/SDL.h>

// sol
#include <sol.hpp>
#include "Scripting/Internal/ScriptContainers.h"

// srtparser.h
#include <srtparser.h>

// spdlog
#include <spdlog.h>
#include <spdlog/fmt/fmt.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

// VLC
#include <vlc/vlc.h>

// =========
// RESOURCES
// =========

#include "Types.h"
#include "Game/debug/debug.h"

using namespace TEN::Debug;
