#include <doctest/doctest.h>
#include <enet/enet.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <jettison/net/Client.h>
#include <jettison/net/Key.h>
#include <jettison/net/Server.h>
#include <jettison/net/Token.h>

#include "Seal.h"
#include "Wire.h"

using namespace Jettison::Net;
using namespace std::chrono_literals;

namespace
{
std::vector<std::byte> Bytes(std::string_view text)
{
	std::vector<std::byte> bytes;
	for (const char character : text)
		bytes.push_back(static_cast<std::byte>(character));
	return bytes;
}


std::string Text(std::span<const std::byte> bytes)
{
	std::string text;
	for (const std::byte byte : bytes)
		text.push_back(static_cast<char>(byte));
	return text;
}


// A server on an ephemeral loopback port that admits the credentials "good" and "other", recording each
// admitted session's credential as the game's actor would be, and refuses "locked" and "full" with
// those reasons, any other as BadCredential.
struct Fixture
{
	explicit Fixture(ServerConfig config = {})
	{
		config.port = 0;
		config.protocol = "test";
		config.versions = {2, 3};
		config.handshakeTimeout = 300ms;
		config.secretKey = key.secretKey;
		pServer = std::make_unique<Server>(
		    config,
		    [this](SessionId session, std::span<const std::byte> credential) -> std::optional<Reason>
		    {
			    const std::string text = Text(credential);
			    if (text == "locked")
				    return Reason::LockedOut;
			    if (text == "full")
				    return Reason::ServerFull;
			    if (text != "good" && text != "other")
				    return Reason::BadCredential;
			    actors[session] = text;
			    return std::nullopt;
		    });
	}


	ClientConfig Config(std::string credential = "good", std::uint32_t version = 3) const
	{
		ClientConfig config;
		config.port = pServer->Port();
		config.protocol = {"test", version};
		config.serverKey = key.publicKey;
		config.credential = Bytes(credential);
		return config;
	}


	// Polls both ends until the condition holds, or fails the case after two seconds.
	void Until(const std::function<bool()> &condition, std::vector<Client *> clients)
	{
		const auto deadline = std::chrono::steady_clock::now() + 2s;
		while (!condition())
		{
			REQUIRE(std::chrono::steady_clock::now() < deadline);
			for (const ServerEvent &event : pServer->Poll(1ms))
				serverEvents.push_back(event);
			for (Client *pClient : clients)
				for (ClientEvent &event : pClient->Poll())
					clientEvents[pClient].push_back(std::move(event));
		}
	}


	std::optional<ClientEvent> Last(Client &client, ClientEvent::Type type) const
	{
		const auto found = clientEvents.find(&client);
		if (found == clientEvents.end())
			return std::nullopt;
		for (const ClientEvent &event : std::views::reverse(found->second))
			if (event.type == type)
				return event;
		return std::nullopt;
	}


	Reason ClosedWith(Client &client)
	{
		Until([&] { return client.Closed(); }, {&client});
		return Last(client, ClientEvent::Type::Closed)->reason;
	}


	ServerKey key = GenerateServerKey();
	std::unique_ptr<Server> pServer;
	std::map<SessionId, std::string> actors;
	std::vector<ServerEvent> serverEvents;
	std::map<Client *, std::vector<ClientEvent>> clientEvents;
};
} // namespace


TEST_CASE("a token matches its own digest and no other")
{
	const std::string token = GenerateToken();
	CHECK(token.size() == 64);
	CHECK(token.find_first_not_of("0123456789abcdef") == std::string::npos);
	CHECK(GenerateToken() != token);

	const std::string digest = DigestToken(token);
	CHECK(digest.size() == 64);
	CHECK(digest != token);
	CHECK(TokenMatches(token, digest));
	CHECK_FALSE(TokenMatches(GenerateToken(), digest));
	CHECK_FALSE(TokenMatches(token, digest.substr(1)));
	CHECK_FALSE(TokenMatches(token, ""));
}


TEST_CASE("a server key's public half is derived from its secret, and a malformed key is refused")
{
	const ServerKey key = GenerateServerKey();
	CHECK(key.publicKey.size() == 64);
	CHECK(key.secretKey.find_first_not_of("0123456789abcdef") == std::string::npos);
	CHECK(key.publicKey != key.secretKey);
	CHECK(GenerateServerKey().secretKey != key.secretKey);
	CHECK(PublicKeyOf(key.secretKey) == key.publicKey);
	CHECK_THROWS_AS(PublicKeyOf(key.secretKey.substr(1)), std::invalid_argument);
	CHECK_THROWS_AS(PublicKeyOf(std::string(64, 'g')), std::invalid_argument);

	ServerConfig server;
	server.secretKey = "not a key";
	CHECK_THROWS_AS(
	    Server(server, [](SessionId, std::span<const std::byte>) { return std::optional<Reason>{}; }),
	    std::invalid_argument);
	ClientConfig client;
	client.port = 1;
	CHECK_THROWS_AS(Client{client}, std::invalid_argument);
}


TEST_CASE("a sealed message opens once, on its own channel, with the other end's keys only")
{
	const Seal::KeyPair server;
	const Seal::KeyPair serverEphemeral;
	const Seal::KeyPair clientEphemeral;
	std::optional<Seal::Keys> client =
	    Seal::Keys::ForClient(clientEphemeral, server.publicKey, serverEphemeral.publicKey);
	std::optional<Seal::Keys> host =
	    Seal::Keys::ForServer(server, serverEphemeral, clientEphemeral.publicKey);
	REQUIRE(client);
	REQUIRE(host);

	const auto seal = [](Seal::Keys &keys, Channel channel, std::string_view text)
	{
		std::vector<std::byte> sealed(text.size() + Seal::kOverhead);
		std::ranges::copy(Bytes(text), sealed.begin() + Seal::kCounterBytes);
		REQUIRE(keys.Seal(channel, sealed));
		return sealed;
	};
	const std::vector<std::byte> first = seal(*client, Channel::Unreliable, "credential");
	CHECK(Text(first).find("credential") == std::string::npos);
	CHECK_FALSE(client->Open(Channel::Unreliable, first));
	CHECK_FALSE(host->Open(Channel::Reliable, first));
	std::vector<std::byte> damaged = first;
	damaged.back() ^= std::byte{1};
	CHECK_FALSE(host->Open(Channel::Unreliable, damaged));
	const std::optional<std::vector<std::byte>> opened = host->Open(Channel::Unreliable, first);
	REQUIRE(opened);
	CHECK(Text(*opened) == "credential");
	CHECK_FALSE(host->Open(Channel::Unreliable, first));

	// The count is shared by both channels, and each channel accepts only what is newer than it has
	// opened: a late unreliable message is dropped, as the transport drops one.
	const std::vector<std::byte> late = seal(*client, Channel::Unreliable, "late");
	const std::vector<std::byte> request = seal(*client, Channel::Reliable, "request");
	const std::vector<std::byte> newest = seal(*client, Channel::Unreliable, "newest");
	CHECK(host->Open(Channel::Unreliable, newest));
	CHECK(host->Open(Channel::Reliable, request));
	CHECK_FALSE(host->Open(Channel::Unreliable, late));
	const std::vector<std::byte> answer = seal(*host, Channel::Reliable, "answer");
	CHECK(Text(*client->Open(Channel::Reliable, answer)) == "answer");

	// A client that pinned another key derives keys of its own. Each is sealed to a server end as
	// new, so only the key decides: the pinned client's first message opens, the other's does not.
	const Seal::KeyPair other;
	std::optional<Seal::Keys> pinned =
	    Seal::Keys::ForClient(clientEphemeral, server.publicKey, serverEphemeral.publicKey);
	std::optional<Seal::Keys> astray =
	    Seal::Keys::ForClient(clientEphemeral, other.publicKey, serverEphemeral.publicKey);
	std::optional<Seal::Keys> hostOfPinned =
	    Seal::Keys::ForServer(server, serverEphemeral, clientEphemeral.publicKey);
	std::optional<Seal::Keys> hostOfAstray =
	    Seal::Keys::ForServer(server, serverEphemeral, clientEphemeral.publicKey);
	REQUIRE((pinned && astray && hostOfPinned && hostOfAstray));
	CHECK(hostOfPinned->Open(Channel::Reliable, seal(*pinned, Channel::Reliable, "hello")));
	CHECK_FALSE(hostOfAstray->Open(Channel::Reliable, seal(*astray, Channel::Reliable, "hello")));

	// A point of small order gives no keys.
	CHECK_FALSE(Seal::Keys::ForServer(server, serverEphemeral, Seal::Key{}));
}


TEST_CASE("the last counter is sealed and opened once, and then nothing more is sealed")
{
	const Seal::KeyPair server;
	const Seal::KeyPair serverEphemeral;
	const Seal::KeyPair clientEphemeral;
	std::optional<Seal::Keys> client =
	    Seal::Keys::ForClient(clientEphemeral, server.publicKey, serverEphemeral.publicKey);
	std::optional<Seal::Keys> host =
	    Seal::Keys::ForServer(server, serverEphemeral, clientEphemeral.publicKey);
	REQUIRE((client && host));
	client->SendFrom(std::numeric_limits<std::uint64_t>::max() - 1);
	std::vector<std::byte> penultimate(Seal::kOverhead);
	std::vector<std::byte> last(Seal::kOverhead);
	std::vector<std::byte> more(Seal::kOverhead);
	REQUIRE(client->Seal(Channel::Unreliable, penultimate));
	REQUIRE(client->Seal(Channel::Unreliable, last));
	CHECK_FALSE(client->Seal(Channel::Unreliable, more));
	CHECK(host->Open(Channel::Unreliable, penultimate));
	CHECK(host->Open(Channel::Unreliable, last));
	CHECK_FALSE(host->Open(Channel::Unreliable, last));
	CHECK_FALSE(host->Open(Channel::Unreliable, penultimate));
}


// A server that does not hold the pinned key, answering a real client: one offers the pinned public
// key as its own fresh one, which would leave the hello sealed by the server's secret alone, and one
// offers a fresh key with a proof sealed by a key pair of its own. Neither is sent a hello.
TEST_CASE("a client sends no hello to a server whose offer does not prove the pinned key")
{
	REQUIRE(enet_initialize() == 0);
	ENetAddress listen{};
	REQUIRE(enet_address_set_host_ip(&listen, "127.0.0.1") == 0);
	ENetHost *pImpostor = enet_host_create(&listen, 4, 2, 0, 0);
	REQUIRE(pImpostor != nullptr);
	const ServerKey pinned = GenerateServerKey();
	const std::optional<Seal::Key> pinnedKey = Jettison::Vfs::ParsePackKey(pinned.publicKey);
	REQUIRE(pinnedKey);
	const Seal::KeyPair own;
	ClientConfig config;
	config.port = pImpostor->address.port;
	config.protocol = {"test", 3};
	config.serverKey = pinned.publicKey;
	config.credential = Bytes("good");
	Client mirrored{config};
	Client proved{config};

	std::map<ENetPeer *, int> received;
	ENetPeer *pMirrored = nullptr;
	std::vector<std::optional<Seal::Keys>> kept;
	std::map<Client *, std::optional<Reason>> closed;
	const auto deadline = std::chrono::steady_clock::now() + 2s;
	while (!closed[&mirrored] || !closed[&proved])
	{
		REQUIRE(std::chrono::steady_clock::now() < deadline);
		ENetEvent event{};
		while (enet_host_service(pImpostor, &event, 1) > 0)
		{
			if (event.type != ENET_EVENT_TYPE_RECEIVE)
				continue;
			if (++received[event.peer] == 1)
			{
				const std::optional<Wire::Offer> offer = Wire::ReadOffer(*event.packet);
				REQUIRE(offer);
				if (pMirrored == nullptr)
				{
					pMirrored = event.peer;
					std::vector<std::byte> proof(Seal::kOverhead + 2);
					ENetPacket *pOffer = Wire::MakeOffer(*pinnedKey);
					const std::size_t length = pOffer->dataLength;
					REQUIRE(enet_packet_resize(pOffer, length + proof.size()) == 0);
					std::ranges::copy(proof, reinterpret_cast<std::byte *>(pOffer->data) + length);
					enet_peer_send(event.peer, 0, pOffer);
				}
				else
				{
					const Seal::KeyPair ephemeral;
					kept.push_back(Seal::Keys::ForServer(own, ephemeral, offer->key));
					REQUIRE(kept.back());
					enet_peer_send(event.peer, 0, Wire::MakeOffer(ephemeral.publicKey, *kept.back()));
				}
			}
			enet_packet_destroy(event.packet);
		}
		for (Client *pClient : {&mirrored, &proved})
			for (const ClientEvent &clientEvent : pClient->Poll())
				if (clientEvent.type == ClientEvent::Type::Closed)
					closed[pClient] = clientEvent.reason;
	}
	CHECK(*closed[&mirrored] == Reason::KeyMismatch);
	CHECK(*closed[&proved] == Reason::KeyMismatch);

	// Each sent its offer and nothing after it.
	CHECK(received.size() == 2);
	for (const auto &[peer, count] : received)
		CHECK(count == 1);
	enet_host_destroy(pImpostor);
}


TEST_CASE("a client that pinned another server's key is refused before its credential is judged")
{
	Fixture fixture;
	ClientConfig config = fixture.Config();
	config.serverKey = GenerateServerKey().publicKey;
	Client astray{config};
	CHECK(fixture.ClosedWith(astray) == Reason::KeyMismatch);
	CHECK(fixture.actors.empty());
	CHECK(fixture.serverEvents.empty());
	CHECK(ReasonName(Reason::KeyMismatch) == "key mismatch");

	Client pinned{fixture.Config()};
	fixture.Until([&] { return pinned.Admitted(); }, {&pinned});
}


TEST_CASE("a host name is looked up without holding its caller, and one that is none closes the client")
{
	Fixture fixture;
	ClientConfig named = fixture.Config();
	named.address = "localhost";
	Client client{named};
	fixture.Until([&] { return client.Admitted(); }, {&client});

	ClientConfig nowhere = fixture.Config();
	nowhere.address = "nowhere.invalid";
	const auto start = std::chrono::steady_clock::now();
	Client lost{nowhere};
	CHECK(std::chrono::steady_clock::now() - start < 500ms);

	// As long as the machine's name servers take to say so.
	std::vector<ClientEvent> events;
	while (events.empty() && std::chrono::steady_clock::now() - start < 60s)
		events = lost.Poll(100ms);
	REQUIRE(events.size() == 1);
	CHECK(events[0].type == ClientEvent::Type::Closed);
	CHECK(events[0].reason == Reason::Unresolved);
	CHECK(lost.Closed());
}


TEST_CASE("a client disconnected before it connects closes at its next poll")
{
	const Fixture fixture;
	for (const char *pAddress : {"127.0.0.1", "localhost"})
	{
		ClientConfig config = fixture.Config();
		config.address = pAddress;
		Client client{config};
		client.Disconnect();
		const std::vector<ClientEvent> events = client.Poll();
		REQUIRE(events.size() == 1);
		CHECK(events[0].reason == Reason::Closed);
		CHECK(client.Closed());
	}
}


TEST_CASE("an admitted client exchanges messages and is sent its own snapshot at a bounded rate")
{
	ServerConfig config;
	config.snapshotInterval = 10min;
	Fixture fixture{config};
	Client first{fixture.Config("good")};
	Client second{fixture.Config("other", 2)};
	fixture.Until([&] { return first.Admitted() && second.Admitted(); }, {&first, &second});
	REQUIRE(fixture.pServer->Sessions().size() == 2);
	REQUIRE(fixture.actors.size() == 2);
	CHECK(
	    std::ranges::count(fixture.serverEvents, ServerEvent::Type::Admitted, &ServerEvent::type) == 2);

	const std::vector<std::byte> request = Bytes("buy");
	CHECK(first.Send(Channel::Reliable, 7, request));
	CHECK_FALSE(first.Send(Channel::Reliable, kFirstEngineKind, request));
	const SessionId firstSession = fixture.actors.begin()->second == "good"
	                                   ? fixture.actors.begin()->first
	                                   : fixture.actors.rbegin()->first;
	std::optional<Message> received;
	fixture.Until(
	    [&]
	    {
		    received = fixture.pServer->Receive(firstSession);
		    return received.has_value();
	    },
	    {&first, &second});
	CHECK(received->kind == 7);
	CHECK(received->channel == Channel::Reliable);
	CHECK(Text(received->body) == "buy");

	CHECK(fixture.pServer->Send(firstSession, Channel::Reliable, 8, Bytes("done")));
	fixture.Until(
	    [&] { return fixture.Last(first, ClientEvent::Type::Message).has_value(); }, {&first});
	CHECK(fixture.Last(first, ClientEvent::Type::Message)->message.kind == 8);

	// Each session's view is its own actor's, and the second call inside the interval sends nothing.
	int views = 0;
	const SnapshotView view = [&](SessionId session) -> std::optional<std::vector<std::byte>>
	{
		++views;
		return Bytes("seen by " + fixture.actors.at(session));
	};
	fixture.pServer->SendSnapshots(41, view);
	fixture.pServer->SendSnapshots(42, view);
	CHECK(views == 2);
	fixture.Until(
	    [&]
	    {
		    return fixture.Last(first, ClientEvent::Type::Snapshot) &&
		           fixture.Last(second, ClientEvent::Type::Snapshot);
	    },
	    {&first, &second});
	const ClientEvent snapshot = *fixture.Last(first, ClientEvent::Type::Snapshot);
	CHECK(snapshot.step == 41);
	CHECK(Text(snapshot.message.body) == "seen by good");
	CHECK(Text(fixture.Last(second, ClientEvent::Type::Snapshot)->message.body) == "seen by other");
}


TEST_CASE("simulated conditions hold a client's messages each way, lose unreliable ones and keep order")
{
	Fixture fixture;
	ClientConfig steadyConfig = fixture.Config("good");
	steadyConfig.simulated =
	    SimulatedConditions{.latency = 50ms, .jitter = 0ms, .loss = 0.25, .seed = 1};
	ClientConfig jitteryConfig = fixture.Config("other");
	jitteryConfig.simulated =
	    SimulatedConditions{.latency = 30ms, .jitter = 25ms, .loss = 0.0, .seed = 2};
	Client steady{steadyConfig};
	Client jittery{jitteryConfig};
	fixture.Until([&] { return steady.Admitted() && jittery.Admitted(); }, {&steady, &jittery});
	std::map<Client *, SessionId> sessions;
	for (const auto &[session, actor] : fixture.actors)
		sessions[actor == "good" ? &steady : &jittery] = session;

	// What each end has been given, by client and channel, as the numbers sent.
	std::map<Client *, std::map<Channel, std::vector<int>>> atServer;
	std::map<Client *, std::map<Channel, std::vector<int>>> atClient;
	const auto take = [&]
	{
		for (auto &[pClient, session] : sessions)
		{
			while (const std::optional<Message> message = fixture.pServer->Receive(session))
				atServer[pClient][message->channel].push_back(std::stoi(Text(message->body)));
			for (const ClientEvent &event : std::exchange(fixture.clientEvents[pClient], {}))
				if (event.type == ClientEvent::Type::Message)
					atClient[pClient][event.message.channel].push_back(
					    std::stoi(Text(event.message.body)));
		}
	};
	const auto send = [&](int number)
	{
		for (auto &[pClient, session] : sessions)
			for (const Channel channel : {Channel::Reliable, Channel::Unreliable})
			{
				CHECK(pClient->Send(channel, 1, Bytes(std::to_string(number))));
				CHECK(fixture.pServer->Send(session, channel, 1, Bytes(std::to_string(number))));
			}
	};

	// Held the latency each way, less the part of a millisecond the client's count rounds off: on
	// loopback with none, a message takes well under a millisecond.
	const auto sent = std::chrono::steady_clock::now();
	send(0);
	fixture.Until(
	    [&]
	    {
		    take();
		    return !atServer[&steady][Channel::Reliable].empty();
	    },
	    {&steady, &jittery});
	CHECK(std::chrono::steady_clock::now() - sent >= 49ms);
	fixture.Until(
	    [&]
	    {
		    take();
		    return !atClient[&steady][Channel::Reliable].empty();
	    },
	    {&steady, &jittery});
	CHECK(std::chrono::steady_clock::now() - sent >= 49ms);

	// A message a millisecond or more, each way on each channel, until the last has had time to arrive.
	constexpr int kMessages = 200;
	for (int number = 1; number < kMessages; ++number)
	{
		send(number);
		const auto next = std::chrono::steady_clock::now() + 1ms;
		fixture.Until(
		    [&]
		    {
			    take();
			    return std::chrono::steady_clock::now() >= next;
		    },
		    {&steady, &jittery});
	}
	const auto settled = std::chrono::steady_clock::now() + 200ms;
	fixture.Until(
	    [&]
	    {
		    take();
		    return std::chrono::steady_clock::now() >= settled;
	    },
	    {&steady, &jittery});

	std::vector<int> all(kMessages);
	std::iota(all.begin(), all.end(), 0);
	for (auto *pGiven : {&atServer, &atClient})
	{
		std::map<Client *, std::map<Channel, std::vector<int>>> &given = *pGiven;

		// Reliable: every one, in order, the jitter notwithstanding.
		CHECK(given[&steady][Channel::Reliable] == all);
		CHECK(given[&jittery][Channel::Reliable] == all);

		// Unreliable: never one older than one given before it. A quarter lost with no jitter; none
		// lost with jitter, but those a newer one overtook dropped.
		for (Client *pClient : {&steady, &jittery})
		{
			const std::vector<int> &unreliable = given[pClient][Channel::Unreliable];
			CHECK(std::ranges::adjacent_find(unreliable, std::greater_equal{}) == unreliable.end());
		}
		CHECK(given[&steady][Channel::Unreliable].size() > 120);
		CHECK(given[&steady][Channel::Unreliable].size() < 180);
		CHECK(given[&jittery][Channel::Unreliable].size() > 0);
		CHECK(given[&jittery][Channel::Unreliable].size() < kMessages);
	}
}


TEST_CASE(
    "a message held under simulated conditions arrives though a snapshot is acknowledged meanwhile")
{
	Fixture fixture;
	ClientConfig config = fixture.Config();
	config.simulated = SimulatedConditions{.latency = 50ms, .jitter = 0ms, .loss = 0.0, .seed = 1};
	Client client{config};
	fixture.Until([&] { return client.Admitted(); }, {&client});
	const SessionId session = fixture.pServer->Sessions().front();

	// Held when the acknowledgement, which is not, goes out on the same channel.
	CHECK(client.Send(Channel::Unreliable, 1, Bytes("input")));
	fixture.pServer->SendSnapshots(1, [](SessionId) { return Bytes("view"); });
	std::optional<Message> message;
	fixture.Until(
	    [&]
	    {
		    message = fixture.pServer->Receive(session);
		    return message || client.Closed();
	    },
	    {&client});
	REQUIRE(message);
	CHECK(Text(message->body) == "input");
	CHECK(fixture.pServer->Sessions().size() == 1);
	CHECK_FALSE(client.Send(Channel::Unreliable, 1, std::vector<std::byte>(Limits{}.maxMessageBytes)));
}


TEST_CASE("traffic is counted as sealed, by channel, for each session, in all and at the client")
{
	Fixture fixture;
	Client client{fixture.Config()};
	fixture.Until([&] { return client.Admitted(); }, {&client});
	const SessionId session = fixture.pServer->Sessions().front();
	const auto reliable = static_cast<std::size_t>(Channel::Reliable);
	const auto unreliable = static_cast<std::size_t>(Channel::Unreliable);

	// The handshake: the client's offer and hello, the server's offer and welcome.
	const Traffic handshake = *fixture.pServer->SessionTraffic(session);
	CHECK(handshake.received[reliable].messages == 2);
	CHECK(handshake.sent[reliable].messages == 2);
	CHECK(client.TotalTraffic().sent[reliable].bytes == handshake.received[reliable].bytes);

	CHECK(client.Send(Channel::Reliable, 7, Bytes("buy")));
	fixture.Until([&] { return fixture.pServer->Receive(session).has_value(); }, {&client});
	fixture.pServer->SendSnapshots(41, [](SessionId) { return Bytes("seen"); });

	// Until the client's acknowledgement of it is in.
	fixture.Until(
	    [&]
	    {
		    return fixture.pServer->SessionTraffic(session)
		               ->received[static_cast<std::size_t>(Channel::Unreliable)]
		               .messages == 1;
	    },
	    {&client});

	const Traffic server = *fixture.pServer->SessionTraffic(session);
	const Traffic mine = client.TotalTraffic();
	CHECK(server.received[reliable].messages == 3);
	CHECK(
	    server.received[reliable].bytes - handshake.received[reliable].bytes ==
	    Wire::kKindBytes + 3 + Seal::kOverhead);
	CHECK(server.sent[unreliable].messages == 1);
	CHECK(server.sent[unreliable].bytes == Wire::kSnapshotHeaderBytes + 4 + Seal::kOverhead);
	CHECK(
	    server.received[unreliable].bytes == Wire::kKindBytes + Wire::kSequenceBytes + Seal::kOverhead);
	for (const std::size_t channel : {reliable, unreliable})
	{
		CHECK(mine.sent[channel].bytes == server.received[channel].bytes);
		CHECK(mine.received[channel].bytes == server.sent[channel].bytes);
	}

	// A closed session's traffic stays in the server's total.
	fixture.pServer->Disconnect(session, Reason::Shutdown);
	CHECK_FALSE(fixture.pServer->SessionTraffic(session).has_value());
	CHECK(fixture.pServer->TotalTraffic().received[reliable].bytes == server.received[reliable].bytes);
	CHECK(fixture.pServer->TotalTraffic().sent[unreliable].bytes == server.sent[unreliable].bytes);
}


TEST_CASE("a message packed expands to itself, and one packed wrongly or past the limit does not")
{
	Wire::Packer packer;
	const std::size_t limit = Limits{}.maxMessageBytes;
	std::string text;
	while (text.size() < 40'000)
		text += "Venue Ore Vale Station, Item Drinking Water, a tote at 1200; ";
	const std::vector<std::byte> body = Bytes(text);

	// Short or incompressible messages go as they are.
	const std::vector<std::byte> request = Bytes("buy");
	CHECK(packer.Pack(7, request, limit)->kind == 7);
	std::vector<std::byte> noise(2'000);
	std::uint64_t state = 0x9E37'79B9'7F4A'7C15;
	for (std::byte &byte : noise)
	{
		state ^= state << 13;
		state ^= state >> 7;
		state ^= state << 17;
		byte = static_cast<std::byte>(state >> 56);
	}
	CHECK(packer.Pack(7, noise, limit)->kind == 7);
	CHECK_FALSE(packer.Pack(7, std::vector<std::byte>(limit), limit).has_value());

	const Wire::Received packed = *packer.Pack(7, body, limit);
	REQUIRE(packed.kind == static_cast<MessageKind>(Wire::EngineKind::Packed));
	CHECK(packed.body.size() * 10 < body.size());
	const std::vector<std::byte> sent{packed.body.begin(), packed.body.end()};
	Wire::Packer other;
	const std::optional<Wire::Received> expanded = other.Unpack({packed.kind, sent}, limit);
	REQUIRE(expanded.has_value());
	CHECK(expanded->kind == 7);
	CHECK(std::ranges::equal(expanded->body, body));
	CHECK(other.Unpack({7, request}, limit)->kind == 7);

	// Past the receiver's limit, cut short, or holding another packed message: refused.
	CHECK_FALSE(other.Unpack({packed.kind, sent}, body.size() + 1).has_value());
	CHECK(other.Unpack({packed.kind, sent}, body.size() + Wire::kKindBytes).has_value());
	const std::vector<std::byte> cut{sent.begin(), sent.end() - 1};
	CHECK_FALSE(other.Unpack({packed.kind, cut}, limit).has_value());
	std::vector<std::byte> nested = sent;
	nested[0] = static_cast<std::byte>(static_cast<MessageKind>(Wire::EngineKind::Packed) & 0xFF);
	nested[1] = static_cast<std::byte>(static_cast<MessageKind>(Wire::EngineKind::Packed) >> 8);
	CHECK_FALSE(other.Unpack({packed.kind, nested}, limit).has_value());
	CHECK_FALSE(other.Unpack({packed.kind, std::span{sent}.first(1)}, limit).has_value());
}


TEST_CASE("a long view and a long message go packed to the client, and a client's go as they are")
{
	Fixture fixture;
	Client client{fixture.Config()};
	fixture.Until([&] { return client.Admitted(); }, {&client});
	const SessionId session = fixture.pServer->Sessions().front();
	const auto reliable = static_cast<std::size_t>(Channel::Reliable);
	const auto unreliable = static_cast<std::size_t>(Channel::Unreliable);
	std::string text;
	while (text.size() < 50'000)
		text += "company Ada Freight, ship Kestrel, docked at Venue Ore Steppe Station; ";
	const std::vector<std::byte> view = Bytes(text);
	const Traffic before = *fixture.pServer->SessionTraffic(session);

	fixture.pServer->SendSnapshots(9, [&](SessionId) { return std::optional{view}; });
	CHECK(fixture.pServer->Send(session, Channel::Reliable, 8, view));
	CHECK(client.Send(Channel::Reliable, 7, view));
	std::optional<Message> received;
	fixture.Until(
	    [&]
	    {
		    if (!received)
			    received = fixture.pServer->Receive(session);
		    return received && fixture.Last(client, ClientEvent::Type::Snapshot) &&
		           fixture.Last(client, ClientEvent::Type::Message);
	    },
	    {&client});
	CHECK(received->kind == 7);
	CHECK(received->body == view);
	const ClientEvent snapshot = *fixture.Last(client, ClientEvent::Type::Snapshot);
	CHECK(snapshot.step == 9);
	CHECK(snapshot.message.body == view);
	CHECK(fixture.Last(client, ClientEvent::Type::Message)->message.body == view);

	const Traffic after = *fixture.pServer->SessionTraffic(session);
	CHECK((after.sent[unreliable].bytes - before.sent[unreliable].bytes) * 10 < view.size());
	CHECK((after.sent[reliable].bytes - before.sent[reliable].bytes) * 10 < view.size());
	CHECK(after.received[reliable].bytes - before.received[reliable].bytes > view.size());
}


TEST_CASE("a view goes as a delta on the one the client acknowledged, and whole once that is dropped")
{
	ServerConfig config;
	config.snapshotInterval = 0ms;
	Fixture fixture{config};
	Client client{fixture.Config()};
	fixture.Until([&] { return client.Admitted(); }, {&client});
	const SessionId session = fixture.pServer->Sessions().front();
	const auto unreliable = static_cast<std::size_t>(Channel::Unreliable);
	std::string text;
	for (std::uint64_t line = 0; text.size() < 50'000; ++line)
		text += std::format(
		    "market {}, item {}, bid {} ask {}, {} totes; ", line % 17, line * 7 % 23,
		    1'000 + line * 7'919 % 997, 1'200 + line * 104'729 % 991, line * 31 % 89);
	const auto viewAt = [&](std::uint64_t step)
	{
		std::string changed = text;
		changed.replace(100, 6, std::to_string(100'000 + step));
		return Bytes(changed);
	};
	const auto send = [&](std::uint64_t step)
	{
		const std::uint64_t before = fixture.pServer->SessionTraffic(session)->sent[unreliable].bytes;
		fixture.pServer->SendSnapshots(step, [&](SessionId) { return std::optional{viewAt(step)}; });
		(void)fixture.pServer->Poll();
		return fixture.pServer->SessionTraffic(session)->sent[unreliable].bytes - before;
	};
	const auto acknowledged = [&](std::uint64_t count)
	{
		fixture.Until(
		    [&]
		    {
			    return fixture.pServer->SessionTraffic(session)->received[unreliable].messages == count;
		    },
		    {&client});
	};

	// Whole and packed at first; once that is acknowledged, a delta of a few dozen bytes.
	const std::uint64_t whole = send(1);
	acknowledged(1);
	CHECK(send(2) < 200);
	acknowledged(2);
	CHECK(whole > 1'000);

	// The client hears nothing more for a while: deltas on the second, until a fifth view held drops
	// it, and the next goes whole.
	CHECK(send(3) < 200);
	CHECK(send(4) < 200);
	CHECK(send(5) < 200);
	CHECK(send(6) < 200);
	CHECK(send(7) > 1'000);
	fixture.Until(
	    [&]
	    {
		    const std::optional<ClientEvent> last = fixture.Last(client, ClientEvent::Type::Snapshot);
		    return last && last->step == 7;
	    },
	    {&client});
	std::size_t seen = 0;
	for (const ClientEvent &event : fixture.clientEvents.at(&client))
		if (event.type == ClientEvent::Type::Snapshot)
		{
			CHECK(event.message.body == viewAt(event.step));
			++seen;
		}
	CHECK(seen >= 3);
}


TEST_CASE("a view that fits whole but not as a delta on the acknowledged one goes whole")
{
	ServerConfig config;
	config.snapshotInterval = 0ms;
	Fixture fixture{config};
	Client client{fixture.Config()};
	fixture.Until([&] { return client.Admitted(); }, {&client});
	const SessionId session = fixture.pServer->Sessions().front();
	const auto unreliable = static_cast<std::size_t>(Channel::Unreliable);
	fixture.pServer->SendSnapshots(1, [](SessionId) { return std::optional{Bytes("small")}; });
	fixture.Until(
	    [&] { return fixture.pServer->SessionTraffic(session)->received[unreliable].messages == 1; },
	    {&client});

	// Bytes no compressor shortens, as many as fit whole: their delta is longer than the limit.
	std::vector<std::byte> noise(Limits{}.maxMessageBytes - Wire::kSnapshotHeaderBytes);
	std::uint32_t state = 1;
	for (std::byte &byte : noise)
	{
		state = state * 1664525u + 1013904223u;
		byte = static_cast<std::byte>(state >> 24);
	}
	fixture.pServer->SendSnapshots(2, [&](SessionId) { return std::optional{noise}; });
	fixture.Until(
	    [&]
	    {
		    const std::optional<ClientEvent> last = fixture.Last(client, ClientEvent::Type::Snapshot);
		    return last && last->step == 2;
	    },
	    {&client});
	CHECK(fixture.Last(client, ClientEvent::Type::Snapshot)->message.body == noise);
}


TEST_CASE("a declined view is asked again at once, and a session a view closes is not asked")
{
	ServerConfig config;
	config.snapshotInterval = 10min;
	Fixture fixture{config};
	Client first{fixture.Config("good")};
	Client second{fixture.Config("other")};
	fixture.Until([&] { return first.Admitted() && second.Admitted(); }, {&first, &second});
	const std::vector<SessionId> sessions = fixture.pServer->Sessions();
	REQUIRE(sessions.size() == 2);

	// The first session's view is declined: the next call asks it alone, the other's interval running.
	std::vector<SessionId> asked;
	const SnapshotView declining = [&](SessionId session) -> std::optional<std::vector<std::byte>>
	{
		asked.push_back(session);
		if (session == sessions[0])
			return std::nullopt;
		return Bytes("view");
	};
	fixture.pServer->SendSnapshots(1, declining);
	CHECK(asked == sessions);
	asked.clear();
	fixture.pServer->SendSnapshots(2, declining);
	CHECK(asked == std::vector{sessions[0]});

	// A view that closes a session still to be asked leaves it out.
	Fixture other{config};
	Client third{other.Config("good")};
	Client fourth{other.Config("other")};
	other.Until([&] { return third.Admitted() && fourth.Admitted(); }, {&third, &fourth});
	const std::vector<SessionId> both = other.pServer->Sessions();
	REQUIRE(both.size() == 2);
	asked.clear();
	other.pServer->SendSnapshots(
	    1,
	    [&](SessionId session)
	    {
		    asked.push_back(session);
		    other.pServer->Disconnect(both[1], Reason::Shutdown);
		    return std::optional{Bytes("view")};
	    });
	CHECK(asked == std::vector{both[0]});
}


TEST_CASE("a session is sent the records of what it knows beside its view, and told what has left")
{
	ServerConfig config;
	config.snapshotInterval = 0ms;
	config.recordInterval = 1ms;
	Fixture fixture{config};
	const RecordRate still{kWhenChanged, kWhenChanged, 1.0f};
	std::map<std::string, std::vector<std::uint32_t>> known{{"good", {1, 2, 3}}, {"other", {3}}};
	std::uint64_t step = 0;
	const auto send = [&]
	{
		fixture.pServer->SendSnapshots(
		    ++step, [&](SessionId session) { return std::optional{Bytes(fixture.actors[session])}; });
		fixture.pServer->SendRecords(
		    step,
		    [&](SessionId session, std::vector<KnownThing> &into)
		    {
			    for (const std::uint32_t id : known[fixture.actors[session]])
				    into.push_back({static_cast<RecordId>(id), still, 0});
		    },
		    [&](SessionId session, RecordId id)
		    {
			    return Bytes(fixture.actors[session] + std::to_string(static_cast<std::uint32_t>(id)));
		    });
	};

	// What each client holds, by the records it was given.
	std::map<Client *, std::map<std::uint32_t, std::string>> held;
	const auto take = [&]
	{
		for (auto &[pClient, events] : fixture.clientEvents)
		{
			for (const ClientEvent &event : events)
				for (const Record &record : event.records)
				{
					CHECK(event.type == ClientEvent::Type::Records);
					CHECK(event.step != 0);
					if (record.body)
						held[pClient][static_cast<std::uint32_t>(record.id)] = Text(*record.body);
					else
						held[pClient].erase(static_cast<std::uint32_t>(record.id));
				}
			std::erase_if(
			    events,
			    [](const ClientEvent &event) { return event.type == ClientEvent::Type::Records; });
		}
	};
	const auto until = [&](Client &client, const std::map<std::uint32_t, std::string> &holds,
	                       const std::vector<Client *> &clients)
	{
		fixture.Until(
		    [&]
		    {
			    send();
			    take();
			    return held[&client] == holds;
		    },
		    clients);
	};
	std::optional<Client> client{fixture.Config("good")};
	Client other{fixture.Config("other")};
	until(*client, {{1, "good1"}, {2, "good2"}, {3, "good3"}}, {&*client, &other});
	until(other, {{3, "other3"}}, {&*client, &other});
	CHECK(fixture.Last(*client, ClientEvent::Type::Snapshot)->message.body == Bytes("good"));
	known["good"] = {2};
	until(*client, {{2, "good2"}}, {&*client, &other});

	// Settled, records cost nothing more.
	const auto unreliable = static_cast<std::size_t>(Channel::Unreliable);
	const auto records = [&]
	{
		fixture.pServer->SendRecords(
		    step,
		    [&](SessionId, std::vector<KnownThing> &into) { into.push_back({RecordId{2}, still, 0}); },
		    [](SessionId, RecordId) { return Bytes("again"); });
		return fixture.pServer->SessionTraffic(fixture.pServer->Sessions().front())
		    ->sent[unreliable]
		    .messages;
	};
	std::uint64_t before = 0;
	fixture.Until([&] { return records() == std::exchange(before, records()); }, {&*client, &other});

	// A new client is told everything again.
	fixture.clientEvents.erase(&*client);
	held.erase(&*client);
	client.emplace(fixture.Config("good"));
	until(*client, {{2, "good2"}}, {&*client, &other});
}


// The line loses a message before the client reads it, so nothing lost is ever acknowledged.
TEST_CASE("records and views lost on the way reach the client in the end")
{
	ServerConfig config;
	config.snapshotInterval = 20ms;
	config.recordInterval = 5ms;
	config.recordBudget = 100;
	Fixture fixture{config};
	ClientConfig lossy = fixture.Config();
	lossy.simulated = SimulatedConditions{.latency = 5ms, .jitter = 2ms, .loss = 0.4, .seed = 3};
	Client client{lossy};
	std::set<std::uint32_t> held;
	std::uint64_t step = 0;
	std::uint64_t seen = 0;
	fixture.Until(
	    [&]
	    {
		    for (const ClientEvent &event : std::exchange(fixture.clientEvents[&client], {}))
		    {
			    for (const Record &record : event.records)
				    held.insert(static_cast<std::uint32_t>(record.id));
			    if (event.type != ClientEvent::Type::Snapshot)
				    continue;
			    CHECK(event.message.body == Bytes(std::format("view {}", event.step)));
			    ++seen;
		    }
		    ++step;
		    fixture.pServer->SendSnapshots(
		        step, [&](SessionId) { return std::optional{Bytes(std::format("view {}", step))}; });
		    fixture.pServer->SendRecords(
		        step,
		        [](SessionId, std::vector<KnownThing> &into)
		        {
			        for (std::uint32_t id = 0; id < 40; ++id)
				        into.push_back(
				            {static_cast<RecordId>(id), {kWhenChanged, kWhenChanged, 1.0f}, 0});
		        },
		        [](SessionId, RecordId) { return Bytes("a thing"); });
		    return held.size() == 40 && seen >= 5;
	    },
	    {&client});
}


TEST_CASE("a session closed as its records are asked for or encoded is sent none")
{
	Fixture fixture;
	Client first{fixture.Config("good")};
	Client second{fixture.Config("other")};
	fixture.Until([&] { return first.Admitted() && second.Admitted(); }, {&first, &second});
	const std::vector<SessionId> both = fixture.pServer->Sessions();
	int encoded = 0;
	fixture.pServer->SendRecords(
	    1,
	    [&](SessionId session, std::vector<KnownThing> &into)
	    {
		    if (session == both[0])
			    fixture.pServer->Disconnect(session, Reason::Shutdown);
		    into.push_back({RecordId{1}, {}, 0});
	    },
	    [&](SessionId session, RecordId)
	    {
		    ++encoded;
		    CHECK(session == both[1]);
		    fixture.pServer->Disconnect(session, Reason::Shutdown);
		    return Bytes("last");
	    });
	CHECK(encoded == 1);
	CHECK(fixture.pServer->Sessions().empty());
}


TEST_CASE("an admitted end that stops answering is closed at the other once its timeout passes")
{
	constexpr auto kTimeout = 200ms;
	ServerConfig config;
	config.limits.timeout = kTimeout;
	for (const bool clientSilent : {true, false})
	{
		CAPTURE(clientSilent);
		Fixture fixture{config};
		ClientConfig clientConfig = fixture.Config();
		clientConfig.limits.timeout = kTimeout;
		Client client{clientConfig};
		fixture.Until([&] { return client.Admitted(); }, {&client});
		if (clientSilent)
		{
			fixture.Until([&] { return fixture.pServer->Sessions().empty(); }, {});
			CHECK(
			    std::ranges::count(
			        fixture.serverEvents, ServerEvent::Type::Closed, &ServerEvent::type) == 1);
			continue;
		}
		const auto deadline = std::chrono::steady_clock::now() + 2s;
		while (!client.Closed())
		{
			REQUIRE(std::chrono::steady_clock::now() < deadline);
			(void)client.Poll(1ms);
		}
	}
}


TEST_CASE("a second disconnect leaves the first's close to finish, with what was queued before it")
{
	Fixture fixture;
	Client client{fixture.Config()};
	fixture.Until([&] { return client.Admitted(); }, {&client});
	const SessionId session = fixture.pServer->Sessions().front();
	const auto reliable = static_cast<std::size_t>(Channel::Reliable);
	const auto before = fixture.pServer->TotalTraffic().received[reliable].messages;
	CHECK(client.Send(Channel::Reliable, 7, Bytes("bye")));
	client.Disconnect();
	client.Disconnect();
	fixture.Until([&] { return fixture.pServer->Sessions().empty() && client.Closed(); }, {&client});
	CHECK(fixture.pServer->TotalTraffic().received[reliable].messages == before + 1);
	REQUIRE(fixture.serverEvents.back().type == ServerEvent::Type::Closed);
	CHECK(fixture.serverEvents.back().session == session);
	CHECK(fixture.serverEvents.back().reason == Reason::Closed);
	CHECK(fixture.Last(client, ClientEvent::Type::Closed)->reason == Reason::Closed);
}


TEST_CASE("a hello is refused for its protocol, its version, the verifier's reason or a full server")
{
	ServerConfig config;
	config.maxSessions = 1;
	Fixture fixture{config};

	ClientConfig unknown = fixture.Config();
	unknown.protocol.name = "other";
	Client stranger{unknown};
	CHECK(fixture.ClosedWith(stranger) == Reason::UnknownProtocol);

	Client old{fixture.Config("good", 1)};
	CHECK(fixture.ClosedWith(old) == Reason::VersionMismatch);

	Client impostor{fixture.Config("bad")};
	CHECK(fixture.ClosedWith(impostor) == Reason::BadCredential);
	Client locked{fixture.Config("locked")};
	CHECK(fixture.ClosedWith(locked) == Reason::LockedOut);
	CHECK(fixture.actors.empty());
	CHECK(fixture.serverEvents.empty());

	// Reconnecting after a refusal is a new session, and one more than the server allows is refused.
	Client player{fixture.Config()};
	fixture.Until([&] { return player.Admitted(); }, {&player});
	Client late{fixture.Config("other")};
	CHECK(fixture.ClosedWith(late) == Reason::ServerFull);
	CHECK(player.Admitted());
}


TEST_CASE("an address refused too often is refused at once until its refusals age out")
{
	ServerConfig config;
	config.maxSessions = 1;
	config.maxFailedAttempts = 2;
	config.failedAttemptWindow = 500ms;
	Fixture fixture{config};

	// Neither an admission nor a full server, the engine's or the verifier's, counts against the
	// address.
	Client player{fixture.Config()};
	fixture.Until([&] { return player.Admitted(); }, {&player});
	Client late{fixture.Config("other")};
	CHECK(fixture.ClosedWith(late) == Reason::ServerFull);
	player.Disconnect();
	fixture.Until([&] { return fixture.pServer->Sessions().empty(); }, {&player});
	Client capped{fixture.Config("full")};
	CHECK(fixture.ClosedWith(capped) == Reason::ServerFull);

	Client first{fixture.Config("bad")};
	CHECK(fixture.ClosedWith(first) == Reason::BadCredential);
	Client second{fixture.Config("good", 1)};
	CHECK(fixture.ClosedWith(second) == Reason::VersionMismatch);
	Client barred{fixture.Config()};
	CHECK(fixture.ClosedWith(barred) == Reason::TooManyAttempts);

	std::this_thread::sleep_for(config.failedAttemptWindow);
	Client again{fixture.Config()};
	fixture.Until([&] { return again.Admitted(); }, {&again});
}


TEST_CASE("what arrives as the server waits is judged by the time it arrives, not when the wait began")
{
	ServerConfig config;
	config.maxFailedAttempts = 1;
	config.failedAttemptWindow = 200ms;
	Fixture fixture{config};

	// A server in one long wait, and a client that goes quiet for longer than the limit first.
	const auto closedAfter = [&](Client &client, std::chrono::milliseconds quiet)
	{
		std::optional<Reason> closed;
		std::atomic<bool> done{false};
		const std::jthread late{
		    [&]
		    {
			    std::this_thread::sleep_for(quiet);
			    const auto deadline = std::chrono::steady_clock::now() + 2s;
			    while (!client.Admitted() && !closed && std::chrono::steady_clock::now() < deadline)
				    for (const ClientEvent &event : client.Poll(1ms))
					    if (event.type == ClientEvent::Type::Closed)
						    closed = event.reason;
			    done = true;
		    }};
		while (!done)
			fixture.pServer->Poll(1s);
		return closed;
	};

	// The server's offer is out, and the client's hello late.
	Client slow{fixture.Config()};
	const auto offers = [&] { return fixture.pServer->TotalTraffic().sent[0].messages; };
	const auto deadline = std::chrono::steady_clock::now() + 2s;
	while (offers() == 0)
	{
		REQUIRE(std::chrono::steady_clock::now() < deadline);
		slow.Poll();
		fixture.pServer->Poll(1ms);
	}
	CHECK(closedAfter(slow, 400ms) == Reason::HandshakeTimeout);
	CHECK(fixture.actors.empty());

	// That refusal bars the address until it ages out, as the server waits.
	Client again{fixture.Config()};
	CHECK_FALSE(closedAfter(again, 300ms).has_value());
	CHECK(again.Admitted());
}


TEST_CASE("connections from one address past its bound go unanswered")
{
	ServerConfig config;
	config.maxConnectionsPerAddress = 2;
	Fixture fixture{config};

	Client one{fixture.Config()};
	Client two{fixture.Config("other")};
	fixture.Until([&] { return one.Admitted() && two.Admitted(); }, {&one, &two});
	ClientConfig third = fixture.Config();
	third.limits.timeout = 500ms;
	Client ignored{third};
	CHECK(fixture.ClosedWith(ignored) == Reason::Closed);
	CHECK(fixture.serverEvents.size() == 2);

	one.Disconnect();
	fixture.Until([&] { return one.Closed() && fixture.pServer->Sessions().size() == 1; }, {&one});
	Client next{fixture.Config()};
	fixture.Until([&] { return next.Admitted(); }, {&next});
}


TEST_CASE("a session past its inbound bound is closed, and the game's reason reaches its client")
{
	ServerConfig config;
	config.maxInbound = 4;
	Fixture fixture{config};
	Client flood{fixture.Config()};
	fixture.Until([&] { return flood.Admitted(); }, {&flood});
	for (int message = 0; message < 5; ++message)
		CHECK(flood.Send(Channel::Reliable, 1, Bytes("spam")));
	CHECK(fixture.ClosedWith(flood) == Reason::InboundOverflow);
	REQUIRE(fixture.serverEvents.size() == 2);
	CHECK(fixture.serverEvents.back().type == ServerEvent::Type::Closed);
	CHECK(fixture.serverEvents.back().reason == Reason::InboundOverflow);
	CHECK(fixture.pServer->Sessions().empty());

	Client again{fixture.Config()};
	fixture.Until([&] { return again.Admitted(); }, {&again});
	const SessionId session = fixture.pServer->Sessions().front();
	CHECK(session != fixture.serverEvents.front().session);
	fixture.pServer->Disconnect(session, Reason::Revoked);
	CHECK(fixture.pServer->Sessions().empty());
	CHECK(fixture.ClosedWith(again) == Reason::Revoked);

	Client leaving{fixture.Config()};
	fixture.Until([&] { return leaving.Admitted(); }, {&leaving});
	leaving.Disconnect();
	fixture.Until([&] { return fixture.pServer->Sessions().empty(); }, {&leaving});
	CHECK(fixture.serverEvents.back().reason == Reason::Closed);
}


TEST_CASE("a session closed after a message is sent it first, and is closing until its client answers")
{
	Fixture fixture;
	Client client{fixture.Config()};
	fixture.Until([&] { return client.Admitted(); }, {&client});
	const SessionId session = fixture.pServer->Sessions().front();
	CHECK_FALSE(fixture.pServer->Closing());
	CHECK(fixture.pServer->Send(session, Channel::Reliable, 9, Bytes("last")));
	fixture.pServer->Disconnect(session, Reason::Shutdown);
	CHECK(fixture.pServer->Closing());
	fixture.Until([&] { return !fixture.pServer->Closing(); }, {&client});
	CHECK(fixture.ClosedWith(client) == Reason::Shutdown);
	const std::optional<ClientEvent> message = fixture.Last(client, ClientEvent::Type::Message);
	REQUIRE(message.has_value());
	CHECK(Text(message->message.body) == "last");
}


TEST_CASE("a message over the limit is not sent")
{
	ServerConfig config;
	config.limits.maxMessageBytes = 128;
	Fixture fixture{config};
	ClientConfig clientConfig = fixture.Config();
	clientConfig.limits.maxMessageBytes = 128;
	Client client{clientConfig};
	fixture.Until([&] { return client.Admitted(); }, {&client});
	CHECK(client.Send(Channel::Unreliable, 1, std::vector<std::byte>(126)));
	CHECK_FALSE(client.Send(Channel::Unreliable, 1, std::vector<std::byte>(127)));
	const SessionId session = fixture.pServer->Sessions().front();
	CHECK_FALSE(fixture.pServer->Send(session, Channel::Reliable, 1, std::vector<std::byte>(127)));

	// A snapshot's step counts against the limit too.
	fixture.pServer->SendSnapshots(1, [](SessionId) { return std::vector<std::byte>(119); });
	CHECK(fixture.pServer->Send(session, Channel::Reliable, 1, std::vector<std::byte>(4)));
	fixture.Until(
	    [&] { return fixture.Last(client, ClientEvent::Type::Message).has_value(); }, {&client});
	CHECK_FALSE(fixture.Last(client, ClientEvent::Type::Snapshot));
}


TEST_CASE("a message several datagrams long arrives whole on either channel")
{
	const auto filled = [](std::size_t bytes)
	{
		std::vector<std::byte> body(bytes);
		for (std::size_t index = 0; index < body.size(); ++index)
			body[index] = static_cast<std::byte>(index * 31 >> 3);
		return body;
	};
	ServerConfig config;
	config.limits.maxMessageBytes = std::size_t{1024} * 1024 + 16;
	Fixture fixture{config};
	ClientConfig clientConfig = fixture.Config();
	clientConfig.limits = config.limits;
	Client client{clientConfig};
	fixture.Until([&] { return client.Admitted(); }, {&client});
	const SessionId session = fixture.pServer->Sessions().front();

	// Unreliable fragments are sent at once and wait in the receiver's socket buffer, ENet's 256 KiB:
	// on loopback 256 KiB arrived twenty times of twenty and 384 KiB never (2026-11-24).
	const std::vector<std::byte> snapshot = filled(std::size_t{192} * 1024);
	fixture.pServer->SendSnapshots(5, [&](SessionId) { return std::vector<std::byte>{snapshot}; });
	fixture.Until(
	    [&] { return fixture.Last(client, ClientEvent::Type::Snapshot).has_value(); }, {&client});
	CHECK(fixture.Last(client, ClientEvent::Type::Snapshot)->message.body == snapshot);

	// Reliable fragments are paced by ENet's window and sent again when lost.
	const std::vector<std::byte> request = filled(std::size_t{1024} * 1024);
	CHECK(client.Send(Channel::Reliable, 1, request));
	std::optional<Message> received;
	fixture.Until(
	    [&]
	    {
		    received = fixture.pServer->Receive(session);
		    return received.has_value();
	    },
	    {&client});
	CHECK(received->body == request);
}


// A peer that is not this engine's client: it records its own sealed hello, then offers the same key
// on a second connection and replays the hello there, as someone who copied it off the wire would.
TEST_CASE("a hello recorded on one connection does not open on another")
{
	Fixture fixture;
	REQUIRE(enet_initialize() == 0);
	ENetHost *pHost = enet_host_create(nullptr, 2, 2, 0, 0);
	REQUIRE(pHost != nullptr);
	ENetAddress address{};
	REQUIRE(enet_address_set_host_ip(&address, "127.0.0.1") == 0);
	address.port = fixture.pServer->Port();
	const std::optional<Seal::Key> serverKey = Jettison::Vfs::ParsePackKey(fixture.key.publicKey);
	REQUIRE(serverKey);
	const Seal::KeyPair ephemeral;
	std::optional<Seal::Keys> keys;
	std::vector<std::byte> recorded;
	bool welcomed = false;
	std::optional<enet_uint32> replayClosed;
	ENetPeer *pFirst = enet_host_connect(pHost, &address, 2, 0);
	ENetPeer *pSecond = nullptr;

	const auto take = [&](const ENetEvent &event)
	{
		if (event.peer == pFirst && !keys)
		{
			const std::optional<Wire::Offer> offer = Wire::ReadOffer(*event.packet);
			REQUIRE(offer);
			keys = Seal::Keys::ForClient(ephemeral, *serverKey, offer->key);
			REQUIRE(keys);
			REQUIRE(keys->Open(Channel::Reliable, offer->proof));
			ENetPacket *pHello = Wire::MakePacket(
			    *keys, Channel::Reliable, static_cast<MessageKind>(Wire::EngineKind::Hello),
			    Wire::EncodeHello({"test", 3, Bytes("good")}), Limits{}.maxMessageBytes);
			REQUIRE(pHello != nullptr);
			const auto *pData = reinterpret_cast<const std::byte *>(pHello->data);
			recorded.assign(pData, pData + pHello->dataLength);
			REQUIRE(enet_peer_send(pFirst, 0, pHello) == 0);
		}
		else if (event.peer == pFirst && pSecond == nullptr)
		{
			const std::optional<std::vector<std::byte>> welcome = keys->Open(
			    Channel::Reliable,
			    {reinterpret_cast<const std::byte *>(event.packet->data), event.packet->dataLength});
			welcomed = welcome && Wire::ReadMessage(*welcome)->kind ==
			                          static_cast<MessageKind>(Wire::EngineKind::Welcome);
			pSecond = enet_host_connect(pHost, &address, 2, 0);
		}
		else if (event.peer == pSecond)
			enet_peer_send(
			    pSecond, 0,
			    enet_packet_create(recorded.data(), recorded.size(), ENET_PACKET_FLAG_RELIABLE));
	};
	fixture.Until(
	    [&]
	    {
		    ENetEvent event{};
		    while (enet_host_service(pHost, &event, 0) > 0)
		    {
			    if (event.type == ENET_EVENT_TYPE_CONNECT)
				    enet_peer_send(event.peer, 0, Wire::MakeOffer(ephemeral.publicKey));
			    if (event.type == ENET_EVENT_TYPE_RECEIVE)
			    {
				    take(event);
				    enet_packet_destroy(event.packet);
			    }
			    if (event.type == ENET_EVENT_TYPE_DISCONNECT && event.peer == pSecond)
				    replayClosed = event.data;
		    }
		    return replayClosed.has_value();
	    },
	    {});
	CHECK(welcomed);
	CHECK(*replayClosed == static_cast<enet_uint32>(Reason::KeyMismatch));
	CHECK(fixture.actors.size() == 1);
	enet_host_destroy(pHost);
}


// A client's packed message would have the server expand and queue the limit's worth for a few bytes.
TEST_CASE(
    "a session that sends a packed message, or a receipt cut short, is closed, and nothing is queued")
{
	bool packs = false;
	SUBCASE("packed")
	{
		packs = true;
	}
	SUBCASE("a receipt")
	{
	}
	Fixture fixture;
	REQUIRE(enet_initialize() == 0);
	ENetHost *pHost = enet_host_create(nullptr, 1, 2, 0, 0);
	REQUIRE(pHost != nullptr);
	ENetAddress address{};
	REQUIRE(enet_address_set_host_ip(&address, "127.0.0.1") == 0);
	address.port = fixture.pServer->Port();
	const std::optional<Seal::Key> serverKey = Jettison::Vfs::ParsePackKey(fixture.key.publicKey);
	REQUIRE(serverKey);
	const Seal::KeyPair ephemeral;
	std::optional<Seal::Keys> keys;
	std::optional<enet_uint32> closed;
	ENetPeer *pPeer = enet_host_connect(pHost, &address, 2, 0);
	Wire::Packer packer;
	const std::vector<std::byte> large(Limits{}.maxMessageBytes - Wire::kKindBytes);

	const auto take = [&](const ENetEvent &event)
	{
		if (!keys)
		{
			const std::optional<Wire::Offer> offer = Wire::ReadOffer(*event.packet);
			REQUIRE(offer);
			keys = Seal::Keys::ForClient(ephemeral, *serverKey, offer->key);
			REQUIRE(keys);
			REQUIRE(keys->Open(Channel::Reliable, offer->proof));
			REQUIRE(
			    enet_peer_send(
			        pPeer, 0,
			        Wire::MakePacket(
			            *keys, Channel::Reliable, static_cast<MessageKind>(Wire::EngineKind::Hello),
			            Wire::EncodeHello({"test", 3, Bytes("good")}), Limits{}.maxMessageBytes)) == 0);
			return;
		}

		// Welcomed: a few dozen bytes that would expand to the limit, or a receipt of three.
		const Wire::Received packed =
		    packs ? *packer.Pack(7, large, Limits{}.maxMessageBytes)
		          : Wire::Received{
		                static_cast<MessageKind>(Wire::EngineKind::Receipt), std::span{large}.first(3)};
		if (packs)
			REQUIRE(packed.kind == static_cast<MessageKind>(Wire::EngineKind::Packed));
		REQUIRE(packed.body.size() < 100);
		REQUIRE(
		    enet_peer_send(
		        pPeer, 0,
		        Wire::MakePacket(
		            *keys, Channel::Reliable, packed.kind, packed.body, Limits{}.maxMessageBytes)) ==
		    0);
	};
	fixture.Until(
	    [&]
	    {
		    ENetEvent event{};
		    while (enet_host_service(pHost, &event, 0) > 0)
		    {
			    if (event.type == ENET_EVENT_TYPE_CONNECT)
				    enet_peer_send(event.peer, 0, Wire::MakeOffer(ephemeral.publicKey));
			    if (event.type == ENET_EVENT_TYPE_RECEIVE)
			    {
				    take(event);
				    enet_packet_destroy(event.packet);
			    }
			    if (event.type == ENET_EVENT_TYPE_DISCONNECT)
				    closed = event.data;
		    }
		    return closed.has_value();
	    },
	    {});
	CHECK(*closed == static_cast<enet_uint32>(Reason::BadMessage));
	CHECK(std::ranges::count(fixture.serverEvents, ServerEvent::Type::Closed, &ServerEvent::type) == 1);
	enet_host_destroy(pHost);
}


// A peer that is not this engine's client: what ENet lets anyone send.
TEST_CASE("a connection that sends no hello, or anything else before one, is closed")
{
	Fixture fixture;
	REQUIRE(enet_initialize() == 0);
	ENetHost *pHost = enet_host_create(nullptr, 2, 2, 0, 0);
	REQUIRE(pHost != nullptr);
	ENetAddress address{};
	REQUIRE(enet_address_set_host_ip(&address, "127.0.0.1") == 0);
	address.port = fixture.pServer->Port();
	ENetPeer *pSilent = enet_host_connect(pHost, &address, 2, 0);
	ENetPeer *pRude = enet_host_connect(pHost, &address, 2, 0);

	std::map<ENetPeer *, std::optional<enet_uint32>> closed{{pSilent, {}}, {pRude, {}}};
	fixture.Until(
	    [&]
	    {
		    ENetEvent event{};
		    while (enet_host_service(pHost, &event, 0) > 0)
		    {
			    if (event.type == ENET_EVENT_TYPE_CONNECT && event.peer == pRude)
			    {
				    const std::array<enet_uint8, 3> message{1, 0, 0};
				    enet_peer_send(
				        pRude, 0,
				        enet_packet_create(message.data(), message.size(), ENET_PACKET_FLAG_RELIABLE));
			    }
			    if (event.type == ENET_EVENT_TYPE_DISCONNECT)
				    closed[event.peer] = event.data;
			    if (event.type == ENET_EVENT_TYPE_RECEIVE)
				    enet_packet_destroy(event.packet);
		    }
		    return closed[pSilent] && closed[pRude];
	    },
	    {});
	CHECK(*closed[pRude] == static_cast<enet_uint32>(Reason::BadMessage));
	CHECK(*closed[pSilent] == static_cast<enet_uint32>(Reason::HandshakeTimeout));
	CHECK(fixture.serverEvents.empty());
	enet_host_destroy(pHost);
}


TEST_CASE("a disconnection's number is the server's reason, or Closed for one it never sends")
{
	CHECK(Wire::ReceivedReason(static_cast<std::uint32_t>(Reason::KeyMismatch)) == Reason::KeyMismatch);
	CHECK(
	    Wire::ReceivedReason(static_cast<std::uint32_t>(Reason::TooManyAttempts)) ==
	    Reason::TooManyAttempts);
	CHECK(Wire::ReceivedReason(static_cast<std::uint32_t>(Reason::LockedOut)) == Reason::LockedOut);
	CHECK(Wire::ReceivedReason(static_cast<std::uint32_t>(Reason::Unresolved)) == Reason::Closed);
	CHECK(Wire::ReceivedReason(9999) == Reason::Closed);
}
