#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <entt/meta/meta.hpp>

#include <jettison/input/MidiExchange.h>
#include <jettison/script/Midi.h>

namespace Jettison::Script
{
class ScriptHost;
struct HostLimits;
} // namespace Jettison::Script

namespace Jettison::App
{
// The machine's MIDI for the mods' scripts (docs/midi-mods.md), over the exchange the game gives
// (Shell::GiveModsMidi). Each script has the ports it opened; one that two have open is heard by both,
// and an answer by whoever asked alone.
class ModMidi final : public Script::Midi
{
  public:
	using Clock = Input::MidiExchange::Clock;

	// Plays for the host's scripts until it goes. Both outlive it.
	ModMidi(Input::MidiExchange &exchange, Script::ScriptHost &scripts);

	~ModMidi() override;

	ModMidi(const ModMidi &) = delete;

	ModMidi &operator=(const ModMidi &) = delete;

	// Once a frame, after the exchange's update: tells the scripts what came, what has gone and which
	// ports came or went. Presentation's seconds are counted from start.
	void Deliver(Clock::time_point start);

	// The ports there are, and a line for each that a script has open.
	std::vector<std::string> Describe();

	std::vector<std::string> Ports() override;

	std::optional<std::uint32_t> Open(std::string_view script, std::string_view name) override;

	void SetPace(
	    std::string_view script, std::uint32_t port, std::uint32_t piece, double every,
	    double between) override;

	std::uint32_t Send(
	    std::string_view script, std::uint32_t port, std::span<const std::uint8_t> message) override;

	std::uint32_t Ask(std::string_view script, const Script::MidiAsking &asking) override;

	void Stop(std::string_view script, std::uint32_t number) override;

	std::uint32_t Gone(std::string_view script, std::uint32_t number) const override;

	std::uint32_t Coming(std::string_view script, std::uint32_t port) const override;

	void Still(std::string_view script) override;

	void Forget(std::string_view script) override;

  private:
	using Bytes = std::shared_ptr<const std::vector<std::uint8_t>>;

	struct Opened
	{
		std::uint32_t port{0};
		std::string name;

		// What the script was last told of it.
		std::optional<Script::MidiPort> told;
	};

	// What a script sends or asks, by its number there.
	struct Doing
	{
		std::uint64_t exchanged{0};
		std::size_t bytes{0};
	};

	struct Owner
	{
		std::vector<Opened> ports;
		std::map<std::uint32_t, Doing> doing;
		std::size_t waiting{0};

		// What it is told of in this frame, and how much was not.
		std::size_t heard{0};
		std::size_t heardBytes{0};
		std::uint64_t dropped{0};

		// What it has been told once why it goes without.
		std::set<std::string> told;
	};

	struct Waiting
	{
		std::string script;
		entt::meta_any event;
		Bytes message;
	};

	static bool HasOpen(const Owner &owner, std::uint32_t port);

	// Throws std::invalid_argument for a port it has not open.
	Owner &OwnerWith(std::string_view script, std::uint32_t port);

	// Whether one more message of so many bytes may wait.
	bool HasRoom(std::string_view script, Owner &owner, std::size_t bytes) const;

	void Hear(const Input::MidiMessage &message);

	// The owner's, unless it has been forgotten or the number's has ended.
	Owner *DoingIt(const std::string &script, std::uint32_t number);

	void Ended(Owner &owner, std::uint32_t number);

	static void TellOnce(std::string_view script, Owner &owner, std::string why);

	Input::MidiExchange &m_exchange;
	Script::ScriptHost &m_scripts;
	std::map<std::string, Owner, std::less<>> m_owners;

	// Over every script's, so that one begun anew is told of nothing its instance before asked for.
	std::uint32_t m_numbers{0};
	std::vector<Waiting> m_waiting;
	Clock::time_point m_start{};

	// The exchange outlives this, and may tell of what was stopped only after it is gone.
	std::shared_ptr<bool> m_here{std::make_shared<bool>(true)};
};
} // namespace Jettison::App
