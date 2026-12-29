#pragma once

#include <sound/asequencer.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "MidiClient.h"
#include "MidiSounding.h"

namespace Jettison::Input
{
// A message, and when it is to go.
struct MidiTimed
{
	std::chrono::steady_clock::time_point at;
	std::span<const std::uint8_t> bytes;
};

// Sends to the machine's MIDI ports: the kernel is given messages ahead and lets each go at its time,
// whatever this program does then. What still sounds is let go as this is destroyed, and as the program
// is ended by a signal (Platform::AtSuddenEnd), but for SIGKILL. There is one at a time.
class MidiSender
{
  public:
	using Clock = std::chrono::steady_clock;

	// Throws std::system_error where there is no sequencer or it cannot be opened, and std::logic_error
	// where there is one already.
	MidiSender();
	~MidiSender();
	MidiSender(const MidiSender &) = delete;
	MidiSender &operator=(const MidiSender &) = delete;

	std::vector<std::string> Ports() const;

	// Every port of that name there is and that comes, as the number.
	void Open(std::string name, std::uint32_t port);

	// Takes up the ports that came, and leaves those that went.
	void Look();

	// 0 for a port that is not there, and else a number that is another each time an instrument of its
	// name comes or goes.
	std::uint64_t Joined(std::uint32_t port) const;

	// How many messages the kernel may hold for each port: more are to wait.
	std::size_t Room() const;

	// In the order of their times; one gone by goes at once. What is music's can be taken back.
	void Give(std::uint32_t port, bool music, std::span<const MidiTimed> messages);

	// All of the music's that is to go at that time or later.
	void TakeBack(Clock::time_point from);

	// What may sound on a port, by all it was given: what is let go as the program is ended.
	void SetSounding(std::uint32_t port, const MidiSounding &sounding);

  private:
	// An instrument that is sent to. The atomics are what a signal's handler reads.
	struct Target
	{
		std::uint32_t port{0};
		std::uint64_t joined{0};

		// Its client's number and its port's, 0 for none.
		std::atomic<std::uint16_t> address{0};
		std::array<std::atomic<std::uint64_t>, MidiSounding::kWords> sounding{};
	};

	static void OnSuddenEnd() noexcept;
	void JoinAll();
	void Leave(Target &target);

	// Whether the kernel took them all.
	bool Write(std::span<const snd_seq_event> events) const noexcept;

	// Takes back all that waits, and lets go of what may sound.
	void LetGo() const noexcept;
	snd_seq_event Addressed(
	    snd_seq_event event, std::uint16_t address, std::chrono::nanoseconds at) const noexcept;

	MidiClient m_client{MidiWay::Send};

	// When the kernel's clock began, by the steady one; the epoch until it has.
	Clock::time_point m_began;
	std::vector<std::pair<std::string, std::uint32_t>> m_wanted;
	std::uint64_t m_joined{0};

	// More instruments than a game has.
	std::array<Target, 16> m_targets;

	// The program is being ended, and nothing more is to sound.
	std::atomic<bool> m_ended{false};
};
} // namespace Jettison::Input
