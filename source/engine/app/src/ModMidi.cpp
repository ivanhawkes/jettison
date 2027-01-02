#include "ModMidi.h"

#include <algorithm>
#include <format>
#include <stdexcept>
#include <utility>

#include <jettison/core/Log.h>
#include <jettison/script/ScriptHost.h>

namespace Jettison::App
{
namespace
{
constexpr Core::Category kModMidi{"mods"};

// The longest a script may have a question wait, or a port rest between pieces or messages: an
// instrument that stores all it has takes some seconds.
constexpr double kMostSeconds = 60.0;

// How often a question may be asked while nothing comes: past that there is nobody there.
constexpr std::uint32_t kMostTries = 10;


std::chrono::nanoseconds Span(double seconds)
{
	if (!(seconds >= 0.0 && seconds <= kMostSeconds))
		throw std::invalid_argument{std::format("a time is of 0 to {} s", kMostSeconds)};
	return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::duration<double>{seconds});
}


double SecondsOf(ModMidi::Clock::time_point at, ModMidi::Clock::time_point start)
{
	return std::chrono::duration<double>(at - start).count();
}


Script::MidiReply ForScript(Input::MidiReply reply)
{
	switch (reply)
	{
		case Input::MidiReply::More: return Script::MidiReply::More;
		case Input::MidiReply::Last: return Script::MidiReply::Last;
		case Input::MidiReply::Nothing: return Script::MidiReply::Nothing;
		case Input::MidiReply::Stopped: return Script::MidiReply::Stopped;
		case Input::MidiReply::Lost: break;
	}
	return Script::MidiReply::Lost;
}


Script::MidiEnd ForScript(Input::MidiEnd end)
{
	switch (end)
	{
		case Input::MidiEnd::Gone: return Script::MidiEnd::Gone;
		case Input::MidiEnd::Stopped: return Script::MidiEnd::Stopped;
		case Input::MidiEnd::Lost: break;
	}
	return Script::MidiEnd::Lost;
}
} // namespace


ModMidi::ModMidi(Input::MidiExchange &exchange, Script::ScriptHost &scripts)
    : m_exchange{exchange}, m_scripts{scripts}
{
	m_exchange.Tell([this](const Input::MidiMessage &message) { Hear(message); });
	m_scripts.PlayOn(this);
}


ModMidi::~ModMidi()
{
	m_scripts.PlayOn(nullptr);
	m_exchange.Tell({});

	while (!m_owners.empty())
		Forget(std::string{m_owners.begin()->first});
}


void ModMidi::TellOnce(std::string_view script, Owner &owner, std::string why)
{
	if (const auto [told, added] = owner.told.insert(std::move(why)); added)
		Core::Log(Core::Severity::Warning, kModMidi, "Script '{}': MIDI: {}", script, *told);
}


std::vector<std::string> ModMidi::Ports()
{
	return m_exchange.Ports();
}


std::optional<std::uint32_t> ModMidi::Open(std::string_view script, std::string_view name)
{
	Owner &owner = m_owners.try_emplace(std::string{script}).first->second;
	if (const auto open = std::ranges::find(owner.ports, name, &Opened::name);
	    open != owner.ports.end())
		return open->port;
	if (owner.ports.size() >= m_scripts.Limits().midiPorts)
	{
		TellOnce(script, owner, std::format("it has its {} ports open", m_scripts.Limits().midiPorts));
		return std::nullopt;
	}
	try
	{
		const std::uint32_t port = m_exchange.Open(name);
		owner.ports.push_back({.port = port, .name = std::string{name}, .told = std::nullopt});
		return port;
	}
	catch (const std::invalid_argument &refused)
	{
		TellOnce(script, owner, std::format("'{}' is not opened: {}", name, refused.what()));
		return std::nullopt;
	}
}


bool ModMidi::HasOpen(const Owner &owner, std::uint32_t port)
{
	return std::ranges::find(owner.ports, port, &Opened::port) != owner.ports.end();
}


ModMidi::Owner &ModMidi::OwnerWith(std::string_view script, std::uint32_t port)
{
	const auto owner = m_owners.find(script);
	if (owner == m_owners.end() || !HasOpen(owner->second, port))
		throw std::invalid_argument{std::format("{} is no port it has opened", port)};
	return owner->second;
}


void ModMidi::SetPace(
    std::string_view script, std::uint32_t port, std::uint32_t piece, double every, double between)
{
	OwnerWith(script, port);
	m_exchange.SetPace(port, {.piece = piece, .every = Span(every), .between = Span(between)});
}


bool ModMidi::HasRoom(std::string_view script, Owner &owner, std::size_t bytes) const
{
	const Script::HostLimits &limits = m_scripts.Limits();
	if (owner.doing.size() < limits.midiWaiting && owner.waiting + bytes <= limits.midiBytes)
		return true;
	TellOnce(
	    script, owner,
	    std::format(
	        "a message is not sent, past the {} or the {} bytes that may wait", limits.midiWaiting,
	        limits.midiBytes));
	return false;
}


std::uint32_t ModMidi::Send(
    std::string_view script, std::uint32_t port, std::span<const std::uint8_t> message)
{
	Owner &owner = OwnerWith(script, port);
	if (!HasRoom(script, owner, message.size()))
		return 0;
	const std::uint32_t number = m_numbers + 1;
	const std::uint64_t exchanged = m_exchange.Send(
	    port, {message.begin(), message.end()},
	    [this, here = std::weak_ptr{m_here}, script = std::string{script},
	     number](Input::MidiEnd how, Clock::time_point)
	    {
		    if (here.expired())
			    return;
		    Owner *pOwner = DoingIt(script, number);
		    if (pOwner == nullptr)
			    return;
		    Ended(*pOwner, number);
		    m_waiting.push_back({script, Script::MidiSent{number, ForScript(how)}, nullptr});
	    });
	m_numbers = number;
	owner.doing.emplace(number, Doing{exchanged, message.size()});
	owner.waiting += message.size();
	return number;
}


std::uint32_t ModMidi::Ask(std::string_view script, const Script::MidiAsking &asking)
{
	Owner &owner = OwnerWith(script, asking.port);
	if (asking.tries > kMostTries)
		throw std::invalid_argument{
		    std::format("a question is asked {} times at the most", kMostTries)};
	const std::size_t bytes = asking.message.size() + asking.last.size() + asking.more.size();
	if (!HasRoom(script, owner, bytes))
		return 0;
	const std::uint32_t number = m_numbers + 1;
	const auto replied =
	    [this, here = std::weak_ptr{m_here}, script = std::string{script},
	     number](Input::MidiReply reply, std::size_t which, const Input::MidiMessage &answer)
	{
		if (here.expired())
			return;
		Owner *pOwner = DoingIt(script, number);
		if (pOwner == nullptr)
			return;
		if (reply != Input::MidiReply::More)
			Ended(*pOwner, number);
		const bool answered = reply == Input::MidiReply::More || reply == Input::MidiReply::Last;
		m_waiting.push_back(
		    {script,
		     Script::MidiAnswered{
		         .question = number,
		         .reply = ForScript(reply),
		         .which = static_cast<std::uint32_t>(which),
		         .size = answered ? static_cast<std::uint32_t>(answer.bytes.size()) : 0,
		         .seconds = SecondsOf(answered ? answer.at : Clock::now(), m_start)},
		     answered ? std::make_shared<const std::vector<std::uint8_t>>(answer.bytes) : nullptr});
	};
	const std::uint64_t exchanged = m_exchange.Ask(
	    {.port = asking.port,
	     .message = {asking.message.begin(), asking.message.end()},
	     .last = {asking.last.begin(), asking.last.end()},
	     .more = {asking.more.begin(), asking.more.end()},
	     .wait = Span(asking.seconds),
	     .tries = static_cast<int>(asking.tries)},
	    replied);
	m_numbers = number;
	owner.doing.emplace(number, Doing{exchanged, bytes});
	owner.waiting += bytes;
	return number;
}


ModMidi::Owner *ModMidi::DoingIt(const std::string &script, std::uint32_t number)
{
	const auto owner = m_owners.find(script);
	return owner != m_owners.end() && owner->second.doing.contains(number) ? &owner->second : nullptr;
}


void ModMidi::Ended(Owner &owner, std::uint32_t number)
{
	const auto doing = owner.doing.find(number);
	owner.waiting -= doing->second.bytes;
	owner.doing.erase(doing);
}


void ModMidi::Stop(std::string_view script, std::uint32_t number)
{
	if (const Owner *pOwner = DoingIt(std::string{script}, number))
		m_exchange.Stop(pOwner->doing.at(number).exchanged);
}


std::uint32_t ModMidi::Gone(std::string_view script, std::uint32_t number) const
{
	const auto owner = m_owners.find(script);
	if (owner == m_owners.end())
		return 0;
	const auto doing = owner->second.doing.find(number);
	if (doing == owner->second.doing.end())
		return 0;
	const std::optional<Input::MidiProgress> progress = m_exchange.Progress(doing->second.exchanged);
	return progress ? static_cast<std::uint32_t>(progress->gone) : 0;
}


std::uint32_t ModMidi::Coming(std::string_view script, std::uint32_t port) const
{
	const_cast<ModMidi *>(this)->OwnerWith(script, port);
	return static_cast<std::uint32_t>(m_exchange.Coming(port));
}


void ModMidi::Still(std::string_view script)
{
	if (const auto owner = m_owners.find(script); owner != m_owners.end())
		for (const auto &[number, doing] : owner->second.doing)
			m_exchange.Stop(doing.exchanged);
}


void ModMidi::Forget(std::string_view script)
{
	Still(script);
	if (const auto owner = m_owners.find(script); owner != m_owners.end())
		m_owners.erase(owner);
	std::erase_if(m_waiting, [&](const Waiting &waiting) { return waiting.script == script; });
}


void ModMidi::Hear(const Input::MidiMessage &message)
{
	const Script::HostLimits &limits = m_scripts.Limits();
	Bytes bytes;
	for (auto &[script, owner] : m_owners)
	{
		if (!HasOpen(owner, message.port))
			continue;
		if (owner.heard >= limits.midiHeard ||
		    owner.heardBytes + message.bytes.size() > limits.midiBytes)
		{
			++owner.dropped;
			TellOnce(
			    script, owner,
			    std::format(
			        "more came than the {} messages or {} bytes a script is told of in a frame, and "
			        "some are left out",
			        limits.midiHeard, limits.midiBytes));
			continue;
		}
		++owner.heard;
		owner.heardBytes += message.bytes.size();
		if (!bytes)
			bytes = std::make_shared<const std::vector<std::uint8_t>>(message.bytes);
		m_waiting.push_back(
		    {script,
		     Script::MidiHeard{
		         .port = message.port,
		         .size = static_cast<std::uint32_t>(message.bytes.size()),
		         .seconds = SecondsOf(message.at, m_start)},
		     bytes});
	}
}


void ModMidi::Deliver(Clock::time_point start)
{
	m_start = start;

	// The ports first, so a script knows of one that came back before what comes from it.
	std::vector<Waiting> waiting;
	for (auto &[script, owner] : m_owners)
	{
		owner.heard = 0;
		owner.heardBytes = 0;
		for (Opened &open : owner.ports)
		{
			const Script::MidiPort now{
			    .port = open.port,
			    .listens = m_exchange.Listens(open.port),
			    .sends = m_exchange.Sends(open.port)};
			if (std::exchange(open.told, now) != now)
				waiting.push_back({script, now, nullptr});
		}
	}
	std::ranges::move(std::exchange(m_waiting, {}), std::back_inserter(waiting));
	for (Waiting &each : waiting)
		m_scripts.Tell(
		    each.script, std::move(each.event),
		    each.message ? std::span{*each.message} : std::span<const std::uint8_t>{});
}


std::vector<std::string> ModMidi::Describe()
{
	std::vector<std::string> lines;
	for (const std::string &port : Ports())
		lines.push_back(std::format("There is '{}'", port));
	for (const auto &[script, owner] : m_owners)
		for (const Opened &open : owner.ports)
			lines.push_back(
			    std::format(
			        "Script '{}' has '{}' open, which {}: {} of its messages wait at its ports, {} "
			        "bytes, and {} were left out",
			        script, open.name,
			        m_exchange.Sends(open.port)     ? "is there"
			        : m_exchange.Listens(open.port) ? "is there to hear alone"
			                                        : "is not there",
			        owner.doing.size(), owner.waiting, owner.dropped));
	return lines;
}
} // namespace Jettison::App
