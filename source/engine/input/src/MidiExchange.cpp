#include <jettison/input/MidiExchange.h>

#include <algorithm>
#include <iterator>
#include <span>
#include <stdexcept>
#include <utility>

namespace Jettison::Input
{
namespace
{
constexpr std::uint8_t kStatusBit = 0x80;
constexpr std::uint8_t kExclusive = 0xF0;
constexpr std::uint8_t kExclusiveEnd = 0xF7;
constexpr std::uint8_t kAny = 0xFF;


// Each of the beginnings, in their order.
template <typename Call> void EachBeginning(std::span<const std::uint8_t> beginnings, Call call)
{
	while (!beginnings.empty())
	{
		const auto next = std::find(beginnings.begin() + 1, beginnings.end(), kExclusive);
		const auto size = static_cast<std::size_t>(next - beginnings.begin());
		call(beginnings.first(size));
		beginnings = beginnings.subspan(size);
	}
}


std::size_t CheckBeginnings(std::span<const std::uint8_t> beginnings)
{
	constexpr const char *kWrong =
	    "MIDI: an answer begins with an F0 and has data bytes after it, or FF for any";
	std::size_t count = 0;
	if (!beginnings.empty() && beginnings.front() != kExclusive)
		throw std::invalid_argument{kWrong};
	EachBeginning(
	    beginnings,
	    [&](std::span<const std::uint8_t> one)
	    {
		    ++count;
		    for (std::size_t index = 1; index < one.size(); ++index)
			    if ((one[index] & kStatusBit) != 0 && one[index] != kAny &&
			        !(one[index] == kExclusiveEnd && index + 1 == one.size()))
				    throw std::invalid_argument{kWrong};
	    });
	return count;
}


bool Begins(std::span<const std::uint8_t> message, std::span<const std::uint8_t> beginning)
{
	return message.size() >= beginning.size() &&
	       std::equal(
	           beginning.begin(), beginning.end(), message.begin(),
	           [](std::uint8_t wanted, std::uint8_t byte)
	           { return wanted == byte || (wanted == kAny && (byte & kStatusBit) == 0); });
}


// Which of the beginnings is the message's.
std::optional<std::size_t> Which(
    std::span<const std::uint8_t> message, std::span<const std::uint8_t> beginnings)
{
	std::optional<std::size_t> which;
	std::size_t index = 0;
	EachBeginning(
	    beginnings,
	    [&](std::span<const std::uint8_t> one)
	    {
		    if (!which && Begins(message, one))
			    which = index;
		    ++index;
	    });
	return which;
}
} // namespace


MidiExchange::MidiExchange(MidiInput &input, MidiOutput &output) : m_input{input}, m_output{output}
{
}


std::vector<std::string> MidiExchange::Ports()
{
	std::vector<std::string> names = m_input.Ports();
	std::ranges::move(m_output.Ports(), std::back_inserter(names));
	std::ranges::sort(names);
	names.erase(std::unique(names.begin(), names.end()), names.end());
	if (m_without)
		std::erase_if(names, m_without);
	return names;
}


void MidiExchange::LeaveOut(std::function<bool(std::string_view)> without)
{
	m_without = std::move(without);
}


std::uint32_t MidiExchange::Open(std::string_view name)
{
	if (m_without && m_without(name))
		throw std::invalid_argument{"MIDI: that port is not offered"};
	const auto known = std::ranges::find(m_ports, name, &Port::name);
	const auto number = static_cast<std::uint32_t>(known - m_ports.begin());
	if (known == m_ports.end())
		m_ports.push_back(
		    {.name = std::string{name},
		     .input = m_input.Open(name),
		     .output = m_output.Open(name),
		     .asked = {}});
	return number;
}


bool MidiExchange::Listens(std::uint32_t port) const
{
	return m_input.Connected(At(port).input);
}


bool MidiExchange::Sends(std::uint32_t port) const
{
	return m_output.Connected(At(port).output);
}


std::uint64_t MidiExchange::Ask(MidiQuestion question, Replied replied)
{
	Port &port = At(question.port);
	if (CheckBeginnings(question.last) + CheckBeginnings(question.more) == 0)
		throw std::invalid_argument{"MIDI: a question needs to say what answers it"};
	if (question.wait <= Clock::duration::zero() || question.tries < 1)
		throw std::invalid_argument{"MIDI: a question waits for a while, and is sent once at least"};
	MidiOutput::Check(question.message);
	port.asked.push_back(
	    {.number = ++m_questions,
	     .question = std::move(question),
	     .replied = std::move(replied),
	     .ended = {},
	     .since = {}});
	return m_questions;
}


std::uint64_t MidiExchange::Send(
    std::uint32_t port, std::vector<std::uint8_t> message, MidiOutput::Ended ended)
{
	MidiOutput::Check(message);
	const std::uint32_t output = At(port).output;
	if (message.front() != kExclusive)
	{
		const bool there = m_output.Connected(output);
		if (there)
			m_output.Send({.at = m_now, .port = output, .bytes = std::move(message)});
		m_told.emplace_back(
		    [ended = std::move(ended), there, at = m_now]
		    {
			    if (ended)
				    ended(there ? MidiEnd::Gone : MidiEnd::Lost, at);
		    });
		return ++m_questions;
	}
	At(port).asked.push_back(
	    {.number = ++m_questions,
	     .question = {.port = port, .message = std::move(message)},
	     .replied = {},
	     .asks = false,
	     .ended = std::move(ended),
	     .since = {}});
	return m_questions;
}


std::optional<MidiProgress> MidiExchange::Progress(std::uint64_t number) const
{
	for (const Port &port : m_ports)
		for (const Asked &asked : port.asked)
			if (asked.number == number)
			{
				const std::size_t size = asked.question.message.size();
				const auto sent = m_output.Progress(asked.exclusive);
				return sent ? *sent : MidiProgress{.gone = asked.since ? size : 0, .size = size};
			}
	return std::nullopt;
}


void MidiExchange::SetPace(std::uint32_t port, MidiPace pace)
{
	m_output.SetPace(At(port).output, pace);
}


void MidiExchange::Stop(std::uint64_t number)
{
	for (Port &port : m_ports)
	{
		const auto asked = std::ranges::find(port.asked, number, &Asked::number);
		if (asked == port.asked.end())
			continue;
		if (asked->exclusive != 0)
			m_output.StopExclusive(asked->exclusive);

		// What is under way is told of once its end has gone.
		if (!asked->asks && asked->sent)
			return;
		if (!asked->asks)
			m_told.emplace_back(
			    [ended = std::move(asked->ended)]
			    {
				    if (ended)
					    ended(MidiEnd::Stopped, Clock::now());
			    });
		else
			m_told.emplace_back([replied = std::move(asked->replied)]
			                    { replied(MidiReply::Stopped, 0, {}); });
		port.asked.erase(asked);
		return;
	}
}


std::size_t MidiExchange::Coming(std::uint32_t port) const
{
	const std::optional<MidiComing> coming = m_input.Coming(At(port).input);
	return coming ? coming->bytes : 0;
}


void MidiExchange::Tell(std::function<void(const MidiMessage &)> heard)
{
	m_heard = std::move(heard);
}


void MidiExchange::Update(Clock::time_point now)
{
	m_now = now;
	for (MidiMessage &message : m_input.Take())
		Hear(std::move(message));
	for (Port &port : m_ports)
	{
		if (port.asked.empty())
			continue;
		if (!m_output.Connected(port.output))
		{
			End(port, MidiReply::Lost);
			continue;
		}
		Asked &asked = port.asked.front();
		if (!asked.sent)
			Send(port, now);
		if (!asked.since)
			continue;

		// Kept, as what was coming may be whole by the next look and then tells no more when it came.
		if (const std::optional<MidiComing> coming = m_input.Coming(port.input))
			asked.since = std::max(*asked.since, coming->at);
		if (now - *asked.since < asked.question.wait)
			continue;
		if (asked.answered || --asked.question.tries == 0)
			End(port, MidiReply::Nothing);
		else
			Send(port, now);
	}

	// One that is told may ask or stop another, which is told of in the next.
	for (const std::function<void()> &told : std::exchange(m_told, {}))
		told();
}


MidiExchange::Port &MidiExchange::At(std::uint32_t port)
{
	if (port >= m_ports.size())
		throw std::invalid_argument{"MIDI: there is no such port"};
	return m_ports[port];
}


const MidiExchange::Port &MidiExchange::At(std::uint32_t port) const
{
	return const_cast<MidiExchange *>(this)->At(port);
}


// Gives the message to whoever asked for it, or to whoever hears the rest.
void MidiExchange::Hear(MidiMessage message)
{
	const auto port = std::ranges::find(m_ports, message.port, &Port::input);
	if (port == m_ports.end())
		return;
	message.port = static_cast<std::uint32_t>(port - m_ports.begin());
	if (!port->asked.empty() && port->asked.front().sent && port->asked.front().asks)
	{
		Asked &asked = port->asked.front();
		const MidiQuestion &question = asked.question;
		const std::optional<std::size_t> last = Which(message.bytes, question.last);
		const std::optional<std::size_t> more = Which(message.bytes, question.more);
		if (last || more)
		{
			const std::size_t which = last ? *last : CheckBeginnings(question.last) + *more;
			asked.answered = true;

			// From now, as the message's own time is its first byte's, and a long one is half a minute
			// in coming.
			asked.since = m_now;
			const MidiReply reply = last ? MidiReply::Last : MidiReply::More;
			m_told.emplace_back([replied = asked.replied, reply, which, answer = std::move(message)]
			                    { replied(reply, which, answer); });
			if (last)
				port->asked.pop_front();
			return;
		}
	}
	if (m_heard)
		m_told.emplace_back([this, heard = std::move(message)] { m_heard(heard); });
}


void MidiExchange::Send(Port &port, Clock::time_point now)
{
	Asked &asked = port.asked.front();
	asked.sent = true;
	asked.since.reset();
	if (asked.question.message.front() != kExclusive)
	{
		m_output.Send({.at = now, .port = port.output, .bytes = asked.question.message});
		asked.since = now;
		return;
	}
	asked.exclusive = m_output.SendExclusive(
	    port.output, asked.question.message,
	    [this, number = asked.number](MidiEnd how, Clock::time_point at) { Went(number, how, at); });
}


// A message has been sent, or was stopped or lost.
void MidiExchange::Went(std::uint64_t number, MidiEnd how, Clock::time_point at)
{
	for (Port &port : m_ports)
		if (!port.asked.empty() && port.asked.front().number == number)
		{
			if (!port.asked.front().asks)
			{
				m_told.emplace_back(
				    [ended = std::move(port.asked.front().ended), how, at]
				    {
					    if (ended)
						    ended(how, at);
				    });
				port.asked.pop_front();
				return;
			}
			if (how == MidiEnd::Lost)
				return End(port, MidiReply::Lost);
			port.asked.front().since = std::max(port.asked.front().since.value_or(at), at);
			port.asked.front().exclusive = 0;
			return;
		}
}


// The first of the port's questions has ended with no answer.
void MidiExchange::End(Port &port, MidiReply reply)
{
	if (!port.asked.front().asks)
		return Went(port.asked.front().number, MidiEnd::Lost, Clock::now());
	m_told.emplace_back([replied = std::move(port.asked.front().replied), reply]
	                    { replied(reply, 0, {}); });
	port.asked.pop_front();
}
} // namespace Jettison::Input
