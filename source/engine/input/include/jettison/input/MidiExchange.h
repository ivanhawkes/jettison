#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/input/Midi.h>
#include <jettison/input/MidiOutput.h>

namespace Jettison::Input
{
// What is asked of an instrument: a message, and how what answers it begins.
struct MidiQuestion
{
	std::uint32_t port{0};

	// One whole message, a system exclusive one of any length.
	std::vector<std::uint8_t> message{};

	// How the system exclusive messages begin that end it, one after the other, each from its 0xF0;
	// 0xFF stands for any data byte, and one that ends in 0xF7 is the whole of its message. And those
	// that answer it with more to come after them.
	std::vector<std::uint8_t> last{};
	std::vector<std::uint8_t> more{};

	// How long nothing may come before it is given up: from when it was sent, and again from each
	// answer and each piece of one that is long.
	std::chrono::nanoseconds wait{std::chrono::seconds{1}};

	// How often it is sent in all while no answer comes, whole.
	int tries{1};
};

// What came of a question.
enum class MidiReply : std::uint8_t
{
	// An answer, with more to come.
	More,

	// The answer that ends it.
	Last,

	// Nothing, or nothing more, for as long as it was to wait: which may be all that an instrument says
	// of a thing it has not got.
	Nothing,

	// It was given up by whoever asked.
	Stopped,

	// The port is not there, or went.
	Lost
};

// Instruments asked and answered by MIDI, for as many at once as like (docs/ui.md, "Asking an
// instrument"). One question at a time is out at a port, whoever asks, and each answer goes to whoever
// asked; all else that comes is told apart. What does not ask by this is not kept from crossing it.
class MidiExchange
{
  public:
	using Clock = std::chrono::steady_clock;

	// Takes all that comes to the input, which is so to be its alone: a game that listens for itself
	// has another. The output is updated by whoever made it, before this in the frame. Both outlive it.
	MidiExchange(MidiInput &input, MidiOutput &output);

	// Which ports there are to ask by, those to listen to and those to send to, by name and each once;
	// but for the ones left out.
	std::vector<std::string> Ports();

	// Leaves out each port for which it is true.
	void LeaveOut(std::function<bool(std::string_view)> without);

	// Listens and sends to the port of that name from now on, as MidiInput::Open and MidiOutput::Open
	// do. Returns the number to call it by here. Throws std::invalid_argument for one left out.
	std::uint32_t Open(std::string_view name);

	bool Listens(std::uint32_t port) const;
	bool Sends(std::uint32_t port) const;

	// Called by an Update with each answer, and the place of how it begins among those of the question,
	// the last ones first; and with what it came to. It may ask again.
	using Replied = std::function<void(MidiReply reply, std::size_t which, const MidiMessage &answer)>;

	// Asks once those asked before at the port have been answered. Returns its number, from 1. Throws
	// std::invalid_argument for a message that is not one, beginnings that are none and a port that is
	// not open.
	std::uint64_t Ask(MidiQuestion question, Replied replied);

	// Sends a whole message, and tells, by an Update, how that ended. A system exclusive one has its
	// turn among the questions, so that what an instrument says to it is not taken for another's
	// answer; any other, as a note, goes at once. Returns its number, as Ask does, and throws as that
	// does.
	std::uint64_t Send(
	    std::uint32_t port, std::vector<std::uint8_t> message, MidiOutput::Ended ended = {});

	// Gives a question up, or stops what is sent, ending it properly. Nothing for one that has ended.
	void Stop(std::uint64_t number);

	// How much has gone of the message that is sent or asked by that number; nothing once it has ended.
	std::optional<MidiProgress> Progress(std::uint64_t number) const;

	// How fast the port is sent to, as MidiOutput::SetPace has it.
	void SetPace(std::uint32_t port, MidiPace pace);

	// How much has come of a system exclusive message that has not ended.
	std::size_t Coming(std::uint32_t port) const;

	// Has what answers no question given to this, by an Update.
	void Tell(std::function<void(const MidiMessage &)> heard);

	// Once a frame, after the output's.
	void Update(Clock::time_point now = Clock::now());

  private:
	struct Asked
	{
		std::uint64_t number{0};
		MidiQuestion question;
		Replied replied;

		// For what is sent and asks nothing.
		bool asks{true};
		MidiOutput::Ended ended;
		bool sent{false};
		bool answered{false};
		std::uint64_t exclusive{0};

		// Since when nothing has come; none while it is being sent.
		std::optional<Clock::time_point> since;
	};

	struct Port
	{
		std::string name;
		std::uint32_t input{0};
		std::uint32_t output{0};
		std::deque<Asked> asked;
	};

	Port &At(std::uint32_t port);
	const Port &At(std::uint32_t port) const;
	void Hear(MidiMessage message);
	void Send(Port &port, Clock::time_point now);
	void Went(std::uint64_t number, MidiEnd how, Clock::time_point at);
	void End(Port &port, MidiReply reply);

	MidiInput &m_input;
	MidiOutput &m_output;
	std::function<bool(std::string_view)> m_without;
	std::function<void(const MidiMessage &)> m_heard;
	std::vector<Port> m_ports;
	std::uint64_t m_questions{0};

	// What is told at the end of an Update, in its order.
	std::vector<std::function<void()>> m_told;
	Clock::time_point m_now{};
};
} // namespace Jettison::Input
