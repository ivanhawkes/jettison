#include "MidiSender.h"

#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <thread>

#include <jettison/core/Log.h>
#include <jettison/input/MidiOutput.h>
#include <jettison/platform/Crash.h>

namespace Jettison::Input
{
namespace
{
constexpr Core::Category kMidi{"midi"};

// How often a second the kernel looks at what is due, its most: 0.16 ms is then the latest a message
// goes but for what holds an interrupt up. Unasked it is 1000.
constexpr unsigned kLooksASecond = 6250;

// Of what the kernel holds, kept for what lets notes go.
constexpr std::size_t kSpare = 500;

// How long the last releases may take to go to the ports' drivers, which is at once but for a kernel
// that is just then at the queue on another core.
constexpr std::chrono::milliseconds kLongestEnd{100};

constexpr std::size_t kWrittenAtOnce = 64;

constexpr std::uint8_t kExclusiveEnd = 0xF7;

std::atomic<MidiSender *> g_sender{nullptr};


constexpr std::uint16_t Packed(MidiClient::Address address)
{
	return static_cast<std::uint16_t>(address.first << 8 | address.second);
}


snd_seq_real_time QueueTime(std::chrono::nanoseconds at)
{
	const auto whole =
	    std::chrono::duration_cast<std::chrono::seconds>(std::max(at, std::chrono::nanoseconds{0}));
	return {
	    static_cast<unsigned>(whole.count()),
	    static_cast<unsigned>((std::max(at, std::chrono::nanoseconds{0}) - whole).count())};
}
} // namespace


MidiSender::MidiSender()
{
	Platform::AtSuddenEnd(OnSuddenEnd);
	MidiSender *none = nullptr;
	if (!g_sender.compare_exchange_strong(none, this))
		throw std::logic_error{"MIDI: there is an output already, and one has all the ports"};
}


MidiSender::~MidiSender()
{
	LetGo();
	const Clock::time_point end = Clock::now() + kLongestEnd;
	snd_seq_client_pool pool{};
	pool.client = m_client.Own().client;
	while (::ioctl(m_client.Descriptor(), SNDRV_SEQ_IOCTL_GET_CLIENT_POOL, &pool) == 0 &&
	       pool.output_free < pool.output_pool && Clock::now() < end)
		std::this_thread::sleep_for(std::chrono::milliseconds{1});
	g_sender = nullptr;

	// As the client goes, each port's driver waits until what it was given is out.
}


std::vector<std::string> MidiSender::Ports() const
{
	std::vector<std::string> names;
	for (MidiClient::Port &port : m_client.Find())
		names.push_back(std::move(port.name));
	return names;
}


void MidiSender::Open(std::string name, std::uint32_t port)
{
	if (m_began == Clock::time_point{})
	{
		m_client.StartQueue(kLooksASecond);
		m_began = m_client.QueueBegan();
	}
	m_wanted.emplace_back(std::move(name), port);
	JoinAll();
}


void MidiSender::JoinAll()
{
	for (const MidiClient::Port &port : m_client.Find())
	{
		const auto wanted =
		    std::ranges::find(m_wanted, port.name, &std::pair<std::string, std::uint32_t>::first);
		const auto at = [](std::uint16_t address)
		{ return [address](const Target &target) { return target.address == address; }; };
		if (wanted == m_wanted.end() || std::ranges::any_of(m_targets, at(Packed(port.address))))
			continue;
		const auto target = std::ranges::find_if(m_targets, at(0));
		if (target == m_targets.end())
		{
			Core::Log(
			    Core::Severity::Warning, kMidi, "MIDI port '{}' is not sent to: {} are already",
			    port.name, m_targets.size());
			continue;
		}
		if (!m_client.Join(port))
			continue;
		target->port = wanted->second;
		target->joined = ++m_joined;
		target->address = Packed(port.address);
	}
}


void MidiSender::Leave(Target &target)
{
	Core::Log(Core::Severity::Info, kMidi, "A MIDI port has gone; it is sent to again when it is back");

	// Or the kernel gives it to whatever has that address next, which may be the same, turned on again.
	if (!m_ended)
	{
		const std::uint16_t address = target.address;
		snd_seq_remove_events waiting{};
		waiting.remove_mode = SNDRV_SEQ_REMOVE_OUTPUT | SNDRV_SEQ_REMOVE_DEST;
		waiting.queue = static_cast<unsigned char>(m_client.Queue());
		waiting.dest = {static_cast<unsigned char>(address >> 8), static_cast<unsigned char>(address)};
		m_client.Control(SNDRV_SEQ_IOCTL_REMOVE_EVENTS, &waiting, "taking messages back");
	}
	target.address = 0;
	for (std::atomic<std::uint64_t> &word : target.sounding)
		word = 0;
	target.within = false;
	for (Target &other : m_targets)
		if (other.address != 0 && other.port == target.port)
			other.joined = ++m_joined;
}


void MidiSender::Look()
{
	std::array<snd_seq_event, kWrittenAtOnce> events;
	for (;;)
	{
		const ssize_t count = ::read(m_client.Descriptor(), events.data(), sizeof(events));
		if (count < 0 && errno == ENOSPC)
		{
			// More came and went than the kernel holds: all is looked for anew.
			for (Target &target : m_targets)
				if (target.address != 0)
					Leave(target);
			JoinAll();
			continue;
		}
		if (count <= 0)
			return;
		for (const snd_seq_event &event :
		     std::span{events}.first(static_cast<std::size_t>(count) / sizeof(snd_seq_event)))
		{
			if (event.type == SNDRV_SEQ_EVENT_PORT_START)
				JoinAll();
			else if (event.type == SNDRV_SEQ_EVENT_PORT_EXIT)
			{
				const std::uint16_t gone = Packed({event.data.addr.client, event.data.addr.port});
				for (Target &target : m_targets)
					if (target.address == gone)
						Leave(target);
			}
		}
	}
}


std::uint64_t MidiSender::Joined(std::uint32_t port) const
{
	std::uint64_t joined = 0;
	for (const Target &target : m_targets)
		if (target.address != 0 && target.port == port)
			joined = std::max(joined, target.joined);
	return joined;
}


std::size_t MidiSender::Room() const
{
	const auto targets =
	    std::ranges::count_if(m_targets, [](const Target &target) { return target.address != 0; });
	return (MidiClient::kHeld - kSpare) /
	       static_cast<std::size_t>(std::max<std::ptrdiff_t>(targets, 1));
}


void MidiSender::Give(std::uint32_t port, MidiKind kind, std::span<const MidiTimed> messages)
{
	std::vector<snd_seq_event> events;
	for (const MidiTimed &message : messages)
	{
		std::optional<snd_seq_event> event = EventOf(message.bytes);
		if (!event)
			continue;
		event->tag = static_cast<char>(kind);
		for (const Target &target : m_targets)
			if (target.address != 0 && target.port == port)
				events.push_back(Addressed(*event, target.address, message.at - m_began));
	}
	if (!m_ended && !Write(events))
		Core::Log(
		    Core::Severity::Error, kMidi, "The MIDI sequencer did not take a message: {}",
		    Core::ErrnoText());
}


std::size_t MidiSender::CellsOf(std::size_t bytes)
{
	// One for the event, and its bytes in as many more of the same size as they fill.
	return 1 + (bytes + sizeof(snd_seq_event) - 1) / sizeof(snd_seq_event);
}


bool MidiSender::GivePiece(std::uint32_t port, const MidiTimed &piece)
{
	if (m_ended)
		return true;

	// Asked first, so that of two instruments of one name none has a piece twice.
	snd_seq_client_pool pool{};
	pool.client = m_client.Own().client;
	m_client.Control(SNDRV_SEQ_IOCTL_GET_CLIENT_POOL, &pool, "asking for room");
	const auto targets = std::ranges::count_if(
	    m_targets, [&](const Target &target) { return target.address != 0 && target.port == port; });
	if (static_cast<std::size_t>(pool.output_free) <
	    static_cast<std::size_t>(targets) * CellsOf(piece.bytes.size()))
		return false;
	for (const Target &target : m_targets)
		if (target.address != 0 && target.port == port &&
		    !WritePiece(target.address, piece.at - m_began, piece.bytes))
			Core::Log(
			    Core::Severity::Error, kMidi, "The MIDI sequencer did not take a message: {}",
			    Core::ErrnoText());
	return true;
}


void MidiSender::TakeBack(MidiKind kind, Clock::time_point from, std::optional<std::uint32_t> port)
{
	snd_seq_remove_events which{};
	which.remove_mode =
	    SNDRV_SEQ_REMOVE_OUTPUT | SNDRV_SEQ_REMOVE_TIME_AFTER | SNDRV_SEQ_REMOVE_TAG_MATCH;
	which.time.time = QueueTime(from - m_began);
	which.queue = static_cast<unsigned char>(m_client.Queue());
	which.tag = static_cast<char>(kind);
	if (m_ended)
		return;
	if (!port)
		return m_client.Control(SNDRV_SEQ_IOCTL_REMOVE_EVENTS, &which, "taking messages back");
	which.remove_mode |= SNDRV_SEQ_REMOVE_DEST;
	for (const Target &target : m_targets)
		if (const std::uint16_t address = target.address; address != 0 && target.port == *port)
		{
			which.dest = {
			    static_cast<unsigned char>(address >> 8), static_cast<unsigned char>(address)};
			m_client.Control(SNDRV_SEQ_IOCTL_REMOVE_EVENTS, &which, "taking messages back");
		}
}


void MidiSender::SetWithin(std::uint32_t port, bool within)
{
	for (Target &target : m_targets)
		if (target.address != 0 && target.port == port)
			target.within = within;
}


void MidiSender::SetSounding(std::uint32_t port, const MidiSounding &sounding)
{
	for (Target &target : m_targets)
		if (target.address != 0 && target.port == port)
			for (std::size_t word = 0; word < MidiSounding::kWords; ++word)
				target.sounding[word] = sounding.words[word];
}

// --- What follows runs inside a signal's handler too. ---


snd_seq_event MidiSender::Addressed(
    snd_seq_event event, std::uint16_t address, std::chrono::nanoseconds at) const noexcept
{
	event.flags = SNDRV_SEQ_TIME_STAMP_REAL | SNDRV_SEQ_TIME_MODE_ABS;
	event.queue = static_cast<unsigned char>(m_client.Queue());
	event.time.time = QueueTime(at);
	event.source = m_client.Own();
	event.dest = {static_cast<unsigned char>(address >> 8), static_cast<unsigned char>(address)};
	return event;
}


bool MidiSender::Write(std::span<const snd_seq_event> events) const noexcept
{
	while (!events.empty())
	{
		const ssize_t count = ::write(m_client.Descriptor(), events.data(), events.size_bytes());
		if (count < 0 && errno == EINTR)
			continue;
		if (count <= 0)
			return false;
		events = events.subspan(static_cast<std::size_t>(count) / sizeof(snd_seq_event));
	}
	return true;
}


bool MidiSender::WritePiece(
    std::uint16_t address, std::chrono::nanoseconds at,
    std::span<const std::uint8_t> bytes) const noexcept
{
	// The bytes come after their event, and are written with it.
	std::array<std::uint8_t, sizeof(snd_seq_event) + kMostMidiPiece> written;
	if (bytes.size() > kMostMidiPiece)
		return false;
	snd_seq_event event{};
	event.type = SNDRV_SEQ_EVENT_SYSEX;
	event.tag = static_cast<char>(MidiKind::Exclusive);
	event = Addressed(event, address, at);
	event.flags |= SNDRV_SEQ_EVENT_LENGTH_VARIABLE;
	event.data.ext.len = static_cast<unsigned>(bytes.size());
	std::memcpy(written.data(), &event, sizeof(event));
	std::memcpy(written.data() + sizeof(event), bytes.data(), bytes.size());
	ssize_t count = -1;
	do
		count = ::write(m_client.Descriptor(), written.data(), sizeof(event) + bytes.size());
	while (count < 0 && errno == EINTR);
	return count > 0;
}


void MidiSender::LetGo() const noexcept
{
	snd_seq_remove_events all{};
	all.remove_mode = SNDRV_SEQ_REMOVE_OUTPUT;
	(void)::ioctl(m_client.Descriptor(), SNDRV_SEQ_IOCTL_REMOVE_EVENTS, &all);

	// Not at once but as if they had been due from the first, so that one the kernel is just then
	// sending goes before them.
	std::array<snd_seq_event, kWrittenAtOnce> events;
	std::size_t count = 0;
	for (const Target &target : m_targets)
	{
		const std::uint16_t address = target.address;
		if (address == 0)
			continue;
		if (target.within)
			(void)WritePiece(address, {}, std::span{&kExclusiveEnd, 1});
		for (std::size_t word = 0; word < MidiSounding::kWords; ++word)
			EachRelease(
			    word, target.sounding[word],
			    [&](std::span<const std::uint8_t> bytes)
			    {
				    events[count++] = Addressed(*EventOf(bytes), address, {});
				    if (count == events.size())
					    (void)Write(std::span{events}.first(std::exchange(count, 0)));
			    });
	}
	(void)Write(std::span{events}.first(count));
}


void MidiSender::OnSuddenEnd() noexcept
{
	MidiSender *const pSender = g_sender;
	if (pSender == nullptr)
		return;
	pSender->m_ended = true;
	pSender->LetGo();

	// The sequencer is left now, not as the process ends, and nothing in its descriptor's place is open
	// to another thread's writes: the drivers wait until what they were given is out, and a thread that
	// runs on strikes nothing more.
	const int nothing = ::open("/dev/null", O_RDWR | O_CLOEXEC);
	if (nothing >= 0)
		(void)::dup3(nothing, pSender->m_client.Descriptor(), O_CLOEXEC);
}
} // namespace Jettison::Input
