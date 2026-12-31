#include <jettison/audio/AudioSystem.h>
#include <jettison/core/Bytes.h>
#include <jettison/core/File.h>
#include <jettison/test/Scratch.h>
#include <jettison/time/MusicClock.h>
#include <jettison/vfs/FileSystem.h>
#include <jettison/vfs/Pack.h>

#include <doctest/doctest.h>
#include <miniaudio.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <utility>
#include <vector>

// Ogg Vorbis, as the WAV it was made of is played: effects/docked.wav and docked.ogg are one sound,
// 1.1 s of it, the second as libvorbis has it, and docked-5.1.ogg is that in each of six channels, at
// half its level (scripts/make-sample-sounds.py).
using namespace Jettison;
using Audio::AudioSystem;
using Audio::Bus;

namespace
{
constexpr std::size_t kFrames = 52800;
constexpr const char *kWav = "effects/docked.wav";
constexpr const char *kOgg = "effects/docked.ogg";

const std::filesystem::path kSounds = std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "audio";


// How far one is from the other, as a share of how loud the first is.
float Apart(std::span<const float> first, std::span<const float> second)
{
	REQUIRE(first.size() == second.size());
	double apart = 0.0;
	double loud = 0.0;
	for (std::size_t at = 0; at < first.size(); ++at)
	{
		apart += std::pow(static_cast<double>(first[at]) - second[at], 2.0);
		loud += std::pow(static_cast<double>(first[at]), 2.0);
	}
	REQUIRE(loud > 0.0);
	return static_cast<float>(std::sqrt(apart / loud));
}


// A whole file in memory, as a game that decodes by the engine's miniaudio has it, Oddkind for one: its
// samples and how many channels it has.
std::pair<std::vector<float>, ma_uint32> Decode(const std::string &bytes)
{
	ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);
	ma_uint64 frames = 0;
	void *pDecoded = nullptr;
	REQUIRE(ma_decode_memory(bytes.data(), bytes.size(), &config, &frames, &pDecoded) == MA_SUCCESS);
	const auto *const pSamples = static_cast<const float *>(pDecoded);
	std::vector<float> samples{pSamples, pSamples + frames * config.channels};
	ma_free(pDecoded, nullptr);
	return {std::move(samples), config.channels};
}


// Three seconds of the mix, and how many blocks of a millisecond of it the sound played for.
struct Heard
{
	std::vector<float> samples;
	int blocks{0};
};


template <typename Start> Heard Hear(const Vfs::FileSystem &files, Start &&start)
{
	AudioSystem audio{files, {.output = Audio::Output::None}};
	const Audio::SourceHandle sound = start(audio);
	REQUIRE(sound != Audio::SourceHandle{});
	Heard heard;
	std::vector<float> block(std::size_t{2} * 48);
	for (int count = 0; count < 3000; ++count)
	{
		REQUIRE(audio.Mix(block) == block.size() / 2);
		audio.Update();
		heard.samples.insert(heard.samples.end(), block.begin(), block.end());
		heard.blocks += audio.IsPlaying(sound) ? 1 : 0;
	}
	CHECK(audio.Problems() == 0);
	return heard;
}
} // namespace


TEST_CASE("Ogg: a file is heard as the WAV of the same sound is, and ends as it does")
{
	Test::Scratch scratch{"ogg-tests"};
	Vfs::WritePack(kSounds, scratch.Path("sounds.pack"));
	Vfs::FileSystem loose;
	loose.AddMount({"sounds", kSounds, false});
	Vfs::FileSystem packed;
	packed.AddMount({"sounds", scratch.Path("sounds.pack"), false});

	for (const Vfs::FileSystem *pFiles : {&loose, &packed})
		for (const bool loop : {false, true})
		{
			CAPTURE(loop);
			const auto source = [&](const char *path)
			{
				return Hear(
				    *pFiles, [&](AudioSystem &audio) { return audio.PlayFlat(path, Bus::Ui, loop); });
			};
			const auto music = [&](const char *path)
			{ return Hear(*pFiles, [&](AudioSystem &audio) { return audio.PlayMusic(path, loop); }); };
			const auto alike = [](const Heard &wav, const Heard &ogg)
			{
				CHECK(ogg.blocks == wav.blocks);
				CHECK(Apart(wav.samples, ogg.samples) < 0.15f);
			};
			alike(source(kWav), source(kOgg));
			alike(music(kWav), music(kOgg));
		}
}


TEST_CASE("Ogg: a piece by a clock is slowed and quickened as its WAV is")
{
	Vfs::FileSystem files;
	files.AddMount({"sounds", kSounds, false});
	for (const double tempo : {90.0, 120.0, 150.0})
	{
		CAPTURE(tempo);
		const auto at = [](double seconds)
		{
			return Time::MusicClock::Clock::time_point{
			    std::chrono::round<Time::MusicClock::Clock::duration>(
			        std::chrono::duration<double>{seconds})};
		};
		Time::MusicClock clock;
		clock.Set(at(0.0), 0.0, tempo);
		const auto heard = [&](const char *path)
		{
			AudioSystem audio{
			    files,
			    {.output = Audio::Output::None, .pieces = {{path, {.sound = path, .tempo = 120.0}}}}};
			REQUIRE(audio.PlayMusic(path) != Audio::SourceHandle{});
			std::vector<float> samples;
			std::vector<float> frame(std::size_t{2} * 800);
			for (int count = 0; count < 240; ++count)
			{
				audio.SetMusicClock(&clock);
				audio.Mix(frame);
				audio.Update();
				samples.insert(samples.end(), frame.begin(), frame.end());
			}
			CHECK(audio.Problems() == 0);
			return samples;
		};
		CHECK(Apart(heard(kWav), heard(kOgg)) < 0.15f);
	}
}


TEST_CASE("Ogg: miniaudio knows a file's length, and has the same samples from wherever it is sought")
{
	const auto [whole, channels] = Decode(Core::ReadTextFile(kSounds / kOgg));
	CHECK(channels == 1);
	CHECK(whole.size() == kFrames);

	ma_decoder decoder;
	ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);
	REQUIRE(ma_decoder_init_file((kSounds / kOgg).c_str(), &config, &decoder) == MA_SUCCESS);
	ma_uint64 length = 0;
	CHECK(ma_decoder_get_length_in_pcm_frames(&decoder, &length) == MA_SUCCESS);
	CHECK(length == kFrames);
	std::vector<float> part(1000);
	for (const std::size_t from :
	     std::to_array<std::size_t>({30000, 100, 0, 51800, 25001, 25000, 1, 47999}))
	{
		CAPTURE(from);
		ma_uint64 read = 0;
		REQUIRE(ma_decoder_seek_to_pcm_frame(&decoder, from) == MA_SUCCESS);
		REQUIRE(ma_decoder_read_pcm_frames(&decoder, part.data(), part.size(), &read) == MA_SUCCESS);
		REQUIRE(read == part.size());
		CHECK(std::equal(part.begin(), part.end(), whole.begin() + static_cast<std::ptrdiff_t>(from)));
	}
	ma_uint64 read = 0;
	CHECK(ma_decoder_seek_to_pcm_frame(&decoder, kFrames - 10) == MA_SUCCESS);
	ma_decoder_read_pcm_frames(&decoder, part.data(), part.size(), &read);
	CHECK(read == 10);
	ma_decoder_uninit(&decoder);
}


TEST_CASE("Ogg: a file cut short has the length of its whole pages, and plays that at the least")
{
	const std::string whole = Core::ReadTextFile(kSounds / kOgg);
	const auto length = [](const std::string &bytes)
	{
		ma_decoder decoder;
		ma_uint64 frames = 0;
		if (ma_decoder_init_memory(bytes.data(), bytes.size(), nullptr, &decoder) != MA_SUCCESS)
			return frames;
		ma_decoder_get_length_in_pcm_frames(&decoder, &frames);
		std::vector<float> all(static_cast<std::size_t>(frames) + 4096);
		ma_uint64 read = 0;
		ma_decoder_read_pcm_frames(&decoder, all.data(), all.size(), &read);
		CHECK(read >= frames);
		ma_decoder_uninit(&decoder);
		return frames;
	};
	CHECK(length(whole) == kFrames);

	// The packets that are whole of the page it is cut in are played too.
	ma_uint64 last = 0;
	for (std::size_t bytes = 0; bytes < whole.size(); bytes += 500)
	{
		const ma_uint64 frames = length(whole.substr(0, bytes));
		CHECK(frames >= last);
		CHECK(frames < kFrames);
		last = frames;
	}
}


TEST_CASE("Ogg: a 5.1 file is its sound in each channel in front")
{
	const std::vector<float> wav = Decode(Core::ReadTextFile(kSounds / kWav)).first;
	const auto [samples, channels] = Decode(Core::ReadTextFile(kSounds / "effects/docked-5.1.ogg"));
	REQUIRE(channels == 6);
	REQUIRE(samples.size() == wav.size() * channels);
	int alike = 0;
	for (std::size_t channel = 0; channel < channels; ++channel)
	{
		std::vector<float> one(wav.size());
		for (std::size_t frame = 0; frame < one.size(); ++frame)
			one[frame] = samples[frame * channels + channel] * 2.0f;
		alike += Apart(wav, one) < 0.25f ? 1 : 0;
	}

	// miniaudio places the two behind anew, and the last has only low sounds.
	CHECK(alike == 3);
}


// As a comment longer than a page is, a cover's picture: a page on which no packet ends has no
// position.
TEST_CASE("Ogg: a file with a page on which no packet ends is the same sound")
{
	using namespace std::string_literals;
	constexpr std::size_t kHeader = 27;
	constexpr std::size_t kSegmentsAt = 26;
	constexpr std::size_t kSecondPage = 58;
	const std::string whole = Core::ReadTextFile(kSounds / kOgg);
	const std::size_t segments = static_cast<unsigned char>(whole[kSecondPage + kSegmentsAt]);
	const std::string sizes = whole.substr(kSecondPage + kHeader, segments);
	const std::size_t body = kSecondPage + kHeader + segments;
	const auto page = [&](char flags, char position, std::size_t from, std::size_t to)
	{
		const auto before = [&](std::size_t segment)
		{
			std::size_t bytes = 0;
			for (std::size_t at = 0; at < segment; ++at)
				bytes += static_cast<unsigned char>(sizes[at]);
			return bytes;
		};
		return "OggS\0"s + flags + std::string(8, position) + whole.substr(14, 4) +
		       std::string(8, '\0') + static_cast<char>(to - from) + sizes.substr(from, to - from) +
		       whole.substr(body + before(from), before(to) - before(from));
	};

	// The second page is the comments and the tables: those apart, and the tables' first piece alone.
	const std::size_t comments = sizes.find_first_not_of('\xff') + 1;
	const std::size_t rest = whole.find("OggS", kSecondPage + 1);
	const std::string split = whole.substr(0, kSecondPage) + page(0, '\0', 0, comments) +
	                          page(0, '\xff', comments, comments + 1) +
	                          page(1, '\0', comments + 1, segments) + whole.substr(rest);
	CHECK(Decode(split) == Decode(whole));
}
