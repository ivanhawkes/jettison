#pragma once

#include <glm/vec3.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/physics/PhysicsWorld.h>

#include "Shapes.h"

namespace Jettison::Physics::Detail
{
// The shapes of a world's pieces (PhysicsWorld::DefinePiece): each is read as it is first needed, or
// beside the step before that (Want), and let go once nothing wants it. Which are here is no state:
// nothing the step asks is answered by it, only how long the step takes.
//
// All is the stepping thread's but Loaded: the pieces are defined at the game's start, and what of them
// is loaded changes as the world steps, while presentation picks against it from another thread
// (SnapshotPicker). So that is under a lock, and what Loaded hands out lives for as long as it is held.
class Pieces
{
  public:
	explicit Pieces(PieceReader read);

	// One piece being read, by whichever thread claims it first.
	struct Load
	{
		std::atomic<bool> claimed{false};

		// Whether the rest may be read, which nothing then writes.
		std::atomic<bool> done{false};
		std::shared_ptr<const ShapeEntry> entry;
		std::exception_ptr error;
	};

	struct Piece
	{
		std::string name;

		// In its body's axes, and how far from its origin the box reaches.
		glm::vec3 least{0.0f};
		glm::vec3 greatest{0.0f};
		double radius{0.0};

		// The bodies that have it, and whether it is kept without one.
		std::size_t bodies{0};
		bool wanted{false};

		// Null while it is not here nor on its way. Written under the lock.
		std::shared_ptr<Load> load{};


		bool Here() const
		{
			return load && load->done.load(std::memory_order_acquire) && !load->error;
		}
	};

	// Where a keeper is to come (PhysicsWorld::ExpectKeeper), until one is there.
	struct Expected
	{
		std::uint64_t frame{0};
		glm::dvec3 position{0.0};
		double near{0.0};
	};
	std::optional<Expected> expected;

	void Define(std::string name, const glm::vec3 &least, const glm::vec3 &greatest);

	// Read with every piece from now on, and by which number (ShapeEntry::beside).
	std::size_t Accompany(PieceCompanion companion)
	{
		m_companions.push_back(std::move(companion));
		return m_companions.size() - 1;
	}

	// Null for a name that is no piece's.
	const Piece *Find(std::string_view name) const;

	Piece *Find(std::string_view name);

	double LargestRadius() const
	{
		return m_largest;
	}

	// The piece's shape if it is here, or null. From any thread.
	std::shared_ptr<const ShapeEntry> Loaded(std::string_view name) const;

	// The piece's shape, read if it is not here. Throws std::runtime_error naming the piece for one
	// that cannot be read. It stays until a Sweep that finds nothing wants it.
	const ShapeEntry &Need(Piece &piece);

	// Reads those of the pieces that are not here, side by side, and throws as Need does, for the first
	// in order. How long each was waited for, in milliseconds.
	std::vector<double> Need(const std::vector<Piece *> &pieces, Jobs::WorkerPool &workers);

	// Reads the piece again and gives the shape it had, or does nothing and gives null where it is not
	// here. Throws as Need does for one that cannot be read, which stays as it was.
	std::shared_ptr<const ShapeEntry> Reread(Piece &piece);

	// Keeps the piece with no body of it, and has it read beside the step if it is not here; or no
	// longer.
	void Want(Piece &piece, bool wanted);

	// A body was made of the shape, or taken away; nothing for a name that is no piece's.
	void Join(std::string_view name);
	void Leave(std::string_view name);

	// Before the bodies of a loaded world are counted.
	void LeaveAll();

	// Lets go of the shapes that nothing wants and no body has.
	void Sweep();

	PieceReads Reads() const;

	// One a step had to wait for as the world went on.
	void CountLate()
	{
		++m_late;
	}

  private:
	std::shared_ptr<Load> Begin(Piece &piece);

	// Reads the piece unless another thread is doing so.
	void Read(const Piece &piece, Load &load) const;

	PieceReader m_read;
	std::vector<PieceCompanion> m_companions;
	std::map<std::string, Piece, std::less<>> m_pieces;
	double m_largest{0.0};
	std::uint64_t m_late{0};
	mutable std::mutex m_mutex;

	// Made by the first piece read ahead. Last, so that what it is reading ends before the rest goes.
	std::unique_ptr<Jobs::IoWorker> m_pReader;
};
} // namespace Jettison::Physics::Detail
