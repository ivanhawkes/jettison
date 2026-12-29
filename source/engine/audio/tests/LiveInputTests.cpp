#include <jettison/audio/AudioSystem.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <jettison/test/LogCapture.h>
#include <jettison/vfs/FileSystem.h>

#include "JackServer.h"

using namespace Jettison;
using namespace std::chrono_literals;
using Audio::AudioSystem;
using Audio::Bus;
using Audio::Output;

namespace
{
using Clock = std::chrono::steady_clock;

constexpr const char *kFilled = "ui/trade-filled.wav";


Vfs::FileSystem Sounds()
{
	Vfs::FileSystem files;
	files.AddMount({"sounds", std::filesystem::path(JETTISON_TEST_CONTENT_DIR) / "audio", false});
	return files;
}


double Seconds(Clock::duration duration)
{
	return std::chrono::duration<double>{duration}.count();
}


// Keeps all it hears, by channel, with when each block was caught, and has the player hear them as
// loud as its gain. It allocates, as a game's own may not.
struct Judge final : Audio::LiveListener
{
	explicit Judge(std::size_t channels) : heard(channels), caught(channels)
	{
	}


	void Hear(const Audio::LiveBlock &block) override
	{
		for (std::size_t channel = 0; channel < heard.size(); ++channel)
		{
			heard[channel].insert(
			    heard[channel].end(), block.channels[channel].begin(), block.channels[channel].end());
			caught[channel].push_back(block.caught[channel]);
		}
		++blocks;
	}


	void Treat(std::span<const std::span<float>> channels) override
	{
		for (const std::span<float> channel : channels)
			for (float &sample : channel)
				sample *= gain;
	}

	std::vector<std::vector<float>> heard;
	std::vector<std::vector<Clock::time_point>> caught;
	float gain{1.0f};
	std::atomic<int> blocks{0};
};


// Something of a tone, different at every frame.
std::vector<float> Played(std::size_t samples)
{
	std::vector<float> played(samples);
	for (std::size_t sample = 0; sample < samples; ++sample)
		played[sample] = 0.4f * std::sin(static_cast<float>(sample) * 0.37f);
	return played;
}


std::vector<float> Mix(AudioSystem &audio, std::size_t frames)
{
	std::vector<float> out(frames * Audio::kMixChannels);
	audio.Mix(out);
	return out;
}
} // namespace


TEST_CASE(
    "Live input: what is fed is listened to as it came, and heard in the same block as it is treated")
{
	const Vfs::FileSystem files = Sounds();
	AudioSystem audio(files, {.output = Output::None});
	const auto judge = std::make_shared<Judge>(1);
	judge->gain = 0.5f;
	audio.OpenLive(std::vector<Audio::LiveChannel>{{.port = "guitar"}}, judge);
	audio.SetLiveVolume(1.0f);
	Mix(audio, 4800);
	const std::vector<float> played = Played(9000);
	audio.FeedLive(played);
	std::vector<float> out;
	for (const std::size_t frames : {1u, 63u, 1024u, 480u, 3000u, 7u, 4425u})
	{
		const std::vector<float> more = Mix(audio, frames);
		out.insert(out.end(), more.begin(), more.end());

		// Of the block, and nothing left for the next.
		CHECK(judge->heard[0].size() == 4800 + out.size() / 2);
	}
	std::size_t wrong = 0;
	std::size_t late = 0;
	for (std::size_t frame = 0; frame + 1 < played.size(); ++frame)
	{
		wrong += judge->heard[0][4800 + frame] != played[frame] ? 1 : 0;

		// Master, as every bus, is a frame late by its resampler.
		const float wanted = played[frame] * 0.5f;
		late += out[(frame + 1) * 2] != doctest::Approx(wanted).epsilon(1e-5) ||
		                out[(frame + 1) * 2] != out[(frame + 1) * 2 + 1]
		            ? 1
		            : 0;
	}
	CHECK(wrong == 0);
	CHECK(late == 0);

	// By the clock, as a fed note's time: the mixer began with it, and the blocks were of 1024 at most.
	CHECK(Seconds(judge->caught[0][0].time_since_epoch()) == 0.0);
	CHECK(Seconds(judge->caught[0][1].time_since_epoch()) == doctest::Approx(1024 / 48000.0));

	// Fed no more, it is silence, and closed it is nothing.
	Mix(audio, 480);
	CHECK(judge->heard[0].back() == 0.0f);
	const int blocks = judge->blocks;
	audio.CloseLive();
	Mix(audio, 480);
	CHECK(judge->blocks == blocks);
	CHECK(judge.use_count() == 1);
}


TEST_CASE(
    "Live input: not heard until it is asked for, eased, by the side it is given and under master")
{
	const Vfs::FileSystem files = Sounds();
	AudioSystem audio(files, {.output = Output::None});
	audio.OpenLive(
	    std::vector<Audio::LiveChannel>{
	        {.port = "left", .side = -1.0f}, {.port = "middle"}, {.port = "right", .side = 1.0f}});
	CHECK(audio.LiveVolume() == 0.0f);
	const auto feed = [&](float left, float middle, float right, std::size_t frames)
	{
		std::vector<float> samples;
		for (std::size_t frame = 0; frame < frames; ++frame)
			samples.insert(samples.end(), {left, middle, right});
		audio.FeedLive(samples);
		return Mix(audio, frames);
	};
	CHECK(std::ranges::all_of(feed(0.5f, 0.5f, 0.5f, 4800), [](float s) { return s == 0.0f; }));
	audio.SetLiveVolume(1.0f);
	const std::vector<float> rising = feed(0.0f, 0.5f, 0.0f, 4800);
	for (std::size_t frame = 1; frame < 4800; ++frame)
		REQUIRE(std::abs(rising[frame * 2] - rising[frame * 2 - 2]) < 0.001f);
	CHECK(rising.back() == doctest::Approx(0.5));
	const std::vector<float> sides = feed(0.1f, 0.2f, 0.4f, 100);
	CHECK(sides[198] == doctest::Approx(0.3));
	CHECK(sides[199] == doctest::Approx(0.6));
	audio.SetBusVolume(Bus::Master, 0.5f);
	const std::vector<float> quieter = feed(0.1f, 0.2f, 0.4f, 9600);
	CHECK(quieter[19198] == doctest::Approx(0.15));
	audio.SetLiveVolume(9.0f);
	CHECK(audio.LiveVolume() == 4.0f);
}


TEST_CASE(
    "Live input: open and unheard, or opened and closed, the mix is what it is without, to the bit")
{
	const Vfs::FileSystem files = Sounds();
	const auto mixed = [&](bool open, bool close)
	{
		AudioSystem audio(files, {.output = Output::None});
		audio.PlayFlat(kFilled, Bus::Effects, true);
		audio.PlayFlat(kFilled, Bus::Voice, true, 0.7f);
		if (open)
			audio.OpenLive(std::vector<Audio::LiveChannel>{{.port = "guitar"}});
		if (close)
			audio.CloseLive();
		audio.FeedLive(Played(9600));
		return Mix(audio, 9600);
	};
	const std::vector<float> without = mixed(false, false);
	CHECK(*std::ranges::max_element(without) > 0.01f);
	CHECK(mixed(true, false) == without);
	CHECK(mixed(true, true) == without);
}


TEST_CASE("Live input: with a device that is not JACK's there is none, and it is said")
{
	const Vfs::FileSystem files = Sounds();
	const Test::LogCapture log{"audio"};
	AudioSystem audio(files, {.output = Output::Null});
	CHECK(audio.LivePorts().empty());
	CHECK(audio.OutputDelay() == Clock::duration{0});
	audio.OpenLive(std::vector<Audio::LiveChannel>{{.port = "guitar"}});
	CHECK(log.Contains("'guitar' is not listened to: only JACK brings sound in"));
	CHECK(audio.Live().empty());
	CHECK_THROWS_AS(audio.FeedLive({}), std::logic_error);
}


TEST_CASE("Live input by JACK: chosen by name, heard in the cycle it came in, with when it was played")
{
	const Vfs::FileSystem files = Sounds();
	JackServer server;
	server.jack.Find("card:capture_2")->latency = 4800;
	server.jack.Find("card:playback_1")->latency = server.jack.Find("card:playback_2")->latency = 9600;
	AudioSystem audio(files, {.output = Output::Jack});
	CHECK(audio.LivePorts() == std::vector<std::string>{"card:capture_1", "card:capture_2"});
	CHECK(Seconds(audio.OutputDelay()) == doctest::Approx(0.2));
	const auto judge = std::make_shared<Judge>(1);
	audio.OpenLive(std::vector<Audio::LiveChannel>{{.port = "card:capture_2"}}, judge);
	audio.SetLiveVolume(1.0f);
	const std::vector<Audio::LiveInputState> live = audio.Live();
	REQUIRE(live.size() == 1);
	CHECK(live[0].port == "card:capture_2");
	CHECK(live[0].joined);
	CHECK(Seconds(live[0].delay) == doctest::Approx(0.1));

	server.Run(5, 1024);
	std::vector<float> &played = server.jack.Find("card:capture_2")->samples;
	played = Played(1024);
	std::ranges::fill(server.jack.Find("card:capture_1")->samples, 0.9f);
	const Clock::time_point began = server.at;
	const std::vector<float> out = server.Run(1, 1024);
	std::size_t wrong = 0;
	for (std::size_t frame = 0; frame + 1 < 1024; ++frame)
		wrong += judge->heard[0][5120 + frame] != played[frame] ||
		                 out[frame + 1] != doctest::Approx(played[frame]).epsilon(1e-5)
		             ? 1
		             : 0;
	CHECK(wrong == 0);
	CHECK(std::abs(Seconds(judge->caught[0].back() - began) + 0.1) < 0.002);

	// One place in the music, a note and what was played, by one clock: a sound that began to be mixed
	// with the last cycle was heard 0.2 s after, and who played to it then is at its beginning.
	const Audio::SourceHandle music = audio.PlayFlat(kFilled, Bus::Effects, true);
	const Clock::time_point start = server.at;
	server.Run(5, 1024);
	const Clock::time_point struck = start + 200ms;
	CHECK(std::abs(audio.PlayPositionAt(music, struck - audio.OutputDelay())) < 0.002);

	// A cycle the server ran without us is counted, and one is all it is.
	std::this_thread::sleep_for(300ms);
	audio.Update();
	const std::uint64_t dropped = audio.Counters().dropped;
	server.jack.frame += 1024;
	server.Run(3, 1024);
	audio.Update();
	CHECK(audio.Counters().dropped == dropped + 1);
	audio.CloseLive();
	CHECK(
	    std::ranges::none_of(
	        server.jack.ports, [](const auto &port) { return port.name.starts_with("Jettison:in"); }));
}


TEST_CASE("Live input by JACK: one not there is waited for, and one gone is taken up as it comes back")
{
	const Vfs::FileSystem files = Sounds();
	JackServer server;
	const Test::LogCapture log{"audio"};
	AudioSystem audio(files, {.output = Output::Jack});
	const auto judge = std::make_shared<Judge>(1);
	audio.OpenLive(std::vector<Audio::LiveChannel>{{.port = "piano:usb_1"}}, judge);
	CHECK(log.Contains("no input 'piano:usb_1' yet"));
	const auto look = [&]
	{
		std::this_thread::sleep_for(300ms);
		audio.Update();
		return audio.Live()[0].joined;
	};
	const auto plug = [&]
	{
		server.jack.ports.push_back(
		    {.name = "piano:usb_1",
		     .flags = FakeJack::kOutput | FakeJack::kPhysical,
		     .samples = std::vector<float>(256, 0.25f)});
	};
	const auto unplug = [&]
	{
		for (FakeJack::Port &port : server.jack.ports)
			port.joined.erase("piano:usb_1");
		std::erase_if(server.jack.ports, [](const auto &port) { return port.name == "piano:usb_1"; });
	};
	server.Run(1, 256);
	CHECK(judge->heard[0].back() == 0.0f);
	for (int time = 0; time < 2; ++time)
	{
		plug();
		CHECK(look());
		server.Run(1, 256);
		CHECK(judge->heard[0].back() == 0.25f);
		unplug();
		CHECK_FALSE(look());
		server.Run(1, 256);
		CHECK(judge->heard[0].back() == 0.0f);
	}
}


TEST_CASE("Live input by JACK: opened, closed and turned up and down as JACK runs, on its own thread")
{
	const Vfs::FileSystem files = Sounds();
	JackServer server;
	AudioSystem audio(files, {.output = Output::Jack});
	std::atomic<bool> done{false};
	std::thread jack{[&]
	                 {
		                 while (!done)
			                 server.Run(1, 256);
	                 }};
	int unheard = 0;
	for (int time = 0; time < 200; ++time)
	{
		const auto judge = std::make_shared<Judge>(2);
		audio.OpenLive(
		    std::vector<Audio::LiveChannel>{{.port = "card:capture_1"}, {.port = "card:capture_2"}},
		    judge);
		audio.SetLiveVolume(static_cast<float>(time % 2));
		audio.Update();
		const Clock::time_point until = Clock::now() + 1s;
		while (judge->blocks == 0 && Clock::now() < until)
			std::this_thread::yield();
		unheard += judge->blocks == 0 ? 1 : 0;
		audio.CloseLive();
		CHECK(judge.use_count() == 1);
	}
	done = true;
	jack.join();
	CHECK(unheard == 0);
	CHECK(audio.Problems() == 0);
}
