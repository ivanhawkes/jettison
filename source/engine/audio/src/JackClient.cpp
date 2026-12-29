#include "JackClient.h"

#include <dlfcn.h>

#include <algorithm>
#include <cerrno>
#include <format>
#include <stdexcept>
#include <utility>

#include <jettison/audio/AudioSystem.h>
#include <jettison/core/Log.h>
#include <jettison/time/Clock.h>

namespace Jettison::Audio
{
struct JackLatency
{
	std::uint32_t least{0};
	std::uint32_t most{0};
};


// What is called of JACK's library, by its names there.
struct JackLibrary
{
	JackHandle *(*open)(const char *, int, int *, ...);
	int (*close)(JackHandle *);
	int (*activate)(JackHandle *);
	std::uint32_t (*rate)(JackHandle *);
	int (*onProcess)(JackHandle *, int (*)(std::uint32_t, void *), void *);
	void (*onShutdown)(JackHandle *, void (*)(void *), void *);
	JackPort *(*addPort)(JackHandle *, const char *, const char *, unsigned long, unsigned long);
	int (*removePort)(JackHandle *, JackPort *);
	void *(*buffer)(JackPort *, std::uint32_t);
	const char *(*nameOf)(const JackPort *);
	JackPort *(*portNamed)(JackHandle *, const char *);
	const char **(*ports)(JackHandle *, const char *, const char *, unsigned long);
	void (*free)(void *);
	int (*connect)(JackHandle *, const char *, const char *);
	void (*latency)(JackPort *, int, JackLatency *);
	int (*cycle)(const JackHandle *, std::uint32_t *, std::uint64_t *, std::uint64_t *, float *);
	std::uint64_t (*time)();
};

namespace
{
constexpr Core::Category kAudio{"audio"};

constexpr const char *kLibrary = "libjack.so.0";
constexpr const char *kClientName = "Jettison";

// Of jack/types.h, JACK's interface since its first version.
constexpr int kNoStartServer = 0x01;
constexpr unsigned long kPortIsInput = 0x1;
constexpr unsigned long kPortIsOutput = 0x2;
constexpr unsigned long kPortIsPhysical = 0x4;
constexpr int kCaptureLatency = 0;
constexpr int kPlaybackLatency = 1;
constexpr const char *kSound = "32 bit float mono audio";

// How often a card that has gone is looked for, and the delays are asked for, which change with the
// server's block.
constexpr std::chrono::milliseconds kLookEvery{250};


JackLibrary Load()
{
	void *pLibrary = dlopen(kLibrary, RTLD_NOW | RTLD_LOCAL);
	if (pLibrary == nullptr)
		throw std::runtime_error(std::format("there is no {} to load", kLibrary));
	JackLibrary jack{};
	const auto find = [&]<typename Function>(const char *pName, Function &function)
	{
		function = reinterpret_cast<Function>(dlsym(pLibrary, pName));
		if (function == nullptr)
			throw std::runtime_error(std::format("{} has no {}", kLibrary, pName));
	};
	find("jack_client_open", jack.open);
	find("jack_client_close", jack.close);
	find("jack_activate", jack.activate);
	find("jack_get_sample_rate", jack.rate);
	find("jack_set_process_callback", jack.onProcess);
	find("jack_on_shutdown", jack.onShutdown);
	find("jack_port_register", jack.addPort);
	find("jack_port_unregister", jack.removePort);
	find("jack_port_get_buffer", jack.buffer);
	find("jack_port_name", jack.nameOf);
	find("jack_port_by_name", jack.portNamed);
	find("jack_get_ports", jack.ports);
	find("jack_free", jack.free);
	find("jack_connect", jack.connect);
	find("jack_port_get_latency_range", jack.latency);
	find("jack_get_cycle_times", jack.cycle);
	find("jack_get_time", jack.time);
	return jack;
}


// Loaded once and kept: one that failed is tried again by the next client.
const JackLibrary &Jack()
{
	static const JackLibrary jack = Load();
	return jack;
}


std::span<float> SamplesOf(const JackLibrary &jack, JackPort *pPort, std::uint32_t frames)
{
	auto *pSamples = static_cast<float *>(jack.buffer(pPort, frames));
	return pSamples != nullptr ? std::span{pSamples, frames} : std::span<float>{};
}
} // namespace


JackClient::JackClient() : m_jack{Jack()}
{
	int status = 0;
	m_pClient = m_jack.open(kClientName, kNoStartServer, &status);
	if (m_pClient == nullptr)
		throw std::runtime_error(std::format("no server answers, status {:#x}", status));
	try
	{
		if (const std::uint32_t rate = m_jack.rate(m_pClient); rate != kMixRate)
			throw std::runtime_error(
			    std::format("it runs at {} Hz, and the mixer at {}", rate, kMixRate));
		m_left = Register("out_left", kPortIsOutput, {});
		m_right = Register("out_right", kPortIsOutput, {});
		m_jack.onShutdown(m_pClient, OnShutdown, this);
		if (m_jack.onProcess(m_pClient, OnProcess, this) != 0 || m_jack.activate(m_pClient) != 0)
			throw std::runtime_error("the server would not have it run");
	}
	catch (...)
	{
		m_jack.close(m_pClient);
		throw;
	}
}


JackClient::~JackClient()
{
	// Its thread is out of OnProcess for good once this returns.
	m_jack.close(m_pClient);
}


void JackClient::Play(Process process)
{
	m_process = std::move(process);
	m_plays.store(true, std::memory_order_release);
	JoinOutputs();
	if (!m_left->Joined())
		Core::Log(Core::Severity::Warning, kAudio, "JACK has no card to play to: it is waited for");
}


void JackClient::Update()
{
	const Clock::time_point now = Clock::now();
	if (now - m_looked < kLookEvery || m_saidGone)
		return;
	m_looked = now;
	if (m_gone.load())
	{
		m_saidGone = true;
		Core::Log(
		    Core::Severity::Error, kAudio,
		    "JACK's server has gone, and nothing is played until the next start");
		return;
	}
	const std::uint32_t rate = m_jack.rate(m_pClient);
	if (rate != kMixRate && !m_offRate)
		Core::Log(
		    Core::Severity::Error, kAudio,
		    "JACK has gone over to {} Hz, and all is out of tune until it is back at {}", rate,
		    kMixRate);
	m_offRate = rate != kMixRate;
	JoinOutputs();
	for (Port *pInput : m_inputs)
		Join(*pInput, false);
}


std::vector<std::string> JackClient::Inputs() const
{
	return m_gone.load() ? std::vector<std::string>{} : CardPorts(kPortIsOutput);
}


std::unique_ptr<JackClient::Port> JackClient::Open(const std::string &input)
{
	auto port = std::make_unique<Port>(input);
	const std::string name = std::format("in_{}", ++m_opened);
	if (!m_gone.load())
		port->m_pOwn = m_jack.addPort(m_pClient, name.c_str(), kSound, kPortIsInput, 0);
	if (port->m_pOwn == nullptr)
	{
		Core::Log(
		    Core::Severity::Warning, kAudio, "JACK gives no port to hear '{}' by: it is silent", input);
		return port;
	}
	m_inputs.push_back(port.get());
	Join(*port, false);
	if (!port->Joined())
		Core::Log(
		    Core::Severity::Warning, kAudio,
		    "JACK has no input '{}' yet: it is listened to once it is there", input);
	return port;
}


void JackClient::Close(Port &port)
{
	std::erase(m_inputs, &port);
	if (port.m_pOwn == nullptr || m_gone.load())
		return;
	if (const int result = m_jack.removePort(m_pClient, port.m_pOwn); result != 0)
		Core::Log(
		    Core::Severity::Warning, kAudio, "JACK would not let go of '{}' ({})", port.m_other,
		    result);
}


std::span<const float> JackClient::Read(const Port &port, std::size_t frames) const
{
	return port.m_pOwn != nullptr ? SamplesOf(m_jack, port.m_pOwn, static_cast<std::uint32_t>(frames))
	                              : std::span<float>{};
}


void JackClient::JoinOutputs()
{
	if (m_left->m_other.empty())
	{
		// The default card's ports come first, and the next may be another's.
		const std::vector<std::string> ports = CardPorts(kPortIsInput);
		if (ports.empty())
			return;
		const std::string_view card = std::string_view{ports[0]}.substr(0, ports[0].find(':') + 1);
		m_left->m_other = ports[0];
		m_right->m_other = ports.size() > 1 && ports[1].starts_with(card) ? ports[1] : ports[0];
	}
	Join(*m_left, true);
	Join(*m_right, true);
}


std::vector<std::string> JackClient::CardPorts(unsigned long flags) const
{
	std::vector<std::string> names;
	const char **ppNames = m_jack.ports(m_pClient, nullptr, kSound, flags | kPortIsPhysical);
	for (const char **ppName = ppNames; ppName != nullptr && *ppName != nullptr; ++ppName)
		names.emplace_back(*ppName);
	if (ppNames != nullptr)
		m_jack.free(static_cast<void *>(ppNames));
	return names;
}


std::unique_ptr<JackClient::Port> JackClient::Register(
    const char *pName, unsigned long flags, std::string other) const
{
	auto port = std::make_unique<Port>(std::move(other));
	port->m_pOwn = m_jack.addPort(m_pClient, pName, kSound, flags, 0);
	if (port->m_pOwn == nullptr)
		throw std::runtime_error(std::format("it would give no port '{}'", pName));
	return port;
}


void JackClient::Join(Port &port, bool out)
{
	JackPort *pOther = m_jack.portNamed(m_pClient, port.m_other.c_str());
	const bool was = std::exchange(port.m_joined, pOther != nullptr);
	if (pOther == nullptr)
	{
		if (was)
			Core::Log(Core::Severity::Warning, kAudio, "JACK: '{}' has gone", port.m_other);
		return;
	}

	// Joined as its card comes, and not again while that is there: whoever parts them by a patchbay
	// has them parted.
	if (!was)
	{
		const char *pOwn = m_jack.nameOf(port.m_pOwn);
		const int result = m_jack.connect(
		    m_pClient, out ? pOwn : port.m_other.c_str(), out ? port.m_other.c_str() : pOwn);
		if (result != 0 && result != EEXIST)
			Core::Log(
			    Core::Severity::Warning, kAudio, "JACK would not join '{}' and '{}' ({})", pOwn,
			    port.m_other, result);
	}
	JackLatency latency;
	m_jack.latency(pOther, out ? kPlaybackLatency : kCaptureLatency, &latency);
	const std::chrono::duration<double> delay{(latency.least + latency.most) / 2.0 / kMixRate};
	port.m_delay.store(
	    std::chrono::duration_cast<Clock::duration>(delay).count(), std::memory_order_relaxed);
}


int JackClient::OnProcess(std::uint32_t frames, void *pSelf) noexcept
{
	JackClient &self = *static_cast<JackClient *>(pSelf);
	const JackLibrary &jack = self.m_jack;
	Block block{
	    SamplesOf(jack, self.m_left->m_pOwn, frames),
	    SamplesOf(jack, self.m_right->m_pOwn, frames),
	    {}};

	block.at = Clock::now();
	std::uint32_t frame = 0;
	std::uint64_t began = 0;
	std::uint64_t next = 0;
	float period = 0.0f;
	if (jack.cycle(self.m_pClient, &frame, &began, &next, &period) == 0)
	{
		// The cycle's beginning by our clock, whichever JACK's own is.
		const auto [time, now] = Time::ReadWithTime([&] { return jack.time(); });
		block.at = now - std::chrono::microseconds{static_cast<std::int64_t>(time - began)};
		if (std::exchange(self.m_ran, true) && frame != self.m_next)
			self.m_dropped.fetch_add(1, std::memory_order_relaxed);
		self.m_next = frame + frames;
	}
	if (block.left.empty() || block.right.empty())
		return 0;
	if (self.m_plays.load(std::memory_order_acquire))
		self.m_process(block);
	else
	{
		std::ranges::fill(block.left, 0.0f);
		std::ranges::fill(block.right, 0.0f);
	}
	return 0;
}


void JackClient::OnShutdown(void *pSelf) noexcept
{
	static_cast<JackClient *>(pSelf)->m_gone.store(true);
}
} // namespace Jettison::Audio
