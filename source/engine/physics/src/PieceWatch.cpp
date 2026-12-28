#include <jettison/physics/PieceWatch.h>

#include <jettison/core/Log.h>
#include <jettison/physics/Components.h>

#include "PhysicsLog.h"

#include <exception>
#include <set>
#include <utility>

namespace Jettison::Physics
{
PieceWatch::PieceWatch(const Vfs::FileSystem &files, FilesOf filesOf)
    : m_files{files}, m_filesOf{std::move(filesOf)}
{
}


std::size_t PieceWatch::RereadChanged(Sim::SimWorld &world, PhysicsWorld &physics)
{
	std::set<std::string> pieces;
	for (const auto [entity, piece, body] : world.Registry().view<const Piece, const Body>().each())
		pieces.insert(body.shape);
	std::size_t reread = 0;
	for (const std::string &piece : pieces)
	{
		std::vector<std::optional<Vfs::FileInfo>> stamps;
		for (const std::string &file : m_filesOf(piece))
			stamps.push_back(m_files.Stamp(file));
		const auto [seen, first] = m_seen.try_emplace(piece, stamps);
		if (first || seen->second == stamps)
			continue;
		seen->second = std::move(stamps);
		try
		{
			reread += physics.RereadPiece(world, piece) ? 1 : 0;
		}
		catch (const std::exception &refused)
		{
			Core::Log(
			    Core::Severity::Warning, kPhysics, "{}: its ground stays as it was", refused.what());
		}
	}
	return reread;
}
} // namespace Jettison::Physics
