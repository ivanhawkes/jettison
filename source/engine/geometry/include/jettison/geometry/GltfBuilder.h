#pragma once

#include <fastgltf/types.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <jettison/geometry/GltfFile.h>

namespace Jettison::Geometry
{
// A glTF asset's buffers as a writer of one fills them (the cook, a MetaHuman's cook, the test meshes'
// generator): its own buffer, the GLB's binary chunk, and, once a view is compressed
// (EXT_meshopt_compression), a fallback buffer after it, with a length and no bytes, that the
// compressed views decode into. Every view starts on a word, which is the alignment of every component
// type glTF has, and the buffer ends on one. It fills the asset it is given, which outlives it, and
// adds its buffers to it in Finish.
class GltfBuilder
{
  public:
	explicit GltfBuilder(fastgltf::Asset &asset);

	std::size_t AddView(
	    std::span<const std::byte> bytes, std::optional<std::size_t> stride = {},
	    std::optional<fastgltf::BufferTarget> target = {});

	// encoded is the codec's output, which decodes into count elements of stride bytes.
	std::size_t AddCompressedView(
	    std::span<const unsigned char> encoded, std::size_t count, std::size_t stride,
	    fastgltf::MeshoptCompressionMode mode, fastgltf::BufferTarget target);

	std::size_t AddAccessor(
	    std::size_t view, std::size_t count, fastgltf::AccessorType type,
	    fastgltf::ComponentType componentType, bool normalized = false);

	// The values in a view of their own, each an element of an accessor of them.
	template <std::ranges::contiguous_range Values>
	std::size_t Add(
	    const Values &values, fastgltf::AccessorType type, fastgltf::ComponentType componentType)
	{
		const std::span elements{values};
		return AddAccessor(AddView(std::as_bytes(elements)), elements.size(), type, componentType);
	}

	// Adds the buffers to the asset; nothing is added after.
	void Finish();

  private:
	fastgltf::Asset &m_asset;
	std::vector<std::byte> m_bin;
	std::size_t m_fallbackLength{0};
};

// The triangles of one material of a model, by its name, with a normal a vertex, and a texture
// coordinate or none at all, and a colour, each from nought to one, or none.
struct ModelPart
{
	std::string material;
	std::vector<glm::vec3> positions;
	std::vector<glm::vec3> normals;
	std::vector<glm::vec2> uvs;
	std::vector<std::uint32_t> triangles;
	std::vector<glm::vec3> colors{};
};

// A GLB of one node, at the origin, with one mesh of those parts. The same parts give the same bytes.
// Throws std::runtime_error naming the model for one fastgltf cannot write.
std::vector<std::byte> WriteModel(std::span<const ModelPart> parts, std::string_view name);

// An accessor's least and greatest value of each component, which glTF requires of a POSITION, a morph
// target's included, and of a clip's times.
void SetBounds(fastgltf::Accessor &accessor, std::span<const float> low, std::span<const float> high);

// The bounds of the values, each element's components one after another; infinite for no values.
void SetBoundsOf(fastgltf::Accessor &accessor, std::span<const float> values, std::uint32_t components);

// A mesh's extras as GltfFile reads them: its morph targets' names, its wrinkle regions, its pose
// drivers and what it is as a garment, after the cook's own member (Extras.h) where one is given; empty
// where there is nothing to write.
std::string MeshExtras(
    std::span<const std::string> targetNames, std::span<const WrinkleRegion> regions,
    std::string_view cooked = {}, std::span<const PoseDriver> drivers = {},
    const GarmentMark *pGarment = nullptr);
} // namespace Jettison::Geometry
