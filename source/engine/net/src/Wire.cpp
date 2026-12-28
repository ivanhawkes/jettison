#include "Wire.h"

#include <sodium.h>
#include <zstd.h>

#include <cstring>
#include <new>
#include <stdexcept>

#include <jettison/core/Bytes.h>
#include <jettison/serialise/Binary.h>

namespace Jettison::Net
{
std::string_view ReasonName(Reason reason)
{
	switch (reason)
	{
		case Reason::Closed: return "closed";
		case Reason::UnknownProtocol: return "unknown protocol";
		case Reason::VersionMismatch: return "version mismatch";
		case Reason::BadCredential: return "bad credential";
		case Reason::ServerFull: return "server full";
		case Reason::HandshakeTimeout: return "handshake timeout";
		case Reason::BadMessage: return "bad message";
		case Reason::InboundOverflow: return "inbound overflow";
		case Reason::Revoked: return "revoked";
		case Reason::Shutdown: return "shutdown";
		case Reason::KeyMismatch: return "key mismatch";
		case Reason::Unresolved: return "host name did not resolve";
		case Reason::TooManyAttempts: return "too many failed attempts";
		case Reason::LockedOut: return "locked out";
	}
	return "unknown reason";
}
} // namespace Jettison::Net

namespace Jettison::Net::Wire
{
namespace
{
constexpr std::string_view kHelloFormat = "jettison.hello";
constexpr Serialise::FormatVersion kHelloVersion{1};
} // namespace


void StartEnet()
{
	// ENet's deinitialise does nothing on Unix, so it is never called: ends outlive no static.
	static const bool started = []
	{
		if (enet_initialize() != 0)
			throw std::runtime_error("net: ENet did not initialise");
		return true;
	}();
	(void)started;
}


bool Fits(std::span<const std::byte> body, std::size_t limit)
{
	return body.size() <= limit && kKindBytes <= limit - body.size();
}


ENetPacket *MakePacket(
    Seal::Keys &keys, Channel channel, MessageKind kind, std::span<const std::byte> body,
    std::size_t limit)
{
	const std::size_t header = kKindBytes;
	if (!Fits(body, limit))
		return nullptr;

	// Unreliable fragments, so a snapshot longer than the MTU is dropped whole rather than sent
	// reliably, which would hold back the newer ones behind it.
	const enet_uint32 flags =
	    channel == Channel::Reliable ? ENET_PACKET_FLAG_RELIABLE : ENET_PACKET_FLAG_UNRELIABLE_FRAGMENT;
	ENetPacket *pPacket = enet_packet_create(nullptr, header + body.size() + Seal::kOverhead, flags);
	if (pPacket == nullptr)
		throw std::bad_alloc();

	// The message is written where it is sealed, so its plain text is never copied.
	auto *pMessage = reinterpret_cast<std::byte *>(pPacket->data) + Seal::kCounterBytes;
	Core::StoreLittleEndian({pMessage, kKindBytes}, kind, kKindBytes);
	if (!body.empty())
		std::memcpy(pMessage + header, body.data(), body.size());
	if (keys.Seal(channel, {reinterpret_cast<std::byte *>(pPacket->data), pPacket->dataLength}))
		return pPacket;
	enet_packet_destroy(pPacket);
	return nullptr;
}


std::vector<std::byte> SnapshotBody(
    std::uint64_t step, SnapshotSequence sequence, std::span<const std::byte> view)
{
	std::vector<std::byte> body(kStepBytes + kSequenceBytes + view.size());
	Core::StoreLittleEndian(body, step, kStepBytes);
	Core::StoreLittleEndian(std::span{body}.subspan(kStepBytes), sequence, kSequenceBytes);
	if (!view.empty())
		std::memcpy(body.data() + kStepBytes + kSequenceBytes, view.data(), view.size());
	return body;
}


std::vector<std::byte> DeltaBody(
    std::uint64_t step, SnapshotSequence sequence, SnapshotSequence baseline,
    std::span<const std::byte> frame)
{
	std::vector<std::byte> body = SnapshotBody(step, sequence, {});
	body.resize(body.size() + kSequenceBytes);
	Core::StoreLittleEndian(
	    std::span{body}.subspan(kStepBytes + kSequenceBytes), baseline, kSequenceBytes);
	body.insert(body.end(), frame.begin(), frame.end());
	return body;
}


std::vector<std::byte> AcknowledgeBody(SnapshotSequence sequence)
{
	std::vector<std::byte> body(kSequenceBytes);
	Core::StoreLittleEndian(body, sequence, kSequenceBytes);
	return body;
}


std::optional<SnapshotSequence> ReadSequence(std::span<const std::byte> &body)
{
	if (body.size() < kSequenceBytes)
		return std::nullopt;
	const auto sequence = static_cast<SnapshotSequence>(Core::LoadLittleEndian(body, kSequenceBytes));
	body = body.subspan(kSequenceBytes);
	return sequence;
}


bool RecordFits(std::size_t bodyBytes, std::size_t budget)
{
	constexpr std::size_t kBefore = kSnapshotHeaderBytes + kRecordHeaderBytes;
	return bodyBytes < kLeftLength && budget >= kBefore && bodyBytes <= budget - kBefore;
}


bool AppendRecord(
    std::vector<std::byte> &update, RecordId id, const std::optional<std::vector<std::byte>> &record,
    std::size_t budget)
{
	const std::size_t bytes = record ? record->size() : 0;
	if (kKindBytes + update.size() + kRecordHeaderBytes + bytes > budget)
		return false;
	Core::AppendLittleEndian(update, static_cast<std::uint32_t>(id), kRecordIdBytes);
	Core::AppendLittleEndian(update, record ? bytes : kLeftLength, kRecordLengthBytes);
	if (record)
		update.insert(update.end(), record->begin(), record->end());
	return true;
}


std::optional<RecordsUpdate> ReadRecords(std::span<const std::byte> body)
{
	RecordsUpdate update;
	const std::optional<std::uint64_t> step = ReadStep(body);
	const std::optional<SnapshotSequence> sequence = step ? ReadSequence(body) : std::nullopt;
	if (!sequence)
		return std::nullopt;
	update.step = *step;
	update.sequence = *sequence;
	while (!body.empty())
	{
		if (body.size() < kRecordHeaderBytes)
			return std::nullopt;
		Record &record = update.records.emplace_back();
		record.id = static_cast<RecordId>(Core::LoadLittleEndian(body, kRecordIdBytes));
		const std::size_t length =
		    Core::LoadLittleEndian(body.subspan(kRecordIdBytes), kRecordLengthBytes);
		body = body.subspan(kRecordHeaderBytes);
		if (length == kLeftLength)
			continue;
		if (length > body.size())
			return std::nullopt;
		const std::span<const std::byte> bytes = body.first(length);
		record.body.emplace(bytes.begin(), bytes.end());
		body = body.subspan(length);
	}
	return update;
}


void Receipt::Take(SnapshotSequence sequence)
{
	const SnapshotSequence passed = sequence - newest;

	// A shift by the whole width is undefined, so the newest is shifted in apart.
	before = passed > kReceiptBits ? 0 : (((before << 1) | 1) << (passed - 1));
	newest = sequence;
}


bool Receipt::Has(SnapshotSequence sequence) const
{
	const SnapshotSequence ago = newest - sequence;
	return ago == 0 || (ago <= kReceiptBits && ((before >> (ago - 1)) & 1) != 0);
}


std::vector<std::byte> ReceiptBody(const Receipt &receipt)
{
	std::vector<std::byte> body;
	Core::AppendLittleEndian(body, receipt.newest, kSequenceBytes);
	Core::AppendLittleEndian(body, receipt.before, sizeof(receipt.before));
	return body;
}


std::optional<Receipt> ReadReceipt(std::span<const std::byte> body)
{
	const std::optional<SnapshotSequence> newest = ReadSequence(body);
	Receipt receipt;
	if (!newest || body.size() != sizeof(receipt.before))
		return std::nullopt;
	receipt.newest = *newest;
	receipt.before = Core::LoadLittleEndian(body, sizeof(receipt.before));
	return receipt;
}


ENetPacket *MakeOffer(const Seal::Key &key)
{
	ENetPacket *pPacket =
	    enet_packet_create(nullptr, kKindBytes + key.size(), ENET_PACKET_FLAG_RELIABLE);
	if (pPacket == nullptr)
		throw std::bad_alloc();
	auto *pData = reinterpret_cast<std::byte *>(pPacket->data);
	Core::StoreLittleEndian(
	    {pData, kKindBytes}, static_cast<MessageKind>(EngineKind::Offer), kKindBytes);
	std::memcpy(pData + kKindBytes, key.data(), key.size());
	return pPacket;
}


ENetPacket *MakeOffer(const Seal::Key &key, Seal::Keys &keys)
{
	const std::size_t proof = Seal::kOverhead + kKindBytes;
	ENetPacket *pPacket =
	    enet_packet_create(nullptr, kKindBytes + key.size() + proof, ENET_PACKET_FLAG_RELIABLE);
	if (pPacket == nullptr)
		throw std::bad_alloc();
	auto *pData = reinterpret_cast<std::byte *>(pPacket->data);
	Core::StoreLittleEndian(
	    {pData, kKindBytes}, static_cast<MessageKind>(EngineKind::Offer), kKindBytes);
	std::memcpy(pData + kKindBytes, key.data(), key.size());
	std::byte *pProof = pData + kKindBytes + key.size();
	Core::StoreLittleEndian(
	    {pProof + Seal::kCounterBytes, kKindBytes}, static_cast<MessageKind>(EngineKind::Offer),
	    kKindBytes);
	if (keys.Seal(Channel::Reliable, {pProof, proof}))
		return pPacket;
	enet_packet_destroy(pPacket);
	return nullptr;
}


std::optional<Offer> ReadOffer(const ENetPacket &packet)
{
	const auto *pData = reinterpret_cast<const std::byte *>(packet.data);
	Offer offer;
	if (packet.dataLength < kKindBytes + offer.key.size() ||
	    Core::LoadLittleEndian({pData, kKindBytes}, kKindBytes) !=
	        static_cast<MessageKind>(EngineKind::Offer))
		return std::nullopt;
	std::memcpy(offer.key.data(), pData + kKindBytes, offer.key.size());
	offer.proof = {
	    pData + kKindBytes + offer.key.size(), packet.dataLength - kKindBytes - offer.key.size()};
	return offer;
}


bool SendPacket(
    ENetPeer *pPeer, Channel channel, ENetPacket *pPacket, std::initializer_list<Traffic *> traffic)
{
	const std::size_t bytes = pPacket->dataLength;
	if (enet_peer_send(pPeer, static_cast<enet_uint8>(channel), pPacket) != 0)
	{
		enet_packet_destroy(pPacket);
		return false;
	}
	for (Traffic *pTraffic : traffic)
	{
		Count &count = pTraffic->sent.at(static_cast<std::size_t>(channel));
		++count.messages;
		count.bytes += bytes;
	}
	return true;
}


void CountReceived(Channel channel, const ENetPacket &packet, std::initializer_list<Traffic *> traffic)
{
	for (Traffic *pTraffic : traffic)
	{
		Count &count = pTraffic->received.at(static_cast<std::size_t>(channel));
		++count.messages;
		count.bytes += packet.dataLength;
	}
}


std::optional<Channel> ChannelOf(std::uint8_t id)
{
	if (id >= kChannelCount)
		return std::nullopt;
	return static_cast<Channel>(id);
}


std::optional<Received> ReadMessage(std::span<const std::byte> message)
{
	if (message.size() < kKindBytes)
		return std::nullopt;
	return Received{
	    static_cast<MessageKind>(Core::LoadLittleEndian(message, kKindBytes)),
	    message.subspan(kKindBytes)};
}


Reason ReceivedReason(std::uint32_t number)
{
	// No default, so a reason added to the enumeration is a warning here until it is placed.
	const auto reason = static_cast<Reason>(number);
	switch (reason)
	{
		case Reason::Closed:
		case Reason::UnknownProtocol:
		case Reason::VersionMismatch:
		case Reason::BadCredential:
		case Reason::ServerFull:
		case Reason::HandshakeTimeout:
		case Reason::BadMessage:
		case Reason::InboundOverflow:
		case Reason::Revoked:
		case Reason::Shutdown:
		case Reason::KeyMismatch:
		case Reason::TooManyAttempts:
		case Reason::LockedOut: return reason;
		case Reason::Unresolved: return Reason::Closed;
	}
	return Reason::Closed;
}


std::optional<std::uint64_t> ReadStep(std::span<const std::byte> &body)
{
	if (body.size() < kStepBytes)
		return std::nullopt;
	const std::uint64_t step = Core::LoadLittleEndian(body, kStepBytes);
	body = body.subspan(kStepBytes);
	return step;
}


struct Packer::Contexts
{
	struct Free
	{
		void operator()(ZSTD_CCtx *pContext) const
		{
			ZSTD_freeCCtx(pContext);
		}

		void operator()(ZSTD_DCtx *pContext) const
		{
			ZSTD_freeDCtx(pContext);
		}
	};

	std::unique_ptr<ZSTD_CCtx, Free> pCompress{ZSTD_createCCtx()};
	std::unique_ptr<ZSTD_DCtx, Free> pExpand{ZSTD_createDCtx()};
};


Packer::Packer() : m_pContexts{std::make_unique<Contexts>()}
{
	if (m_pContexts->pCompress == nullptr || m_pContexts->pExpand == nullptr)
		throw std::bad_alloc();

	// The seal already proves every byte, so the frame carries no checksum of its own.
	ZSTD_CCtx *pCompress = m_pContexts->pCompress.get();
	ZSTD_CCtx_setParameter(pCompress, ZSTD_c_compressionLevel, kPackLevel);
	ZSTD_CCtx_setParameter(pCompress, ZSTD_c_contentSizeFlag, 1);
	ZSTD_CCtx_setParameter(pCompress, ZSTD_c_checksumFlag, 0);
}


Packer::~Packer() = default;


std::optional<Received> Packer::Pack(
    MessageKind kind, std::span<const std::byte> body, std::size_t limit)
{
	if (body.size() > limit || kKindBytes > limit - body.size())
		return std::nullopt;
	if (kKindBytes + body.size() < kPackFrom)
		return Received{kind, body};
	m_packed.resize(kKindBytes + ZSTD_compressBound(body.size()));
	Core::StoreLittleEndian(m_packed, kind, kKindBytes);
	const std::size_t size = ZSTD_compress2(
	    m_pContexts->pCompress.get(), m_packed.data() + kKindBytes, m_packed.size() - kKindBytes,
	    body.data(), body.size());

	// What does not shrink goes as it is: the Packed kind costs two bytes more.
	if (ZSTD_isError(size) != 0 || kKindBytes + size >= body.size())
		return Received{kind, body};
	m_packed.resize(kKindBytes + size);
	return Received{static_cast<MessageKind>(EngineKind::Packed), m_packed};
}


std::optional<Received> Packer::Unpack(const Received &message, std::size_t limit)
{
	if (message.kind != static_cast<MessageKind>(EngineKind::Packed))
		return message;
	if (message.body.size() < kKindBytes || limit < kKindBytes)
		return std::nullopt;
	const auto kind = static_cast<MessageKind>(Core::LoadLittleEndian(message.body, kKindBytes));
	const std::span<const std::byte> frame = message.body.subspan(kKindBytes);
	if (kind == static_cast<MessageKind>(EngineKind::Packed))
		return std::nullopt;

	const std::optional<std::span<const std::byte>> body = Apply(frame, {}, limit - kKindBytes);
	if (!body)
		return std::nullopt;
	return Received{kind, *body};
}


std::optional<std::span<const std::byte>> Packer::Delta(
    std::span<const std::byte> view, std::span<const std::byte> baseline)
{
	ZSTD_CCtx *pCompress = m_pContexts->pCompress.get();
	m_packed.resize(ZSTD_compressBound(view.size()));
	if (ZSTD_isError(ZSTD_CCtx_refPrefix(pCompress, baseline.data(), baseline.size())) != 0)
		return std::nullopt;
	const std::size_t size =
	    ZSTD_compress2(pCompress, m_packed.data(), m_packed.size(), view.data(), view.size());
	if (ZSTD_isError(size) != 0)
		return std::nullopt;
	m_packed.resize(size);
	return std::span<const std::byte>{m_packed};
}


std::optional<std::span<const std::byte>> Packer::Apply(
    std::span<const std::byte> frame, std::span<const std::byte> baseline, std::size_t limit)
{
	// The size a frame declares bounds what is allocated, and the frame must fill it exactly.
	const unsigned long long declared = ZSTD_getFrameContentSize(frame.data(), frame.size());
	if (declared == ZSTD_CONTENTSIZE_UNKNOWN || declared == ZSTD_CONTENTSIZE_ERROR || declared > limit)
		return std::nullopt;
	ZSTD_DCtx *pExpand = m_pContexts->pExpand.get();
	if (!baseline.empty() &&
	    ZSTD_isError(ZSTD_DCtx_refPrefix(pExpand, baseline.data(), baseline.size())) != 0)
		return std::nullopt;
	m_expanded.resize(static_cast<std::size_t>(declared));
	const std::size_t written =
	    ZSTD_decompressDCtx(pExpand, m_expanded.data(), m_expanded.size(), frame.data(), frame.size());
	// zstd takes a prefix up as the frame starts, so one that fails leaves none for the next.
	if (ZSTD_isError(written) != 0 || written != m_expanded.size())
		return std::nullopt;
	return std::span<const std::byte>{m_expanded};
}


std::vector<std::byte> EncodeHello(const Hello &hello)
{
	Serialise::BinaryWriter writer{kHelloFormat};
	writer.WriteName(hello.protocol);
	writer.WriteUnsigned(hello.version, 4);
	writer.WriteBytes(hello.credential);
	return writer.Finish(kHelloVersion);
}


std::optional<Hello> DecodeHello(std::span<const std::byte> body)
{
	Hello hello;
	try
	{
		Serialise::BinaryReader reader{body, kHelloFormat, kHelloVersion};
		hello.protocol = reader.ReadName();
		hello.version = static_cast<std::uint32_t>(reader.ReadUnsigned(4));
		hello.credential = reader.ReadBytes();
		reader.End();
		return hello;
	}
	catch (const std::runtime_error &)
	{
		// A peer's bytes: whatever the reader refuses is a bad hello, never the server's failure.
		sodium_memzero(hello.credential.data(), hello.credential.size());
		hello.credential.clear();
		return std::nullopt;
	}
}
} // namespace Jettison::Net::Wire
