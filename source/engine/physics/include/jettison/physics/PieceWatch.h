#pragma once

#include <jettison/physics/PhysicsWorld.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/vfs/FileSystem.h>

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Jettison::Physics
{
// The files a world's pieces are read from, for a development build: a piece whose file has changed is
// read again (PhysicsWorld::RereadPiece), so that edited ground can be stood on without a restart. It
// looks at every piece's files each time it is asked, so a game asks a few times a second at most.
class PieceWatch
{
  public:
	// Each piece's files by its name, and those of whatever is read with it. The files outlive this.
	using FilesOf = std::function<std::vector<std::string>(const std::string &piece)>;

	PieceWatch(const Vfs::FileSystem &files, FilesOf filesOf);

	// Between steps. How many pieces were read again; one that cannot be is logged, and stays as it was
	// until its file changes once more. The first call finds none: it is what the others go by.
	std::size_t RereadChanged(Sim::SimWorld &world, PhysicsWorld &physics);

  private:
	const Vfs::FileSystem &m_files;
	FilesOf m_filesOf;
	std::map<std::string, std::vector<std::optional<Vfs::FileInfo>>, std::less<>> m_seen;
};
} // namespace Jettison::Physics
