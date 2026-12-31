#include "framework.h"
#include "Renderer/Renderer.h"

#include <chrono>

#include "Game/camera.h"
#include "Game/control/control.h"
#include "Renderer/Graphics/VRAMTracker.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Specific/clock.h"
#include "Specific/configuration.h"
#include "Specific/EngineMain.h"

namespace TEN::Renderer
{
	void Renderer::ResetDebugVariables()
	{
		_timeUpdate = 0;
		_timeDraw = 0;
		_timeFrame = 0;
		_timeRoomsCollector = 0;
		_numDrawCalls = 0;

		_numRoomsDrawCalls = 0;
		_numSortedRoomsDrawCalls = 0;
		_numMoveablesDrawCalls = 0;
		_numSortedMoveablesDrawCalls = 0;
		_numStaticsDrawCalls = 0;
		_numInstancedStaticsDrawCalls = 0;
		_numSortedStaticsDrawCalls = 0;
		_numSpritesDrawCalls = 0;
		_numInstancedSpritesDrawCalls = 0;
		_numSortedSpritesDrawCalls = 0;
		
		_numLinesDrawCalls = 0;

		_numTriangles = 0;
		_numSortedTriangles = 0;

		_numShadowMapDrawCalls = 0;
		_numDebrisDrawCalls = 0;
		_numEffectsDrawCalls = 0;

		_numDotProducts = 0;
		_numCheckPortalCalls = 0;
		_numGetVisibleRoomsCalls = 0;

		_numConstantBufferUpdates = 0;
        _numConstantBufferBytes = 0;
        _numPerDrawUpdates = 0;

		_numRequestedMaterialsUpdates = 0;
		_numExecutedMaterialsUpdates = 0;

		_currentLineHeight;
	}

	// Writes a line of JSON for each frame, after a first one for the machine and settings.
	void Renderer::WriteMeasuredFrame(float presentTime)
	{
		constexpr auto MEGABYTE = 1024.0 * 1024.0;

		static auto file = std::ofstream(std::filesystem::path{ MeasureFile }, std::ios_base::trunc);
		static auto startTime = std::chrono::high_resolution_clock::now();
		static auto lastTime = startTime;
		static auto lines = std::deque<std::string>{}; // Frames whose time on the GPU is not known yet.

		auto time = std::chrono::high_resolution_clock::now();
		const auto& vram = Graphics::VRAMTracker::Get();

		// Asked once a second at most: it takes the driver's time.
		static auto memory = std::pair<unsigned long long, unsigned long long>{};
		static int memoryTick = -FPS;
		if (GlobalCounter >= memoryTick + FPS)
		{
			memory = _graphicsDevice->GetGpuMemoryUse();
			memoryTick = GlobalCounter;
		}

		if (lastTime == startTime)
		{
			auto name = vram.GetAdapterInfo().Name;
			name.erase(std::remove_if(name.begin(), name.end(), [](char letter) { return letter == '"' || letter == '\\' || (unsigned char)letter < ' '; }), name.end());

			file << fmt::format(
				"{{\"adapter\":\"{}\",\"width\":{},\"height\":{},\"windowed\":{},\"antialiasing\":{},\"ambientOcclusion\":{},\"shadows\":{},"
				"\"shadowMapSize\":{},\"highFramerate\":{}}}\n",
				name, _graphicsDevice->GetScreenWidth(), _graphicsDevice->GetScreenHeight(), g_Configuration.EnableWindowedMode,
				(int)g_Configuration.AntialiasingMode, g_Configuration.EnableAmbientOcclusion, (int)g_Configuration.ShadowType,
				g_Configuration.ShadowMapSize, g_Configuration.EnableHighFramerate);
		}

		lines.push_back(fmt::format(
			"\"tick\":{},\"time\":{:.3f},\"frame\":{:.3f},\"control\":{:.3f},\"mirrors\":{:.3f},\"rooms\":{:.3f},\"update\":{:.3f},\"draw\":{:.3f},\"present\":{:.3f},"
			"\"eye\":[{},{},{}],\"target\":[{},{},{}],\"room\":{},"
			"\"roomsDrawn\":{},\"draws\":{},\"roomDraws\":{},\"staticDraws\":{},\"instancedStaticDraws\":{},\"moveableDraws\":{},\"spriteDraws\":{},"
			"\"sortedDraws\":{},\"shadowDraws\":{},\"triangles\":{},\"sortedFaces\":{},\"bufferUpdates\":{},\"vramMB\":{:.1f},\"cardMemoryMB\":{:.1f},\"cardBudgetMB\":{:.1f},\"savings\":{},\"focus\":{}",
			GlobalCounter, std::chrono::duration<float, std::milli>(time - startTime).count(), std::chrono::duration<float, std::milli>(time - lastTime).count(),
			ControlPhaseTimeSum, _measuredMirrorsTime, _measuredRoomsTime, _measuredUpdateTime, _measuredDrawTime, presentTime,
			Camera.pos.x, Camera.pos.y, Camera.pos.z, Camera.target.x, Camera.target.y, Camera.target.z, Camera.pos.RoomNumber,
			_measuredRooms, _numDrawCalls, _numRoomsDrawCalls, _numStaticsDrawCalls, _numInstancedStaticsDrawCalls, _numMoveablesDrawCalls,
			_numSpritesDrawCalls + _numInstancedSpritesDrawCalls,
			_numSortedRoomsDrawCalls + _numSortedMoveablesDrawCalls + _numSortedStaticsDrawCalls + _numSortedSpritesDrawCalls,
			_numShadowMapDrawCalls, _numTriangles, _measuredSortedFaces, _numConstantBufferUpdates, vram.GetTotal() / MEGABYTE,
			memory.first / MEGABYTE, memory.second / MEGABYTE,
			g_GameFlow->GetSettings()->Graphics.Savings, (SDL_GetWindowFlags(g_Platform->GetSDL3Window()) & SDL_WINDOW_INPUT_FOCUS) != 0));

		while (!lines.empty())
		{
			auto parts = _graphicsDevice->ReadGpuTimer();
			if (!parts.has_value())
				break;

			// Milliseconds and runs of pixel shaders of each part.
			auto times = std::string{};
			auto pixels = std::string{};
			float gpuTime = parts->empty() ? -1.0f : 0.0f;
			for (const auto& part : *parts)
			{
				gpuTime += part.Time;
				times += fmt::format("{}\"{}\":{:.3f}", times.empty() ? "" : ",", part.Name, part.Time);
				if (part.ShadedPixels >= 0)
					pixels += fmt::format("{}\"{}\":{}", pixels.empty() ? "" : ",", part.Name, part.ShadedPixels);
			}

			file << fmt::format("{{{},\"gpu\":{:.3f},\"parts\":{{{}}},\"pixels\":{{{}}}}}\n", lines.front(), gpuTime, times, pixels);
			lines.pop_front();
		}

		ControlPhaseTimeSum = 0.0f;
		lastTime = std::chrono::high_resolution_clock::now();
	}

	void Renderer::PrintDebugMessage(const char* msg, va_list args)
	{
		constexpr auto LINE_X_POS	= DISPLAY_SPACE_RES.x / 100;
		constexpr auto LINE_SPACING = DISPLAY_SPACE_RES.y / 30;
		constexpr auto COLOR		= Color(1.0f, 1.0f, 1.0f);
		constexpr auto SCALE		= 0.8f;

		char buffer[255];
		vsnprintf(buffer, sizeof(buffer), msg, args);
		AddString(buffer, Vector2(LINE_X_POS, _currentLineHeight), COLOR, SCALE, (int)PrintStringFlags::Outline);

		_currentLineHeight += LINE_SPACING;
	}

	void Renderer::PrintDebugMessage(const char* msg, ...)
	{
		if (_isLocked)
			return;

		va_list args;
		va_start(args, msg);
		PrintDebugMessage(msg, args);
		va_end(args);
	}
}
