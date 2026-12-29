#pragma once

#include <chrono>
#include <span>
#include <string>

namespace Jettison::Audio
{
// An input of the machine's to listen to: a guitar's socket, or one side of a keyboard's.
struct LiveChannel
{
	// By the name AudioSystem::LivePorts gives it.
	std::string port;

	// Where it is heard from: 0 the middle, as loud on both sides, -1 the left alone and 1 the right.
	float side{0.0f};

	bool operator==(const LiveChannel &) const = default;
};

// A block of what came in, as it came, before anything was done to it: some milliseconds.
struct LiveBlock
{
	// Each channel's samples, in the order they were opened, as many of each, at kMixRate.
	std::span<const std::span<const float>> channels;

	// When the first of each was at its socket, by the clock a note's time is of
	// (Input::MidiMessage::at) and AudioSystem::PlayPositionAt takes.
	std::span<const std::chrono::steady_clock::time_point> caught;
};

// What a game makes of what is played (AudioSystem::OpenLive). Called on the thread that mixes, a block
// at a time and none twice, in real time: neither may allocate, lock, wait for anything or throw, and
// what they find is for atomics, or a ring, to hand to the game's own thread.
class LiveListener
{
  public:
	virtual ~LiveListener() = default;

	// What was played, to be judged: whether it is heard or not, and before Treat has it.
	virtual void Hear(const LiveBlock &block) = 0;

	// The same samples, to be changed in place into what the player hears of them: a game's effects.
	virtual void Treat(std::span<const std::span<float>> channels)
	{
		static_cast<void>(channels);
	}
};
} // namespace Jettison::Audio
