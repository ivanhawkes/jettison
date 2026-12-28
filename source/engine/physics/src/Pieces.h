#pragma once

#include <glm/vec3.hpp>

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

#include <jettison/physics/PhysicsWorld.h>

#include "Shapes.h"

namespace Jettison::Physics::Detail
{
// The shapes of a world's pieces (PhysicsWorld::DefinePiece): each is read as it is first needed, and
// let go once no body has it. Which are here is no state: nothing the step asks is answered by it, only
// how long the step takes.
//
// The pieces are defined at the game's start. What is loaded changes as the world steps, and
// presentation picks against it from another thread meanwhile (SnapshotPicker), so it is under a lock,
// and what Loaded hands out lives for as long as it is held.
class Pieces
{
  public:
	explicit Pieces(PieceReader read);

	void Define(std::string name, const glm::vec3 &least, const glm::vec3 &greatest);

	struct Piece
	{
		// In its body's axes, and how far from its origin the box reaches.
		glm::vec3 least{0.0f};
		glm::vec3 greatest{0.0f};
		double radius{0.0};

		// The bodies that have it.
		std::size_t bodies{0};
	};

	// Null for a name that is no piece's.
	const Piece *Find(std::string_view name) const;

	double LargestRadius() const
	{
		return m_largest;
	}

	// The piece's shape if it is here, or null. From any thread.
	std::shared_ptr<const ShapeEntry> Loaded(std::string_view name) const;

	// The piece's shape, read if it is not here. Throws std::runtime_error naming the piece for one
	// that cannot be read. It stays until a Sweep that finds no body with it.
	const ShapeEntry &Need(std::string_view name);

	// A body was made of the shape, or taken away; nothing for a name that is no piece's.
	void Join(std::string_view name);
	void Leave(std::string_view name);

	// Before the bodies of a loaded world are counted.
	void LeaveAll();

	// Lets go of the shapes no body has.
	void Sweep();

  private:
	PieceReader m_read;
	std::map<std::string, Piece, std::less<>> m_pieces;
	double m_largest{0.0};
	mutable std::mutex m_mutex;
	std::map<std::string, std::shared_ptr<const ShapeEntry>, std::less<>> m_loaded;
};
} // namespace Jettison::Physics::Detail
