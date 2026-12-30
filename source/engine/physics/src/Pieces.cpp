#include "Pieces.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <chrono>
#include <exception>
#include <format>
#include <stdexcept>
#include <utility>
#include <vector>

#include <jettison/math/Vector.h>

#include "Convert.h"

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


// How far from its origin a piece's box reaches.
double RadiusOf(const glm::vec3 &least, const glm::vec3 &greatest)
{
	return glm::length(glm::dvec3{glm::max(glm::abs(least), glm::abs(greatest))});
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
	Piece piece{name, least, greatest, RadiusOf(least, greatest)};
	m_largest = std::max(m_largest, piece.radius);
	m_pieces.emplace(std::move(name), std::move(piece));
}


const Pieces::Piece *Pieces::Find(std::string_view name) const
{
	const auto found = m_pieces.find(name);
	return found == m_pieces.end() ? nullptr : &found->second;
}


Pieces::Piece *Pieces::Find(std::string_view name)
{
	const auto found = m_pieces.find(name);
	return found == m_pieces.end() ? nullptr : &found->second;
}


std::shared_ptr<const ShapeEntry> Pieces::Loaded(std::string_view name) const
{
	const Piece *piece = Find(name);
	if (piece == nullptr)
		return nullptr;
	const std::scoped_lock lock{m_mutex};
	return piece->Here() ? piece->load->entry : nullptr;
}


std::shared_ptr<Pieces::Load> Pieces::Begin(Piece &piece)
{
	// One that failed as it was read ahead is tried again as it is needed.
	if (!piece.load || (piece.load->done.load(std::memory_order_acquire) && piece.load->error))
	{
		const std::scoped_lock lock{m_mutex};
		piece.load = std::make_shared<Load>();
	}
	return piece.load;
}


void Pieces::Read(const Piece &piece, Load &load) const
{
	if (load.claimed.exchange(true))
		return;
	try
	{
		const ShapeDefinition shape = m_read(piece.name);
		ShapeEntry entry{
		    BuildShape(piece.name, shape), HasMesh(shape), piece.radius, Outline(shape), {}};
		for (const PieceCompanion &companion : m_companions)
			entry.beside.push_back(companion(piece.name));
		load.entry = std::make_shared<const ShapeEntry>(std::move(entry));
	}
	catch (const std::exception &refused)
	{
		load.error = std::make_exception_ptr(
		    std::runtime_error{
		        std::format("Physics: piece '{}' cannot be read: {}", piece.name, refused.what())});
	}
	catch (...)
	{
		// Whatever it is, a step that waits has to be told.
		load.error = std::current_exception();
	}
	load.done.store(true, std::memory_order_release);
	load.done.notify_all();
}


const ShapeEntry &Pieces::Need(Piece &piece)
{
	const std::shared_ptr<Load> load = Begin(piece);
	Read(piece, *load);
	load->done.wait(false, std::memory_order_acquire);
	if (load->error)
		std::rethrow_exception(load->error);
	return *load->entry;
}


std::vector<double> Pieces::Need(const std::vector<Piece *> &pieces, Jobs::WorkerPool &workers)
{
	std::vector<std::shared_ptr<Load>> loads;
	loads.reserve(pieces.size());
	for (Piece *piece : pieces)
		loads.push_back(Begin(*piece));

	// The wall clock is read to be told of, and nothing goes by it.
	std::vector<double> waited(pieces.size());
	workers.ParallelFor(
	    pieces.size(), 1,
	    [&](std::size_t begin, std::size_t end)
	    {
		    for (std::size_t piece = begin; piece < end; ++piece)
		    {
			    const auto from = std::chrono::steady_clock::now();
			    Read(*pieces[piece], *loads[piece]);
			    loads[piece]->done.wait(false, std::memory_order_acquire);
			    waited[piece] =
			        std::chrono::duration<double, std::milli>{std::chrono::steady_clock::now() - from}
			            .count();
		    }
	    });
	for (const std::shared_ptr<Load> &load : loads)
		if (load->error)
			std::rethrow_exception(load->error);
	return waited;
}


std::shared_ptr<const ShapeEntry> Pieces::Reread(Piece &piece)
{
	if (!piece.load)
		return nullptr;

	// Whatever the reader has begun is let end, or it would be put in this one's place.
	Read(piece, *piece.load);
	piece.load->done.wait(false, std::memory_order_acquire);
	const auto load = std::make_shared<Load>();
	Read(piece, *load);
	if (load->error)
		std::rethrow_exception(load->error);
	std::shared_ptr<const ShapeEntry> was = piece.load->entry;

	// Higher or lower ground than its box was made for: all that finds it goes by the box or the
	// radius.
	auto entry = std::make_shared<ShapeEntry>(*load->entry);
	const JPH::Vec3 centre = entry->shape->GetCenterOfMass();
	const JPH::AABox bounds = entry->shape->GetLocalBounds();
	const std::scoped_lock lock{m_mutex};
	piece.least = glm::min(piece.least, ToGlmFloat(centre + bounds.mMin));
	piece.greatest = glm::max(piece.greatest, ToGlmFloat(centre + bounds.mMax));
	piece.radius = RadiusOf(piece.least, piece.greatest);
	m_largest = std::max(m_largest, piece.radius);
	entry->radius = piece.radius;
	load->entry = std::move(entry);
	piece.load = load;
	return was;
}


void Pieces::Want(Piece &piece, bool wanted)
{
	piece.wanted = wanted;
	if (!wanted || piece.load)
		return;
	if (!m_pReader)
		m_pReader = std::make_unique<Jobs::IoWorker>();
	m_pReader->Drain();
	m_pReader->Enqueue([this, &piece, load = Begin(piece)] { Read(piece, *load); }, {});
}


void Pieces::Join(std::string_view name)
{
	if (Piece *piece = Find(name))
		++piece->bodies;
}


void Pieces::Leave(std::string_view name)
{
	if (Piece *piece = Find(name))
		--piece->bodies;
}


void Pieces::LeaveAll()
{
	for (auto &[name, piece] : m_pieces)
		piece.bodies = 0;
}


void Pieces::Sweep()
{
	// Freed past the lock.
	std::vector<std::shared_ptr<Load>> gone;
	const std::scoped_lock lock{m_mutex};
	for (auto &[name, piece] : m_pieces)
		if (piece.load && piece.bodies == 0 && !piece.wanted)
			gone.push_back(std::move(piece.load));
}


PieceReads Pieces::Reads() const
{
	return {
	    static_cast<std::size_t>(
	        std::ranges::count_if(m_pieces, [](const auto &entry) { return entry.second.Here(); })),
	    m_late};
}
} // namespace Jettison::Physics::Detail
