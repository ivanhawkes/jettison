#include <jettison/net/Client.h>

#include <enet/enet.h>
#include <sodium.h>

#include <algorithm>
#include <array>
#include <condition_variable>
#include <deque>
#include <format>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

#include <jettison/core/Log.h>
#include <jettison/math/Random.h>
#include <jettison/net/DelayLine.h>

#include "NetLog.h"
#include "Wire.h"

namespace Jettison::Net
{
namespace
{
// A host name being looked up, shared with the thread that does it, which may outlive the client: a
// lookup cannot be cancelled.
struct Lookup
{
	std::mutex mutex;
	std::condition_variable finished;
	bool done{false};
	std::optional<ENetAddress> address;
};


std::shared_ptr<Lookup> LookUp(const std::string &host, std::uint16_t port)
{
	auto pLookup = std::make_shared<Lookup>();
	std::thread{[pLookup, host, port]
	            {
		            ENetAddress address{};
		            const bool found = enet_address_set_host(&address, host.c_str()) == 0;
		            address.port = port;
		            const std::scoped_lock lock{pLookup->mutex};
		            if (found)
			            pLookup->address = address;
		            pLookup->done = true;
		            pLookup->finished.notify_one();
	            }}
	    .detach();
	return pLookup;
}

using HeldPacket = std::unique_ptr<ENetPacket, decltype(&enet_packet_destroy)>;

// The simulated conditions' lines (ClientConfig::simulated), each way, indexed by channel.
struct Lines
{
	std::array<DelayLine<HeldPacket>, kChannelCount> out;
	std::array<DelayLine<ClientEvent>, kChannelCount> in;
};


template <typename T>
DelayLine<T> MakeLine(const SimulatedConditions &conditions, Channel channel, std::uint64_t stream)
{
	return {
	    channel, Math::Random{conditions.seed, stream}, conditions.latency.count(),
	    static_cast<std::int32_t>(conditions.jitter.count()), conditions.loss};
}


Lines MakeLines(const SimulatedConditions &conditions)
{
	return {
	    {MakeLine<HeldPacket>(conditions, Channel::Reliable, 0),
	     MakeLine<HeldPacket>(conditions, Channel::Unreliable, 1)},
	    {MakeLine<ClientEvent>(conditions, Channel::Reliable, 2),
	     MakeLine<ClientEvent>(conditions, Channel::Unreliable, 3)}};
}


std::int64_t NowMilliseconds()
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(
	           std::chrono::steady_clock::now().time_since_epoch())
	    .count();
}
} // namespace


struct Client::Impl
{
	enum class State : std::uint8_t
	{
		Connecting,
		Admitted,
		Closed
	};

	ClientConfig config;
	Seal::Key serverKey{};

	// Wiped once the server's offer has made the keys, so a recorded session cannot be opened later.
	std::optional<Seal::KeyPair> ephemeral{std::in_place};
	std::optional<Seal::Keys> keys;
	ENetHost *pHost = nullptr;
	ENetPeer *pPeer = nullptr;
	State state = State::Connecting;

	// Set while the server's host name is looked up, before there is a peer.
	std::shared_ptr<Lookup> pLookup;

	// Disconnected before it connected: the next Poll closes it.
	bool abandoned = false;
	Traffic traffic;
	Wire::Packer packer;

	// The last views received, oldest first, by sequence: what a delta's baseline is found in.
	std::deque<std::pair<Wire::SnapshotSequence, std::vector<std::byte>>> views;
	std::optional<Lines> lines;


	// What is held to be sent by the time given, sent.
	void SendHeld(std::int64_t by)
	{
		for (std::size_t index = 0; index < kChannelCount; ++index)
			for (HeldPacket &pPacket : lines->out.at(index).Receive(by))
				// One the peer no longer takes is lost, as on the line.
				Wire::SendPacket(pPeer, static_cast<Channel>(index), pPacket.release(), {&traffic});
	}


	// The game's messages and snapshots among the events held, and what of them has arrived by now
	// put after the rest, unless the client has closed.
	void Hold(std::vector<ClientEvent> &events, std::int64_t now)
	{
		std::vector<ClientEvent> passed;
		for (ClientEvent &event : events)
			if (event.type == ClientEvent::Type::Message || event.type == ClientEvent::Type::Snapshot)
				lines->in.at(static_cast<std::size_t>(event.message.channel))
				    .Send(now, std::move(event));
			else
				passed.push_back(std::move(event));
		events = std::move(passed);
		if (state == State::Closed)
			return;
		for (DelayLine<ClientEvent> &line : lines->in)
			for (ClientEvent &event : line.Receive(now))
				events.push_back(std::move(event));
	}


	std::optional<std::int64_t> NextArrival() const
	{
		std::optional<std::int64_t> next;
		const auto earliest = [&next](const auto &line)
		{
			const std::optional<std::int64_t> at = line.NextArrival();
			if (at && (!next || *at < *next))
				next = at;
		};
		std::ranges::for_each(lines->out, earliest);
		std::ranges::for_each(lines->in, earliest);
		return next;
	}


	bool Connect(const ENetAddress &address)
	{
		pPeer = enet_host_connect(pHost, &address, kChannelCount, 0);
		if (pPeer == nullptr)
			return false;
		const auto timeout = static_cast<enet_uint32>(config.limits.timeout.count());
		enet_peer_timeout(pPeer, 0, timeout, timeout);
		return true;
	}


	// Waits up to wait for the host name, and connects once it is found. Whether the lookup is over.
	bool Resolve(std::chrono::milliseconds wait, std::vector<ClientEvent> &events)
	{
		std::unique_lock lock{pLookup->mutex};
		if (!pLookup->finished.wait_for(lock, wait, [this] { return pLookup->done; }))
			return false;
		const std::optional<ENetAddress> address = pLookup->address;
		lock.unlock();
		pLookup.reset();
		if (!address)
			Lose(Reason::Unresolved, events);
		else if (!Connect(*address))
			Lose(Reason::Closed, events);
		return true;
	}


	void Offer(std::vector<ClientEvent> &events)
	{
		if (!Wire::SendPacket(
		        pPeer, Channel::Reliable, Wire::MakeOffer(ephemeral->publicKey), {&traffic}))
			Abandon(Reason::Closed, events);
	}


	void Hello(std::vector<ClientEvent> &events)
	{
		Wire::Hello hello{config.protocol.name, config.protocol.version, std::move(config.credential)};
		std::vector<std::byte> body = Wire::EncodeHello(hello);
		ENetPacket *pPacket = Wire::MakePacket(
		    *keys, Channel::Reliable, static_cast<MessageKind>(Wire::EngineKind::Hello), body,
		    config.limits.maxMessageBytes);

		// The credential is sent once, so no copy is kept past the hello.
		sodium_memzero(body.data(), body.size());
		body.clear();
		sodium_memzero(hello.credential.data(), hello.credential.size());
		hello.credential.clear();
		if (pPacket != nullptr && Wire::SendPacket(pPeer, Channel::Reliable, pPacket, {&traffic}))
			return;
		Core::Log(Core::Severity::Error, kNet, "the hello is over the limit or could not be sent");
		Abandon(Reason::BadMessage, events);
	}


	// The server's offer makes the keys, and the hello goes sealed with them, but only once the offer's
	// proof opens: no one but the pinned key's holder can seal it, so a credential is never sent to an
	// offer of another key, which could open it later with the server's secret alone.
	void Answer(const ENetPacket &packet, std::vector<ClientEvent> &events)
	{
		const std::optional<Wire::Offer> offer = Wire::ReadOffer(packet);
		if (!offer)
			return;
		keys = Seal::Keys::ForClient(*ephemeral, serverKey, offer->key);
		ephemeral.reset();
		std::optional<std::vector<std::byte>> proof;
		if (keys)
			proof = keys->Open(Channel::Reliable, offer->proof);
		const std::optional<Wire::Received> received = proof ? Wire::ReadMessage(*proof) : std::nullopt;
		if (!received || received->kind != static_cast<MessageKind>(Wire::EngineKind::Offer) ||
		    !received->body.empty())
			return Abandon(Reason::KeyMismatch, events);
		Hello(events);
	}


	void Abandon(Reason reason, std::vector<ClientEvent> &events)
	{
		enet_peer_disconnect_now(pPeer, static_cast<enet_uint32>(Reason::Closed));
		Lose(reason, events);
	}


	// A spent client keeps no secret of its connection.
	void Lose(Reason reason, std::vector<ClientEvent> &events)
	{
		state = State::Closed;
		pPeer = nullptr;
		ephemeral.reset();
		keys.reset();
		sodium_memzero(config.credential.data(), config.credential.size());
		config.credential.clear();
		events.push_back({.type = ClientEvent::Type::Closed, .message = {}, .reason = reason});
	}


	// A snapshot, whole or as a delta against a view kept, kept itself and acknowledged. One that does
	// not read, or names a baseline not kept, is dropped, and the server's next is against what was
	// last acknowledged.
	void View(const Wire::Received &received, std::vector<ClientEvent> &events)
	{
		std::span<const std::byte> body = received.body;
		const std::optional<std::uint64_t> step = Wire::ReadStep(body);
		const std::optional<Wire::SnapshotSequence> sequence =
		    step ? Wire::ReadSequence(body) : std::nullopt;
		if (!sequence)
			return;
		std::span<const std::byte> view = body;
		if (received.kind == static_cast<MessageKind>(Wire::EngineKind::Delta))
		{
			const std::optional<Wire::SnapshotSequence> baseline = Wire::ReadSequence(body);
			const auto kept =
			    baseline ? std::ranges::find(views, *baseline, &decltype(views)::value_type::first)
			             : views.end();
			const std::optional<std::span<const std::byte>> applied =
			    kept == views.end() ? std::nullopt
			                        : packer.Apply(
			                              body, kept->second,
			                              config.limits.maxMessageBytes - Wire::kSnapshotHeaderBytes);
			if (!applied)
				return;
			view = *applied;
		}
		views.emplace_back(*sequence, std::vector<std::byte>{view.begin(), view.end()});
		if (views.size() > Wire::kKeptViews)
			views.pop_front();
		ENetPacket *pAcknowledge = Wire::MakePacket(
		    *keys, Channel::Unreliable, static_cast<MessageKind>(Wire::EngineKind::Acknowledge),
		    Wire::AcknowledgeBody(*sequence), config.limits.maxMessageBytes);
		if (pAcknowledge != nullptr)
			Wire::SendPacket(pPeer, Channel::Unreliable, pAcknowledge, {&traffic});
		events.push_back(
		    {.type = ClientEvent::Type::Snapshot,
		     .message =
		         {Channel::Unreliable, static_cast<MessageKind>(Wire::EngineKind::Snapshot),
		          views.back().second},
		     .step = *step});
	}


	void Take(const ENetEvent &event, std::vector<ClientEvent> &events)
	{
		const std::optional<Channel> channel = Wire::ChannelOf(event.channelID);
		if (!channel)
			return;
		if (!keys)
			return Answer(*event.packet, events);
		const std::optional<std::vector<std::byte>> message = keys->Open(
		    *channel,
		    {reinterpret_cast<const std::byte *>(event.packet->data), event.packet->dataLength});

		// The welcome is the first sealed message, and only the pinned key's holder can seal it.
		if (!message && state == State::Connecting)
			return Abandon(Reason::KeyMismatch, events);

		// A server's packet this end cannot read is dropped: a client has nothing to report it to.
		std::optional<Wire::Received> received;
		if (message)
			received = Wire::ReadMessage(*message);
		if (received)
			received = packer.Unpack(*received, config.limits.maxMessageBytes);
		if (!received)
			return;
		if (received->kind == static_cast<MessageKind>(Wire::EngineKind::Welcome))
		{
			if (state == State::Connecting)
			{
				state = State::Admitted;
				events.push_back({.type = ClientEvent::Type::Admitted, .message = {}});
			}
			return;
		}
		if (state != State::Admitted)
			return;
		if (received->kind == static_cast<MessageKind>(Wire::EngineKind::Snapshot) ||
		    received->kind == static_cast<MessageKind>(Wire::EngineKind::Delta))
			return View(*received, events);
		if (received->kind < kFirstEngineKind)
			events.push_back(
			    {.type = ClientEvent::Type::Message,
			     .message = {
			         *channel, received->kind, {received->body.begin(), received->body.end()}}});
	}
};


Client::Client(ClientConfig config) : m_pImpl{std::make_unique<Impl>()}
{
	Wire::StartEnet();
	const std::optional<Seal::Key> serverKey = Vfs::ParsePackKey(config.serverKey);
	if (!serverKey)
		throw std::invalid_argument("net: a server's public key is 64 hex characters");
	m_pImpl->serverKey = *serverKey;
	m_pImpl->pHost = enet_host_create(nullptr, 1, kChannelCount, 0, 0);
	if (m_pImpl->pHost == nullptr)
		throw std::runtime_error("net: cannot open a client socket");
	m_pImpl->pHost->maximumPacketSize = config.limits.maxMessageBytes + Seal::kOverhead;
	if (config.simulated)
		m_pImpl->lines = MakeLines(*config.simulated);
	m_pImpl->config = std::move(config);
	const ClientConfig &kept = m_pImpl->config;
	ENetAddress address{};
	address.port = kept.port;
	if (enet_address_set_host_ip(&address, kept.address.c_str()) != 0)
		m_pImpl->pLookup = LookUp(kept.address, kept.port);
	else if (!m_pImpl->Connect(address))
	{
		enet_host_destroy(m_pImpl->pHost);
		throw std::runtime_error(std::format("net: cannot connect to {}:{}", kept.address, kept.port));
	}
}


Client::~Client()
{
	sodium_memzero(m_pImpl->config.credential.data(), m_pImpl->config.credential.size());
	m_pImpl->config.credential.clear();
	if (m_pImpl->pPeer != nullptr)
	{
		enet_peer_disconnect_now(m_pImpl->pPeer, static_cast<enet_uint32>(Reason::Closed));
		enet_host_flush(m_pImpl->pHost);
	}
	enet_host_destroy(m_pImpl->pHost);
}


std::vector<ClientEvent> Client::Poll(std::chrono::milliseconds wait)
{
	std::vector<ClientEvent> events;
	if (m_pImpl->state == Impl::State::Closed)
		return events;
	if (m_pImpl->abandoned)
	{
		m_pImpl->Lose(Reason::Closed, events);
		return events;
	}
	if (m_pImpl->pLookup)
	{
		if (!m_pImpl->Resolve(wait, events))
			return events;
		wait = {};
	}
	ENetEvent event{};
	auto timeout = static_cast<enet_uint32>(std::max<std::int64_t>(wait.count(), 0));
	if (m_pImpl->lines)
	{
		const std::int64_t now = NowMilliseconds();
		m_pImpl->SendHeld(now);
		if (const std::optional<std::int64_t> next = m_pImpl->NextArrival())
			timeout =
			    std::min(timeout, static_cast<enet_uint32>(std::max<std::int64_t>(*next - now, 0)));
	}
	int result = 0;
	while (m_pImpl->state != Impl::State::Closed &&
	       (result = enet_host_service(m_pImpl->pHost, &event, timeout)) > 0)
	{
		timeout = 0;
		switch (event.type)
		{
			case ENET_EVENT_TYPE_CONNECT: m_pImpl->Offer(events); break;
			case ENET_EVENT_TYPE_RECEIVE:
				if (const std::optional<Channel> channel = Wire::ChannelOf(event.channelID))
					Wire::CountReceived(*channel, *event.packet, {&m_pImpl->traffic});
				m_pImpl->Take(event, events);
				enet_packet_destroy(event.packet);
				break;
			case ENET_EVENT_TYPE_DISCONNECT:
				// The server's reason, or Closed for a timeout or a number this build does not know;
				// Unresolved is the client's alone.
				m_pImpl->Lose(Wire::ReceivedReason(event.data), events);
				break;
			case ENET_EVENT_TYPE_NONE: break;
		}
	}
	if (result < 0)
		Core::Log(Core::Severity::Error, kNet, "the client's socket failed");
	if (m_pImpl->lines)
		m_pImpl->Hold(events, NowMilliseconds());
	return events;
}


bool Client::Admitted() const
{
	return m_pImpl->state == Impl::State::Admitted;
}


bool Client::Closed() const
{
	return m_pImpl->state == Impl::State::Closed;
}


bool Client::Send(Channel channel, MessageKind kind, std::span<const std::byte> body)
{
	if (m_pImpl->state != Impl::State::Admitted || kind >= kFirstEngineKind)
		return false;
	// Sent as it is: the server expands nothing a client sends (Server.cpp's Take).
	ENetPacket *pPacket =
	    Wire::MakePacket(*m_pImpl->keys, channel, kind, body, m_pImpl->config.limits.maxMessageBytes);
	if (pPacket == nullptr)
		return false;

	// Sealed as it is held, so its counter keeps its place in the order sent, and the server drops an
	// unreliable one held past a newer one, as a late packet is dropped.
	if (m_pImpl->lines)
	{
		m_pImpl->lines->out.at(static_cast<std::size_t>(channel))
		    .Send(NowMilliseconds(), HeldPacket{pPacket, &enet_packet_destroy});
		return true;
	}
	return Wire::SendPacket(m_pImpl->pPeer, channel, pPacket, {&m_pImpl->traffic});
}


Traffic Client::TotalTraffic() const
{
	return m_pImpl->traffic;
}


void Client::Disconnect()
{
	if (m_pImpl->state == Impl::State::Closed)
		return;
	if (m_pImpl->pPeer != nullptr && m_pImpl->pPeer->state == ENET_PEER_STATE_CONNECTED)
	{
		if (m_pImpl->lines)
			m_pImpl->SendHeld(std::numeric_limits<std::int64_t>::max());
		enet_peer_disconnect_later(m_pImpl->pPeer, static_cast<enet_uint32>(Reason::Closed));
		return;
	}

	// A close under way is left to finish: a reset would drop it and what was queued before it.
	if (m_pImpl->pPeer != nullptr &&
	    (m_pImpl->pPeer->state == ENET_PEER_STATE_DISCONNECT_LATER ||
	     m_pImpl->pPeer->state == ENET_PEER_STATE_DISCONNECTING ||
	     m_pImpl->pPeer->state == ENET_PEER_STATE_ACKNOWLEDGING_DISCONNECT ||
	     m_pImpl->pPeer->state == ENET_PEER_STATE_ZOMBIE))
		return;

	// ENet reports no end of a connection that never was, so the next Poll does.
	if (m_pImpl->pPeer != nullptr)
		enet_peer_reset(m_pImpl->pPeer);
	m_pImpl->pPeer = nullptr;
	m_pImpl->pLookup.reset();
	m_pImpl->abandoned = true;
}
} // namespace Jettison::Net
