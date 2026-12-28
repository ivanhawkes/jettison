# Networking

The `net` module is the transport a game's dedicated server and its clients are built on. It
carries messages between one server and many clients over UDP, admits a client by a handshake,
bounds what each client may cost the server, and sends each client its own view of the world. It
knows nothing of what the messages mean: the protocol, the accounts, and what a client may do and
see stay in the game.

One stack, ENet over UDP, single-threaded and polled, serves an idle game's occasional requests and
a real-time game's stream of inputs and snapshots. Every message is sealed to keys the handshake
makes with the server's key, which the client pins, so a game may host on an open network.

## Concepts

| Term | What it is |
| --- | --- |
| Server | `Net::Server`: listens on one IPv4 address and port, admits clients and queues their messages. |
| Client | `Net::Client`: one connection to a server. It connects as it is made and is spent once closed; to reconnect, make another. |
| Net session | One connection on the server, named by a `SessionId`. Ids count up from 1 and are never reused, so a reconnection is a new session. It is not a [host session](glossary.md#session) (`Host::Session`, a running world). |
| Server key | The server's key pair (`Net::ServerKey`): the secret stays with the server, and every client pins the public half. |
| Protocol | The game's name for its protocol and a version number (`Net::Protocol`). A server lists the versions it accepts. A message's shape changing is a new version. |
| Credential | Bytes the client sends in its hello, opaque to the engine. Usually a bearer token. |
| Verifier | The game's function that judges a credential and admits the session or refuses it with a reason. It records whom the session stands for, the game's *actor*. |
| Channel | `Reliable` (reliable and ordered) or `Unreliable` (unreliable and sequenced: a packet older than one already delivered is dropped). |
| Message | A `MessageKind` (the game's number for it, two bytes) and a body the game encodes, usually in the [binary archive](persistence.md#archives). |
| Record | One thing a session knows of, sent by itself (`Net::Record`): its number, and its state as the game encodes it for that session, or that it has left. Records go by priority, where a view goes whole. |
| Snapshot view | The game's function that encodes what one session may see, which `SendSnapshots` sends. A network snapshot is this encoded view, not a presentation [snapshot](glossary.md#snapshot). |
| Reason | `Net::Reason`: why a connection ended, reported the same at both ends (`ReasonName` gives its text). |
| Token | A bearer token: 32 random bytes as 64 lower-case hex characters. The server keeps only its digest. |

### Reasons

| Reason | When |
| --- | --- |
| `Closed` | The other end closed, or nothing was heard from it within `Limits::timeout` (5 s). |
| `UnknownProtocol` | The hello names another protocol. |
| `VersionMismatch` | The hello's version is not one the server lists. |
| `ServerFull` | `maxSessions` are already admitted. |
| `BadCredential` | The verifier refused the credential as no one's. |
| `HandshakeTimeout` | No hello within `handshakeTimeout` (2 s) of connecting. |
| `BadMessage` | Anything but an offer and then a hello before admission, a hello that does not decode, a packet that does not open after admission, or a message of an engine kind. |
| `InboundOverflow` | A message arrived while `maxInbound` were already waiting for the game. |
| `Revoked` | The game closed the session because its credential was withdrawn. |
| `Shutdown` | The game closed the session, or destroyed the server, because the server is stopping. |
| `KeyMismatch` | The client's hello was not sealed to the server's key: it pinned another server's. The client also closes so when the server's proof, or its welcome, does not open: a server that does not hold the key it pinned. |
| `Unresolved` | The client's alone, never sent: the server's host name did not resolve. The name is looked up on a thread of its own, so a silent name server never holds the game's frame. |
| `TooManyAttempts` | The client's address was refused `maxFailedAttempts` times within `failedAttemptWindow`. |
| `LockedOut` | The verifier refused a good credential whose account the game bars for now. |

## How it works

### The network never steps the world

The server does nothing between calls, and every call is made from the thread that made it. So the
game decides when the network runs: it polls between its [steps](glossary.md#step), and the
[simulation](glossary.md#simulation) steps exactly as it would with no clients. This sequence shows
one turn of a server's loop:

```mermaid
sequenceDiagram
    participant Game
    participant Server
    participant World as Simulation
    Game->>Server: Poll(wait)
    Server-->>Game: admissions and closings
    loop each admitted session
        Game->>Server: Receive(session)
        Server-->>Game: oldest waiting message
        Game->>World: push a command for the session's actor
    end
    Game->>World: step
    Game->>Server: SendSnapshots(step, view)
    Server->>Game: view(session), for each session due one
```

`Server::Poll` sends what is queued and takes in what has arrived: connections, hellos, messages
and closings. It waits up to `wait` for the first event and never longer; zero does not block.
Messages from admitted sessions go into each session's queue, and `Server::Receive` takes them
out oldest first. The game turns each request into a [command](glossary.md#command) for the
session's actor, so no request can name whom it acts for.

The client is the same: `Client::Poll` returns `ClientEvent`s (`Admitted`, `Message`,
`Snapshot`, `Closed`) in order, and `Client::Send` queues a message for the next poll.

### The handshake

A connection carries nothing but the offers and a hello until it is admitted. This diagram shows a connection's
life on the server:

```mermaid
stateDiagram-v2
    [*] --> Pending: ENet connects
    Pending --> Refused: anything but an offer (BadMessage)
    Pending --> Offered: offer, answered with the server's and its proof
    Offered --> Refused: a hello that does not open (KeyMismatch)
    Pending --> Refused: no hello in time (HandshakeTimeout)
    Offered --> Checking: hello
    Checking --> Refused: UnknownProtocol, VersionMismatch, ServerFull, the verifier's reason
    Checking --> Admitted: verifier says yes, welcome sent
    Admitted --> Closed: client closes or times out (Closed)
    Admitted --> Closed: engine kind or bad packet (BadMessage)
    Admitted --> Closed: queue full (InboundOverflow)
    Admitted --> Closed: Disconnect, with the game's reason
    Refused --> [*]
    Closed --> [*]
```

As soon as ENet connects, the client sends its *offer*, a fresh Curve25519 key, and the server
answers with one of its own. Each end then derives the connection's keys, one for each direction,
from two exchanges: the client's key with the server's own key, which the client pinned, and with
the server's fresh one. The first means only the holder of the server's secret can open what the
client seals; the second means a server's secret taken later opens no recorded connection, since
both fresh secrets are wiped once the keys are made.

The server's offer carries a *proof*: a message with no body sealed with the connection's keys,
which only the holder of the pinned secret can make. The client checks it before it sends anything
more, and closes as `KeyMismatch` if it does not open. Without it, a server that did not hold the
key could offer the pinned public key as its fresh one, and the hello it was sent would be sealed by
the server's secret alone, to be opened by whoever took that secret later.

Once the proof opens, the client sends its hello, sealed. It is a binary archive, format `jettison.hello` version 1,
of the protocol's name, its version and the credential, so the credential never crosses the network
in the clear. The hello's keys depend on the server's fresh key, so a hello recorded and replayed
on another connection does not open. The server checks, in this order:

1. that the hello opens, or the client pinned another key;
2. the protocol's name;
3. the version, against `ServerConfig::versions`;
4. that fewer than `maxSessions` are admitted;
5. the game's verifier, called once per session inside `Poll`, which admits or gives the reason it
   refuses: `BadCredential` or `LockedOut` usually, or `ServerFull` for a cap of the game's own, which
   does not count against the address as the others do.

Each refusal closes the connection with its reason, which ENet's disconnect carries, so the client
reads it in its `Closed` event. A refusal raises no `ServerEvent`: the
game only hears of sessions it admitted. Admission sends the welcome, and only then does either end
accept a game's message. A game checks that a client runs on the server's world content with its own
first message, as [files, packs and mods](files-and-mods.md#the-servers-world-content) sets out.

### The wire

A message is its kind, two bytes little-endian, then its body. A snapshot's body begins with the
step it was taken at, eight bytes little-endian. Every message is sealed: the packet is a counter,
eight bytes little-endian, then the message under XChaCha20-Poly1305 with the counter as its nonce
and the channel as additional data, 24 bytes more than the message. Only the two offers go
unsealed, each a kind and a 32-byte key. The server's is followed by its proof, a sealed message of
the offer's kind with no body, on the reliable channel at counter 0: 26 bytes, 60 for the whole
offer. Each end counts what it sends over both channels, and accepts on each channel only a counter
above the last it opened there, so a packet replayed, moved to the other channel, damaged or forged
is not opened. One that does not open closes an admitted session on the server (`BadMessage`) and is
dropped by a client. The largest counter is sealed once and then nothing more is, so neither count
wraps round to a nonce already used.

ENet's own headers, its sequence numbers, acknowledgements and closings, are not sealed. Someone
on the path can therefore close a connection, and the reason a closing gives is not proved to be
the other end's; they cannot read a message or make one that opens. Kinds from
`kFirstEngineKind` (`0xFF00`) up are the engine's own: the hello, the welcome, the snapshot, the
offer, the packed message, the delta, the acknowledgement, an update of records and its receipt. Neither end sends a game's message
of one of those kinds (`Send` returns false), and a server closes a session that does
(`BadMessage`). Changing any of this breaks every client of an earlier build.

A message from the server of 512 bytes or more, its kind included, goes packed when that shortens
it: the engine's `Packed` kind, whose body is the kind of the message it holds, then a zstd frame (level 1, its
content size declared, no checksum, since the seal proves every byte) of that message's body. A
snapshot's step goes inside the frame. The receiver reads the declared size first and refuses a frame
that declares none, more than `maxMessageBytes` less its kind, or does not expand to exactly what it
declared, before allocating past the limit, and drops the packet. A packed message holding another is
refused. A client's messages go as they are, and the server closes a session that sends a packed one
(`BadMessage`, as for any engine kind): otherwise a few dozen bytes could have the server expand and
queue the limit's worth, 256 times a session. So no credential is ever compressed either. On Manifest's views level 1 is 12 times
smaller at 1.4 GB/s, within 2% of level 3; level 19 is 17% smaller at 2 MB/s
([L01](../../manifest/docs/kanban/01-to-do/hosting-and-recovery/p8-ft-l01-hardening-capacity-and-a-soak.md),
measured 2026-12-06).

The handshake, requests and their results go `Reliable`; snapshots and a real-time game's inputs
go `Unreliable`, the newest superseding whatever is in flight. A snapshot longer than the MTU goes
in unreliable fragments, so a lost one is dropped whole rather than resent, holding back the next.

### Bounds

Every resource a client can make the server spend is bounded. These are `ServerConfig`'s fields
and `Limits`, which both ends have:

| Setting | Default | What it bounds |
| --- | --- | --- |
| `maxSessions` | 32 | Admitted sessions. A hello past it is `ServerFull`. |
| `maxPending` | 8 | Connections not yet admitted, on top of the sessions. Past both, ENet ignores a new connection, which times out at its client with `Closed`. |
| `handshakeTimeout` | 2 s | Time from connecting to the hello. |
| `maxConnectionsPerAddress` | none | Connections from one IPv4 address, admitted or not. Past it ENet ignores a new one, as past `maxPending`. |
| `maxFailedAttempts` | none | The handshake's refusals of one address within `failedAttemptWindow` (1 min). At the bound its new connections are closed as `TooManyAttempts`, and a warning names the address for a firewall to read. `ServerFull` and admissions do not count, so players reconnecting after a restart do not lock themselves out. |
| `maxInbound` | 256 | Messages a session may have waiting for `Receive`. One more closes it as `InboundOverflow`. |
| `snapshotInterval` | 100 ms | The least time between two snapshots to one session. |
| `recordInterval` | 50 ms | The least time between two updates of [records](#records) to one session. |
| `recordBudget` | 1,200 bytes | An update of records, before it is packed and sealed: with the interval, what records cost a session at most. |
| `Limits::maxMessageBytes` | 64 KiB | A whole message before it is sealed, kind and snapshot step included, and a packed one as it expands. |
| `Limits::timeout` | 5 s | How long a reliable message to a peer, a ping every 500 ms when idle, may go unacknowledged before the peer is closed. ENet checks it when the message falls due to be resent, so a silent peer goes some way past it: with 200 ms, after about 0.8 s on loopback (2026-12-10). |

A message is one ENet packet, which ENet splits into datagrams and reassembles, so
`maxMessageBytes` bounds the whole message; the packet is the 24 bytes of its seal longer, and ENet's
limit is set to match. ENet drops a longer packet before it is reassembled
(its `maximumPacketSize`), and `Send` refuses to make one. A peer that sends an oversize reliable
packet therefore stalls its own reliable channel until it times out, rather than being closed with
a reason.

A reliable message of any length under the limit arrives, paced by ENet's window. An unreliable
message's fragments are all sent at once and must all arrive, so it must also fit the receiver's
socket buffer, the 256 KiB ENet asks for, as it goes: packed, when it packs. On loopback 256 KiB
arrived every time and 384 KiB never (2026-11-24).

### Snapshots

`Server::SendSnapshots(step, view)` asks the view for each admitted session whose last snapshot
is at least `snapshotInterval` old, and sends the body on the unreliable channel with the step
first. So the view on the server decides what each session may see, at a rate bounded per session.
A view that returns `nullopt`, or one over the limit (logged), sends nothing, and the session is
asked again next time. The view may disconnect sessions as it
runs: the server walks the sessions by id and skips any that closed. On the client, a `Snapshot`
event holds the body in `message.body` and the step in `step`.

A snapshot goes as its difference from one the client has
([J109](kanban/03-done/network-and-scripts/p2-ft-j109-snapshot-deltas.md)). Each carries a sequence,
numbered from 1 for its session, after its step. The client acknowledges each it takes, on the
unreliable channel (the engine's `Acknowledge`, its sequence), and keeps the last four views. The
server keeps the views sent since the newest acknowledged one, four at most, and sends the next as
the engine's `Delta`: the step, the sequence, the baseline's sequence, then the view as a zstd frame
with the acknowledged view as its prefix. With nothing acknowledged, or the baseline dropped past
four, it sends the view whole, packed. The client receives in order and at most three after the
baseline, so it always holds the baseline the server names; a delta whose baseline it does not hold,
or that does not expand, is dropped, and the next is against what it last acknowledged. The game
sees whole views either way. Sequences, not steps, name the views, so two taken at one step are not
confused. A frame is bounded by the limit as a packed one is.

On Manifest's views a delta against a view one or ten seconds old is 37 to 65 bytes where the whole
view packs to 7,786 to 13,041 and is 89,771 to 162,269 raw: an idle player's view changes in a few
bytes ([L01](../../manifest/docs/kanban/01-to-do/hosting-and-recovery/p8-ft-l01-hardening-capacity-and-a-soak.md),
measured 2026-12-06). The views kept cost memory: four a session at the server, at most, and four at
a client.

### Records

A view goes whole and at one rate. A game with many things about a player, some urgent and most not, sends
them one by one instead, or as well: `Server::SendRecords(step, known, body)` sends each session, every
`recordInterval`, the records most due to it, as many as `recordBudget` holds. Views are untouched by it,
and a game that never calls it sends and keeps nothing more.

The game answers two questions for a session:

- **What it knows now** (`known`): every thing, each as a `KnownThing`, its number, the rate wanted and a
  revision. What is not listed is never encoded, so a cheat has nothing to read, and what no longer is
  listed the client is told has left.
- **What it knows of one** (`body`): asked only of those about to go, so a server encodes tens of things an
  update and not a thousand.

A rate (`RecordRate`) is a class of thing's, a constant of the game's:

| Field | What it says |
| --- | --- |
| `interval` | The time wanted between two sends, to the nearest update. 0 is every update; `kWhenChanged` is only when the revision changes. |
| `longest` | Unsent for this long it is late, and goes ahead of all that is not. 0 is always late: every update, whatever else waits. |
| `weight` | Its share where not everything fits. |

What is late goes first, by its weight times one and the seconds it has been late; then what is due, by its
weight times the share of its interval it has waited; ties go to the lower number. A thing new to the session,
one whose **revision** has changed, one lost on the way and one that has left are late at once. The first
that does not fit the budget ends the update, so a long record is not passed over for ever for shorter ones.

The revision is for what a client cannot foresee: a turn, a shot, a thing known better than before. It is not
for a move the client carries on by itself. Changed at every step for everything, all is late and the rates
say nothing: once that has been so of most that is sent for five seconds the log says it, at debug, once a
session.

`UnseenFor(distance, agility, angle)` gives an interval: how long a thing that may begin to accelerate so
hard stays within an angle of where the client carries it, `sqrt(2 * angle * distance / agility)`. The angle is a
pixel's for an eye, about 0.0007 rad on a screen 1,440 high that shows 60 degrees, and a sensor's resolution
for a sensor. At 20 m/s² the eye's is 83 ms at 100 m, 0.26 s at 1 km and 1.9 s at 50 km. Speed does not come
into it, since the client carries that.

What happens when:

| Case | What is done |
| --- | --- |
| An update is lost | The channel gives nothing older than what it has given, so the client's receipt, the newest update it has had and which of the 64 before it, says for certain what was lost. What was in it goes at once, as it is by then, unless it has gone since. |
| The last update before a quiet is lost | While an update is unanswered and nothing is due, one of no records goes each interval, whose receipt tells. |
| A thing leaves | The client is told until it has heard. One never sent is not mentioned. |
| One number is listed twice | It is one thing, at the shorter times, the greater weight and the greater revision: a thing both seen and held by a sensor. |
| A number is given at once to another thing | The client takes the one for the other, since nothing was said to leave. Give a new thing a new number; an EnTT identifier, which carries its version, is one. |
| A record alone is longer than an update | It is not sent, a warning says so once a session, and it is tried again at its rate. The budget is a promise, and sent alone at every update it would starve the rest. |
| The server is held (a debugger, a suspended process) | Time past a second between two updates is not counted, as nothing moved meanwhile, so nothing is late for it. |
| A client reconnects | It is a new session and is sent everything, the heaviest first. The game's client forgets at `Admitted` what it held, as nothing says what left in between. |
| A client answers nothing, or falsely | What it is sent never passes the budget. An update 64 behind counts as lost, a receipt for one never sent is ignored, and one that does not read closes the session (`BadMessage`). |

A number goes to the client, so one that names a thing elsewhere gives it away: a contact the player has not
identified needs a number of its own. How many things a player may have raised, by targeting them say, is the
game's to bound.

What the default budget holds, 1,200 bytes twenty times a second, 24 KB/s, less 14 bytes an update and 6 a
record:

| A record of | Bytes | An update | A second |
| --- | --- | --- | --- |
| A sensor's contact: a place and a velocity, as floats | 24 | 39 | 780 |
| A thing carried on: a place, a velocity and an acceleration | 36 | 28 | 560 |
| The same, facing and turning | 64 | 16 | 320 |

So 1,000 contacts at one a second each are over it, and at one in five to ten seconds take a quarter to an
eighth of it; ten things at twenty a second with their facing take two thirds. Joining among 1,000 contacts takes 1.3 s, the
heaviest first. For more, shorten `recordInterval` before raising `recordBudget`: 1,200 bytes are one datagram,
and an update of several is lost whole with any one of them.

The server keeps when each thing was last sent and in which update, not what: 80 bytes a thing, so 80 KB a
session that knows 1,000 and about 6 MB for 64 of them, updates in flight included. A turn
for 64 sessions of 1,000 things, listed, chosen, encoded, packed and sealed, takes 2.1 to 3.3 ms on one core of
the 3900X, and 5.2 to 7.8 ms when all 64 join on it (Release, 2026-12-28, with other work on the machine: a load
of 11 to 18, so to be measured again when it is quiet).

**On the client** a `Records` event holds the update's records, each a number and a body, or none for a thing
that has left; its `step` is the one they were encoded at. The engine keeps none of them: the game holds its things
by number. `Net::Course` shows one between updates: made of its `Motion` (a place, a velocity, an acceleration,
an orientation and a spin) it carries it on, and at newer word (`Take`) eases the error out over the time since the
last, from 0.1 to 3 s, with no jump in its place or its speed. A game's client gives it the server's time as it
estimates it. Following a lane, and what a sensor's display shows, are the game's. A thing put elsewhere, or
now in another frame's axes, is a new `Course`.

### Traffic

Each end counts what it sends and receives, as messages and their sealed bytes, each way by channel:
a `Traffic` of `Count`s, indexed by `Channel`. `Server::SessionTraffic(session)` is an admitted
session's since it connected, its handshake included; `Server::TotalTraffic()` is every connection's
since the server started, closed and refused ones too; `Client::TotalTraffic()` is the client's
own. The engine's messages count as the game's do. ENet's headers, acknowledgements and resends are
not counted: the host's own accounting (systemd's `IPAccounting`, say) has them.

### Simulated conditions

A test of a game over a network slower than loopback gives its client `ClientConfig::simulated`: a
latency each way, a jitter, a loss rate and a seed. The client holds each message after the handshake,
either way, the latency give or take up to the jitter before it sends or reads it, and loses an
unreliable one at the rate; nothing on the wire changes. The engine's acknowledgements are held and lost
too, and a message that is lost is never acknowledged. Each channel keeps its promise:
a reliable message is never lost and is held behind the one before it, and an unreliable one older
than one already given is dropped. `Net::DelayLine` plays it, one a way and a channel, counted in the
client's milliseconds; a test with no sockets plays its own line on one in steps, as the ground sample's
prediction cases do ([prediction](simulation.md#prediction)). The net suite holds it to the latency,
the loss rate and each channel's order.

### Closing

| Call | What happens |
| --- | --- |
| `Server::Disconnect(session, reason)` | Sends what was queued, then closes with the reason. No `Closed` event follows for that session. |
| `Server::Closing()` | True while a session closed with `Disconnect` still has messages unacknowledged or its client has not answered. |
| `~Server` | Closes every connection at once as `Shutdown`, dropping what is queued. |
| `Client::Disconnect()` | Sends what was queued, then closes; the server sees `Closed`. |
| `~Client` | Closes at once. |

A server that must deliver its last messages disconnects each session, then polls until
`Closing()` is false or a deadline of its own passes, and only then is destroyed: polling, not a
blocking shutdown, because the game owns the loop.

### Keys

`Net::GenerateServerKey` makes a server's key pair, each key 64 lower-case hex characters, and
`Net::PublicKeyOf` gives the public half of a secret one. The server is given the secret
(`ServerConfig::secretKey`) and every client the public half (`ClientConfig::serverKey`); either
end refuses a key that is not 64 hex characters as `std::invalid_argument` when it is made.

The engine wipes the secrets it keeps once they are spent: the server's text of its secret key once
read, each fresh key once the connection's keys are made, the credential once the hello is sealed,
once it is judged and when a client is destroyed, and a connection's keys when it closes. A message
is written into its packet and sealed there, so its plain text is not copied. That narrows what a
later look at the process's memory could find; it does not close it. The hello is encoded by the
binary archive, whose working buffers, and any buffer a growing vector leaves behind, go back to
the allocator unwiped, and the engine does not lock its memory against swap. The caller's own
copies of its keys and credentials are its own. Where
the keys are kept and how a client is given its server's is the game's: a file the operator keeps
private, and the public half in the client's configuration or its build. A secret lost or leaked is
a new pair, and every client given the new public half, since a client connects only to the key it
pinned.

### Tokens

`Net::GenerateToken` gives a new bearer token from libsodium's random source. `Net::DigestToken`
gives its BLAKE2b-256 digest, also as hex. `Net::TokenMatches` compares a token's digest with a
stored one in constant time. A leaked store of digests gives away no token, and a token's 256 bits
of entropy make a fast digest enough where a password would want a slow one. The game issues, stores
and revokes tokens; revoking one closes its sessions with `Server::Disconnect(session,
Reason::Revoked)`.

## Using it

The [consumer project](sample-game.md#the-consumer-project), `source/test/consumer/main.cpp`, serves
a small race game over loopback. Its server holds a key its players pin, admits by token, and the verifier records the actor:

```cpp
const Net::ServerKey key = Net::GenerateServerKey();
const std::string hareToken = Net::GenerateToken();
const std::map<std::string, std::string> digests{{Net::DigestToken(hareToken), "hare"}};
std::map<Net::SessionId, std::string> actors;
Net::ServerConfig config;
config.protocol = "race";
config.versions = {kVersion};
config.maxInbound = 2;
config.secretKey = key.secretKey;
Net::Server server{
    config,
    [&](Net::SessionId session,
        std::span<const std::byte> credential) -> std::optional<Net::Reason>
    {
	    const std::string token{
	        reinterpret_cast<const char *>(credential.data()), credential.size()};
	    for (const auto &[digest, piece] : digests)
		    if (Net::TokenMatches(token, digest))
		    {
			    actors[session] = piece;
			    return std::nullopt;
		    }
	    return Net::Reason::BadCredential;
    }};
```

A client names the port, the protocol, the server's public key and its credential, then polls
until it is admitted or closed. `port` 0 on the server took an ephemeral one, which `Server::Port` reports:

```cpp
Net::ClientConfig player;
player.port = server.Port();
player.protocol = {"race", kVersion};
player.serverKey = key.publicKey;
player.credential = Bytes(hareToken);
Net::Client client{player};
// Poll both ends until client.Admitted(), or a Closed event gives the reason it was refused.
```

A request becomes a command for the session's actor; it names no piece, so a client cannot act
for another:

```cpp
const std::optional<Net::Message> request = server.Receive(session);
if (request && request->kind == kPlaceMine)
	world.Commands().Push(Place{actors.at(session)});
```

After a step, each session is sent only what its actor may see, encoded in the binary archive:

```cpp
server.SendSnapshots(
    world.Clock().Step(),
    [&](Net::SessionId viewer) -> std::optional<std::vector<std::byte>>
    {
	    std::vector<Token> visible;
	    for (auto [entity, token] : world.Registry().view<Token>().each())
		    if (token.piece == actors.at(viewer))
			    visible.push_back(token);
	    Serialise::BinaryWriter writer{kViewFormat};
	    writer.Write(visible);
	    return writer.Finish({1});
    });
```

A player among many things is sent them by what they can notice. A ship under a pixel across, or behind a
moon, is not listed as seen, so a far one goes at its sensor's rate alone; one seen and held by a sensor is listed
for both, and goes at the better:

```cpp
constexpr Net::RecordRate kMissile{0ms, 0ms, 100.0f};
constexpr Net::RecordRate kTracked{50ms, 200ms, 20.0f};
constexpr Net::RecordRate kStation{Net::kWhenChanged, Net::kWhenChanged, 2.0f};

server.SendRecords(
    world.Clock().Step(),
    [&](Net::SessionId viewer, std::vector<Net::KnownThing> &known)
    {
	    for (const Ship &ship : ShipsAbout(actors.at(viewer)))
	    {
		    const Net::RecordId id = NumberFor(viewer, ship);
		    if (ship.radius / ship.distance > kPixel && !ship.hidden)
			    known.push_back(
			        {id,
			         {std::clamp(Net::UnseenFor(ship.distance, ship.agility, kPixel), 50ms, 10'000ms), 15s, 5.0f},
			         ship.manoeuvres});
		    if (ship.sensed)
			    known.push_back(
			        {id,
			         {std::clamp(Net::UnseenFor(ship.distance, ship.agility, kSensor), 1'000ms, 10'000ms), 15s, 1.0f},
			         ship.manoeuvres});
	    }
	    // Missiles at kMissile, what the player tracks at kTracked and stations at kStation likewise.
    },
    [&](Net::SessionId viewer, Net::RecordId id) { return Encode(viewer, id); });
```

`Encode` writes only what the viewer knows, a bearing for a contact and no more, and writes it as bare bytes
(`Core::AppendLittleEndian`): a binary archive's header and names may be longer than a record. The consumer
project's `Watch` is a whole one, its client included.

A clean stop delivers its last message before closing, from
`source/engine/net/tests/NetTests.cpp` (`Until` polls both ends until the condition holds):

```cpp
CHECK(fixture.pServer->Send(session, Channel::Reliable, 9, Bytes("last")));
fixture.pServer->Disconnect(session, Reason::Shutdown);
CHECK(fixture.pServer->Closing());
fixture.Until([&] { return !fixture.pServer->Closing(); }, {&client});
CHECK(fixture.ClosedWith(client) == Reason::Shutdown);
```

Manifest's dedicated server and remote client are a full example: `Manifest::Remote::Server`
(Manifest's `source/game/remote/include/manifest/remote/Server.h`) reads its tokens from a file,
closes revoked sessions as `Revoked`, and stops through `Closing`. Its contract is [Manifest's
network contract](../../manifest/docs/server.md).

## Limits and open work

- ENet's headers are not sealed, so someone on the path can close a connection, with any reason
  (above).
- Secrets are wiped where the engine keeps them, not in the serialiser's or the allocator's spent
  buffers (above).
- One key a server, pinned: changing it means giving every client the new one. A long-lived key that
  signs the server's working keys is not provisioned.
- No IPv6: ENet 1.3 does not have it.
- A view goes whole when nothing is acknowledged, so an unreliable view must pack to under 256 KiB
  (above).
- A real-time game's inputs at step rate need nothing new until a game measures them.
- A record is sent whole each time, not as its difference from the last; a budget is the same for every
  session and does not follow a connection's quality; and a client estimates the server's time itself.
- A peer's oversize packet stalls it to a timeout (above).

## Decisions

The settled choices are in [decisions](decisions.md#networking); the scope's verdicts in
[scope](scope.md#networking).

## Source

- `source/engine/net`: the module, which depends on `core`, `math`, `serialise` and `vfs` and
  links ENet and libsodium privately.
  - `include/jettison/net/Protocol.h`: `Channel`, `Reason`, `Protocol`, `MessageKind`,
    `Message`, `Limits`.
  - `include/jettison/net/Records.h`: `KnownThing`, `RecordRate`, `Record`, `UnseenFor`.
  - `include/jettison/net/Course.h`: `Course`, `Motion`.
  - `include/jettison/net/DelayLine.h`: `DelayLine`, a network's latency, jitter and loss played on
    a channel.
  - `include/jettison/net/Server.h`: `Server`, `ServerConfig`, `ServerEvent`, `Verifier`,
    `SnapshotView`, `KnownThings`, `RecordBody`.
  - `include/jettison/net/Client.h`: `Client`, `ClientConfig`, `ClientEvent`,
    `SimulatedConditions`.
  - `include/jettison/net/Key.h`: `ServerKey`, `GenerateServerKey`, `PublicKeyOf`.
  - `include/jettison/net/Token.h`: `GenerateToken`, `DigestToken`, `TokenMatches`.
  - `src/Seal.h`: the key exchange and the sealed packet, on libsodium.
  - `src/RecordQueue.h`: what a session is due, and what was lost of it.
  - `src/Wire.h`: the packet layout, the offers and the hello's encoding.
- `source/engine/net/tests/NetTests.cpp`: the `net` suite over loopback, including a raw ENet
  peer that is not the engine's client. `RecordTests.cpp` beside it has the records' queue over a delay
  line, with no sockets.
- `source/test/consumer/main.cpp`: the independent consumer's served race, and its watcher among a
  thousand lanterns.
