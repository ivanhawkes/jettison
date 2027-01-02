#include <jettison/input/MidiOutput.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <utility>

#include <jettison/core/Log.h>

#include "MidiClaim.h"
#include "MidiSender.h"
#include "MidiSounding.h"

namespace Jettison::Input
{
namespace
{
using namespace std::chrono_literals;
using Clock = MidiOutput::Clock;

constexpr Core::Category kMidi{"midi"};

// How far ahead the kernel is given what is to go: as long as a frame may take and nothing be late.
constexpr Clock::duration kAhead = 2s;

// What is due sooner than this is not taken back, for it may go meanwhile, and would be sent twice; and
// if less than so much of it is left once all is worked out anew, that is done again.
constexpr Clock::duration kGuard = 10ms;
constexpr Clock::duration kLeastGuard = 5ms;

// Worked out again, it is given so many times as long as it last took, and it is no more than so many
// times in a frame.
constexpr int kSlower = 2;
constexpr int kMostGoes = 3;

// Music that began this long ago or less is still played from its beginning, late by so much.
constexpr Clock::duration kLate = 30ms;

// A start or a continue is said this long before its first tick, as MIDI 1.0 asks, and what is set
// before a part's first note is before it too.
constexpr Clock::duration kStartAhead = 1ms;

// How far ahead pieces of a system exclusive message are given: longer than a frame, and no longer than
// it may take to change one's mind. After a longer frame the message pauses, which MIDI allows.
constexpr Clock::duration kExclusiveAhead = 500ms;

// How much of what the kernel holds such pieces may take, on all ports together: a third of what the
// messages with their own times have. It is four cables' worth of the time above.
constexpr std::size_t kExclusiveCells = 500;

// A part's notes are kept waiting so long by such a message, and by a longer one the part stands.
constexpr Clock::duration kLongestWait = 50ms;

// What is left free on the cable before a tick, since the kernel sends each at its next look.
constexpr Clock::duration kBeforeTick = 300us;

constexpr std::uint8_t kExclusive = 0xF0;
constexpr std::uint8_t kExclusiveEnd = 0xF7;
constexpr std::uint8_t kRealTime = 0xF8;

constexpr double kTicksPerCrotchet = 24.0;
constexpr std::int64_t kTicksPerSongPosition = 6;
constexpr std::int64_t kMostSongPosition = (1 << 14) - 1;
constexpr double kSecondsPerMinute = 60.0;

// A place this far from where the music was going is a jump, in crotchets: half a tick, since whoever
// follows by when the ticks come takes more for one that was lost.
constexpr double kJump = 0.5 / kTicksPerCrotchet;

// What a place may be out by and be a tick's still, in ticks.
constexpr double kNear = 1e-6;

constexpr std::uint8_t kSongPosition = 0xF2;
constexpr std::uint8_t kTick = 0xF8;
constexpr std::uint8_t kStart = 0xFA;
constexpr std::uint8_t kContinue = 0xFB;
constexpr std::uint8_t kStop = 0xFC;

constexpr std::size_t kMostBytes = 3;


// How long a message is by its status byte, 0 for one that is not sent.
std::size_t LengthOf(std::uint8_t status)
{
	switch (status & 0xF0)
	{
		case 0x80:
		case 0x90:
		case 0xA0:
		case 0xB0:
		case 0xE0: return 3;
		case 0xC0:
		case 0xD0: return 2;
		default: break;
	}
	switch (status)
	{
		case 0xF2: return 3;
		case 0xF1:
		case 0xF3: return 2;
		case 0xF6:
		case 0xF8:
		case 0xFA:
		case 0xFB:
		case 0xFC:
		case 0xFE:
		case 0xFF: return 1;
		default: return 0;
	}
}


constexpr std::uint8_t kStatusBit = 0x80;


bool IsStatus(std::uint8_t byte)
{
	return (byte & kStatusBit) != 0;
}


void CheckShort(std::span<const std::uint8_t> bytes)
{
	if (bytes.empty() || bytes.size() != LengthOf(bytes[0]) ||
	    std::ranges::any_of(bytes.subspan(1), IsStatus))
		throw std::invalid_argument{
		    "MIDI: what is sent is one whole message, and a system exclusive one by SendExclusive"};
}


void CheckExclusive(std::span<const std::uint8_t> bytes)
{
	if (bytes.size() < 2 || bytes.front() != kExclusive || bytes.back() != kExclusiveEnd ||
	    std::ranges::any_of(bytes.subspan(1, bytes.size() - 2), IsStatus))
		throw std::invalid_argument{
		    "MIDI: a system exclusive message is from an F0 to an F7, with data bytes alone between"};
}


// A message's bytes, none for a mark of where a port is alone.
struct Bytes
{
	std::array<std::uint8_t, kMostBytes> bytes{};
	std::uint8_t count{0};

	Bytes() = default;

	explicit Bytes(std::span<const std::uint8_t> from) : count{static_cast<std::uint8_t>(from.size())}
	{
		std::ranges::copy(from, bytes.begin());
	}


	std::span<const std::uint8_t> All() const
	{
		return std::span{bytes}.first(count);
	}
};


Bytes One(std::uint8_t status)
{
	return Bytes{std::array{status}};
}


// Where a port is in the music, after what it was given up to some time.
struct Stage
{
	// Its part: which one, by its number, and the next of its messages.
	bool plays{false};
	std::uint64_t part{0};
	std::size_t next{0};

	// Its clock: the next tick, the one the gear is started at, and whether it was.
	bool ticks{false};
	bool started{false};
	std::int64_t tick{0};
	std::int64_t begins{0};
};

// What moves a port's stage on.
enum class Mover : std::uint8_t
{
	Part,
	Clock
};

// A message the kernel has been given, and maybe sent; and where its port then is, for the music's.
struct Given
{
	Clock::time_point at;
	Bytes bytes;
	Stage after{};
	Mover by{Mover::Part};
};

// A system exclusive message that waits its turn or goes.
struct Exclusive
{
	std::uint64_t number{0};
	std::vector<std::uint8_t> bytes;
	MidiOutput::Ended ended;
};

// A run of its bytes, and when what comes after may go.
struct Piece
{
	Clock::time_point at;
	std::size_t from{0};
	std::size_t count{0};
	Clock::time_point next;
};

// Where a port is in the first of its system exclusive messages. Nothing but the clock goes between its
// beginning and its end, which is known once all its pieces are given.
struct Going
{
	bool goes{false};
	Clock::time_point begins;
	std::optional<Clock::time_point> ends{};
	Clock::time_point next;
	std::size_t given{0};


	Clock::time_point Ends() const
	{
		return ends.value_or(Clock::time_point::max());
	}


	// Just as it begins there is still room before its first byte.
	bool Holds(Clock::time_point at) const
	{
		return goes && at > begins && at < Ends();
	}


	bool Long() const
	{
		return goes && (!ends || *ends - begins > kLongestWait);
	}
};


// Since when the music has gone on as it does at a time, without a jump or a stand, but no longer ago
// than is still to be made up for.
Clock::time_point Began(const Time::MusicClock &music, Clock::time_point time)
{
	Clock::time_point began = time - kLate;
	std::optional<Clock::time_point> change = music.ChangeAfter(began - 1ns);
	for (; change && *change <= time; change = music.ChangeAfter(*change))
	{
		const std::optional<double> before = music.PlaceAt(*change - 1ns);
		if (!before || music.TempoAt(*change - 1ns) == 0.0 ||
		    std::abs(*music.PlaceAt(*change) - *before) > kJump)
			began = *change;
	}
	return std::min(began, time);
}
} // namespace


struct MidiOutput::Port
{
	std::string name;
	std::uint64_t joined{0};

	Clock::duration delay{0};
	std::uint64_t partNumber{0};
	std::vector<MidiPartMessage> part{};

	// Where in it each controller, programme, pressure and bend is set, by its status and the
	// controller's number: the last before a place is found without reading all that comes before it.
	std::map<std::pair<std::uint8_t, std::uint8_t>, std::vector<std::size_t>> sets{};
	std::optional<MidiClaim> clock{};

	// The delay the music was last given with, and up to when it was.
	Clock::duration givenDelay{0};
	Clock::time_point until{};

	// In the order of their times: the music's, those of a time of their own, and of these the ones
	// that are too far ahead to be given yet.
	std::deque<Given> music{};
	std::multimap<Clock::time_point, Bytes> own{};
	std::multimap<Clock::time_point, Bytes> waiting{};

	// What the kernel is to be given next, after so many of the music's: the rest are then taken back.
	std::size_t kept{0};
	std::vector<Given> fresh{};
	Clock::time_point freshUntil{};

	// The system exclusive messages to go, the first maybe going; its pieces that were given, how many
	// bytes of it have gone, and when the next may begin.
	MidiPace pace{};
	std::deque<Exclusive> exclusives{};
	Going going{};
	std::deque<Piece> pieces{};
	std::size_t goneBytes{0};
	Clock::time_point notBefore{};
	// Whether it is to be stopped, and whether its end has been given for that.
	bool stops{false};
	bool stopped{false};

	// The instrument went in the middle of one, and waits for its end.
	bool owesEnd{false};

	// What of it the kernel is to be given next, after so many of its pieces.
	std::size_t keptPieces{0};
	std::vector<Piece> freshPieces{};
	Going freshGoing{};


	bool Starts(Clock::time_point by) const
	{
		return !going.goes && !exclusives.empty() && notBefore <= by;
	}


	// Where it is after the last of the music's that has gone, and what sounds by that and by the
	// others.
	Stage gone{};
	MidiSounding musicSounds{};
	MidiSounding ownSounds{};
};


MidiOutput::MidiOutput() = default;


MidiOutput::MidiOutput(
    std::function<void(const MidiMessage &)> gone, std::function<Clock::time_point()> clock)
    : m_gone{std::move(gone)}, m_alone{true}, m_clock{std::move(clock)}
{
}


void MidiOutput::Tell(std::function<void(const MidiMessage &)> gone)
{
	m_gone = std::move(gone);
}


MidiOutput::~MidiOutput()
{
	if (!m_gone)
		return;
	if (m_clock)
		m_now = std::max(m_now, m_clock());
	for (std::uint32_t number = 0; number < m_ports.size(); ++number)
	{
		Settle(number);
		if (const Port &port = *m_ports[number]; port.goneBytes != 0)
		{
			std::vector<std::uint8_t> bytes = port.exclusives.front().bytes;
			bytes.resize(port.goneBytes);
			bytes.push_back(kExclusiveEnd);
			m_gone({.at = port.going.begins, .port = number, .bytes = std::move(bytes)});
		}
		MidiSounding sounds = m_ports[number]->musicSounds;
		sounds.Add(m_ports[number]->ownSounds);
		for (std::size_t word = 0; word < MidiSounding::kWords; ++word)
			EachRelease(
			    word, sounds.words[word], [&](std::span<const std::uint8_t> bytes)
			    { m_gone({.at = m_now, .port = number, .bytes = {bytes.begin(), bytes.end()}}); });
	}
}


std::vector<std::string> MidiOutput::Ports()
{
	const MidiSender *pSender = Sender();
	return pSender != nullptr ? pSender->Ports() : std::vector<std::string>{};
}


std::uint32_t MidiOutput::Open(std::string_view name)
{
	const auto known = std::ranges::find(
	    m_ports, name, [](const auto &pPort) -> const std::string & { return pPort->name; });
	const auto number = static_cast<std::uint32_t>(known - m_ports.begin());
	if (known != m_ports.end())
		return number;
	MidiSender *pSender = Sender();
	m_ports.emplace_back(std::make_unique<Port>())->name = name;
	if (pSender != nullptr)
	{
		pSender->Open(std::string{name}, number);
		m_ports.back()->joined = pSender->Joined(number);
	}
	else if (m_alone)
		m_ports.back()->joined = 1;
	m_changed = true;
	if (!Connected(number))
		Core::Log(
		    Core::Severity::Warning, kMidi, "No MIDI port '{}'{}", name,
		    m_pSender ? " yet: it is sent to once it is plugged in" : ": the machine has no MIDI");
	return number;
}


bool MidiOutput::Connected(std::uint32_t port) const
{
	return port < m_ports.size() && m_ports[port]->joined != 0;
}


void MidiOutput::SetDelay(std::uint32_t port, Clock::duration delay)
{
	m_changed = m_changed || At(port).delay != delay;
	At(port).delay = delay;
}


void MidiOutput::SetPart(std::uint32_t port, std::vector<MidiPartMessage> part)
{
	for (const MidiPartMessage &message : part)
	{
		CheckShort(message.bytes);
		if (!std::isfinite(message.place))
			throw std::invalid_argument{"MIDI: a part's message has a place that is no number"};
	}
	std::ranges::stable_sort(part, {}, &MidiPartMessage::place);
	Port &played = At(port);
	played.sets.clear();
	for (std::size_t index = 0; index < part.size(); ++index)
	{
		const std::vector<std::uint8_t> &bytes = part[index].bytes;
		const int kind = bytes[0] & 0xF0;
		if (kind >= 0xB0 && kind <= 0xE0)
			played.sets[{bytes[0], kind == 0xB0 ? bytes[1] : std::uint8_t{0}}].push_back(index);
	}
	played.part = std::move(part);
	++played.partNumber;
	m_changed = true;
}


void MidiOutput::SendClock(std::uint32_t port, bool on)
{
	Port &led = At(port);
	if (led.clock.has_value() == on)
		return;
	if (on)
		led.clock.emplace(led.name, MidiClock::Led);
	else
		led.clock.reset();
	m_changed = true;
}


void MidiOutput::Send(MidiMessage message)
{
	CheckShort(message.bytes);
	Port &port = At(message.port);
	if (port.joined == 0)
		return;
	if (m_clock)
		m_now = std::max(m_now, m_clock());
	port.waiting.emplace(std::max(m_now, message.at + port.delay), Bytes{message.bytes});
	GiveOwn(message.port);
}


void MidiOutput::Check(std::span<const std::uint8_t> bytes)
{
	if (!bytes.empty() && bytes.front() == kExclusive)
		CheckExclusive(bytes);
	else
		CheckShort(bytes);
}


std::uint64_t MidiOutput::SendExclusive(
    std::uint32_t number, std::vector<std::uint8_t> bytes, Ended ended)
{
	CheckExclusive(bytes);
	Port &port = At(number);
	port.exclusives.push_back({++m_exclusives, std::move(bytes), std::move(ended)});
	if (port.joined == 0)
		EndExclusive(port, port.exclusives.size() - 1, MidiEnd::Lost, m_now);
	return m_exclusives;
}


std::optional<MidiProgress> MidiOutput::Progress(std::uint64_t exclusive) const
{
	for (const std::unique_ptr<Port> &pPort : m_ports)
		for (const Exclusive &message : pPort->exclusives)
			if (message.number == exclusive)
				return MidiProgress{
				    &message == &pPort->exclusives.front() ? pPort->goneBytes : 0,
				    message.bytes.size()};
	return std::nullopt;
}


void MidiOutput::StopExclusive(std::uint64_t exclusive)
{
	for (const std::unique_ptr<Port> &pPort : m_ports)
		for (std::size_t index = 0; index < pPort->exclusives.size(); ++index)
		{
			if (pPort->exclusives[index].number != exclusive)
				continue;
			if (index > 0 || !pPort->going.goes)
				return EndExclusive(*pPort, index, MidiEnd::Stopped, m_now);
			pPort->stops = true;
			m_changed = true;
			return;
		}
}


void MidiOutput::SetPace(std::uint32_t port, MidiPace pace)
{
	if (pace.piece == 0 || pace.piece > kMostMidiPiece ||
	    pace.every < std::chrono::nanoseconds{static_cast<std::int64_t>(pace.piece)} ||
	    pace.between < 0ns)
		throw std::invalid_argument{"MIDI: no port is sent to at such a pace"};
	At(port).pace = pace;
}


void MidiOutput::Update(const Time::MusicClock &music, Clock::time_point now)
{
	m_now = std::max(m_now, now);
	if (m_clock)
		m_now = std::max(m_now, m_clock());
	if (m_pSender)
		m_pSender->Look();
	for (std::uint32_t number = 0; number < m_ports.size(); ++number)
	{
		Port &port = *m_ports[number];
		const std::uint64_t joined = m_pSender ? m_pSender->Joined(number) : port.joined;
		if (joined != port.joined)
			Rejoin(number, joined);
		SettleExclusive(number);
		Settle(number);
	}

	// All is worked out first, so that hardly a moment passes between the taking back and the giving.
	bool changed =
	    m_changed || !(music == m_music) ||
	    std::ranges::any_of(m_ports, [&](const auto &pPort) { return pPort->Starts(m_now + kGuard); });
	const auto busy = static_cast<std::size_t>(
	    std::ranges::count_if(m_ports, [](const auto &pPort) { return !pPort->exclusives.empty(); }));
	const std::size_t cells =
	    (kExclusiveCells - std::min(CellsTaken(), kExclusiveCells)) / std::max<std::size_t>(busy, 1);
	Clock::duration took{0};
	bool late = false;
	for (int go = 0; go == 0 || (late && go < kMostGoes); ++go)
	{
		if (m_clock)
			m_now = std::max(m_now, m_clock());
		const auto cut = [&] { m_cut = std::max(m_now + kGuard + took * kSlower, m_cut + 1ns); };
		if (changed)
			cut();
		bool ends = false;
		for (const std::unique_ptr<Port> &pPort : m_ports)
		{
			PlanExclusive(*pPort, cells);
			ends = ends || pPort->freshGoing.ends != pPort->going.ends;
		}

		// What waits for a message may be given once it is known when that ends.
		if (ends && !std::exchange(changed, true))
			cut();
		for (const std::unique_ptr<Port> &pPort : m_ports)
			if (pPort->joined != 0)
				Plan(*pPort, music, changed);
		if (changed && m_clock)
		{
			const Clock::time_point done = m_clock();
			took = done - m_now;
			late = done > m_cut - kLeastGuard;
		}
	}
	if (late && !std::exchange(m_saidLate, true))
		Core::Log(
		    Core::Severity::Warning, kMidi,
		    "What is to be sent took {} to work out, too long to give it: what was given goes on",
		    std::chrono::round<std::chrono::milliseconds>(took));
	bool refused = false;
	if (changed && !late && m_pSender)
		m_pSender->TakeBack(MidiKind::Music, m_cut);
	for (std::uint32_t number = 0; number < m_ports.size(); ++number)
		if (m_ports[number]->joined != 0)
		{
			if (!late)
			{
				refused = !GiveExclusive(number) || refused;
				GiveMusic(number);
			}
			GiveOwn(number);
			TellSounding(number);
		}

	// What was not given is worked out again in the next frame.
	if (!late)
	{
		m_music = music;
		m_changed = refused;
	}
	for (const std::function<void()> &ended : std::exchange(m_ended, {}))
		ended();
}


MidiOutput::Port &MidiOutput::At(std::uint32_t port)
{
	if (port >= m_ports.size())
		throw std::invalid_argument{"MIDI: there is no such port to send to"};
	return *m_ports[port];
}


MidiSender *MidiOutput::Sender()
{
	if (!m_pSender && !m_alone)
	{
		try
		{
			m_pSender = std::make_unique<MidiSender>();
			m_clock = &Clock::now;
		}
		catch (const std::system_error &error)
		{
			// Not a warning: a machine need not have MIDI, and Open says so where it was asked for.
			Core::Log(Core::Severity::Debug, kMidi, "No MIDI: {}", error.what());
		}
	}
	return m_pSender.get();
}


// Takes what has gone by now off what waits, or what had before a time.
void MidiOutput::Settle(std::uint32_t number, Clock::time_point before)
{
	Port &port = *m_ports[number];
	const auto gone = [&](Clock::time_point at, const Bytes &bytes, MidiSounding &sounds)
	{
		sounds.Hear(bytes.All());
		if (m_gone && bytes.count != 0)
			m_gone({.at = at, .port = number, .bytes = {bytes.All().begin(), bytes.All().end()}});
	};
	for (;;)
	{
		const bool music =
		    !port.music.empty() && port.music.front().at <= m_now && port.music.front().at < before;
		const bool own =
		    !port.own.empty() && port.own.begin()->first <= m_now && port.own.begin()->first < before;
		if (music && (!own || port.music.front().at <= port.own.begin()->first))
		{
			gone(port.music.front().at, port.music.front().bytes, port.musicSounds);
			port.gone = port.music.front().after;
			port.music.pop_front();
		}
		else if (own)
		{
			gone(port.own.begin()->first, port.own.begin()->second, port.ownSounds);
			port.own.erase(port.own.begin());
		}
		else
			return;
	}
}


// Works out what the port is to be given: what comes after what it has, or anew from the cut on.
void MidiOutput::Plan(Port &port, const Time::MusicClock &music, bool changed) const
{
	port.fresh.clear();
	port.kept = port.music.size();
	Clock::time_point from = port.until;

	// Nothing was given for longer than it was given ahead: the gear is told anew where the music is.
	const bool dry = port.until + kLate < m_now;
	if (changed)
	{
		port.kept = static_cast<std::size_t>(
		    std::ranges::lower_bound(port.music, m_cut, {}, &Given::at) - port.music.begin());
		from = m_cut;
	}
	const auto last = [&]() -> const Given *
	{
		return !port.fresh.empty() ? &port.fresh.back()
		       : port.kept > 0     ? &port.music[port.kept - 1]
		                           : nullptr;
	};
	Stage stage = last() != nullptr ? last()->after : port.gone;
	if (from < m_now)
		from = m_now + kGuard;
	const Clock::time_point floor = from;
	const Going &going = port.freshGoing;
	std::array<Clock::time_point, 2> least{floor, floor};
	const auto put = [&](Clock::time_point at, const Bytes &bytes, Mover by = Mover::Part)
	{
		// Only what MIDI lets into a system exclusive message does not wait for its end.
		Clock::time_point &before = least[static_cast<std::size_t>(by)];
		at = std::max(at, before);
		if (going.Holds(at) && (by == Mover::Part || bytes.bytes[0] == kSongPosition))
			at = going.Ends();
		before = at;
		port.fresh.push_back({at, bytes, stage, by});
	};

	const auto stopPart = [&](Clock::time_point at)
	{
		if (!std::exchange(stage.plays, false))
			return;
		MidiSounding sounds = port.musicSounds;
		for (std::size_t index = 0; index < port.kept; ++index)
			sounds.Hear(port.music[index].bytes.All());
		for (const Given &given : port.fresh)
			sounds.Hear(given.bytes.All());

		// The clock is not the part's to stop.
		sounds.Hear(One(kStop).All());
		put(at, {});
		for (std::size_t word = 0; word < MidiSounding::kWords; ++word)
			EachRelease(
			    word, sounds.words[word],
			    [&](std::span<const std::uint8_t> bytes) { put(at, Bytes{bytes}); });
	};
	const auto stopClock = [&](Clock::time_point at)
	{
		if (std::exchange(stage.ticks, false))
			put(at, std::exchange(stage.started, false) ? One(kStop) : Bytes{}, Mover::Clock);
	};

	// At the place, with all that was set before it as it was last set.
	const auto beginPart = [&](Clock::time_point at, double place)
	{
		stage.plays = true;
		stage.part = port.partNumber;
		const auto first = std::ranges::lower_bound(
		    port.part, place - kNear / kTicksPerCrotchet, {}, &MidiPartMessage::place);
		stage.next = static_cast<std::size_t>(first - port.part.begin());
		std::vector<std::size_t> set;
		set.reserve(port.sets.size());
		for (const auto &[what, indices] : port.sets)
			if (const auto past = std::ranges::lower_bound(indices, stage.next);
			    past != indices.begin())
				set.push_back(*std::prev(past));
		std::ranges::sort(set);
		put(at - kStartAhead, {});
		for (const std::size_t index : set)
			put(at - kStartAhead, Bytes{port.part[index].bytes});
	};
	const auto beginClock = [&](Clock::time_point at, double place)
	{
		stage.ticks = true;
		stage.tick = std::llround(std::ceil(place * kTicksPerCrotchet - kNear));
		const std::int64_t position =
		    (std::max<std::int64_t>(stage.tick, 0) + kTicksPerSongPosition - 1) / kTicksPerSongPosition;
		stage.begins = position * kTicksPerSongPosition;
		const std::int64_t said = std::min(position, kMostSongPosition);
		put(at - kStartAhead,
		    position == 0 ? Bytes{}
		                  : Bytes{std::array{
		                        kSongPosition, static_cast<std::uint8_t>(said & 0x7F),
		                        static_cast<std::uint8_t>(said >> 7)}},
		    Mover::Clock);
	};

	// The music at a time, in the port's own: where, and how fast; and whether it goes on there from
	// where it was just before.
	const auto enter = [&](Clock::time_point at, const std::optional<double> &was)
	{
		const std::optional<double> place = music.PlaceAt(at - port.delay);
		const bool goes = place && music.TempoAt(at - port.delay) > 0.0;
		const bool jumps = !goes || !was || std::abs(*place - *was) > kJump;
		if (jumps || stage.part != port.partNumber)
			stopPart(at);
		if (jumps || !port.clock)
			stopClock(at);
		return goes;
	};
	if (enter(from, dry ? std::nullopt : m_music.PlaceAt(from - port.givenDelay - 1ns)) &&
	    !stage.plays && !stage.ticks)
		from = Began(music, from - port.delay) + port.delay;

	const std::size_t room = Room();
	const Clock::time_point to = m_now + kAhead;
	bool full = false;
	Clock::time_point until;
	while (from < to && !full)
	{
		const Clock::time_point time = from - port.delay;
		const std::optional<Clock::time_point> change = music.ChangeAfter(time);
		Clock::time_point end = change ? std::min(to, *change + port.delay) : to;
		if (going.goes && from < going.begins)
			end = std::min(end, going.begins);
		const bool within = going.goes && from >= going.begins && from < going.Ends();
		if (within)
			end = std::min(end, going.Ends());
		if (enter(from, music.PlaceAt(time - 1ns)))
		{
			const double place = *music.PlaceAt(time);
			const double tempo = music.TempoAt(time);
			const double placeAtEnd =
			    place + std::chrono::duration<double>{end - from}.count() * tempo / kSecondsPerMinute;
			const bool stands = within && going.Long();
			if (stands)
				stopPart(from);
			if (!stage.plays && !port.part.empty() && !stands)
				beginPart(from, place);

			// Its place is said before a continue, and cannot be within the message.
			if (!stage.ticks && port.clock && (!within || place * kTicksPerCrotchet <= kNear))
				beginClock(from, place);
			for (;;)
			{
				constexpr double kNever = std::numeric_limits<double>::infinity();
				const double message =
				    stage.plays && stage.next < port.part.size() ? port.part[stage.next].place : kNever;
				const double tick =
				    stage.ticks ? static_cast<double>(stage.tick) / kTicksPerCrotchet : kNever;
				const double next = std::min(message, tick);
				if (next >= placeAtEnd)
					break;
				const Clock::time_point at =
				    from + std::chrono::round<Clock::duration>(std::chrono::duration<double>{
				               (next - place) / tempo * kSecondsPerMinute});
				if (port.kept + port.fresh.size() + port.own.size() >= room)
				{
					// The rest once some of it has gone.
					full = true;
					until = std::max(at, floor);
					break;
				}
				if (tick > message)
				{
					const Bytes bytes{port.part[stage.next].bytes};
					++stage.next;
					put(at, bytes);
					continue;
				}
				if (!stage.started && stage.tick == stage.begins)
				{
					stage.started = true;
					put(at - kStartAhead, One(stage.tick == 0 ? kStart : kContinue), Mover::Clock);
				}
				++stage.tick;
				put(at, One(kTick), Mover::Clock);
			}
		}
		from = end;
	}
	port.freshUntil = full ? until : std::max(from, floor);
	if (!going.goes)
		return;

	// What waited goes after ticks that are later in the music, and the part and the clock are each
	// where their own last message has them.
	std::ranges::stable_sort(port.fresh, {}, &Given::at);
	Stage after = port.kept > 0 ? port.music[port.kept - 1].after : port.gone;
	for (Given &given : port.fresh)
	{
		const Stage &own = given.after;
		if (given.by == Mover::Part)
		{
			after.plays = own.plays;
			after.part = own.part;
			after.next = own.next;
		}
		else
		{
			after.ticks = own.ticks;
			after.started = own.started;
			after.tick = own.tick;
			after.begins = own.begins;
		}
		given.after = after;
	}
}


// How much of what the kernel holds the pieces that have not gone take, on all ports.
std::size_t MidiOutput::CellsTaken() const
{
	std::size_t cells = 0;
	for (const std::unique_ptr<Port> &pPort : m_ports)
		for (const Piece &piece : pPort->pieces)
			cells += MidiSender::CellsOf(piece.count);
	return cells;
}


// How many messages with times of their own the kernel may hold for each port.
std::size_t MidiOutput::Room() const
{
	if (!m_pSender)
		return std::numeric_limits<std::size_t>::max();
	return m_pSender->Room() - std::min(CellsTaken(), m_pSender->Room() / 2);
}


// Works out the next pieces of the port's system exclusive message, of what the kernel may hold so much
// for: those of one that starts from the cut on, and the end of one that is stopped.
void MidiOutput::PlanExclusive(Port &port, std::size_t cells) const
{
	port.freshPieces.clear();
	port.keptPieces = port.pieces.size();
	port.freshGoing = port.going;
	Going &going = port.freshGoing;
	if (port.joined == 0 || port.exclusives.empty())
		return;
	const Clock::duration perByte = port.pace.every / static_cast<std::int64_t>(port.pace.piece);
	const std::size_t size = port.exclusives.front().bytes.size();
	if (going.goes && port.stops)
	{
		const auto kept = std::ranges::lower_bound(port.pieces, m_cut, {}, &Piece::at);
		port.keptPieces = static_cast<std::size_t>(kept - port.pieces.begin());
		const std::size_t sent =
		    port.keptPieces == 0 ? port.goneBytes : std::prev(kept)->from + std::prev(kept)->count;
		if (sent == size)
			return;
		going.given = sent;
		going.ends = port.keptPieces == 0 ? m_cut : std::max(m_cut, std::prev(kept)->next);
		if (sent == 0)
			return;
		port.freshPieces.push_back({*going.ends, sent, 1, *going.ends + perByte});
		going.ends = port.freshPieces.back().next;
		++going.given;
		return;
	}
	if (!going.goes)
	{
		if (!port.Starts(m_now + kGuard))
			return;
		going.goes = true;
		going.begins = std::max(m_cut, port.notBefore);
		going.next = going.begins + kStartAhead;
	}
	if (going.ends)
		return;
	Clock::time_point at = std::max(going.next, m_now + kGuard);
	auto tick = port.music.begin();
	std::size_t taken = 0;
	while (going.given < size && at < m_now + kExclusiveAhead)
	{
		std::size_t count = std::min(port.pace.piece, size - going.given);

		// No piece is on the cable as a tick is due.
		while (tick != port.music.end() && (tick->at < at || tick->by != Mover::Clock))
			++tick;
		if (tick != port.music.end())
		{
			const std::int64_t fits = (tick->at - at - kBeforeTick) / perByte;
			if (fits < 1)
			{
				at = tick->at + perByte;
				continue;
			}
			count = std::min(count, static_cast<std::size_t>(fits));
		}
		taken += MidiSender::CellsOf(count);
		if (m_pSender && taken > cells)
			break;
		const Clock::time_point next = at + perByte * static_cast<std::int64_t>(count);
		port.freshPieces.push_back({at, going.given, count, next});
		going.given += count;
		at = next;
	}
	going.next = at;
	if (going.given == size)
		going.ends = at;
}


// Gives the pieces. False where the kernel had no room, and the rest waits for the next Update.
bool MidiOutput::GiveExclusive(std::uint32_t number)
{
	Port &port = *m_ports[number];
	if (port.exclusives.empty())
		return true;
	Exclusive &message = port.exclusives.front();
	if (port.freshGoing.goes && !port.going.goes)
	{
		// What has a time of its own and was given is given again, to wait for the message's end.
		if (m_pSender)
		{
			m_pSender->TakeBack(MidiKind::Own, m_cut, number);
			m_pSender->SetWithin(number, true);
		}
		for (auto own = port.own.lower_bound(m_cut); own != port.own.end();)
			port.waiting.insert(port.own.extract(own++));
	}
	if (port.stops && port.freshGoing.ends && port.freshGoing.given != message.bytes.size())
	{
		port.stops = false;
		port.stopped = true;
		if (m_pSender)
			m_pSender->TakeBack(MidiKind::Exclusive, m_cut, number);
		port.pieces.resize(port.keptPieces);
		message.bytes.resize(port.freshGoing.given);
		if (!port.freshPieces.empty())
			message.bytes.back() = kExclusiveEnd;
	}
	port.going = port.freshGoing;
	for (const Piece &piece : port.freshPieces)
	{
		if (m_pSender &&
		    !m_pSender->GivePiece(
		        number, {piece.at, std::span{message.bytes}.subspan(piece.from, piece.count)}))
		{
			port.going.given = piece.from;
			port.going.next = piece.at;
			port.going.ends.reset();

			// Nothing may go by the end that it was to have.
			port.fresh.clear();
			port.freshUntil = m_cut;
			return false;
		}
		port.pieces.push_back(piece);
	}
	return true;
}


// What is to be told of one of the port's system exclusive messages, which is then no more.
void MidiOutput::EndExclusive(Port &port, std::size_t index, MidiEnd how, Clock::time_point at)
{
	const auto ended = port.exclusives.begin() + static_cast<std::ptrdiff_t>(index);
	if (ended->ended)
		m_ended.emplace_back([tell = std::move(ended->ended), how, at] { tell(how, at); });
	port.exclusives.erase(ended);
}


// Takes off what has gone of the port's system exclusive message, and the message once it has ended.
void MidiOutput::SettleExclusive(std::uint32_t number)
{
	Port &port = *m_ports[number];
	for (; !port.pieces.empty() && port.pieces.front().next <= m_now; port.pieces.pop_front())
		port.goneBytes = port.pieces.front().from + port.pieces.front().count;
	if (!port.going.goes || port.going.Ends() > m_now)
		return;
	Settle(number, port.going.Ends());
	if (m_gone && port.goneBytes != 0)
		m_gone({.at = port.going.begins, .port = number, .bytes = port.exclusives.front().bytes});
	EndExclusive(port, 0, port.stopped ? MidiEnd::Stopped : MidiEnd::Gone, *port.going.ends);
	port.notBefore = *port.going.ends + port.pace.between;
	port.going = {};
	port.goneBytes = 0;
	port.stops = false;
	port.stopped = false;
	if (m_pSender)
		m_pSender->SetWithin(number, false);
}


// Another instrument, or the same with nothing sounding, starts with nothing known.
void MidiOutput::Rejoin(std::uint32_t number, std::uint64_t joined)
{
	Port &port = *m_ports[number];
	port.joined = joined;
	port.music.clear();
	port.own.clear();
	port.waiting.clear();
	port.gone = {};
	port.musicSounds = {};
	port.ownSounds = {};
	port.owesEnd = port.owesEnd || port.going.goes;
	port.going = {};
	port.pieces.clear();
	port.goneBytes = 0;
	port.stops = false;
	port.stopped = false;
	while (!port.exclusives.empty())
		EndExclusive(port, 0, MidiEnd::Lost, m_now);
	m_changed = true;
	if (joined == 0 || !std::exchange(port.owesEnd, false) || !m_pSender)
		return;
	m_pSender->TakeBack(MidiKind::Exclusive, m_now, number);
	(void)m_pSender->GivePiece(number, {m_now, std::span{&kExclusiveEnd, 1}});
}


void MidiOutput::GiveMusic(std::uint32_t number)
{
	Port &port = *m_ports[number];
	port.until = port.freshUntil;
	port.givenDelay = port.delay;
	port.music.resize(port.kept);
	port.music.insert(port.music.end(), port.fresh.begin(), port.fresh.end());
	if (!m_pSender || port.fresh.empty())
		return;
	TellSounding(number);
	std::vector<MidiTimed> messages;
	for (const Given &given : port.fresh)
		if (given.bytes.count != 0)
			messages.push_back({given.at, given.bytes.All()});
	m_pSender->Give(number, MidiKind::Music, messages);
}


// Gives those of a time of their own that are due before long.
void MidiOutput::GiveOwn(std::uint32_t number)
{
	Port &port = *m_ports[number];
	const std::size_t room = Room();
	std::vector<MidiTimed> messages;
	for (auto next = port.waiting.begin(); next != port.waiting.end() &&
	                                       next->first <= m_now + kAhead &&
	                                       port.music.size() + port.own.size() < room;)
	{
		const auto each = next++;
		const bool waits = port.going.Holds(each->first) && each->second.bytes[0] < kRealTime;
		if (waits && !port.going.ends)
			continue;
		auto node = port.waiting.extract(each);
		if (waits)
			node.key() = port.going.Ends();
		const auto given = port.own.insert(std::move(node));
		messages.push_back({given->first, given->second.All()});
	}
	if (!m_pSender || messages.empty())
		return;
	TellSounding(number);
	m_pSender->Give(number, MidiKind::Own, messages);
}


// Tells the sender what may sound: all that was struck and is not known to have been let go.
void MidiOutput::TellSounding(std::uint32_t number)
{
	if (!m_pSender)
		return;
	const Port &port = *m_ports[number];
	MidiSounding sounds = port.musicSounds;
	sounds.Add(port.ownSounds);
	for (const Given &given : port.music)
		sounds.Hear(given.bytes.All(), false);
	for (const auto &[at, bytes] : port.own)
		sounds.Hear(bytes.All(), false);
	m_pSender->SetSounding(number, sounds);
}
} // namespace Jettison::Input
