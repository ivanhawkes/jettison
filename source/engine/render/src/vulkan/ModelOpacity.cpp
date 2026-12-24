#include "vulkan/Model.h"

#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include <jettison/core/Hash.h>
#include <jettison/core/Log.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/Opacity.h>
#include <jettison/vfs/FileSystem.h>

#include "RenderLog.h"

namespace Jettison::Render
{
namespace
{
constexpr std::string_view kModelExtension = ".glb";
constexpr std::string_view kOpacityExtension = ".opacity";
} // namespace


std::uint64_t CutOutIn(std::uint64_t cutOut, std::size_t mount)
{
	return Core::HashCombine(cutOut, mount);
}


void ReadModelOpacity(const Vfs::FileSystem &files, const Geometry::GltfFile &glb, ModelSet &models)
{
	const std::string &path = glb.Name();
	if (glb.CookKey().empty() || !path.ends_with(kModelExtension))
		return;
	const std::string opacityPath =
	    path.substr(0, path.size() - kModelExtension.size()) + std::string{kOpacityExtension};
	try
	{
		// The GLB's own mount, as the meshlets' page file is (ReadModelMeshlets). Most have none.
		const std::optional<Vfs::FileInfo> info = files.Find(path);
		const std::optional<Vfs::FileInfo> found =
		    info ? files.FindInMount(info->mount, opacityPath) : std::nullopt;
		if (!found)
			return;
		const std::optional<std::vector<std::byte>> bytes =
		    files.ReadRangeOf(*found, opacityPath, 0, found->size);
		if (!bytes)
			throw std::runtime_error("it changed as it was read");
		Geometry::OpacityFile file = Geometry::ReadOpacityFile(*bytes, opacityPath);
		if (file.cookKey != glb.CookKey())
			throw std::runtime_error(std::format("{} is of another cook", opacityPath));
		for (const Geometry::OpacityPart &part : file.parts)
			if (part.mesh >= models.meshes.size() ||
			    (models.meshes[part.mesh] &&
			     (part.primitive >= models.meshes[part.mesh]->m_primitives.size() ||
			      part.indices.size() * 3 !=
			          models.meshes[part.mesh]->m_primitives[part.primitive].indexCount)))
				throw std::runtime_error(std::format("{} has a part the model lacks", opacityPath));
		for (Geometry::OpacityPart &part : file.parts)
		{
			// One with a state for each triangle and no micro-triangles is a texture of one alpha.
			Model *pModel = models.meshes[part.mesh].get();
			if (pModel == nullptr || part.subdivisions.empty())
				continue;
			part.cutOut = CutOutIn(part.cutOut, info->mount);
			pModel->m_opacity.resize(pModel->m_primitives.size());
			pModel->m_opacity[part.primitive] = std::move(part);
		}
	}
	catch (const std::exception &error)
	{
		Core::Log(
		    Core::Severity::Warning, kRender,
		    "model {}: a ray looks into its cut-out textures, with no opacity micromaps: {}", path,
		    error.what());
	}
}
} // namespace Jettison::Render
