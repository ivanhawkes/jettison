#include <jettison/net/Client.h>

#include <enet/enet.h>

#include <algorithm>
#include <deque>
#include <format>
#include <stdexcept>
#include <utility>

#include <jettison/core/Log.h>

#include "Wire.h"

namespace Jettison::Net
{
namespace
{
constexpr Core::Category kNet{"net"};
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
	Traffic traffic;
	Wire::Packer packer;

	// The last views received, oldest first, by sequence: what a delta's baseline is found in.
	std::deque<std::pair<Wire::SnapshotSequence, std::vector<std::byte>>> views;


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
		Seal::Wipe(body);
		Seal::Wipe(hello.credential);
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
		Seal::Wipe(config.credential);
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
			const std::size_t header = Wire::kKindBytes + Wire::kStepBytes + Wire::kSequenceBytes;
			const std::optional<std::span<const std::byte>> applied =
			    kept == views.end()
			        ? std::nullopt
			        : packer.Apply(body, kept->second, config.limits.maxMessageBytes - header);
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
		const std::optional<std::vector<std::byte>> message =
		    Wire::Open(*keys, *channel, *event.packet);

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
	const std::optional<Seal::Key> serverKey = Seal::ParseKey(config.serverKey);
	if (!serverKey)
		throw std::invalid_argument("net: a server's public key is 64 hex characters");
	m_pImpl->serverKey = *serverKey;
	ENetAddress address{};
	address.port = config.port;
	if (enet_address_set_host(&address, config.address.c_str()) != 0)
		throw std::runtime_error(std::format("net: '{}' does not resolve", config.address));

	m_pImpl->pHost = enet_host_create(nullptr, 1, Wire::kChannelCount, 0, 0);
	if (m_pImpl->pHost == nullptr)
		throw std::runtime_error("net: cannot open a client socket");
	m_pImpl->pHost->maximumPacketSize = config.limits.maxMessageBytes + Seal::kOverhead;
	m_pImpl->pPeer = enet_host_connect(m_pImpl->pHost, &address, Wire::kChannelCount, 0);
	if (m_pImpl->pPeer == nullptr)
	{
		enet_host_destroy(m_pImpl->pHost);
		throw std::runtime_error(
		    std::format("net: cannot connect to {}:{}", config.address, config.port));
	}
	const auto timeout = static_cast<enet_uint32>(config.limits.timeout.count());
	enet_peer_timeout(m_pImpl->pPeer, 0, timeout, timeout);
	m_pImpl->config = std::move(config);
}


Client::~Client()
{
	Seal::Wipe(m_pImpl->config.credential);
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
	ENetEvent event{};
	auto timeout = static_cast<enet_uint32>(std::max<std::int64_t>(wait.count(), 0));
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
				// The server's reason, or Closed for a timeout or a number this build does not know.
				m_pImpl->Lose(
				    event.data <= static_cast<enet_uint32>(Reason::KeyMismatch)
				        ? static_cast<Reason>(event.data)
				        : Reason::Closed,
				    events);
				break;
			case ENET_EVENT_TYPE_NONE: break;
		}
	}
	if (result < 0)
		Core::Log(Core::Severity::Error, kNet, "the client's socket failed");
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
	const std::size_t limit = m_pImpl->config.limits.maxMessageBytes;
	const std::optional<Wire::Received> packed = m_pImpl->packer.Pack(kind, body, limit);
	ENetPacket *pPacket =
	    packed ? Wire::MakePacket(*m_pImpl->keys, channel, packed->kind, packed->body, limit) : nullptr;
	return pPacket != nullptr &&
	       Wire::SendPacket(m_pImpl->pPeer, channel, pPacket, {&m_pImpl->traffic});
}


Traffic Client::TotalTraffic() const
{
	return m_pImpl->traffic;
}


void Client::Disconnect()
{
	if (m_pImpl->pPeer != nullptr && m_pImpl->state != Impl::State::Closed)
		enet_peer_disconnect_later(m_pImpl->pPeer, static_cast<enet_uint32>(Reason::Closed));
}
} // namespace Jettison::Net
