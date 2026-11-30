#include "vulkan/Model.h"

#include <jettison/core/Log.h>
#include <jettison/vfs/FileSystem.h>

#include <fastgltf/core.hpp>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Render
{
namespace
{
constexpr Core::Category kRender{"render"};

constexpr std::string_view kModelExtension = ".glb";

constexpr std::string_view kMeshletExtension = ".meshlets";


// What makes a page file not the pair of its GLB, or empty for one that is: each part a primitive
// of the GLB's, with no joints and as many vertices as the part was cut from.
std::string PartMismatch(const fastgltf::Asset &asset, const Geometry::MeshletFile &file)
{
	for (std::size_t index = 0; index < file.parts.size(); ++index)
	{
		const Geometry::MeshletPart &part = file.parts[index];
		if (part.mesh >= asset.meshes.size() ||
		    part.primitive >= asset.meshes[part.mesh].primitives.size())
			return std::format(
			    "its part {} is primitive {} of mesh {}, which the model lacks", index, part.primitive,
			    part.mesh);
		const fastgltf::Primitive &primitive = asset.meshes[part.mesh].primitives[part.primitive];
		const auto positions = primitive.findAttribute("POSITION");
		if (positions == primitive.attributes.end() ||
		    primitive.findAttribute("JOINTS_0") != primitive.attributes.end() ||
		    asset.accessors[positions->accessorIndex].count != part.vertexCount)
			return std::format(
			    "its part {} was cut from {} vertices, which primitive {} of mesh {} does not have, or "
			    "has with joints",
			    index, part.vertexCount, part.primitive, part.mesh);
	}
	return {};
}
} // namespace


std::unique_ptr<const ModelMeshlets> ReadModelMeshlets(
    const Vfs::FileSystem &files, const Geometry::GltfFile &glb)
{
	const std::string &path = glb.Name();
	if (glb.CookKey().empty())
		return nullptr;
	const auto indexed = [&](std::string_view why)
	{
		Core::Log(
		    Core::Severity::Warning, kRender, "model {} draws on the indexed path: {}", path, why);
		return nullptr;
	};
	if (!path.ends_with(kModelExtension))
		return indexed(
		    std::format("a page file is named for a {} file, which it is not", kModelExtension));
	const std::string pagePath =
	    path.substr(0, path.size() - kModelExtension.size()) + std::string{kMeshletExtension};

	// The GLB's mount as it is now, which a mount changed since its read may have moved: the cook key
	// is what proves the two one cook's.
	const std::optional<Vfs::FileInfo> info = files.Find(path);
	if (!info)
		return indexed(std::format("its page file {} has no GLB in any mount to be beside", pagePath));
	const std::string &mount = files.Mounts()[info->mount].name;
	std::optional<std::vector<std::byte>> bytes = files.ReadInMount(info->mount, pagePath);
	if (!bytes)
		return indexed(std::format("its page file {} is not in its mount '{}'", pagePath, mount));

	auto pMeshlets = std::make_unique<ModelMeshlets>();
	try
	{
		pMeshlets->file = Geometry::ReadMeshletFile(*bytes, pagePath);
		if (pMeshlets->file.cookKey != glb.CookKey())
			return indexed(
			    std::format(
			        "its page file {} in mount '{}' has cook key '{}', not the model's '{}'", pagePath,
			        mount, pMeshlets->file.cookKey, glb.CookKey()));
		if (const std::string mismatch = PartMismatch(glb.Asset(), pMeshlets->file); !mismatch.empty())
			return indexed(
			    std::format(
			        "its page file {} in mount '{}' is not its pair: {}", pagePath, mount, mismatch));
		pMeshlets->pages.resize(pMeshlets->file.pages.size() * Geometry::kMeshletPageBytes);
		for (std::size_t page = 0; page < pMeshlets->file.pages.size(); ++page)
		{
			const std::vector<std::byte> decoded =
			    Geometry::DecodeMeshletPage(pMeshlets->file, page, pagePath);
			std::ranges::copy(
			    decoded, pMeshlets->pages.begin() +
			                 static_cast<std::ptrdiff_t>(page * Geometry::kMeshletPageBytes));
		}
	}
	catch (const std::exception &error)
	{
		return indexed(
		    std::format(
		        "its page file {} in mount '{}' is refused: {}", pagePath, mount, error.what()));
	}
	pMeshlets->file.pageData = {};
	return pMeshlets;
}
} // namespace Jettison::Render
