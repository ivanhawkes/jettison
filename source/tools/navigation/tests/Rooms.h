#pragma once

#include <NavigationBake.h>
#include <jettison/ai/Navigation.h>
#include <jettison/physics/Shape.h>

#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>

#include <memory>
#include <string>
#include <vector>

// Places made of boxes, to bake and to walk in.
namespace Jettison::NavigationTests
{
inline constexpr double kStep = 1.0 / 60.0;

// A solid by what it is made of, in the place's own axes.
using Place = std::vector<Physics::ShapeDefinition>;


// Its middle, half of each side, and how far it is turned about its up, in degrees.
inline Physics::ShapeDefinition Solid(glm::vec3 middle, glm::vec3 half, float turned = 0.0f)
{
	Physics::ShapeDefinition shape;
	shape.offset = middle;
	shape.halfExtents = half;
	shape.turn = glm::angleAxis(glm::radians(turned), glm::vec3{0.0f, 1.0f, 0.0f});
	return shape;
}


// A wall from one place along X to another, at a Z, 20 cm thick.
inline Physics::ShapeDefinition Wall(float from, float to, float z)
{
	return Solid({(from + to) / 2.0f, 1.3f, z}, {(to - from) / 2.0f, 1.3f, 0.1f});
}


inline Physics::ShapeDefinition Side(float x, float from, float to)
{
	return Solid({x, 1.3f, (from + to) / 2.0f}, {0.1f, 1.3f, (to - from) / 2.0f});
}

// The doors of the corridor's wall: their middles along X, and how wide they are.
inline constexpr float kNearDoor = 4.5f;
inline constexpr float kFarDoor = 15.5f;
inline constexpr float kDoorWidth = 1.0f;


// A corridor of 20 m, z from -2.4 to 0, and a lounge of 20 by 12 m beside it, two doors between them:
// tables with seats round them, some set askew, and a bar.
inline Place CorridorAndLounge()
{
	constexpr float kHalf = kDoorWidth / 2.0f;
	Place place{
	    Solid({10.0f, -0.25f, 4.8f}, {10.2f, 0.25f, 7.4f}),
	    Wall(-0.1f, 20.1f, -2.5f),
	    Wall(-0.1f, 20.1f, 12.1f),
	    Side(-0.1f, -2.4f, 12.0f),
	    Side(20.1f, -2.4f, 12.0f),
	    Wall(0.0f, kNearDoor - kHalf, 0.0f),
	    Wall(kNearDoor + kHalf, kFarDoor - kHalf, 0.0f),
	    Wall(kFarDoor + kHalf, 20.0f, 0.0f),
	    Solid({10.0f, 0.55f, 10.8f}, {3.0f, 0.55f, 0.3f})};
	for (int table = 0; table < 6; ++table)
	{
		const float x = 3.5f + (static_cast<float>(table % 3) * 6.5f);
		const float z = 3.4f + (static_cast<float>(table / 3) * 4.2f);
		const float turned = 15.0f * static_cast<float>(table);
		place.push_back(Solid({x, 0.375f, z}, {0.8f, 0.375f, 0.45f}, turned));
		const glm::quat turn = glm::angleAxis(glm::radians(turned), glm::vec3{0.0f, 1.0f, 0.0f});
		for (const float along : {-0.4f, 0.4f})
			for (const float across : {-0.85f, 0.85f})
				place.push_back(Solid(
				    glm::vec3{x, 0.225f, z} + (turn * glm::vec3{along, 0.0f, across}),
				    {0.22f, 0.225f, 0.22f}, turned));
	}
	return place;
}


// Two rooms of 6 by 5 m, a wall between them along X at z = 0, and one door in it, at x = 0.
inline Place TwoRooms(float doorWidth)
{
	return {
	    Solid({0.0f, -0.25f, 0.0f}, {3.2f, 0.25f, 5.2f}),
	    Wall(-3.0f, -doorWidth / 2.0f, 0.0f),
	    Wall(doorWidth / 2.0f, 3.0f, 0.0f),
	    Wall(-3.0f, 3.0f, -5.1f),
	    Wall(-3.0f, 3.0f, 5.1f),
	    Side(-3.1f, -5.2f, 5.2f),
	    Side(3.1f, -5.2f, 5.2f)};
}


inline void Serially(std::size_t count, const std::function<void(std::size_t)> &body)
{
	for (std::size_t index = 0; index < count; ++index)
		body(index);
}


inline Ai::NavigationPiece PieceOf(
    const Place &place, const Ai::WalkerDefinition &walker = {}, const Bake::Loop &loop = Serially)
{
	std::vector<Bake::GroundTriangle> ground;
	for (const Physics::ShapeDefinition &solid : place)
		Bake::AddSolid("solid", solid, {}, Bake::SurfacesOf(walker), ground);
	return Bake::BakePiece("a test's place", walker, ground, Bake::TilesOver(ground), loop);
}


inline std::shared_ptr<const Ai::NavigationMesh> MeshOf(
    const Place &place, const Ai::WalkerDefinition &walker = {},
    const std::vector<Ai::NavigationLink> &links = {})
{
	const Ai::NavigationPiece piece = PieceOf(place, walker);
	return std::make_shared<const Ai::NavigationMesh>("a test's", walker, std::span{&piece, 1}, links);
}
} // namespace Jettison::NavigationTests
