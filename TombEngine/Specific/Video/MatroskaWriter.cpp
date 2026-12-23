#include "framework.h"
#include "Specific/Video/MatroskaWriter.h"

namespace TEN::Video
{
	constexpr auto VIDEO_TRACK = 1;
	constexpr auto AUDIO_TRACK = 2;

	// Appends a big-endian integer.
	static void AppendBytes(std::string& out, std::uint64_t value, int byteCount)
	{
		for (int i = byteCount - 1; i >= 0; i--)
			out += (char)((value >> (i * 8)) & 0xFF);
	}

	static void AppendID(std::string& out, unsigned int id)
	{
		AppendBytes(out, id, (id > 0xFFFFFF) ? 4 : ((id > 0xFFFF) ? 3 : ((id > 0xFF) ? 2 : 1)));
	}

	// Sizes always use 8 bytes, so that they can be replaced later.
	static void AppendSize(std::string& out, std::uint64_t size)
	{
		AppendBytes(out, size | (1ull << 56), 8);
	}

	static std::string Element(unsigned int id, const std::string& content)
	{
		auto out = std::string();
		AppendID(out, id);
		AppendSize(out, content.size());
		return out + content;
	}

	static std::string UIntElement(unsigned int id, std::uint64_t value)
	{
		auto content = std::string();
		AppendBytes(content, value, 8);
		return Element(id, content);
	}

	static std::string DoubleBytes(double value)
	{
		std::uint64_t bits = 0;
		memcpy(&bits, &value, sizeof(bits));

		auto out = std::string();
		AppendBytes(out, bits, 8);
		return out;
	}

	bool MatroskaWriter::Open(const std::filesystem::path& path, const MatroskaVideoFormat& video, const MatroskaAudioFormat& audio)
	{
		_duration = 0;
		_file.open(path, std::ios::binary | std::ios::trunc);
		if (!_file)
			return false;

		auto header = Element(0x1A45DFA3, // EBML
			UIntElement(0x4286, 1) +			// EBMLVersion
			UIntElement(0x42F7, 1) +			// EBMLReadVersion
			UIntElement(0x42F2, 4) +			// EBMLMaxIDLength
			UIntElement(0x42F3, 8) +			// EBMLMaxSizeLength
			Element(0x4282, "matroska") +		// DocType
			UIntElement(0x4287, 4) +			// DocTypeVersion
			UIntElement(0x4285, 2));			// DocTypeReadVersion

		// Segment. Size is unknown until file is closed, players accept that.
		AppendID(header, 0x18538067);
		AppendBytes(header, 0x01FFFFFFFFFFFFFF, 8);
		_segmentStart = header.size();

		// Info. Duration comes last, it's replaced when file is closed.
		header += Element(0x1549A966,
			UIntElement(0x2AD7B1, 1000000) +	// TimestampScale: 1 ms
			Element(0x4D80, "TombEngine") +		// MuxingApp
			Element(0x5741, "TombEngine") +		// WritingApp
			Element(0x4489, DoubleBytes(0.0)));	// Duration
		_durationPosition = header.size() - sizeof(double);

		auto tracks = Element(0xAE,
			UIntElement(0xD7, VIDEO_TRACK) +		// TrackNumber
			UIntElement(0x73C5, VIDEO_TRACK) +		// TrackUID
			UIntElement(0x83, 1) +					// TrackType: video
			UIntElement(0x9C, 0) +					// FlagLacing
			UIntElement(0x23E383, 1000000000ull / video.FrameRate) + // DefaultDuration
			Element(0x86, "V_UNCOMPRESSED") +		// CodecID
			Element(0xE0,
				UIntElement(0xB0, video.Width) +
				UIntElement(0xBA, video.Height) +
				UIntElement(0x9A, 2) +				// FlagInterlaced: progressive
				Element(0x2EB524, "I420") +			// ColourSpace
				Element(0x55B0,
					UIntElement(0x55B1, 1) +		// MatrixCoefficients: BT.709
					UIntElement(0x55B7, 2) +		// ChromaSitingHorz: half
					UIntElement(0x55B8, 2) +		// ChromaSitingVert: half
					UIntElement(0x55B9, 1) +		// Range: limited
					UIntElement(0x55BA, 1) +		// TransferCharacteristics: BT.709
					UIntElement(0x55BB, 1))));		// Primaries: BT.709

		if (audio.SampleRate > 0)
		{
			tracks += Element(0xAE,
				UIntElement(0xD7, AUDIO_TRACK) +
				UIntElement(0x73C5, AUDIO_TRACK) +
				UIntElement(0x83, 2) +				// TrackType: audio
				UIntElement(0x9C, 0) +
				Element(0x86, audio.IsFloat ? "A_PCM/FLOAT/IEEE" : "A_PCM/INT/LIT") +
				Element(0xE1,
					Element(0xB5, DoubleBytes(audio.SampleRate)) +
					UIntElement(0x9F, audio.ChannelCount) +
					UIntElement(0x6264, audio.BitsPerSample)));
		}

		header += Element(0x1654AE6B, tracks);

		_file.write(header.data(), header.size());
		return _file.good();
	}

	bool MatroskaWriter::WriteVideo(std::int64_t milliseconds, const std::vector<unsigned char>& data)
	{
		return WriteBlock(VIDEO_TRACK, milliseconds, data);
	}

	bool MatroskaWriter::WriteAudio(std::int64_t milliseconds, const std::vector<unsigned char>& data)
	{
		return WriteBlock(AUDIO_TRACK, milliseconds, data);
	}

	// Every block gets its own cluster. It costs few bytes compared to uncompressed data, and block timestamps,
	// which are relative to the cluster and have only 16 bits, are always 0.
	bool MatroskaWriter::WriteBlock(int track, std::int64_t milliseconds, const std::vector<unsigned char>& data)
	{
		constexpr auto BLOCK_HEADER_SIZE = 4;

		auto content = UIntElement(0xE7, milliseconds); // Timestamp
		AppendID(content, 0xA3);						// SimpleBlock
		AppendSize(content, data.size() + BLOCK_HEADER_SIZE);
		content += (char)(0x80 | track);
		AppendBytes(content, 0, 2);
		content += (char)0x80; // Keyframe

		auto header = std::string();
		AppendID(header, 0x1F43B675); // Cluster
		AppendSize(header, content.size() + data.size());
		header += content;

		_file.write(header.data(), header.size());
		_file.write((const char*)data.data(), data.size());

		_duration = std::max(_duration, milliseconds);
		return _file.good();
	}

	bool MatroskaWriter::Close()
	{
		_file.clear();
		_file.seekp(0, std::ios::end);
		auto segmentSize = (std::uint64_t)_file.tellp() - _segmentStart;

		auto size = std::string();
		AppendSize(size, segmentSize);
		_file.seekp(_segmentStart - size.size());
		_file.write(size.data(), size.size());

		auto duration = DoubleBytes((double)_duration);
		_file.seekp(_durationPosition);
		_file.write(duration.data(), duration.size());

		_file.close();
		return !_file.fail();
	}
}
