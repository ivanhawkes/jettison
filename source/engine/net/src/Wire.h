#pragma once

#include <enet/enet.h>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <jettison/net/Protocol.h>
#include <jettison/net/Records.h>

#include "Seal.h"

namespace Jettison::Net::Wire
{
// What goes on the wire, and is the protocol's: a message is its kind, two bytes little-endian, then
// its body, sealed (Seal.h). A snapshot's body begins with its step, eight bytes little-endian. A
// message may go packed (Packer): a Packed message's body is the kind of the message it holds, then a
// zstd frame of that message's body, its content size declared. Only
// the offers, each end's ephemeral key, go unsealed: the client's first, the server's in answer with
// its sealed proof, then the client's sealed hello and the server's sealed welcome. Changing any of it,
// or a kind's number, breaks every client of the build before.
enum class EngineKind : MessageKind
{
	Hello = kFirstEngineKind,
	Welcome,
	Snapshot,
	Offer,
	Packed,
	// A snapshot as its difference from one the client acknowledged, and the client's acknowledgement.
	Delta,
	Acknowledge,
	// Records of the things a session knows, and the client's receipt for them.
	Records,
	Receipt
};

inline constexpr std::size_t kKindBytes = 2;
inline constexpr std::size_t kStepBytes = 8;
inline constexpr std::size_t kSequenceBytes = 4;

// A snapshot's or a delta's message before its view: its kind, its step and its sequence.
inline constexpr std::size_t kSnapshotHeaderBytes = kKindBytes + kStepBytes + kSequenceBytes;

// A delta's, which names its baseline's sequence as well.
inline constexpr std::size_t kDeltaHeaderBytes = kSnapshotHeaderBytes + kSequenceBytes;

// A snapshot's sequence, numbered from 1 for each session; 0 names none.
using SnapshotSequence = std::uint32_t;

// Snapshots each end keeps for deltas: the server those sent since the newest the client
// acknowledged, the client those it received last. A client receives in order and at most this many
// less one after the baseline the server names, so it always holds it.
inline constexpr std::size_t kKeptViews = 4;

// An update of records is its step and its sequence, as a snapshot's body begins, then each record: its
// id, its body's length and its body, or kLeftLength and nothing for a thing that has left.
inline constexpr std::size_t kRecordIdBytes = 4;
inline constexpr std::size_t kRecordLengthBytes = 2;
inline constexpr std::size_t kRecordHeaderBytes = kRecordIdBytes + kRecordLengthBytes;
inline constexpr std::size_t kLeftLength = 0xFFFF;

// Updates before the newest that a receipt tells of: over 3 s of them at twenty a second.
inline constexpr std::uint32_t kReceiptBits = 64;

// A message from this many bytes, its kind included, goes packed when that makes it shorter: a
// request stays as it is, a view goes compressed.
inline constexpr std::size_t kPackFrom = 512;

// zstd's level for a packed message. On Manifest's views level 1 is 12 times smaller at 1.4 GB/s,
// within 2% of level 3; level 19 is 17% smaller at 2 MB/s (L01, measured 2026-12-06).
inline constexpr int kPackLevel = 1;

// Throws std::runtime_error when ENet cannot start; once per process, from any end's constructor.
void StartEnet();

// Whether a message with this body is no longer than limit, its kind counted.
bool Fits(std::span<const std::byte> body, std::size_t limit);

// Sealed. Null when the message would be longer than limit, or the keys have sealed all they may;
// otherwise owned by the caller until sent.
ENetPacket *MakePacket(
    Seal::Keys &keys, Channel channel, MessageKind kind, std::span<const std::byte> body,
    std::size_t limit);

// A snapshot's body: its step, its sequence, then the view. A delta's: its step, its sequence, its
// baseline's sequence, then the view as a zstd frame against the baseline's (Packer::Delta).
std::vector<std::byte> SnapshotBody(
    std::uint64_t step, SnapshotSequence sequence, std::span<const std::byte> view);

std::vector<std::byte> DeltaBody(
    std::uint64_t step, SnapshotSequence sequence, SnapshotSequence baseline,
    std::span<const std::byte> frame);

// The acknowledgement's body: the sequence received.
std::vector<std::byte> AcknowledgeBody(SnapshotSequence sequence);

// Reads a sequence off the front of the body. Nullopt for one too short.
std::optional<SnapshotSequence> ReadSequence(std::span<const std::byte> &body);

// Whether an update of the budget, its kind counted, can hold a record with a body this long.
bool RecordFits(std::size_t bodyBytes, std::size_t budget);

// Appends a record, or that the thing has left for none, to an update's body; false, with nothing
// appended, when the update would pass the budget.
bool AppendRecord(
    std::vector<std::byte> &update, RecordId id, const std::optional<std::vector<std::byte>> &record,
    std::size_t budget);

struct RecordsUpdate
{
	std::uint64_t step{};
	SnapshotSequence sequence{};
	std::vector<Record> records;
};

// Nullopt for a body that is not whole.
std::optional<RecordsUpdate> ReadRecords(std::span<const std::byte> body);

// The updates of records a client has had: the newest, and of the kReceiptBits before it, the one
// before in the lowest bit. The channel drops one older than one delivered, so what a receipt says has
// not come never will.
struct Receipt
{
	SnapshotSequence newest{};
	std::uint64_t before{};

	// A newer update has come.
	void Take(SnapshotSequence sequence);

	// Of one no newer than the newest.
	bool Has(SnapshotSequence sequence) const;
};

std::vector<std::byte> ReceiptBody(const Receipt &receipt);

// Nullopt for a body that is not a receipt.
std::optional<Receipt> ReadReceipt(std::span<const std::byte> body);

// Reliable and unsealed: the client's ephemeral key. Owned by the caller until sent.
ENetPacket *MakeOffer(const Seal::Key &key);

// The server's ephemeral key, then its proof: a message of the offer's kind and no body, sealed with
// the connection's keys, which only the holder of the pinned secret can make. The client sends its
// credential only once the proof opens, so an offer of any other key gets none. Null when the keys
// have sealed all they may.
ENetPacket *MakeOffer(const Seal::Key &key, Seal::Keys &keys);

struct Offer
{
	Seal::Key key{};

	// Empty in the client's offer. A view of the packet, which it must not outlive.
	std::span<const std::byte> proof;
};

// Nullopt for a packet that is not an offer.
std::optional<Offer> ReadOffer(const ENetPacket &packet);


// Sends the packet, destroying it if the peer will not take it (false then), and adds it to each
// traffic's sent once taken.
bool SendPacket(
    ENetPeer *pPeer, Channel channel, ENetPacket *pPacket, std::initializer_list<Traffic *> traffic);

// Adds a received packet to each traffic's received.
void CountReceived(Channel channel, const ENetPacket &packet, std::initializer_list<Traffic *> traffic);

std::optional<Channel> ChannelOf(std::uint8_t id);

struct Received
{
	MessageKind kind{};
	std::span<const std::byte> body;
};

// Reads an opened message, which it must outlive. Nullopt for one shorter than its kind.
std::optional<Received> ReadMessage(std::span<const std::byte> message);

std::optional<std::uint64_t> ReadStep(std::span<const std::byte> &body);

// The reason a disconnection's number names: the server's, or Closed for a number this build does
// not know and for Unresolved, which is the client's alone and never sent.
Reason ReceivedReason(std::uint32_t number);

// One end's zstd contexts and buffers, made once, so each message reuses them.
class Packer
{
  public:
	Packer();

	~Packer();

	Packer(const Packer &) = delete;

	Packer &operator=(const Packer &) = delete;

	// The message as it goes on the wire: itself, or a Packed message holding its kind and its body
	// compressed, when the message is at least kPackFrom bytes and packing shortens it. The receiver
	// bounds what it expands by the limit, so nullopt for a message longer than it. A packed body is
	// the packer's until its next Pack.
	std::optional<Received> Pack(MessageKind kind, std::span<const std::byte> body, std::size_t limit);

	// A message as it arrived: itself, or the message a Packed one holds, its body the packer's until
	// its next Unpack. Nullopt for a Packed message that holds another, does not declare its size,
	// declares more than the limit allows, or does not expand to what it declared, all before anything
	// past the limit is allocated.
	std::optional<Received> Unpack(const Received &message, std::size_t limit);

	// The view as a zstd frame against the baseline as its prefix, the packer's until its next call;
	// nullopt when zstd fails.
	std::optional<std::span<const std::byte>> Delta(
	    std::span<const std::byte> view, std::span<const std::byte> baseline);

	// The view a delta's frame makes against the baseline, the packer's until its next call. Nullopt
	// for a frame refused as Unpack refuses one, its size bounded by the limit.
	std::optional<std::span<const std::byte>> Apply(
	    std::span<const std::byte> frame, std::span<const std::byte> baseline, std::size_t limit);

  private:
	struct Contexts;
	std::unique_ptr<Contexts> m_pContexts;
	std::vector<std::byte> m_packed;
	std::vector<std::byte> m_expanded;
};

struct Hello
{
	std::string protocol;
	std::uint32_t version{};
	std::vector<std::byte> credential;
};

std::vector<std::byte> EncodeHello(const Hello &hello);

// Nullopt for a body that is not a hello.
std::optional<Hello> DecodeHello(std::span<const std::byte> body);
} // namespace Jettison::Net::Wire
