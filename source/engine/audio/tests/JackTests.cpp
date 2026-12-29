#include <jettison/audio/AudioSystem.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <jettison/test/LogCapture.h>
#include <jettison/vfs/FileSystem.h>

#include "../src/JackClient.h"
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
} // namespace


TEST_CASE(
    "JACK: what is mixed for it is what is mixed with no device, to the bit, by blocks of any size")
{
	const Vfs::FileSystem files = Sounds();
	AudioSystem unheard(files, {.output = Output::None});
	unheard.PlayFlat(kFilled, Bus::Effects, true);
	std::vector<float> wanted(std::size_t{2} * 9000);
	unheard.Mix(wanted);

	JackServer server;
	std::optional<AudioSystem> audio{std::in_place, files, Audio::AudioOptions{.output = Output::Jack}};
	CHECK(server.jack.active);
	audio->PlayFlat(kFilled, Bus::Effects, true);
	std::vector<float> left = server.Run(1, 64);
	for (const std::uint32_t frames : {1u, 1024u, 37u, 2048u, 3000u})
	{
		const std::vector<float> more = server.Run(1, frames);
		left.insert(left.end(), more.begin(), more.end());
	}
	std::size_t apart = 0;
	for (std::size_t frame = 0; frame < left.size(); ++frame)
		apart += left[frame] != wanted[frame * 2] ? 1 : 0;
	CHECK(apart == 0);
	CHECK(*std::ranges::max_element(left) > 0.01f);

	// Into the default card's two sides, and no other's.
	CHECK(server.jack.Find("card:playback_1")->joined == std::set<std::string>{"Jettison:out_left"});
	CHECK(server.jack.Find("card:playback_2")->joined == std::set<std::string>{"Jettison:out_right"});
	CHECK(server.jack.Find("other:playback_1")->joined.empty());
	CHECK(audio->Problems() == 0);
	audio.reset();
	CHECK_FALSE(server.jack.open);
}


TEST_CASE("JACK: none, or one at another rate than the mixer's, is refused, saying why")
{
	JackServer server;
	server.jack.refuses = true;
	CHECK_THROWS_WITH_AS(Audio::JackClient{}, "no server answers, status 0x11", std::runtime_error);
	server.jack.refuses = false;
	server.jack.rate = 44100;
	CHECK_THROWS_WITH_AS(
	    Audio::JackClient{}, "it runs at 44100 Hz, and the mixer at 48000", std::runtime_error);
	CHECK_FALSE(server.jack.open);
}


TEST_CASE("JACK: a card that goes and comes back is joined again, and one parted by hand is let be")
{
	const Vfs::FileSystem files = Sounds();
	JackServer server;
	const Test::LogCapture log{"audio"};
	AudioSystem audio(files, {.output = Output::Jack});
	const auto look = [&]
	{
		std::this_thread::sleep_for(300ms);
		audio.Update();
	};
	FakeJack::Port card = *server.jack.Find("card:playback_1");
	card.joined.clear();
	server.jack.Find("card:playback_1")->joined.clear();
	look();
	CHECK(server.jack.Find("card:playback_1")->joined.empty());
	std::erase_if(server.jack.ports, [](const auto &port) { return port.name == "card:playback_1"; });
	look();
	CHECK(log.Contains("'card:playback_1' has gone"));
	server.jack.ports.push_back(card);
	look();
	CHECK(server.jack.Find("card:playback_1")->joined.contains("Jettison:out_left"));

	// The server itself gone is said once.
	server.jack.pShutdown(server.jack.pShutdownData);
	look();
	look();
	CHECK(
	    std::ranges::count_if(
	        log.Records(),
	        [](const auto &record) { return record.severity == Core::Severity::Error; }) == 1);
}
