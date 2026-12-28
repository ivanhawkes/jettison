#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <span>
#include <vector>

#include <jettison/net/Records.h>
#include <jettison/net/Server.h>

#include "Wire.h"

namespace Jettison::Net
{
// What one session is sent of the things it knows (Server::SendRecords): when each last went and in
// which update, so what is due is chosen and what was lost goes again. It holds no body: a thing lost
// is sent as it is now.
class RecordQueue
{
  public:
	using Time = std::chrono::steady_clock::time_point;
	using Encode = std::function<std::vector<std::byte>(RecordId)>;

	struct Bounds
	{
		// Between two updates, as the server means to send them.
		std::chrono::milliseconds interval{};

		// The bytes of an update's message, before it is packed and sealed.
		std::size_t budget{};
	};

	// The session is for the log.
	explicit RecordQueue(SessionId session) : m_session{session}
	{
	}

	// The next update's body, of what the session knows now, in any order, which is sorted; nullopt
	// when there is nothing to say. With nothing due while an update is unanswered it is one of no
	// records, whose acknowledgement tells whether the last was lost.
	std::optional<std::vector<std::byte>> Next(
	    std::uint64_t step, Time now, std::vector<KnownThing> &known, const Encode &encode,
	    const Bounds &bounds);

	void Acknowledge(const Wire::Receipt &receipt);

  private:
	struct Held
	{
		KnownThing thing;

		// The revision it was last sent at, and the update that took it, 0 for one never sent.
		std::uint32_t sentRevision{};
		Wire::SnapshotSequence update{};
		std::chrono::nanoseconds sentAt{};

		// Late since then whatever its rate: new, changed, lost or leaving.
		std::optional<std::chrono::nanoseconds> raisedAt;

		// Late before its rate would have it, for a changed revision.
		bool early{false};

		// No longer known, and the client not yet known to have been told.
		bool leaving{false};
	};

	struct Update
	{
		Wire::SnapshotSequence sequence{};
		std::vector<RecordId> ids;
	};

	// The things held brought up to those known.
	void Hold(std::vector<KnownThing> &known);

	// The oldest unanswered update received or lost: what it was the last word of, and is lost, is late
	// again, and what it told to have left is forgotten.
	void Settle(bool received);

	// Says once that revisions changed too freely leave the rates no say, given an update's records and
	// how many of them went before their time for a changed revision.
	void Watch(std::size_t sent, std::size_t early);

	SessionId m_session;

	// When it was last asked, and the time it has counted, which the times below are of.
	std::optional<Time> m_asked;
	std::chrono::nanoseconds m_now{};

	// By id.
	std::vector<Held> m_held;

	// Those with records in them not yet known to have come or been lost, oldest first.
	std::deque<Update> m_unanswered;
	Wire::SnapshotSequence m_nextSequence{1};
	std::optional<std::chrono::nanoseconds> m_mostlyEarlySince;
	bool m_warnedEarly{false};
	bool m_warnedTooLong{false};
};
} // namespace Jettison::Net
