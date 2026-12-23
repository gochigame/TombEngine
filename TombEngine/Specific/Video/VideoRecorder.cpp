#include "framework.h"
#include "Specific/Video/VideoRecorder.h"

#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Sound/sound.h"
#include "Specific/trutils.h"

namespace TEN::Video
{
	constexpr auto RECORDING_DIRECTORY = "Recordings";
	constexpr auto MAX_QUEUED_BYTES	   = (size_t)256 * 1024 * 1024;
	constexpr auto MIN_FREE_DISK_SPACE = (std::uintmax_t)1024 * 1024 * 1024;
	constexpr auto DISK_CHECK_INTERVAL = 100; // Packets.

	VideoRecorder g_VideoRecorder;

	VideoRecorder::~VideoRecorder()
	{
		// Normally done by DeInitialize() while BASS is still available.
		_soundStream = 0;
		_isRecording = false;

		if (_thread.joinable())
		{
			{
				auto lock = std::lock_guard(_mutex);
				_isFinishing = true;
			}

			_condition.notify_one();
			_thread.join();
		}
	}

	bool VideoRecorder::ParseSettings(const std::string& text)
	{
		static const auto pattern = std::regex("(\\d{2,4})[xX](\\d{2,4})(?:@(\\d{1,3}))?");

		auto match = std::smatch{};
		if (!std::regex_match(text, match, pattern))
			return false;

		auto size = Vector2i(std::stoi(match[1]), std::stoi(match[2]));
		int frameRate = match[3].matched ? std::stoi(match[3]) : _frameRate;
		if (size.x < 64 || size.y < 64 || frameRate < 1)
			return false;

		_maxSize = size;
		_frameRate = frameRate;
		return true;
	}

	void VideoRecorder::Toggle(const Vector2i& screenSize)
	{
		if (_isRecording)
		{
			Stop();
		}
		else
		{
			Start(screenSize);
		}
	}

	void VideoRecorder::Start(const Vector2i& screenSize)
	{
		if (_isRecording || screenSize.x <= 0 || screenSize.y <= 0)
			return;

		// Wait for previous recording.
		if (_thread.joinable())
			_thread.join();

		// Fit into maximum size, never enlarge. I420 needs even dimensions.
		float scale = std::min({ 1.0f, (float)_maxSize.x / screenSize.x, (float)_maxSize.y / screenSize.y });
		_screenSize = screenSize;
		_frameSize = Vector2i(
			std::max(2, (int)std::round(screenSize.x * scale / 2) * 2),
			std::max(2, (int)std::round(screenSize.y * scale / 2) * 2));

		char name[64];
		auto rawTime = std::time(nullptr);
		strftime(name, sizeof(name), "TEN-%Y-%m-%d_%H-%M-%S.mkv", localtime(&rawTime));

		auto directory = std::filesystem::path(TEN::Utils::ToWString(g_GameFlow->GetGameDir() + RECORDING_DIRECTORY));
		auto error = std::error_code{};
		std::filesystem::create_directories(directory, error);
		_path = directory / name;
		_fileName = name;

		_packets.clear();
		_freeFrames.clear();
		_queuedBytes = 0;
		_isFinishing = false;
		_error.clear();
		_nextFrameTime = 0.0;
		_droppedFrames = 0;
		_soundStartTime = -1.0;
		_soundSampleCount = 0;

		// Create sound stream first, because file header needs its format.
		StartSound();

		if (!_writer.Open(_path, MatroskaVideoFormat{ _frameSize.x, _frameSize.y, _frameRate }, _audioFormat))
		{
			TENLog("Failed to create video recording '" + _fileName + "'.", LogLevel::Error);
			if (_soundStream != 0)
				BASS_StreamFree(_soundStream);
			_soundStream = 0;
			return;
		}

		_startTime = std::chrono::steady_clock::now();
		_isRecording = true;
		_thread = std::thread(&VideoRecorder::WritePackets, this);

		if (_soundStream != 0)
			BASS_ChannelSetDSP(_soundStream, OnSound, this, 0);

		TENLog(fmt::format("Recording video '{}', {}x{}, up to {} FPS{}.", _fileName, _frameSize.x, _frameSize.y, _frameRate,
			(_soundStream != 0) ? "" : ", without sound"), LogLevel::Info);
	}

	void VideoRecorder::Stop()
	{
		if (!_isRecording)
			return;

		_isRecording = false;

		// OnSound() isn't called anymore after this.
		if (_soundStream != 0)
			BASS_StreamFree(_soundStream);
		_soundStream = 0;

		auto error = std::string();
		{
			auto lock = std::lock_guard(_mutex);
			_isFinishing = true;
			error = _error;
		}
		_condition.notify_one();

		if (!error.empty())
			TENLog("Video recording failed: " + error, LogLevel::Error);

		TENLog(fmt::format("Stopped video recording '{}'. Dropped frames: {}.", _fileName, _droppedFrames), LogLevel::Info);
	}

	void VideoRecorder::DeInitialize()
	{
		Stop();

		if (_thread.joinable())
			_thread.join();
	}

	std::optional<double> VideoRecorder::BeginFrame(const Vector2i& screenSize)
	{
		if (!_isRecording)
			return std::nullopt;

		bool hasFailed = false;
		{
			auto lock = std::lock_guard(_mutex);
			hasFailed = !_error.empty();
		}

		// Frame size is fixed in the file.
		if (hasFailed || screenSize != _screenSize)
		{
			Stop();
			return std::nullopt;
		}

		// Allow slightly early frames. Otherwise, frames are skipped if game runs at the same rate as the recording.
		double interval = 1.0 / _frameRate;
		double time = GetTime();
		if (time < _nextFrameTime - (interval / 4))
			return std::nullopt;

		_nextFrameTime = ((time > _nextFrameTime + interval) ? time : _nextFrameTime) + interval;
		return time;
	}

	std::vector<unsigned char> VideoRecorder::GetFrameBuffer()
	{
		auto buffer = std::vector<unsigned char>{};
		{
			auto lock = std::lock_guard(_mutex);
			if (!_freeFrames.empty())
			{
				buffer = std::move(_freeFrames.back());
				_freeFrames.pop_back();
			}
		}

		buffer.resize((size_t)_frameSize.x * _frameSize.y * 3 / 2);
		return buffer;
	}

	void VideoRecorder::AddFrame(std::vector<unsigned char>&& data, double time)
	{
		{
			auto lock = std::lock_guard(_mutex);

			if (_queuedBytes + data.size() > MAX_QUEUED_BYTES)
			{
				_droppedFrames++;
				_freeFrames.push_back(std::move(data));
				return;
			}

			_queuedBytes += data.size();
			_packets.push_back(Packet{ true, std::llround(time * 1000), std::move(data) });
		}

		_condition.notify_one();
	}

	double VideoRecorder::GetTime() const
	{
		return std::chrono::duration<double>(std::chrono::steady_clock::now() - _startTime).count();
	}

	void VideoRecorder::StartSound()
	{
		_audioFormat = {};

		// Final mix of the device: 3D sounds, music and videos.
		_soundStream = BASS_StreamCreate(SOUND_SAMPLE_RATE, SOUND_CHANNEL_COUNT, BASS_SAMPLE_FLOAT, STREAMPROC_DEVICE, nullptr);

		auto info = BASS_CHANNELINFO{};
		if (_soundStream == 0 || !BASS_ChannelGetInfo(_soundStream, &info))
		{
			TENLog(fmt::format("Can't record sound, BASS error {}.", BASS_ErrorGetCode()), LogLevel::Warning);
			if (_soundStream != 0)
				BASS_StreamFree(_soundStream);
			_soundStream = 0;
			return;
		}

		// Device format may differ from the requested one.
		_audioFormat.SampleRate = info.freq;
		_audioFormat.ChannelCount = info.chans;
		_audioFormat.IsFloat = (info.flags & BASS_SAMPLE_FLOAT) != 0;
		_audioFormat.BitsPerSample = _audioFormat.IsFloat ? 32 : 16;
	}

	void CALLBACK VideoRecorder::OnSound(HDSP handle, DWORD channel, void* buffer, DWORD length, void* user)
	{
		((VideoRecorder*)user)->AddSound(buffer, length);
	}

	void VideoRecorder::AddSound(const void* data, int byteCount)
	{
		// Sound time is counted in samples, because callback comes at irregular times.
		if (_soundStartTime < 0.0)
			_soundStartTime = GetTime();

		double time = _soundStartTime + ((double)_soundSampleCount / _audioFormat.SampleRate);
		_soundSampleCount += byteCount / (_audioFormat.ChannelCount * _audioFormat.BitsPerSample / 8);

		auto* bytes = (const unsigned char*)data;
		{
			auto lock = std::lock_guard(_mutex);
			_packets.push_back(Packet{ false, std::llround(time * 1000), std::vector<unsigned char>(bytes, bytes + byteCount) });
		}

		_condition.notify_one();
	}

	void VideoRecorder::WritePackets()
	{
		int packetCount = 0;

		auto lock = std::unique_lock(_mutex);
		while (true)
		{
			_condition.wait(lock, [this] { return !_packets.empty() || _isFinishing; });
			if (_packets.empty())
				break;

			auto packet = std::move(_packets.front());
			_packets.pop_front();
			bool hasFailed = !_error.empty();
			lock.unlock();

			auto error = std::string();
			if (!hasFailed)
			{
				if ((packetCount++ % DISK_CHECK_INTERVAL) == 0)
				{
					auto code = std::error_code{};
					auto space = std::filesystem::space(_path.parent_path(), code);
					if (!code && space.available < MIN_FREE_DISK_SPACE)
						error = "less than 1 GB of disk space left.";
				}

				if (error.empty())
				{
					bool isWritten = packet.IsVideo ?
						_writer.WriteVideo(packet.Milliseconds, packet.Data) :
						_writer.WriteAudio(packet.Milliseconds, packet.Data);

					if (!isWritten)
						error = "can't write to file.";
				}
			}

			lock.lock();
			if (!error.empty())
				_error = error;

			if (packet.IsVideo)
			{
				_queuedBytes -= packet.Data.size();
				_freeFrames.push_back(std::move(packet.Data));
			}
		}
		lock.unlock();

		_writer.Close();
	}
}
