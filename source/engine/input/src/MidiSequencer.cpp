#include "MidiSequencer.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <format>
#include <iterator>
#include <string_view>
#include <system_error>

#include <jettison/core/Log.h>

namespace Jettison::Input
{
namespace
{
constexpr Core::Category kMidi{"midi"};

constexpr const char *kDevice = "/dev/snd/seq";
constexpr std::string_view kClientName = "Jettison";

// How many messages the kernel holds until the reading thread has woken, the most it allows: two
// seconds of all that a MIDI cable carries, 1000 messages a second. It gives 200 unasked.
constexpr int kHeld = 2000;

// As much as one read may bring: all that a sender's pool of events holds, the most a system exclusive
// message given in one piece can be, which is only given whole.
constexpr std::size_t kReadBytes = std::size_t{64} * 1024;

// The longest system exclusive message put together from its pieces. An instrument's whole memory is
// some hundreds of kilobytes; past this it is one whose end was lost.
constexpr std::size_t kLongestExclusive = std::size_t{1024} * 1024;

constexpr std::uint8_t kExclusive = 0xF0;
constexpr std::uint8_t kExclusiveEnd = 0xF7;

constexpr unsigned kReadable = SNDRV_SEQ_PORT_CAP_READ | SNDRV_SEQ_PORT_CAP_SUBS_READ;

using Clock = std::chrono::steady_clock;


template <std::size_t Size> void SetName(char (&name)[Size], std::string_view text)
{
	const std::size_t length = std::min(text.size(), Size - 1);
	std::ranges::copy(text.substr(0, length), name);
	name[length] = '\0';
}


template <std::size_t Size> std::string_view NameIn(const char (&name)[Size])
{
	return {name, ::strnlen(name, Size)};
}


Clock::duration DurationOf(const snd_seq_real_time &time)
{
	return std::chrono::seconds{time.tv_sec} + std::chrono::nanoseconds{time.tv_nsec};
}


// The bytes of a message on the wire, or none for an event that is no message: the kernel has parsed an
// instrument's bytes into fields. A pitch bend's middle is 0 there and 8192 on the wire.
std::vector<std::uint8_t> BytesOf(const snd_seq_event &event)
{
	constexpr int kBendMiddle = 8192;
	constexpr int kDataBits = 7;
	const auto data = [](int value) { return static_cast<std::uint8_t>(value & 0x7F); };
	const auto status = [](int kind, int channel)
	{ return static_cast<std::uint8_t>(kind | (channel & 0x0F)); };
	const snd_seq_ev_note &note = event.data.note;
	const snd_seq_ev_ctrl &control = event.data.control;
	const auto pair = [&](std::uint8_t first, int value) -> std::vector<std::uint8_t>
	{ return {first, data(value), data(value >> kDataBits)}; };
	switch (event.type)
	{
		case SNDRV_SEQ_EVENT_NOTEOFF:
			return {status(0x80, note.channel), data(note.note), data(note.velocity)};
		case SNDRV_SEQ_EVENT_NOTEON:
			return {status(0x90, note.channel), data(note.note), data(note.velocity)};
		case SNDRV_SEQ_EVENT_KEYPRESS:
			return {status(0xA0, note.channel), data(note.note), data(note.velocity)};
		case SNDRV_SEQ_EVENT_CONTROLLER:
			return {
			    status(0xB0, control.channel), data(static_cast<int>(control.param)),
			    data(control.value)};
		case SNDRV_SEQ_EVENT_PGMCHANGE: return {status(0xC0, control.channel), data(control.value)};
		case SNDRV_SEQ_EVENT_CHANPRESS: return {status(0xD0, control.channel), data(control.value)};
		case SNDRV_SEQ_EVENT_PITCHBEND:
			return pair(status(0xE0, control.channel), control.value + kBendMiddle);
		case SNDRV_SEQ_EVENT_QFRAME: return {0xF1, data(control.value)};
		case SNDRV_SEQ_EVENT_SONGPOS: return pair(0xF2, control.value);
		case SNDRV_SEQ_EVENT_SONGSEL: return {0xF3, data(control.value)};
		case SNDRV_SEQ_EVENT_TUNE_REQUEST: return {0xF6};
		case SNDRV_SEQ_EVENT_CLOCK: return {0xF8};
		case SNDRV_SEQ_EVENT_START: return {0xFA};
		case SNDRV_SEQ_EVENT_CONTINUE: return {0xFB};
		case SNDRV_SEQ_EVENT_STOP: return {0xFC};
		case SNDRV_SEQ_EVENT_SENSING: return {0xFE};
		case SNDRV_SEQ_EVENT_RESET: return {0xFF};
		default: return {};
	}
}
} // namespace


MidiSequencer::MidiSequencer(Deliver deliver)
    : m_deliver{std::move(deliver)}, m_sequencer{::open(kDevice, O_RDWR | O_NONBLOCK | O_CLOEXEC)}
{
	if (m_sequencer.Get() < 0)
		throw std::system_error{errno, std::generic_category(), kDevice};
	m_stop = Core::UniqueDescriptor{::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)};
	if (m_stop.Get() < 0)
		throw std::system_error{errno, std::generic_category(), "eventfd"};

	int client = 0;
	Control(SNDRV_SEQ_IOCTL_CLIENT_ID, &client, "asking who we are");
	m_own.client = static_cast<unsigned char>(client);
	snd_seq_client_info own{};
	own.client = client;
	Control(SNDRV_SEQ_IOCTL_GET_CLIENT_INFO, &own, "asking who we are");
	SetName(own.name, kClientName);
	Control(SNDRV_SEQ_IOCTL_SET_CLIENT_INFO, &own, "saying who we are");
	snd_seq_client_pool pool{};
	pool.client = client;
	Control(SNDRV_SEQ_IOCTL_GET_CLIENT_POOL, &pool, "asking how much it holds");
	pool.input_pool = kHeld;
	Control(SNDRV_SEQ_IOCTL_SET_CLIENT_POOL, &pool, "having it hold more");

	StartQueue();

	// Whatever comes to the port is stamped by the queue as it does. Nobody else is to route to it, so
	// a patch bay does not show it.
	snd_seq_port_info port{};
	port.addr = m_own;
	SetName(port.name, "in");
	port.capability =
	    SNDRV_SEQ_PORT_CAP_WRITE | SNDRV_SEQ_PORT_CAP_SUBS_WRITE | SNDRV_SEQ_PORT_CAP_NO_EXPORT;
	port.type = SNDRV_SEQ_PORT_TYPE_MIDI_GENERIC | SNDRV_SEQ_PORT_TYPE_APPLICATION;
	port.flags = SNDRV_SEQ_PORT_FLG_TIMESTAMP | SNDRV_SEQ_PORT_FLG_TIME_REAL;
	port.time_queue = static_cast<unsigned char>(m_queue);
	Control(SNDRV_SEQ_IOCTL_CREATE_PORT, &port, "making a port");
	m_own = port.addr;

	// What says that ports come and go.
	snd_seq_port_subscribe announcements{};
	announcements.sender = {SNDRV_SEQ_CLIENT_SYSTEM, SNDRV_SEQ_PORT_SYSTEM_ANNOUNCE};
	announcements.dest = m_own;
	Control(SNDRV_SEQ_IOCTL_SUBSCRIBE_PORT, &announcements, "hearing of ports");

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
	for (Port &port : Find())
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


void MidiSequencer::Control(unsigned long request, void *argument, const char *doing) const
{
	if (::ioctl(m_sequencer.Get(), request, argument) < 0)
		throw std::system_error{
		    errno, std::generic_category(), std::format("the MIDI sequencer, {}", doing)};
}


// A queue of our own, for its clock alone: nothing is put on it. It is started by an event to the
// sequencer's timer, there being no other way.
void MidiSequencer::StartQueue()
{
	snd_seq_queue_info queue{};
	queue.owner = m_own.client;
	queue.locked = 1;
	Control(SNDRV_SEQ_IOCTL_CREATE_QUEUE, &queue, "making a clock");
	m_queue = queue.queue;

	snd_seq_event start{};
	start.type = SNDRV_SEQ_EVENT_START;
	start.queue = SNDRV_SEQ_QUEUE_DIRECT;
	start.source = m_own;
	start.dest = {SNDRV_SEQ_CLIENT_SYSTEM, SNDRV_SEQ_PORT_SYSTEM_TIMER};
	start.data.queue.queue = static_cast<unsigned char>(m_queue);
	if (::write(m_sequencer.Get(), &start, sizeof(start)) != sizeof(start))
		throw std::system_error{
		    errno, std::generic_category(), "the MIDI sequencer, starting its clock"};
}


std::vector<MidiSequencer::Port> MidiSequencer::Find() const
{
	std::vector<Port> ports;
	snd_seq_client_info client{};
	client.client = -1;
	while (::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_QUERY_NEXT_CLIENT, &client) == 0)
	{
		if (client.client == SNDRV_SEQ_CLIENT_SYSTEM)
			continue;

		// The next after this one, which is one before the first.
		constexpr unsigned char kBeforeFirst = 255;
		snd_seq_port_info port{};
		port.addr = {static_cast<unsigned char>(client.client), kBeforeFirst};
		while (::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_QUERY_NEXT_PORT, &port) == 0)
		{
			if ((port.capability & kReadable) != kReadable)
				continue;

			// An instrument's port has its name in its own already, "MidiSport 4x4 MIDI 1".
			const std::string_view owner = NameIn(client.name);
			const std::string_view name = NameIn(port.name);
			ports.push_back(
			    {{port.addr.client, port.addr.port},
			     name.starts_with(owner) ? std::string{name} : std::format("{}: {}", owner, name)});
		}
	}
	return ports;
}


// Has every port that is wanted and there listened to. Under the lock, so that nothing one sends is
// read before it is known.
void MidiSequencer::ConnectAll()
{
	for (const Port &port : Find())
	{
		const auto wanted =
		    std::ranges::find(m_wanted, port.name, &std::pair<std::string, std::uint32_t>::first);
		if (wanted == m_wanted.end() || m_sources.contains(port.address))
			continue;
		snd_seq_port_subscribe subscription{};
		subscription.sender = {port.address.first, port.address.second};
		subscription.dest = m_own;
		if (::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_SUBSCRIBE_PORT, &subscription) < 0)
		{
			// Listened to already is said as an instrument some other program holds is.
			const int error = errno;
			if (::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_GET_SUBSCRIPTION, &subscription) < 0)
			{
				Core::Log(
				    Core::Severity::Warning, kMidi, "MIDI port '{}' cannot be listened to: {}",
				    port.name, Core::ErrnoText(error));
				continue;
			}
		}
		m_sources[port.address] = {.port = wanted->second, .partial = {}};
		Core::Log(Core::Severity::Info, kMidi, "Listening to MIDI port '{}'", port.name);
	}
}


void MidiSequencer::Read()
{
	alignas(snd_seq_event) std::array<std::byte, kReadBytes> bytes;
	std::array<pollfd, 2> ready{
	    {{.fd = m_sequencer.Get(), .events = POLLIN, .revents = 0},
	     {.fd = m_stop.Get(), .events = POLLIN, .revents = 0}}};
	for (;;)
	{
		if (::poll(ready.data(), ready.size(), -1) < 0 && errno != EINTR)
			break;
		if ((ready[1].revents & POLLIN) != 0)
			return;
		const ssize_t count = ::read(m_sequencer.Get(), bytes.data(), bytes.size());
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
		Core::Log(Core::Severity::Warning, kMidi, "MIDI was lost: over {} messages came unread", kHeld);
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
	snd_seq_queue_status status{};
	status.queue = m_queue;
	const Clock::time_point before = Clock::now();
	if (::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_GET_QUEUE_STATUS, &status) < 0)
	{
		// Only for a queue that is not there, and ours is as long as we are.
		Core::Log(Core::Severity::Error, kMidi, "MIDI has no clock: {}", Core::ErrnoText());
		return;
	}
	const Clock::time_point now = before + (Clock::now() - before) / 2;
	const Clock::duration queueNow = DurationOf(status.time);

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
	if (extra.back() == kExclusiveEnd)
		m_deliver(std::exchange(partial, {}));
	else if (partial.bytes.size() > kLongestExclusive)
	{
		Core::Log(Core::Severity::Warning, kMidi, "A MIDI message with no end was left out");
		partial = {};
	}
}
} // namespace Jettison::Input
