#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace Jettison::Audio
{
// JACK's own, which only it looks into: a client of a server's, and a port.
struct JackHandle;
struct JackPort;

struct JackLatency
{
	std::uint32_t least{0};
	std::uint32_t most{0};
};

// What is called of its library.
struct JackLibrary;

// A client of the machine's JACK, a jackd's or PipeWire's: two ports out, and those in that are asked
// for, all in one callback, so that what comes in is heard in the block it came in. JACK's library is
// found as the first is made, and nothing links to it.
//
// But for what says otherwise, called on one thread, and not JACK's.
class JackClient
{
  public:
	using Clock = std::chrono::steady_clock;

	// What is to be filled, a side each, and when JACK has its cycle begin.
	struct Block
	{
		std::span<float> left;
		std::span<float> right;
		Clock::time_point at;
	};

	// Called on JACK's thread, in real time: it allocates nothing, waits for nothing and throws
	// nothing.
	using Process = std::function<void(const Block &)>;

	// A port of ours, and the one of a card's it is joined to, by name.
	class Port
	{
	  public:
		explicit Port(std::string other) : m_other{std::move(other)}
		{
		}


		const std::string &Other() const
		{
			return m_other;
		}


		// Whether the card's port is there now.
		bool Joined() const
		{
			return m_joined;
		}


		// How long a sample takes from the card's socket to the block, or from the block to the socket,
		// as JACK reports it. Any thread's.
		Clock::duration Delay() const
		{
			return Clock::duration{m_delay.load(std::memory_order_relaxed)};
		}

	  private:
		friend class JackClient;

		JackPort *m_pOwn{nullptr};
		std::string m_other;
		bool m_joined{false};
		std::atomic<Clock::rep> m_delay{0};
	};

	// Throws std::runtime_error, saying why, where there is no JACK, or one that runs at another rate
	// than the mixer. No server is started, and nothing is heard or joined to until Play.
	JackClient();
	~JackClient();
	JackClient(const JackClient &) = delete;
	JackClient &operator=(const JackClient &) = delete;

	// Fills the blocks from now on, into the first two ports of the card that is the default as one is
	// first there.
	void Play(Process process);

	// The inputs of cards', by name, the default card's first.
	std::vector<std::string> Inputs() const;

	// Listens to an input from now on, and again each time its card comes back; one not there yet is
	// waited for, with a warning in the log. Silent, with one too, where JACK gives us no port for it.
	std::unique_ptr<Port> Open(const std::string &input);

	// Once no Process reads it any more.
	void Close(Port &port);

	// A Process's: the block of an input's, as long as that to be filled, or empty for one with none.
	std::span<const float> Read(const Port &port, std::size_t frames) const;

	// Once a frame: joins again the ports whose card has come back, and asks for the delays anew.
	void Update();

	// Cycles of the server's that went by without us, by its own count of frames.
	std::uint64_t Dropped() const
	{
		return m_dropped.load(std::memory_order_relaxed);
	}


	Clock::duration OutputDelay() const
	{
		return m_left->Delay();
	}

  private:
	static int OnProcess(std::uint32_t frames, void *pSelf) noexcept;
	static void OnShutdown(void *pSelf) noexcept;

	std::vector<std::string> CardPorts(unsigned long flags) const;
	std::unique_ptr<Port> Register(const char *pName, unsigned long flags, std::string other) const;
	void JoinOutputs();
	void Join(Port &port, bool out);

	// Kept, so that JACK's thread has no loading of it to come by, which may throw.
	const JackLibrary &m_jack;
	JackHandle *m_pClient{nullptr};
	std::unique_ptr<Port> m_left;
	std::unique_ptr<Port> m_right;

	// Those of Open, and how many there have been, for their names.
	std::vector<Port *> m_inputs;
	std::uint32_t m_opened{0};
	Clock::time_point m_looked;
	bool m_offRate{false};
	bool m_saidGone{false};

	Process m_process;
	std::atomic<bool> m_plays{false};
	std::atomic<bool> m_gone{false};
	std::atomic<std::uint64_t> m_dropped{0};

	// JACK's thread's: the frame the next cycle begins at, by the server's count.
	std::uint32_t m_next{0};
	bool m_ran{false};
};
} // namespace Jettison::Audio
