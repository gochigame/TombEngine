#pragma once

#include "Math/Math.h"
#include "Platform/ISubsystem.h"

using TEN::Platform::ISubsystem;
using TEN::Platform::MessageBoxIcon;
using TEN::Platform::CreatePlatformSubsystem;

using namespace TEN::Math;

extern std::string GameDirectory;
extern std::unique_ptr<ISubsystem> g_Platform;
extern bool ResetClock;

// File for the times and counts of each frame (-measure argument); empty if they are not measured.
extern std::string MeasureFile;

int main(int argc, char* argv[]);

Vector2i GetScreenResolution();
std::vector<Vector2i> GetAllSupportedScreenResolutions();
int GetCurrentScreenRefreshRate();
void PauseGameThread();
void ResumeGameThread();
void WaitIfGamePaused();
void ApplyPendingWindowResize();
void EngineClose();
