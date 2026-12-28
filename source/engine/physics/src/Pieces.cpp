#include "Pieces.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <exception>
#include <format>
#include <stdexcept>
#include <utility>
#include <vector>

#include <jettison/math/Vector.h>

namespace Jettison::Physics::Detail
{
namespace
{
// What of a definition is asked for once Jolt has the shape: what its parts and squares are of. The
// rest is as much again as Jolt keeps.
ShapeDefinition Outline(const ShapeDefinition &shape)
{
	ShapeDefinition outline;
	outline.kind = shape.kind;
	outline.offset = shape.offset;
	outline.turn = shape.turn;
	outline.halfExtents = shape.halfExtents;
	outline.radius = shape.radius;
	outline.halfHeight = shape.halfHeight;
	outline.surface = shape.surface;
	for (const ShapeDefinition &part : shape.parts)
		outline.parts.push_back(Outline(part));
	if (const auto &field = shape.heightField)
		outline.heightField = HeightField{
		    field->samples, field->spacing, field->lowest, field->highest, {}, field->surfaces};
	return outline;
}
} // namespace


Pieces::Pieces(PieceReader read) : m_read{std::move(read)}
{
}


void Pieces::Define(std::string name, const glm::vec3 &least, const glm::vec3 &greatest)
{
	const glm::vec3 reach = glm::max(glm::abs(least), glm::abs(greatest));
	if (!Math::IsFinite(least) || !Math::IsFinite(greatest) ||
	    glm::any(glm::greaterThan(least, greatest)) ||
	    std::max({reach.x, reach.y, reach.z}) > kMaxCoordinate)
		throw std::invalid_argument{std::format(
		    "Physics: piece '{}' has a box from ({}, {}, {}) to ({}, {}, {}), which is none", name,
		    least.x, least.y, least.z, greatest.x, greatest.y, greatest.z)};
	const double radius = glm::length(glm::dvec3{reach});
	m_largest = std::max(m_largest, radius);
	m_pieces.emplace(std::move(name), Piece{least, greatest, radius});
}


const Pieces::Piece *Pieces::Find(std::string_view name) const
{
	const auto found = m_pieces.find(name);
	return found == m_pieces.end() ? nullptr : &found->second;
}


std::shared_ptr<const ShapeEntry> Pieces::Loaded(std::string_view name) const
{
	const std::scoped_lock lock{m_mutex};
	const auto found = m_loaded.find(name);
	return found == m_loaded.end() ? nullptr : found->second;
}


const ShapeEntry &Pieces::Need(std::string_view name)
{
	if (const std::shared_ptr<const ShapeEntry> loaded = Loaded(name))
		return *loaded;
	std::string key{name};
	std::shared_ptr<const ShapeEntry> read;
	try
	{
		const ShapeDefinition shape = m_read(key);
		read = std::make_shared<const ShapeEntry>(
		    BuildShape(name, shape), HasMesh(shape), Find(name)->radius, Outline(shape));
	}
	catch (const std::exception &refused)
	{
		throw std::runtime_error{
		    std::format("Physics: piece '{}' cannot be read: {}", name, refused.what())};
	}
	const ShapeEntry &entry = *read;
	const std::scoped_lock lock{m_mutex};
	m_loaded.emplace(std::move(key), std::move(read));
	return entry;
}


void Pieces::Join(std::string_view name)
{
	if (const auto found = m_pieces.find(name); found != m_pieces.end())
		++found->second.bodies;
}


void Pieces::Leave(std::string_view name)
{
	if (const auto found = m_pieces.find(name); found != m_pieces.end())
		--found->second.bodies;
}


void Pieces::LeaveAll()
{
	for (auto &[name, piece] : m_pieces)
		piece.bodies = 0;
}


void Pieces::Sweep()
{
	// Freed past the lock.
	std::vector<std::shared_ptr<const ShapeEntry>> gone;
	const std::scoped_lock lock{m_mutex};
	for (auto loaded = m_loaded.begin(); loaded != m_loaded.end();)
	{
		if (Find(loaded->first)->bodies != 0)
		{
			++loaded;
			continue;
		}
		gone.push_back(std::move(loaded->second));
		loaded = m_loaded.erase(loaded);
	}
}
} // namespace Jettison::Physics::Detail
