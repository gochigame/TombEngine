#pragma once

#include <condition_variable>
#include <mutex>
#include <thread>

#include "Math/Math.h"
#include "Specific/Video/MatroskaWriter.h"

using namespace TEN::Math;

namespace TEN::Video
{
	// Records rendered frames and sound to an uncompressed video in the Recordings directory. Renderer scales and
	// converts frames on the GPU (Renderer::CaptureVideoFrame), a thread writes them. If disk is too slow, frames are
	// dropped, and remaining ones keep their correct time.
	class VideoRecorder
	{
	private:
		struct Packet
		{
			bool					   IsVideo		= false;
			std::int64_t			   Milliseconds = 0;
			std::vector<unsigned char> Data			= {};
		};

		// Settings

		Vector2i _maxSize	= Vector2i(1280, 720);
		int		 _frameRate = 30;

		// Current recording, game thread only

		bool								  _isRecording	 = false;
		Vector2i							  _screenSize	 = Vector2i::Zero;
		Vector2i							  _frameSize	 = Vector2i::Zero;
		std::string							  _fileName		 = {};
		double								  _nextFrameTime = 0.0;
		int									  _droppedFrames = 0;
		HSTREAM								  _soundStream	 = 0;
		std::chrono::steady_clock::time_point _startTime	 = {};

		// Sound, BASS thread only during recording

		MatroskaAudioFormat _audioFormat	  = {};
		double				_soundStartTime	  = -1.0;
		std::int64_t		_soundSampleCount = 0;

		// Shared with writer thread, guarded by mutex

		std::mutex								_mutex		 = {};
		std::condition_variable					_condition	 = {};
		std::deque<Packet>						_packets	 = {};
		std::vector<std::vector<unsigned char>> _freeFrames	 = {};
		size_t									_queuedBytes = 0;
		bool									_isFinishing = false;
		std::string								_error		 = {};

		std::filesystem::path _path	  = {};
		MatroskaWriter		  _writer = {};
		std::thread			  _thread = {};

	public:
		VideoRecorder() = default;
		~VideoRecorder();

		// Reads settings from "WIDTHxHEIGHT" or "WIDTHxHEIGHT@FPS". Size is a maximum, aspect ratio is kept.
		bool ParseSettings(const std::string& text);

		void Toggle(const Vector2i& screenSize);
		void Start(const Vector2i& screenSize);
		void Stop();		 // Returns immediately, remaining frames are written in the background.
		void DeInitialize(); // Stops and waits until everything is written.

		bool			IsRecording() const { return _isRecording; }
		const Vector2i& GetFrameSize() const { return _frameSize; }

		// Returns time of current frame in seconds if it should be recorded.
		std::optional<double> BeginFrame(const Vector2i& screenSize);

		std::vector<unsigned char> GetFrameBuffer();
		void					   AddFrame(std::vector<unsigned char>&& data, double time);

	private:
		double GetTime() const;
		void   StartSound();
		void   AddSound(const void* data, int byteCount);
		void   WritePackets();

		static void CALLBACK OnSound(HDSP handle, DWORD channel, void* buffer, DWORD length, void* user);
	};

	extern VideoRecorder g_VideoRecorder;
}
