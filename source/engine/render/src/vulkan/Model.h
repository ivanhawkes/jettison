#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/geometry/GltfFile.h>
#include <jettison/render/Mesh.h>
#include <jettison/render/Texture.h>

#include "vulkan/DeviceContext.h"

namespace Jettison::Render
{
// How the mesh programs' vertex input reads a Vertex: one binding, every attribute in it.
VkVertexInputBindingDescription VertexBindingDescription();

std::vector<VkVertexInputAttributeDescription> VertexAttributeDescriptions();

// A set of a model's on the CPU, until Upload packs it: components values a vertex, as floats (a
// normalised value as fastgltf reads it), stored as Type, and for a texture coordinate set the
// offset (xy) and scale (zw) that take a value back to the set's own (Geometry::TexCoordSet).
struct VertexSetStream
{
	enum class Type : std::uint32_t
	{
		Float,
		Unorm16,
	};

	std::uint32_t components{};
	Type type{Type::Float};
	glm::vec4 dequant{0.0f, 0.0f, 1.0f, 1.0f};
	std::vector<float> values;
};

// A set as the device reads it, an entry of the model's stream table (assets/shaders/include/
// mesh_vertex.glsl's VertexStream): its values at offset bytes from the table, a vertex every stride
// bytes, as VertexSetStream has them.
struct GpuVertexStream
{
	std::uint32_t offset{};
	std::uint32_t stride{};
	std::uint32_t components{};
	VertexSetStream::Type type{VertexSetStream::Type::Float};
	glm::vec4 dequant{0.0f, 0.0f, 1.0f, 1.0f};
};
static_assert(sizeof(GpuVertexStream) == 32);
static_assert(offsetof(GpuVertexStream, stride) == 4);
static_assert(offsetof(GpuVertexStream, components) == 8);
static_assert(offsetof(GpuVertexStream, type) == 12);
static_assert(offsetof(GpuVertexStream, dequant) == 16);

// The stream table's entries: the texture coordinate sets, then the colour sets, one place each for as
// many as a mesh may have, unused ones zero.
inline constexpr std::size_t kStreamTableEntries = 2 * Geometry::kMaxVertexSets;

// The alignment mesh_vertex.glsl's VertexStreams declares (buffer_reference_align), which the stream
// buffer's start is allocated at and every stream's offset in it is rounded up to.
inline constexpr VkDeviceSize kStreamTableAlignment = 16;

// Whether a stream table's device address is one the shader may read it at.
constexpr bool IsStreamTableAligned(VkDeviceAddress address)
{
	return address % kStreamTableAlignment == 0;
}

struct ModelPrimitive
{
	uint32_t firstIndex{};
	uint32_t indexCount{};

	// The primitive's own base colour image, encoded as the file had it, until the material cache
	// makes the primitive's material from it: a KTX 2 file where its texture names one through
	// KHR_texture_basisu, as a cooked file's does.
	std::vector<std::byte> baseColorImageData;
	bool baseColorKtx2{false};

	// The texture coordinate set its base colour texture reads, by index, as glTF names it.
	std::size_t baseColorTexCoord{0};

	// The image decoded, sRGB as glTF says a base colour is, unless a KTX 2 file says otherwise.
	TextureData DecodeBaseColor(TranscodeTarget target, std::string_view name) const;
};

// Geometry on the device: one vertex and one index buffer, a primitive per material, the levels of
// detail as runs of primitives, and a stream buffer of its texture coordinate and colour sets, which
// the programs fetch by its device address (docs/rendering.md, "Texture coordinate sets"). Made in two
// steps, so the slow one runs where a resource's decode does: the geometry is read or generated with no
// device (FromGltf on the I/O worker, FromMeshes for a procedural shape), then Upload makes the buffers
// on the main thread and drops the CPU copy. What draws with it owns the buffers' release
// (render/vulkan/ModelCache.h), since a frame in flight may still read them when the model goes.
class Model
{
  public:
	Model() = default;

	Model(const Model &) = delete;

	Model &operator=(const Model &) = delete;

	// The geometry in a parsed glTF file: its one mesh node's triangle primitives, each with the base
	// colour image its material names, embedded, since the file's bytes are all there is, and the
	// mesh's levels of detail as the file has them (one, exact, for a file that was not cooked, which
	// is logged as a warning). The node hierarchy, skin and clips are the animation module's to read
	// from the same parse (Animation::ReadGltfRig), so the file is read once for both. Throws naming
	// the file.
	static std::unique_ptr<Model> FromGltf(const Geometry::GltfFile &file);

	// A model from geometry made in code: a primitive per level of detail, finest first, untextured,
	// with a texture coordinate a vertex as its unique set and one colour as its base set. Each level's
	// indices are into its own vertices.
	struct MeshLevel
	{
		std::vector<Vertex> vertices;
		std::vector<glm::vec2> texCoords;
		std::vector<uint32_t> indices;
		float error{};
	};

	static std::unique_ptr<Model> FromMeshes(
	    std::vector<MeshLevel> levels, const glm::vec3 &color, std::string_view name);

	// Makes the buffers, named for the validation layer, and frees the CPU copy of the vertices and
	// sets. Throws for sets past what the stream table's offsets reach.
	void Upload(DeviceContext &deviceContext, const std::string &name);

	// The CPU copy of the vertices, empty once Upload has freed it.
	const std::vector<Vertex> &Vertices() const
	{
		return m_vertices;
	}

	// The CPU copy of the texture coordinate sets, in set order, empty once Upload has freed it.
	const std::vector<VertexSetStream> &TexCoordSets() const
	{
		return m_texCoordSets;
	}

	// The file it was read from, or the shape it was made as.
	const std::string &Name() const
	{
		return m_name;
	}

	// Hands the buffers over, leaving the model with none: to whoever frees them once no frame in
	// flight reads them.
	void TakeBuffers(Buffer &vertexBuffer, Buffer &indexBuffer, Buffer &streamBuffer);

	// The primitive whose material a primitive of any level draws with.
	uint32_t MaterialPrimitive(uint32_t primitive) const
	{
		for (const ModelLod &lod : m_lods)
			if (primitive >= lod.firstPrimitive && primitive < lod.firstPrimitive + lod.primitiveCount)
				return primitive - lod.firstPrimitive;
		return primitive;
	}

	std::vector<ModelPrimitive> m_primitives{};

	// Finest first.
	std::vector<ModelLod> m_lods{};
	ModelBounds m_bounds{};
	Buffer m_vertexBuffer{};
	Buffer m_indexBuffer{};
	Buffer m_streamBuffer{};

	// The stream table's address on the device, which a draw pushes (assets/shaders/include/draw.glsl).
	VkDeviceAddress m_streamAddress{0};

	// The roles of its sets, in set order (Geometry::MeshSets), which a material's are found among.
	std::vector<std::string> m_texCoordRoles;
	std::vector<std::string> m_colorRoles;

  private:
	void ReadGltf(const Geometry::GltfFile &file);

	void ComputeBounds();

	std::vector<Vertex> m_vertices{};
	std::vector<uint32_t> m_indices{};
	std::vector<VertexSetStream> m_texCoordSets;
	std::vector<VertexSetStream> m_colorSets;
	std::string m_name;
};
} // namespace Jettison::Render
