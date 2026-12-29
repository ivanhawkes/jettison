#include "MidiClient.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <format>
#include <system_error>
#include <thread>

#include <jettison/core/Log.h>

namespace Jettison::Input
{
namespace
{
constexpr Core::Category kMidi{"midi"};

constexpr const char *kDevice = "/dev/snd/seq";
constexpr std::string_view kClientName = "Jettison";

constexpr unsigned kReadable = SNDRV_SEQ_PORT_CAP_READ | SNDRV_SEQ_PORT_CAP_SUBS_READ;
constexpr unsigned kWritable = SNDRV_SEQ_PORT_CAP_WRITE | SNDRV_SEQ_PORT_CAP_SUBS_WRITE;

constexpr int kBendMiddle = 8192;
constexpr int kDataBits = 7;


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
} // namespace


std::chrono::nanoseconds DurationOf(const snd_seq_real_time &time)
{
	return std::chrono::seconds{time.tv_sec} + std::chrono::nanoseconds{time.tv_nsec};
}


std::vector<std::uint8_t> BytesOf(const snd_seq_event &event)
{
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


std::optional<snd_seq_event> EventOf(std::span<const std::uint8_t> bytes) noexcept
{
	snd_seq_event event{};
	const std::uint8_t status = bytes.empty() ? std::uint8_t{0} : bytes[0];
	const auto channel = static_cast<unsigned char>(status & 0x0F);
	const int first = bytes.size() > 1 ? bytes[1] : 0;
	const int second = bytes.size() > 2 ? bytes[2] : 0;
	const int pair = first | second << kDataBits;
	const auto note = [&](int type)
	{
		event.type = static_cast<snd_seq_event_type_t>(type);
		event.data.note.channel = channel;
		event.data.note.note = static_cast<unsigned char>(first);
		event.data.note.velocity = static_cast<unsigned char>(second);
		return event;
	};
	const auto control = [&](int type, int value, int param = 0)
	{
		event.type = static_cast<snd_seq_event_type_t>(type);
		event.data.control.channel = channel;
		event.data.control.param = static_cast<unsigned>(param);
		event.data.control.value = value;
		return event;
	};
	switch (status & 0xF0)
	{
		case 0x80: return note(SNDRV_SEQ_EVENT_NOTEOFF);
		case 0x90: return note(SNDRV_SEQ_EVENT_NOTEON);
		case 0xA0: return note(SNDRV_SEQ_EVENT_KEYPRESS);
		case 0xB0: return control(SNDRV_SEQ_EVENT_CONTROLLER, second, first);
		case 0xC0: return control(SNDRV_SEQ_EVENT_PGMCHANGE, first);
		case 0xD0: return control(SNDRV_SEQ_EVENT_CHANPRESS, first);
		case 0xE0: return control(SNDRV_SEQ_EVENT_PITCHBEND, pair - kBendMiddle);
		default: break;
	}
	switch (status)
	{
		case 0xF1: return control(SNDRV_SEQ_EVENT_QFRAME, first);
		case 0xF2: return control(SNDRV_SEQ_EVENT_SONGPOS, pair);
		case 0xF3: return control(SNDRV_SEQ_EVENT_SONGSEL, first);
		case 0xF6: return control(SNDRV_SEQ_EVENT_TUNE_REQUEST, 0);
		case 0xF8: return control(SNDRV_SEQ_EVENT_CLOCK, 0);
		case 0xFA: return control(SNDRV_SEQ_EVENT_START, 0);
		case 0xFB: return control(SNDRV_SEQ_EVENT_CONTINUE, 0);
		case 0xFC: return control(SNDRV_SEQ_EVENT_STOP, 0);
		case 0xFE: return control(SNDRV_SEQ_EVENT_SENSING, 0);
		case 0xFF: return control(SNDRV_SEQ_EVENT_RESET, 0);
		default: return std::nullopt;
	}
}


MidiClient::MidiClient(MidiWay way)
    : m_way{way}, m_sequencer{::open(kDevice, O_RDWR | O_NONBLOCK | O_CLOEXEC)}
{
	if (m_sequencer.Get() < 0)
		throw std::system_error{errno, std::generic_category(), kDevice};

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
	(way == MidiWay::Listen ? pool.input_pool : pool.output_pool) = kHeld;
	Control(SNDRV_SEQ_IOCTL_SET_CLIENT_POOL, &pool, "having it hold more");

	snd_seq_queue_info queue{};
	queue.owner = client;
	queue.locked = 1;
	Control(SNDRV_SEQ_IOCTL_CREATE_QUEUE, &queue, "making a clock");
	m_queue = queue.queue;

	// Whatever comes to the port is stamped by the queue as it does. Nobody else is to route to it, so
	// a patch bay does not show it. One that sends is written to as well, by what says that ports come.
	snd_seq_port_info port{};
	port.addr = m_own;
	SetName(port.name, way == MidiWay::Listen ? "in" : "out");
	port.capability = SNDRV_SEQ_PORT_CAP_NO_EXPORT |
	                  (way == MidiWay::Listen ? kWritable : kReadable | SNDRV_SEQ_PORT_CAP_WRITE);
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
}


// The queue is started by an event to the sequencer's timer, there being no other way.
void MidiClient::StartQueue(unsigned hertz)
{
	if (hertz != 0)
	{
		snd_seq_queue_timer timer{};
		timer.queue = m_queue;
		Control(SNDRV_SEQ_IOCTL_GET_QUEUE_TIMER, &timer, "asking how fine its clock is");
		timer.u.alsa.resolution = hertz;
		Control(SNDRV_SEQ_IOCTL_SET_QUEUE_TIMER, &timer, "having its clock finer");
	}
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


std::chrono::steady_clock::time_point MidiClient::QueueBegan() const
{
	// All clocks are one timer's, which starts another at its next interrupt alone, a millisecond later
	// or as the others have it: until then the time it says is one it will go back from. So a message
	// to ourselves is sent by it, and comes once it goes.
	constexpr int kLongestStart = 200;
	snd_seq_event event{};
	event.type = SNDRV_SEQ_EVENT_ECHO;
	event.flags = SNDRV_SEQ_TIME_STAMP_REAL | SNDRV_SEQ_TIME_MODE_ABS;
	event.queue = static_cast<unsigned char>(m_queue);
	event.time.time.tv_nsec = 1;
	event.source = m_own;
	event.dest = m_own;
	if (::write(m_sequencer.Get(), &event, sizeof(event)) != sizeof(event))
		throw std::system_error{errno, std::generic_category(), "the MIDI sequencer, asking its time"};
	pollfd ready{.fd = m_sequencer.Get(), .events = POLLIN, .revents = 0};
	do
	{
		event.type = SNDRV_SEQ_EVENT_NONE;
		if (::poll(&ready, 1, kLongestStart) > 0)
			(void)::read(m_sequencer.Get(), &event, sizeof(event));
	} while (event.type != SNDRV_SEQ_EVENT_ECHO && (ready.revents & POLLIN) != 0);

	// It is never ahead, nor read later than the steady clock is after it, but behind where an
	// interrupt came late, until the next: the least of some readings is the nearest.
	constexpr int kReadings = 16;
	constexpr std::chrono::microseconds kBetween{300};
	auto began = std::chrono::steady_clock::time_point::max();
	for (int reading = 0; reading < kReadings; ++reading)
	{
		snd_seq_queue_status status{};
		status.queue = m_queue;
		Control(SNDRV_SEQ_IOCTL_GET_QUEUE_STATUS, &status, "asking the time");
		began = std::min(began, std::chrono::steady_clock::now() - DurationOf(status.time));
		std::this_thread::sleep_for(kBetween);
	}
	return began;
}


bool MidiClient::Join(const Port &port) const
{
	const snd_seq_addr other{port.address.first, port.address.second};
	snd_seq_port_subscribe subscription{};
	subscription.sender = m_way == MidiWay::Listen ? other : m_own;
	subscription.dest = m_way == MidiWay::Listen ? m_own : other;
	if (::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_SUBSCRIBE_PORT, &subscription) < 0)
	{
		// Joined already is said as an instrument some other program holds is.
		const int error = errno;
		if (::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_GET_SUBSCRIPTION, &subscription) < 0)
		{
			Core::Log(
			    Core::Severity::Warning, kMidi, "MIDI port '{}' cannot be {}: {}", port.name,
			    m_way == MidiWay::Listen ? "listened to" : "sent to", Core::ErrnoText(error));
			return false;
		}
	}
	Core::Log(
	    Core::Severity::Info, kMidi, "{} MIDI port '{}'",
	    m_way == MidiWay::Listen ? "Listening to" : "Sending to", port.name);
	return true;
}


void MidiClient::Control(unsigned long request, void *argument, const char *doing) const
{
	if (::ioctl(m_sequencer.Get(), request, argument) < 0)
		throw std::system_error{
		    errno, std::generic_category(), std::format("the MIDI sequencer, {}", doing)};
}


std::vector<MidiClient::Port> MidiClient::Find() const
{
	const unsigned wanted = m_way == MidiWay::Listen ? kReadable : kWritable;
	std::vector<Port> ports;
	snd_seq_client_info client{};
	client.client = -1;
	while (::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_QUERY_NEXT_CLIENT, &client) == 0)
	{
		if (client.client == SNDRV_SEQ_CLIENT_SYSTEM || NameIn(client.name) == kClientName)
			continue;

		// The next after this one, which is one before the first.
		constexpr unsigned char kBeforeFirst = 255;
		snd_seq_port_info port{};
		port.addr = {static_cast<unsigned char>(client.client), kBeforeFirst};
		while (::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_QUERY_NEXT_PORT, &port) == 0)
		{
			if ((port.capability & wanted) != wanted)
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
} // namespace Jettison::Input
