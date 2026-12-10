#include "vulkan/Model.h"

#include <jettison/core/Log.h>
#include <jettison/math/Integer.h>
#include <jettison/render/MeshletCull.h>
#include <jettison/vfs/FileSystem.h>

#include <fastgltf/core.hpp>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <exception>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "RenderLog.h"

namespace Jettison::Render
{
namespace
{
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


// How the stages read a stream (mesh_vertex.glsl's FetchStream), or none for a type they do not.
std::optional<VertexSetStream::Type> StreamType(const Geometry::MeshletStream &stream)
{
	const auto type = static_cast<fastgltf::ComponentType>(stream.componentType);
	if (type == fastgltf::ComponentType::Float && !stream.normalized)
		return VertexSetStream::Type::Float;
	if (type == fastgltf::ComponentType::UnsignedShort && stream.normalized)
		return VertexSetStream::Type::Unorm16;
	if (type == fastgltf::ComponentType::Short && stream.normalized)
		return VertexSetStream::Type::Snorm16;
	return std::nullopt;
}


// What a page's table reads a set its part lacks as: a white colour, a float4 of ones, at the start of
// each page's data, read at no stride.
constexpr std::array<float, 4> kMissingColor{1.0f, 1.0f, 1.0f, 1.0f};

// A page's meshlets' triangles are three local indices, a byte each.
constexpr std::size_t kTriangleBytes = 3;

// The bits of a draw entry's counts the vertex count takes, below the triangle count.
constexpr unsigned kTriangleCountShift = 16;

// The components glTF gives a texture coordinate set, and a colour set (VEC3 or VEC4), which the
// stages read into a vec4: a page's stream of another width is not drawn.
constexpr std::uint32_t kTexCoordComponents = 2;
constexpr std::uint32_t kColorComponentsLeast = 3;
constexpr std::uint32_t kColorComponentsMost = 4;

constexpr std::string_view kTexCoordPrefix = "TEXCOORD_";
constexpr std::string_view kColorPrefix = "COLOR_";


// Whether the stages can read a stream of a set as its name says it is: two components for a
// texture coordinate set, three or four for a colour set. Other streams are not set ones.
bool SetStreamFits(const Geometry::MeshletStream &stream)
{
	if (stream.name.starts_with(kTexCoordPrefix))
		return stream.components == kTexCoordComponents;
	if (stream.name.starts_with(kColorPrefix))
		return stream.components >= kColorComponentsLeast && stream.components <= kColorComponentsMost;
	return true;
}


// Holds a page's decoded bytes, refusing pages that decode to more than kMeshletDecodedLimit together.
void KeepDecoded(
    ModelMeshlets &meshlets, std::size_t page, std::vector<std::byte> decoded, std::size_t &total,
    std::string_view name)
{
	if (decoded.size() > kMeshletDecodedLimit - total)
		throw std::runtime_error(
		    std::format(
		        "{}: its pages decode to more than the {} bytes a model's meshlets may hold", name,
		        kMeshletDecodedLimit));
	total += decoded.size();
	meshlets.decoded[page] = std::move(decoded);
}


// Reads and decodes the file's pinned pages by range, a run of pages that follow one another in the
// page data in one read. A run is bounded by the page data the file holds (ReadMeshletHead checked
// every page within it), and is decoded and dropped before the next is read.
void DecodePinnedPagesByRange(
    const Vfs::FileSystem &files, ModelMeshlets &meshlets, std::string_view name)
{
	const Geometry::MeshletFile &file = *meshlets.pFile;
	const std::vector<Geometry::MeshletPage> &pages = file.pages;
	meshlets.decoded.assign(pages.size(), {});
	std::vector<std::size_t> pinned;
	for (std::size_t page = 0; page < pages.size(); ++page)
		if (IsPinnedMeshletPage(file, page))
			pinned.push_back(page);
	std::ranges::sort(
	    pinned, [&](std::size_t left, std::size_t right)
	    { return std::pair{pages[left].offset, left} < std::pair{pages[right].offset, right}; });

	std::size_t total = 0;
	for (std::size_t first = 0; first < pinned.size();)
	{
		const std::uint64_t start = pages[pinned[first]].offset;
		std::uint64_t end = start;
		std::size_t last = first;
		while (last < pinned.size() && pages[pinned[last]].offset == end)
			end += pages[pinned[last++]].size;
		const std::optional<std::vector<std::byte>> bytes =
		    files.ReadRangeOf(meshlets.info, meshlets.path, meshlets.dataOffset + start, end - start);
		if (!bytes)
			throw std::runtime_error(std::format("{}: it has changed since its head was read", name));
		for (std::size_t index = first; index < last; ++index)
		{
			const Geometry::MeshletPage &entry = pages[pinned[index]];
			KeepDecoded(
			    meshlets, pinned[index],
			    Geometry::DecodeMeshletPage(
			        file, pinned[index], std::span{*bytes}.subspan(entry.offset - start, entry.size),
			        name),
			    total, name);
		}
		first = last;
	}
}
} // namespace


std::vector<std::byte> ReadMeshletPageSlot(
    const Vfs::FileSystem &files, const MeshletPageSource &source, std::uint32_t page)
{
	const std::uint32_t filePage = source.filePages.at(page);
	const Geometry::MeshletPage &entry = source.pFile->pages.at(filePage);
	const std::optional<std::vector<std::byte>> encoded =
	    files.ReadRangeOf(source.info, source.path, source.dataOffset + entry.offset, entry.size);
	if (!encoded)
		throw std::runtime_error(std::format("{} has changed since its model was read", source.path));
	const std::vector<std::byte> decoded =
	    Geometry::DecodeMeshletPage(*source.pFile, filePage, *encoded, source.path);
	const std::size_t dataBytes = source.dataBytes.at(page);
	if (decoded.size() < dataBytes)
		throw std::runtime_error(
		    std::format(
		        "{}: its page {} decodes to less than its meshlets hold", source.path, filePage));
	std::vector<std::byte> slot = source.heads.at(page);
	slot.insert(slot.end(), decoded.begin(), decoded.begin() + static_cast<std::ptrdiff_t>(dataBytes));
	return slot;
}


bool IsPinnedMeshletPage(const Geometry::MeshletFile &file, std::size_t page)
{
	const Geometry::MeshletPage &entry = file.pages.at(page);
	for (std::uint32_t meshlet = entry.firstMeshlet; meshlet < entry.firstMeshlet + entry.meshletCount;
	     ++meshlet)
		if (file.groups.at(file.meshlets.at(meshlet).group).bounds.error >=
		    std::numeric_limits<float>::max())
			return true;
	return false;
}


void DecodeMeshletPages(ModelMeshlets &meshlets, std::string_view name, bool all)
{
	const Geometry::MeshletFile &file = *meshlets.pFile;
	meshlets.decoded.assign(file.pages.size(), {});
	std::size_t total = 0;
	for (std::size_t page = 0; page < file.pages.size(); ++page)
	{
		if (!all && !IsPinnedMeshletPage(file, page))
			continue;
		KeepDecoded(meshlets, page, Geometry::DecodeMeshletPage(file, page, name), total, name);
	}
}


MeshletGeometry PackMeshlets(
    const ModelMeshlets &meshlets, const Geometry::GltfFile &glb, std::size_t mesh)
{
	const Geometry::MeshletFile &file = *meshlets.pFile;
	const auto refuse = [&](std::string_view why)
	{
		return std::runtime_error(
		    std::format("mesh {} of {} cannot draw by meshlets: {}", mesh, glb.Name(), why));
	};
	std::vector<const Geometry::MeshletPart *> parts;
	for (const Geometry::MeshletPart &part : file.parts)
		if (part.mesh == mesh)
			parts.push_back(&part);
	if (parts.empty())
		return {};
	if (file.settings.maxVertices > kMeshletMaxVertices ||
	    file.settings.maxTriangles > kMeshletMaxTriangles)
		throw refuse(
		    std::format(
		        "its meshlets hold up to {} vertices and {} triangles, past the {} and {} the mesh "
		        "stage draws",
		        file.settings.maxVertices, file.settings.maxTriangles, kMeshletMaxVertices,
		        kMeshletMaxTriangles));

	// The cull entries of each part's meshlets in turn, their groups renumbered into this mesh's.
	MeshletGeometry geometry;
	geometry.primitives.resize(glb.Levels(mesh).front().primitiveCount);
	std::vector<GpuMeshletCull> culls;
	std::vector<GpuMeshletGroup> groups;
	for (const Geometry::MeshletPart *pPart : parts)
	{
		if (pPart->primitive >= geometry.primitives.size() ||
		    geometry.primitives[pPart->primitive].meshletCount != 0)
			throw refuse(
			    std::format(
			        "a part is primitive {}, which is not one of its finest level's once",
			        pPart->primitive));
		geometry.primitives[pPart->primitive] = {
		    static_cast<std::uint32_t>(culls.size()), pPart->meshletCount};
		const auto groupBase = static_cast<std::uint32_t>(groups.size());
		const auto renumber = [&](std::uint32_t group)
		{ return group == kMeshletNoGroup ? group : group - pPart->firstGroup + groupBase; };
		for (std::uint32_t index = 0; index < pPart->meshletCount; ++index)
		{
			GpuMeshletCull entry = MeshletCullEntry(file.meshlets[pPart->firstMeshlet + index]);
			entry.group = renumber(entry.group);
			entry.refined = renumber(entry.refined);
			culls.push_back(entry);
		}
		for (std::uint32_t group = pPart->firstGroup; group < pPart->firstGroup + pPart->groupCount;
		     ++group)
			groups.push_back(MeshletGroupEntry(file.groups[group]));
	}
	if (std::ranges::any_of(
	        geometry.primitives, [](const MeshletRange &range) { return range.meshletCount == 0; }))
		throw refuse("only some of its finest level's primitives have meshlets");

	GpuMeshletHeader header;
	header.meshletCount = static_cast<std::uint32_t>(culls.size());
	const std::size_t cullOffset = Math::AlignUp(sizeof header, kStreamTableAlignment);
	const std::size_t groupOffset =
	    Math::AlignUp(cullOffset + culls.size() * sizeof(GpuMeshletCull), kStreamTableAlignment);
	const std::size_t drawOffset =
	    Math::AlignUp(groupOffset + groups.size() * sizeof(GpuMeshletGroup), kStreamTableAlignment);
	const std::size_t pageOffset =
	    Math::AlignUp(drawOffset + culls.size() * sizeof(GpuMeshletDraw), kStreamTableAlignment);
	std::uint32_t pageCount = 0;
	for (const Geometry::MeshletPart *pPart : parts)
		pageCount += pPart->pageCount;
	const std::size_t feedbackOffset =
	    Math::AlignUp(pageOffset + (pageCount * sizeof(GpuMeshletPage)), kStreamTableAlignment);
	std::vector<GpuMeshletDraw> draws(culls.size());
	std::vector<std::byte> &bytes = geometry.bytes;
	bytes.resize(feedbackOffset + ((pageCount + groups.size()) * sizeof(std::uint32_t)));
	auto pSource = std::make_shared<MeshletPageSource>();
	pSource->path = meshlets.path;
	pSource->info = meshlets.info;
	pSource->dataOffset = meshlets.dataOffset;
	pSource->pFile = meshlets.pFile;

	const Geometry::MeshSets &sets = glb.Sets(mesh);
	constexpr std::size_t kTableBytes = kMeshletPageStreams * sizeof(GpuVertexStream);
	for (const Geometry::MeshletPart *pPart : parts)
	{
		const std::span streams{file.streams.data() + pPart->firstStream, pPart->streamCount};
		for (const Geometry::MeshletStream &stream : streams)
			if (!StreamType(stream) || !SetStreamFits(stream))
				throw refuse(
				    std::format(
				        "its stream {} is of a type or width ({} components) the stages do not read",
				        stream.name, stream.components));
		const auto find = [&](std::string_view name) -> const Geometry::MeshletStream *
		{
			const auto found = std::ranges::find(streams, name, &Geometry::MeshletStream::name);
			return found != streams.end() ? &*found : nullptr;
		};
		const Geometry::MeshletStream *pPosition = find("POSITION");
		const Geometry::MeshletStream *pNormal = find("NORMAL");
		const Geometry::MeshletStream *pTangent = find("TANGENT");
		if (pPosition == nullptr || pPosition->components != 3 ||
		    StreamType(*pPosition) != VertexSetStream::Type::Float || pNormal == nullptr ||
		    pNormal->components != 3)
			throw refuse("a part has no float position or no normal of three components");

		for (std::uint32_t pageIndex = pPart->firstPage;
		     pageIndex < pPart->firstPage + pPart->pageCount; ++pageIndex)
		{
			const Geometry::MeshletPage &page = file.pages[pageIndex];
			const auto slotIndex = static_cast<std::uint32_t>(geometry.pages.size());
			const std::size_t data = kTableBytes;

			// Each stream's values in turn after the missing colour, then the triangles.
			std::vector<std::uint32_t> offsets;
			std::size_t at = sizeof kMissingColor;
			for (const Geometry::MeshletStream &stream : streams)
			{
				offsets.push_back(static_cast<std::uint32_t>(kTableBytes + at));
				at += std::size_t{stream.stride} * page.vertexCount;
			}
			const std::size_t triangles = kTableBytes + at;
			std::uint32_t triangleCount = 0;
			for (std::uint32_t meshlet = page.firstMeshlet;
			     meshlet < page.firstMeshlet + page.meshletCount; ++meshlet)
				triangleCount += file.meshlets[meshlet].triangleCount;
			const std::size_t decoded =
			    at - sizeof kMissingColor +
			    Math::AlignUp(kTriangleBytes * triangleCount, sizeof(std::uint32_t));
			if (data + sizeof kMissingColor + decoded > kMeshletSlotBytes)
				throw refuse(std::format("its page {} is larger than a pool's slot", pageIndex));
			std::vector<std::byte> head(data + sizeof kMissingColor);
			std::memcpy(head.data() + data, kMissingColor.data(), sizeof kMissingColor);

			const auto entry = [&](const Geometry::MeshletStream &stream, glm::vec4 dequant)
			{
				const auto index = static_cast<std::size_t>(&stream - streams.data());
				return GpuVertexStream{
				    offsets[index], stream.stride, stream.components, *StreamType(stream), dequant};
			};
			const glm::vec4 identity = VertexSetStream{}.dequant;
			std::array<GpuVertexStream, kMeshletPageStreams> entries{};
			for (std::size_t set = 0; set < sets.texCoords.size() && set < Geometry::kMaxVertexSets;
			     ++set)
				if (const auto *pStream = find(std::format("TEXCOORD_{}", set)); pStream != nullptr)
				{
					const Geometry::TexCoordSet &range = sets.texCoords[set];
					entries.at(set) = entry(
					    *pStream,
					    StreamType(*pStream) == VertexSetStream::Type::Float
					        ? identity
					        : glm::vec4{
					              range.offset[0], range.offset[1], range.scale[0], range.scale[1]});
				}
			for (std::size_t set = 0; set < sets.colors.size() && set < Geometry::kMaxVertexSets; ++set)
			{
				GpuVertexStream &color = entries.at(Geometry::kMaxVertexSets + set);
				if (const auto *pStream = find(std::format("COLOR_{}", set)); pStream != nullptr)
					color = entry(*pStream, identity);
				else
					color = {
					    static_cast<std::uint32_t>(kTableBytes), 0, kMissingColor.size(),
					    VertexSetStream::Type::Float, identity};
			}
			entries.at(kMeshletPositionStream) = entry(*pPosition, identity);
			entries.at(kMeshletNormalStream) = entry(*pNormal, identity);

			// A part with no tangents leaves the entry empty, which reads as a zero tangent.
			if (pTangent != nullptr && pTangent->components == 4)
				entries.at(kMeshletTangentStream) = entry(*pTangent, identity);
			std::memcpy(head.data(), entries.data(), sizeof entries);

			// The page whole where it was decoded with the model; the rest are read as they are
			// wanted, and the pinned ones never are.
			const bool pinned = IsPinnedMeshletPage(file, pageIndex);
			std::vector<std::byte> &slot = geometry.pages.emplace_back();
			if (pageIndex < meshlets.decoded.size() && !meshlets.decoded[pageIndex].empty())
			{
				const std::vector<std::byte> &decodedPage = meshlets.decoded[pageIndex];
				if (decodedPage.size() < decoded)
					throw refuse(
					    std::format("its page {} decodes to less than its meshlets hold", pageIndex));
				slot = head;
				slot.insert(
				    slot.end(), decodedPage.begin(),
				    decodedPage.begin() + static_cast<std::ptrdiff_t>(decoded));
			}
			else if (pinned)
				throw refuse(std::format("its pinned page {} was not decoded with it", pageIndex));
			pSource->filePages.push_back(pageIndex);
			pSource->heads.push_back(std::move(head));
			pSource->dataBytes.push_back(decoded);
			geometry.map.pinned.push_back(pinned);

			for (std::uint32_t meshlet = page.firstMeshlet;
			     meshlet < page.firstMeshlet + page.meshletCount; ++meshlet)
			{
				const Geometry::Meshlet &source = file.meshlets[meshlet];
				const std::uint32_t local = geometry.primitives[pPart->primitive].firstMeshlet +
				                            (meshlet - pPart->firstMeshlet);
				draws[local] = {
				    slotIndex, source.firstVertex,
				    static_cast<std::uint32_t>(triangles + (kTriangleBytes * source.firstTriangle)),
				    source.vertexCount | (source.triangleCount << kTriangleCountShift)};
			}
		}
	}
	if (bytes.size() > std::numeric_limits<std::uint32_t>::max())
		throw refuse("its meshlets are past the 4 GiB a 32-bit offset reaches");

	header.cullOffset = static_cast<std::uint32_t>(cullOffset);
	header.groupOffset = static_cast<std::uint32_t>(groupOffset);
	header.drawOffset = static_cast<std::uint32_t>(drawOffset);
	header.pageOffset = static_cast<std::uint32_t>(pageOffset);
	header.pageCount = pageCount;
	header.feedbackOffset = static_cast<std::uint32_t>(feedbackOffset);
	std::memcpy(bytes.data(), &header, sizeof header);
	std::memcpy(bytes.data() + cullOffset, culls.data(), culls.size() * sizeof(GpuMeshletCull));
	std::memcpy(bytes.data() + groupOffset, groups.data(), groups.size() * sizeof(GpuMeshletGroup));
	std::memcpy(bytes.data() + drawOffset, draws.data(), draws.size() * sizeof(GpuMeshletDraw));
	geometry.map.meshletPages.reserve(draws.size());
	for (const GpuMeshletDraw &draw : draws)
		geometry.map.meshletPages.push_back(draw.page);
	geometry.map.tables = std::make_shared<const MeshletCullTables>(
	    MeshletCullTables{std::move(culls), std::move(groups)});
	geometry.source = std::move(pSource);
	return geometry;
}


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

	// The page file is the GLB's to draw with, not to load: whatever reading it throws (a loose file
	// that will not open, a pack entry that will not decompress) leaves the GLB drawing indexed.
	auto pMeshlets = std::make_unique<ModelMeshlets>();
	try
	{
		// The head by range, then the pinned pages: the page file is never read whole, a model of
		// hundreds of megabytes being slow to load and held in memory for it otherwise.
		const std::optional<Vfs::FileInfo> pageInfo = files.FindInMount(info->mount, pagePath);
		if (!pageInfo)
			return indexed(std::format("its page file {} is not in its mount '{}'", pagePath, mount));
		const std::uint64_t fileSize = pageInfo->size;
		const auto readRange = [&](std::uint64_t offset, std::uint64_t size)
		{
			std::optional<std::vector<std::byte>> bytes =
			    files.ReadRangeOf(*pageInfo, pagePath, offset, size);
			if (!bytes)
				throw std::runtime_error("it changed as it was read");
			return std::move(*bytes);
		};
		std::vector<std::byte> head =
		    readRange(0, std::min<std::uint64_t>(fileSize, Geometry::kMeshletPrefixBytes));
		const std::uint64_t headBytes = Geometry::ReadMeshletHeadSize(head, fileSize, pagePath);
		if (headBytes > head.size())
		{
			const std::vector<std::byte> rest = readRange(head.size(), headBytes - head.size());
			head.insert(head.end(), rest.begin(), rest.end());
		}
		pMeshlets->pFile = std::make_shared<const Geometry::MeshletFile>(
		    Geometry::ReadMeshletHead(head, fileSize, pagePath));
		const Geometry::MeshletFile &file = *pMeshlets->pFile;
		pMeshlets->path = pagePath;
		pMeshlets->info = *pageInfo;

		// The page data is the file's last bytes (Geometry::WriteMeshletFile).
		pMeshlets->dataOffset = headBytes;
		if (file.cookKey != glb.CookKey())
			return indexed(
			    std::format(
			        "its page file {} in mount '{}' has cook key '{}', not the model's '{}'", pagePath,
			        mount, file.cookKey, glb.CookKey()));
		if (const std::string mismatch = PartMismatch(glb.Asset(), file); !mismatch.empty())
			return indexed(
			    std::format(
			        "its page file {} in mount '{}' is not its pair: {}", pagePath, mount, mismatch));
		DecodePinnedPagesByRange(files, *pMeshlets, pagePath);
	}
	catch (const std::exception &error)
	{
		return indexed(
		    std::format(
		        "its page file {} in mount '{}' is refused: {}", pagePath, mount, error.what()));
	}
	return pMeshlets;
}
} // namespace Jettison::Render
