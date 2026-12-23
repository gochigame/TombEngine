#pragma once

namespace TEN::Video
{
	struct MatroskaVideoFormat
	{
		int Width	  = 0; // Must be even.
		int Height	  = 0; // Must be even.
		int FrameRate = 0; // Nominal value, frames have their own timestamps.
	};

	struct MatroskaAudioFormat
	{
		int	 SampleRate	   = 0; // 0 = no audio track.
		int	 ChannelCount  = 0;
		int	 BitsPerSample = 0;
		bool IsFloat	   = false;
	};

	// Writes uncompressed I420 video (BT.709, limited range) and PCM audio to a Matroska file.
	class MatroskaWriter
	{
	private:
		std::ofstream _file				= {};
		std::uint64_t _segmentStart		= 0;
		std::uint64_t _durationPosition = 0;
		std::int64_t  _duration			= 0;

	public:
		bool Open(const std::filesystem::path& path, const MatroskaVideoFormat& video, const MatroskaAudioFormat& audio);
		bool WriteVideo(std::int64_t milliseconds, const std::vector<unsigned char>& data);
		bool WriteAudio(std::int64_t milliseconds, const std::vector<unsigned char>& data);
		bool Close();

	private:
		bool WriteBlock(int track, std::int64_t milliseconds, const std::vector<unsigned char>& data);
	};
}
