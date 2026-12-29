#pragma once

#include <chrono>
#include <cstdint>
#include <vector>

#include <jettison/audio/AudioSystem.h>

#include "FakeJack.h"

inline std::uint64_t Microseconds(std::chrono::steady_clock::time_point time)
{
	return static_cast<std::uint64_t>(
	    std::chrono::duration_cast<std::chrono::microseconds>(time.time_since_epoch()).count());
}


// The suite's server, with a card of two ports each way, and another before it whose name sorts first.
struct JackServer
{
	JackServer()
	{
		jack.refuses = false;
		jack.rate = Jettison::Audio::kMixRate;
		jack.frame = 0;
		jack.ports.clear();
		for (const char *pName : {"card:playback_1", "card:playback_2"})
			jack.ports.push_back({.name = pName, .flags = FakeJack::kInput | FakeJack::kPhysical});
		for (const char *pName : {"card:capture_1", "card:capture_2"})
			jack.ports.push_back({.name = pName, .flags = FakeJack::kOutput | FakeJack::kPhysical});
		jack.ports.push_back(
		    {.name = "other:playback_1", .flags = FakeJack::kInput | FakeJack::kPhysical});
	}


	// Cycles of so many frames each, by the steady clock, and what the card was given.
	std::vector<float> Run(int cycles, std::uint32_t frames, const char *pPort = "card:playback_1")
	{
		std::vector<float> played;
		for (int cycle = 0; cycle < cycles; ++cycle)
		{
			jack.Cycle(frames, Microseconds(at));
			at += std::chrono::microseconds{
			    std::uint64_t{frames} * 1'000'000 / Jettison::Audio::kMixRate};
			const std::vector<float> &samples = jack.Find(pPort)->samples;
			played.insert(played.end(), samples.begin(), samples.end());
		}
		return played;
	}

	FakeJack &jack = FakeJack::Load(JETTISON_FAKE_JACK);
	std::chrono::steady_clock::time_point at = std::chrono::steady_clock::now();
};
