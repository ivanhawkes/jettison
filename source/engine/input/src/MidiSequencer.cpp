#include "MidiSequencer.h"

#include <poll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <system_error>

#include <jettison/core/Log.h>
#include <jettison/time/Clock.h>

namespace Jettison::Input
{
namespace
{
constexpr Core::Category kMidi{"midi"};

// As much as one read may bring: all that a sender's pool of events holds, the most a system exclusive
// message given in one piece can be, which is only given whole.
constexpr std::size_t kReadBytes = std::size_t{64} * 1024;

// The longest system exclusive message put together from its pieces. An instrument's whole memory is
// some hundreds of kilobytes; past this it is one whose end was lost.
constexpr std::size_t kLongestExclusive = std::size_t{1024} * 1024;

constexpr std::uint8_t kExclusive = 0xF0;
constexpr std::uint8_t kExclusiveEnd = 0xF7;

using Clock = std::chrono::steady_clock;
} // namespace


MidiSequencer::MidiSequencer(Deliver deliver)
    : m_deliver{std::move(deliver)}, m_stop{::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)}
{
	if (m_stop.Get() < 0)
		throw std::system_error{errno, std::generic_category(), "eventfd"};
	m_client.StartQueue();
	m_reader = std::thread{[this] { Read(); }};
}


MidiSequencer::~MidiSequencer()
{
	// An eventfd takes a count that is not full, so this cannot fail.
	static_cast<void>(::eventfd_write(m_stop.Get(), 1));
	m_reader.join();
}


std::vector<std::string> MidiSequencer::Ports() const
{
	std::vector<std::string> names;
	for (MidiClient::Port &port : m_client.Find())
		names.push_back(std::move(port.name));
	return names;
}


void MidiSequencer::Listen(std::string name, std::uint32_t port)
{
	const std::scoped_lock lock{m_mutex};
	m_wanted.emplace_back(std::move(name), port);
	ConnectAll();
}


bool MidiSequencer::Connected(std::uint32_t port) const
{
	const std::scoped_lock lock{m_mutex};
	return std::ranges::any_of(
	    m_sources, [port](const auto &source) { return source.second.port == port; });
}


std::optional<MidiComing> MidiSequencer::Coming(std::uint32_t port) const
{
	const std::scoped_lock lock{m_mutex};
	for (const auto &[address, source] : m_sources)
		if (source.port == port && !source.partial.bytes.empty())
			return MidiComing{.bytes = source.partial.bytes.size(), .at = source.pieceAt};
	return std::nullopt;
}


// Has every port that is wanted and there listened to. Under the lock, so that nothing one sends is
// read before it is known.
void MidiSequencer::ConnectAll()
{
	for (const MidiClient::Port &port : m_client.Find())
	{
		const auto wanted =
		    std::ranges::find(m_wanted, port.name, &std::pair<std::string, std::uint32_t>::first);
		if (wanted == m_wanted.end() || m_sources.contains(port.address))
			continue;
		if (m_client.Join(port))
			m_sources[port.address] = {.port = wanted->second, .partial = {}, .pieceAt = {}};
	}
}


void MidiSequencer::Read()
{
	alignas(snd_seq_event) std::array<std::byte, kReadBytes> bytes;
	std::array<pollfd, 2> ready{
	    {{.fd = m_client.Descriptor(), .events = POLLIN, .revents = 0},
	     {.fd = m_stop.Get(), .events = POLLIN, .revents = 0}}};
	for (;;)
	{
		if (::poll(ready.data(), ready.size(), -1) < 0 && errno != EINTR)
			break;
		if ((ready[1].revents & POLLIN) != 0)
			return;
		const ssize_t count = ::read(m_client.Descriptor(), bytes.data(), bytes.size());
		if (count >= 0)
		{
			Receive(std::span{bytes}.first(static_cast<std::size_t>(count)));
			continue;
		}
		if (errno == EAGAIN || errno == EINTR)
			continue;
		if (errno != ENOSPC)
			break;

		// The kernel ran out of room and threw away what it held, ports' comings and goings with it.
		Core::Log(
		    Core::Severity::Warning, kMidi, "MIDI was lost: over {} messages came unread",
		    MidiClient::kHeld);
		const std::scoped_lock lock{m_mutex};
		m_sources.clear();
		ConnectAll();
	}
	Core::Log(Core::Severity::Error, kMidi, "MIDI is heard no more: {}", Core::ErrnoText());
}


void MidiSequencer::Receive(std::span<const std::byte> bytes)
{
	// How long ago each was stamped, by the queue's clock as it is now, is taken off the steady clock's
	// now: the queue's has a start of its own, and an interrupt that comes late sets it back a little.
	int result = 0;
	const auto [queueNow, now] = Time::ReadWithTime(
	    [&]
	    {
		    snd_seq_queue_status status{};
		    status.queue = m_client.Queue();
		    result = ::ioctl(m_client.Descriptor(), SNDRV_SEQ_IOCTL_GET_QUEUE_STATUS, &status);
		    return DurationOf(status.time);
	    });
	if (result < 0)
	{
		// Only for a queue that is not there, and ours is as long as we are.
		Core::Log(Core::Severity::Error, kMidi, "MIDI has no clock: {}", Core::ErrnoText());
		return;
	}

	while (bytes.size() >= sizeof(snd_seq_event))
	{
		snd_seq_event event;
		std::memcpy(&event, bytes.data(), sizeof(event));
		bytes = bytes.subspan(sizeof(event));
		std::span<const std::uint8_t> extra;
		if ((event.flags & SNDRV_SEQ_EVENT_LENGTH_MASK) == SNDRV_SEQ_EVENT_LENGTH_VARIABLE)
		{
			// Its bytes come after it, filled out to a whole number of events.
			const std::size_t length = std::min<std::size_t>(event.data.ext.len, bytes.size());
			const std::size_t events = (length + sizeof(event) - 1) / sizeof(event);
			extra = {reinterpret_cast<const std::uint8_t *>(bytes.data()), length};
			bytes = bytes.subspan(std::min(events * sizeof(event), bytes.size()));
		}

		// Two reads' clocks may differ by some microseconds, and what came later is not to be earlier.
		m_last = std::max(m_last, now - (queueNow - DurationOf(event.time.time)));
		Receive(event, extra, m_last);
	}
}


void MidiSequencer::Receive(
    const snd_seq_event &event, std::span<const std::uint8_t> extra, Clock::time_point at)
{
	const std::scoped_lock lock{m_mutex};
	if (event.type == SNDRV_SEQ_EVENT_PORT_START)
		return ConnectAll();
	if (event.type == SNDRV_SEQ_EVENT_PORT_EXIT)
	{
		if (m_sources.erase({event.data.addr.client, event.data.addr.port}) != 0)
			Core::Log(
			    Core::Severity::Info, kMidi,
			    "A MIDI port has gone; it is listened to again when it is back");
		return;
	}
	const auto source = m_sources.find({event.source.client, event.source.port});
	if (source == m_sources.end())
		return;
	const std::uint32_t port = source->second.port;
	if (event.type != SNDRV_SEQ_EVENT_SYSEX)
	{
		std::vector<std::uint8_t> bytes = BytesOf(event);
		if (!bytes.empty())
			m_deliver({.at = at, .port = port, .bytes = std::move(bytes)});
		return;
	}

	// Its time is its first piece's.
	MidiMessage &partial = source->second.partial;
	if (extra.empty())
		return;
	if (extra.front() == kExclusive)
		partial = {.at = at, .port = port, .bytes = {}};
	else if (partial.bytes.empty())
		return;
	partial.bytes.insert(partial.bytes.end(), extra.begin(), extra.end());
	source->second.pieceAt = at;
	if (extra.back() == kExclusiveEnd)
		m_deliver(std::exchange(partial, {}));
	else if (partial.bytes.size() > kLongestExclusive)
	{
		Core::Log(Core::Severity::Warning, kMidi, "A MIDI message with no end was left out");
		partial = {};
	}
}
} // namespace Jettison::Input
