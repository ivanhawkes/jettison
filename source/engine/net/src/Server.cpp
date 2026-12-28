#include <jettison/net/Server.h>

#include <enet/enet.h>
#include <sodium.h>

#include <algorithm>
#include <array>
#include <deque>
#include <format>
#include <map>
#include <span>
#include <stdexcept>
#include <utility>

#include <jettison/core/Log.h>

#include "NetLog.h"
#include "RecordQueue.h"
#include "Wire.h"

namespace Jettison::Net
{
namespace
{
using Clock = std::chrono::steady_clock;

// A dotted IPv4 address and its terminator.
constexpr std::size_t kAddressText = 16;
} // namespace


struct Server::Impl
{
	struct Session
	{
		SessionId id{};
		ENetPeer *pPeer = nullptr;
		bool admitted = false;

		// From the client's offer on.
		std::optional<Seal::Keys> keys;
		Clock::time_point connectedAt;
		std::optional<Clock::time_point> lastSnapshot;
		std::deque<Message> inbound;
		Traffic traffic;

		// The views sent since the newest the client acknowledged, that one first, oldest first, at
		// most Wire::kKeptViews; the sequence the next takes; and the acknowledged one, a delta's
		// baseline, while it is kept.
		std::deque<std::pair<Wire::SnapshotSequence, std::vector<std::byte>>> sent;
		Wire::SnapshotSequence nextSequence = 1;
		std::optional<Wire::SnapshotSequence> acknowledged;
		RecordQueue records{SessionId{}};
		std::optional<Clock::time_point> lastRecords;
	};

	ServerConfig config;
	Verifier verifier;
	std::optional<Seal::KeyPair> key;
	ENetHost *pHost = nullptr;

	// A session's peer points back at its node, which the map never moves.
	std::map<SessionId, Session> sessions;
	std::uint32_t nextId = 1;
	std::size_t admittedCount = 0;

	// Every connection's since the server started, closed and refused ones included.
	Traffic total;

	// Each address's refusals within the window, oldest first: never more than maxFailedAttempts, as
	// an address at the bound is refused before it can fail again.
	std::map<enet_uint32, std::deque<Clock::time_point>> failures;
	Wire::Packer packer;


	Session *Find(SessionId id, bool admitted)
	{
		const auto found = sessions.find(id);
		if (found == sessions.end() || found->second.admitted != admitted)
			return nullptr;
		return &found->second;
	}


	bool Send(Session &session, Channel channel, ENetPacket *pPacket)
	{
		return Wire::SendPacket(session.pPeer, channel, pPacket, {&session.traffic, &total});
	}


	// Closes the connections past their time to say hello, and drops the refusals past the window and
	// the addresses left with none.
	void Expire(Clock::time_point now)
	{
		for (auto next = sessions.begin(); next != sessions.end();)
		{
			Session &session = (next++)->second;
			if (!session.admitted && now - session.connectedAt > config.handshakeTimeout)
				Close(session, Reason::HandshakeTimeout, nullptr);
		}
		std::erase_if(
		    failures,
		    [&](auto &entry)
		    {
			    std::deque<Clock::time_point> &times = entry.second;
			    while (!times.empty() && now - times.front() >= config.failedAttemptWindow)
				    times.pop_front();
			    return times.empty();
		    });
	}


	// The wait, or less when a connection's time to say hello is up sooner.
	std::chrono::milliseconds UntilExpiry(Clock::time_point now, std::chrono::milliseconds wait) const
	{
		for (const auto &[id, session] : sessions)
			if (!session.admitted)
				wait = std::min(
				    wait, std::chrono::ceil<std::chrono::milliseconds>(
				              session.connectedAt + config.handshakeTimeout - now));
		return std::max(wait, std::chrono::milliseconds{0});
	}


	bool Barred(const ENetAddress &address) const
	{
		const auto found = failures.find(address.host);
		return config.maxFailedAttempts != 0 && found != failures.end() &&
		       found->second.size() >= config.maxFailedAttempts;
	}


	// A refusal of the handshake's counts against the address, but ServerFull, which is no fault of
	// the client's; a firewall reads the warning when the address reaches the bound.
	void CountFailure(const ENetAddress &address, Reason reason)
	{
		if (config.maxFailedAttempts == 0 || reason == Reason::ServerFull || reason == Reason::Closed)
			return;
		std::deque<Clock::time_point> &times = failures[address.host];
		times.push_back(Clock::now());
		if (times.size() < config.maxFailedAttempts)
			return;
		std::array<char, kAddressText> text{};
		enet_address_get_host_ip(&address, text.data(), text.size());
		Core::Log(
		    Core::Severity::Warning, kNet, "{} is refused for its {} failed attempts", text.data(),
		    times.size());
	}


	// The peer is left to finish closing in ENet, which reports nothing more of it to the game.
	void Close(Session &session, Reason reason, std::vector<ServerEvent> *pEvents)
	{
		if (!session.admitted)
			CountFailure(session.pPeer->address, reason);
		enet_peer_disconnect_later(session.pPeer, static_cast<enet_uint32>(reason));
		session.pPeer->data = nullptr;
		if (session.admitted)
		{
			--admittedCount;
			if (pEvents != nullptr)
				pEvents->push_back({ServerEvent::Type::Closed, session.id, reason});
		}
		sessions.erase(session.id);
	}


	void Greet(Session &session, const Wire::Hello &hello, std::vector<ServerEvent> &events)
	{
		if (hello.protocol != config.protocol)
			return Close(session, Reason::UnknownProtocol, nullptr);
		if (std::ranges::find(config.versions, hello.version) == config.versions.end())
			return Close(session, Reason::VersionMismatch, nullptr);
		if (admittedCount >= config.maxSessions)
			return Close(session, Reason::ServerFull, nullptr);
		if (const std::optional<Reason> refusal = verifier(session.id, hello.credential))
			return Close(session, *refusal, nullptr);

		ENetPacket *pWelcome = Wire::MakePacket(
		    *session.keys, Channel::Reliable, static_cast<MessageKind>(Wire::EngineKind::Welcome), {},
		    config.limits.maxMessageBytes);
		if (pWelcome == nullptr || !Send(session, Channel::Reliable, pWelcome))
			return Close(session, Reason::Closed, nullptr);
		session.admitted = true;
		++admittedCount;
		events.push_back({ServerEvent::Type::Admitted, session.id, Reason::Closed});
	}


	// Answers the client's offer with the server's own, an ephemeral key wiped as it goes out of
	// scope, so a secret key taken later opens no recorded session.
	void Answer(Session &session, const ENetPacket &packet)
	{
		const std::optional<Wire::Offer> offer = Wire::ReadOffer(packet);
		if (!offer || !offer->proof.empty())
			return Close(session, Reason::BadMessage, nullptr);
		const Seal::KeyPair ephemeral;
		session.keys = Seal::Keys::ForServer(*key, ephemeral, offer->key);
		if (!session.keys)
			return Close(session, Reason::BadMessage, nullptr);
		ENetPacket *pOffer = Wire::MakeOffer(ephemeral.publicKey, *session.keys);
		if (pOffer == nullptr || !Send(session, Channel::Reliable, pOffer))
			Close(session, Reason::Closed, nullptr);
	}


	// A snapshot the client received becomes the baseline when it is newer than the last and kept:
	// the views before it are dropped. One that is neither changes nothing, as the unreliable channel
	// may bring it late.
	void Acknowledge(
	    Session &session, std::span<const std::byte> body, std::vector<ServerEvent> &events)
	{
		const std::optional<Wire::SnapshotSequence> sequence = Wire::ReadSequence(body);
		if (!sequence || !body.empty())
			return Close(session, Reason::BadMessage, &events);
		if (session.acknowledged && *sequence <= *session.acknowledged)
			return;
		const auto kept =
		    std::ranges::find(session.sent, *sequence, &decltype(session.sent)::value_type::first);
		if (kept == session.sent.end())
			return;
		session.sent.erase(session.sent.begin(), kept);
		session.acknowledged = sequence;
	}


	// The session's next snapshot: a delta against its baseline when it has one, else the view whole,
	// packed. Null when it is over the limit.
	ENetPacket *Snapshot(Session &session, std::uint64_t step, std::span<const std::byte> view)
	{
		const std::size_t limit = config.limits.maxMessageBytes;
		if (view.size() > limit || Wire::kSnapshotHeaderBytes > limit - view.size())
			return nullptr;
		const Wire::SnapshotSequence sequence = session.nextSequence;

		// A delta longer than the limit goes whole, as the view fits: one that compresses poorly
		// against its baseline would otherwise be refused at every send while the baseline stands.
		if (session.acknowledged)
			if (const std::optional<std::span<const std::byte>> frame =
			        packer.Delta(view, session.sent.front().second);
			    frame && Wire::kDeltaHeaderBytes <= limit &&
			    frame->size() <= limit - Wire::kDeltaHeaderBytes)
				return Wire::MakePacket(
				    *session.keys, Channel::Unreliable,
				    static_cast<MessageKind>(Wire::EngineKind::Delta),
				    Wire::DeltaBody(step, sequence, *session.acknowledged, *frame), limit);

		// Kept here: a message packing does not shorten is sent from it.
		const std::vector<std::byte> snapshot = Wire::SnapshotBody(step, sequence, view);
		const std::optional<Wire::Received> packed =
		    packer.Pack(static_cast<MessageKind>(Wire::EngineKind::Snapshot), snapshot, limit);
		return packed ? Wire::MakePacket(
		                    *session.keys, Channel::Unreliable, packed->kind, packed->body, limit)
		              : nullptr;
	}


	void Take(Session &session, const ENetEvent &event, std::vector<ServerEvent> &events)
	{
		const std::optional<Channel> channel = Wire::ChannelOf(event.channelID);
		if (!channel || (!session.admitted && *channel != Channel::Reliable))
			return Close(session, Reason::BadMessage, &events);
		if (!session.keys)
			return Answer(session, *event.packet);

		// The first sealed message is the hello: one that does not open was sealed to another key.
		std::optional<std::vector<std::byte>> message = session.keys->Open(
		    *channel,
		    {reinterpret_cast<const std::byte *>(event.packet->data), event.packet->dataLength});
		if (!message)
			return Close(session, session.admitted ? Reason::BadMessage : Reason::KeyMismatch, &events);
		// A client's messages are never packed: a Packed one, an engine kind, is closed below, so a
		// short message cannot make the server expand and queue the limit's worth.
		const std::optional<Wire::Received> received = Wire::ReadMessage(*message);
		if (!received)
			return Close(session, Reason::BadMessage, &events);

		if (!session.admitted)
		{
			if (received->kind != static_cast<MessageKind>(Wire::EngineKind::Hello))
				return Close(session, Reason::BadMessage, nullptr);

			// The credential is judged once, so no copy of it is kept past the verifier.
			std::optional<Wire::Hello> hello = Wire::DecodeHello(received->body);
			sodium_memzero(message->data(), message->size());
			message->clear();
			if (!hello)
				return Close(session, Reason::BadMessage, nullptr);
			Greet(session, *hello, events);
			sodium_memzero(hello->credential.data(), hello->credential.size());
			hello->credential.clear();
			return;
		}

		if (received->kind == static_cast<MessageKind>(Wire::EngineKind::Acknowledge))
			return Acknowledge(session, received->body, events);
		if (received->kind == static_cast<MessageKind>(Wire::EngineKind::Receipt))
		{
			const std::optional<Wire::Receipt> receipt = Wire::ReadReceipt(received->body);
			if (!receipt)
				return Close(session, Reason::BadMessage, &events);
			return session.records.Acknowledge(*receipt);
		}
		if (received->kind >= kFirstEngineKind)
			return Close(session, Reason::BadMessage, &events);
		if (session.inbound.size() >= config.maxInbound)
			return Close(session, Reason::InboundOverflow, &events);
		session.inbound.push_back(
		    {*channel, received->kind, {received->body.begin(), received->body.end()}});
	}


	void Handle(const ENetEvent &event, std::vector<ServerEvent> &events)
	{
		auto *pSession = static_cast<Session *>(event.peer->data);
		switch (event.type)
		{
			case ENET_EVENT_TYPE_CONNECT:
			{
				if (Barred(event.peer->address))
				{
					enet_peer_disconnect_later(
					    event.peer, static_cast<enet_uint32>(Reason::TooManyAttempts));
					break;
				}
				const SessionId id{nextId++};
				Session &session = sessions[id];
				session.id = id;
				session.records = RecordQueue{id};
				session.pPeer = event.peer;
				session.connectedAt = Clock::now();
				event.peer->data = &session;
				const auto timeout = static_cast<enet_uint32>(config.limits.timeout.count());
				enet_peer_timeout(event.peer, 0, timeout, timeout);
				break;
			}
			case ENET_EVENT_TYPE_RECEIVE:
				if (const std::optional<Channel> channel = Wire::ChannelOf(event.channelID))
				{
					if (pSession != nullptr)
						Wire::CountReceived(*channel, *event.packet, {&pSession->traffic, &total});
					else
						Wire::CountReceived(*channel, *event.packet, {&total});
				}
				if (pSession != nullptr)
					Take(*pSession, event, events);
				enet_packet_destroy(event.packet);
				break;
			case ENET_EVENT_TYPE_DISCONNECT:
				if (pSession != nullptr)
				{
					if (pSession->admitted)
					{
						--admittedCount;
						events.push_back({ServerEvent::Type::Closed, pSession->id, Reason::Closed});
					}
					sessions.erase(pSession->id);
					event.peer->data = nullptr;
				}
				break;
			case ENET_EVENT_TYPE_NONE: break;
		}
	}
};


Server::Server(ServerConfig config, Verifier verifier) : m_pImpl{std::make_unique<Impl>()}
{
	Wire::StartEnet();
	if (!verifier)
		throw std::invalid_argument("net: a server needs a verifier");
	m_pImpl->key.emplace(config.secretKey);
	sodium_memzero(config.secretKey.data(), config.secretKey.size());
	config.secretKey.clear();
	ENetAddress address{};
	address.host = ENET_HOST_ANY;
	address.port = config.port;
	if (!config.address.empty() && enet_address_set_host_ip(&address, config.address.c_str()) != 0)
		throw std::runtime_error(std::format("net: '{}' is not an IPv4 address", config.address));

	m_pImpl->pHost =
	    enet_host_create(&address, config.maxSessions + config.maxPending, kChannelCount, 0, 0);
	if (m_pImpl->pHost == nullptr)
		throw std::runtime_error(
		    std::format("net: cannot listen on {}:{}", config.address, config.port));

	// A longer packet is dropped by ENet before it is reassembled.
	m_pImpl->pHost->maximumPacketSize = config.limits.maxMessageBytes + Seal::kOverhead;
	if (config.maxConnectionsPerAddress != 0)
		m_pImpl->pHost->duplicatePeers = config.maxConnectionsPerAddress;
	m_pImpl->config = std::move(config);
	m_pImpl->verifier = std::move(verifier);
}


Server::~Server()
{
	if (m_pImpl->pHost == nullptr)
		return;
	for (auto &[id, session] : m_pImpl->sessions)
		enet_peer_disconnect_now(session.pPeer, static_cast<enet_uint32>(Reason::Shutdown));
	enet_host_destroy(m_pImpl->pHost);
}


std::uint16_t Server::Port() const
{
	return m_pImpl->pHost->address.port;
}


std::vector<ServerEvent> Server::Poll(std::chrono::milliseconds wait)
{
	std::vector<ServerEvent> events;
	const Clock::time_point now = Clock::now();
	m_pImpl->Expire(now);

	ENetEvent event{};
	auto timeout = static_cast<enet_uint32>(m_pImpl->UntilExpiry(now, wait).count());
	int result = 0;
	while ((result = enet_host_service(m_pImpl->pHost, &event, timeout)) > 0)
	{
		// The wait took time of its own.
		m_pImpl->Expire(Clock::now());
		m_pImpl->Handle(event, events);
		timeout = 0;
	}
	if (result < 0)
		Core::Log(Core::Severity::Error, kNet, "the server's socket failed");
	return events;
}


std::optional<Message> Server::Receive(SessionId session)
{
	Impl::Session *pSession = m_pImpl->Find(session, true);
	if (pSession == nullptr || pSession->inbound.empty())
		return std::nullopt;
	Message message = std::move(pSession->inbound.front());
	pSession->inbound.pop_front();
	return message;
}


bool Server::Send(SessionId session, Channel channel, MessageKind kind, std::span<const std::byte> body)
{
	Impl::Session *pSession = m_pImpl->Find(session, true);
	if (pSession == nullptr || kind >= kFirstEngineKind)
		return false;
	const std::size_t limit = m_pImpl->config.limits.maxMessageBytes;
	const std::optional<Wire::Received> packed = m_pImpl->packer.Pack(kind, body, limit);
	ENetPacket *pPacket =
	    packed ? Wire::MakePacket(*pSession->keys, channel, packed->kind, packed->body, limit)
	           : nullptr;
	return pPacket != nullptr && m_pImpl->Send(*pSession, channel, pPacket);
}


void Server::SendSnapshots(std::uint64_t step, const SnapshotView &view)
{
	const Clock::time_point now = Clock::now();

	// By id, so a view that disconnects a session leaves the rest to be asked.
	for (const SessionId id : Sessions())
	{
		Impl::Session *pSession = m_pImpl->Find(id, true);
		if (pSession == nullptr || (pSession->lastSnapshot &&
		                            now - *pSession->lastSnapshot < m_pImpl->config.snapshotInterval))
			continue;
		std::optional<std::vector<std::byte>> body = view(id);
		pSession = m_pImpl->Find(id, true);
		if (!body || pSession == nullptr)
			continue;
		ENetPacket *pPacket = m_pImpl->Snapshot(*pSession, step, *body);
		if (pPacket == nullptr)
		{
			Core::Log(
			    Core::Severity::Warning, kNet,
			    "session {}'s snapshot at step {} is {} bytes, over the limit",
			    static_cast<std::uint32_t>(id), step, body->size());
			continue;
		}
		if (!m_pImpl->Send(*pSession, Channel::Unreliable, pPacket))
			continue;
		pSession->lastSnapshot = now;
		pSession->sent.emplace_back(pSession->nextSequence++, std::move(*body));

		// Past the bound the oldest goes, the baseline with it if it was that.
		if (pSession->sent.size() > Wire::kKeptViews)
		{
			if (pSession->acknowledged == pSession->sent.front().first)
				pSession->acknowledged.reset();
			pSession->sent.pop_front();
		}
	}
}


void Server::SendRecords(std::uint64_t step, const KnownThings &known, const RecordBody &body)
{
	const Clock::time_point now = Clock::now();
	const ServerConfig &config = m_pImpl->config;
	const std::size_t limit = config.limits.maxMessageBytes;
	std::vector<KnownThing> things;
	for (const SessionId id : Sessions())
	{
		Impl::Session *pSession = m_pImpl->Find(id, true);
		if (pSession == nullptr ||
		    (pSession->lastRecords && now - *pSession->lastRecords < config.recordInterval))
			continue;
		things.clear();
		known(id, things);
		pSession = m_pImpl->Find(id, true);
		if (pSession == nullptr)
			continue;

		// Held here while the game encodes, which may disconnect the session.
		RecordQueue records = std::move(pSession->records);
		const std::optional<std::vector<std::byte>> update = records.Next(
		    step, now, things, [&](RecordId thing) { return body(id, thing); },
		    {config.recordInterval, std::min(config.recordBudget, limit)});
		pSession = m_pImpl->Find(id, true);
		if (pSession == nullptr)
			continue;
		pSession->records = std::move(records);
		pSession->lastRecords = now;
		if (!update)
			continue;

		// One that cannot go is found lost, as one lost on the way is.
		const std::optional<Wire::Received> packed =
		    m_pImpl->packer.Pack(static_cast<MessageKind>(Wire::EngineKind::Records), *update, limit);
		if (ENetPacket *pPacket =
		        packed ? Wire::MakePacket(
		                     *pSession->keys, Channel::Unreliable, packed->kind, packed->body, limit)
		               : nullptr)
			m_pImpl->Send(*pSession, Channel::Unreliable, pPacket);
	}
}


void Server::Disconnect(SessionId session, Reason reason)
{
	if (Impl::Session *pSession = m_pImpl->Find(session, true))
		m_pImpl->Close(*pSession, reason, nullptr);
}


bool Server::Closing() const
{
	const std::span<const ENetPeer> peers{m_pImpl->pHost->peers, m_pImpl->pHost->peerCount};
	return std::ranges::any_of(
	    peers,
	    [](const ENetPeer &peer)
	    {
		    return peer.state == ENET_PEER_STATE_DISCONNECT_LATER ||
		           peer.state == ENET_PEER_STATE_DISCONNECTING ||
		           peer.state == ENET_PEER_STATE_ACKNOWLEDGING_DISCONNECT ||
		           peer.state == ENET_PEER_STATE_ZOMBIE;
	    });
}


std::optional<Traffic> Server::SessionTraffic(SessionId session) const
{
	const auto found = m_pImpl->sessions.find(session);
	if (found == m_pImpl->sessions.end() || !found->second.admitted)
		return std::nullopt;
	return found->second.traffic;
}


Traffic Server::TotalTraffic() const
{
	return m_pImpl->total;
}


std::vector<SessionId> Server::Sessions() const
{
	std::vector<SessionId> ids;
	for (const auto &[id, session] : m_pImpl->sessions)
		if (session.admitted)
			ids.push_back(id);
	return ids;
}
} // namespace Jettison::Net
