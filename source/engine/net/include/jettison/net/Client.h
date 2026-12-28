#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <jettison/net/Protocol.h>
#include <jettison/net/Records.h>

namespace Jettison::Net
{
// A network's conditions played at the client, for a test of a game over one slower than loopback:
// each message after the handshake, either way, the engine's acknowledgements too, is held the latency,
// give or take up to the jitter, before it is sent or read, and an unreliable one is lost at the rate,
// as a DelayLine (DelayLine.h) plays it. Nothing on the wire changes.
struct SimulatedConditions
{
	std::chrono::milliseconds latency{};
	std::chrono::milliseconds jitter{};
	double loss{0.0};
	std::uint64_t seed{0};
};

struct ClientConfig
{
	// A host name or dotted IPv4.
	std::string address{"127.0.0.1"};
	std::uint16_t port{};
	Protocol protocol;

	// The server's public key (Key.h), pinned: a server that cannot open the hello sealed to it
	// refuses as KeyMismatch. An offer whose proof was not sealed by the key's holder closes the client
	// so before the credential is sent, and a welcome not sealed by it closes the client so too.
	std::string serverKey;

	// Opaque to the engine: what the server's verifier is given, sealed.
	std::vector<std::byte> credential;
	Limits limits;
	std::optional<SimulatedConditions> simulated;
};

struct ClientEvent
{
	enum class Type : std::uint8_t
	{
		Admitted,
		Message,
		Snapshot,
		// Things the session knows, or no longer does. What it told of before stands, but for a new
		// client: what an earlier one was told is to be forgotten at Admitted, as nothing says what
		// left in between.
		Records,
		// Refused, or closed after admission: the reason says which. The client is spent.
		Closed
	};

	Type type{};

	// A Message's; a Snapshot's body, with its kind kept by the engine.
	Message message;

	// The step a Snapshot was taken at, or Records.
	std::uint64_t step{};
	std::vector<Record> records{};
	Reason reason{Reason::Closed};
};

// The client end of Server (Server.h): connects as it is made, sends the hello once connected, and
// is admitted or refused. To reconnect, make another. Single-threaded, as the server is.
class Client
{
  public:
	// Throws std::invalid_argument for a server key that is not one, std::runtime_error when no socket
	// can be opened. A host name is looked up on a thread of its own, since that can take the name
	// servers' whole timeout: one that does not resolve closes the client as Unresolved.
	explicit Client(ClientConfig config);

	~Client();

	Client(const Client &) = delete;

	Client &operator=(const Client &) = delete;

	// As Server::Poll: what happened, in order, waiting up to wait for the first of it. Under simulated
	// conditions it may return sooner with nothing, when what arrived is held, and what is held when
	// the client closes is lost with it.
	std::vector<ClientEvent> Poll(std::chrono::milliseconds wait = std::chrono::milliseconds{0});

	bool Admitted() const;

	bool Closed() const;

	// Queues a message, sent at the next Poll. False before admission, after closing, for a kind the
	// engine keeps, or for a packet over the limit.
	bool Send(Channel channel, MessageKind kind, std::span<const std::byte> body);

	// What this client has sent and received since it was made, its handshake included.
	Traffic TotalTraffic() const;

	// Closes the connection, sending what is queued first, held or not; the server sees Reason::Closed.
	// One not yet connected is given up, its Closed event the next Poll's. A call while closing changes
	// nothing.
	void Disconnect();

  private:
	struct Impl;
	std::unique_ptr<Impl> m_pImpl;
};
} // namespace Jettison::Net
