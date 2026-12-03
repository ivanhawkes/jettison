#include <jettison/render/Overlay.h>

#include <format>
#include <limits>
#include <stdexcept>
#include <utility>

namespace Jettison::Render
{
OverlayTextureId Overlay::AddTexture(OverlayTexture texture)
{
	const std::size_t expected = std::size_t{texture.width} * texture.height * 4;
	if (expected == 0 || texture.texels.size() != expected)
		throw std::invalid_argument(
		    std::format(
		        "Overlay: a {} x {} texture has {} bytes of texels, not {}", texture.width,
		        texture.height, texture.texels.size(), expected));
	const OverlayTextureId id = m_nextTexture++;
	m_textures.emplace(id, std::move(texture));
	return id;
}


void Overlay::RemoveTexture(OverlayTextureId texture)
{
	m_textures.erase(texture);
}


const OverlayTexture *Overlay::FindTexture(OverlayTextureId texture) const
{
	const auto found = m_textures.find(texture);
	return found != m_textures.end() ? &found->second : nullptr;
}


void Overlay::Clear()
{
	m_vertices.clear();
	m_indices.clear();
	m_draws.clear();
	m_transforms.clear();
	m_scissor.reset();
	m_transform.reset();
	m_clipMask = false;
	m_maskReference = 0;
}


void Overlay::SetTransform(const std::optional<glm::mat4> &transform)
{
	if (!transform)
	{
		m_transform.reset();
		return;
	}
	m_transform = static_cast<std::uint32_t>(m_transforms.size());
	m_transforms.push_back(*transform);
}


void Overlay::Draw(
    std::span<const OverlayVertex> vertices, std::span<const std::uint32_t> indices,
    const glm::vec2 &translation, OverlayTextureId texture)
{
	Append(
	    vertices, indices, translation, texture, m_clipMask ? OverlayMask::Clipped : OverlayMask::None,
	    m_maskReference);
}


void Overlay::DrawClipMask(
    OverlayMask operation, std::span<const OverlayVertex> vertices,
    std::span<const std::uint32_t> indices, const glm::vec2 &translation)
{
	switch (operation)
	{
		case OverlayMask::Set:
			Append(vertices, indices, translation, kNoOverlayTexture, operation, kOverlayMaskInside);
			m_maskReference = kOverlayMaskInside;
			break;
		case OverlayMask::SetInverse:
			Append(vertices, indices, translation, kNoOverlayTexture, operation, 0);
			m_maskReference = kOverlayMaskInside;
			break;
		case OverlayMask::Intersect:
			Append(vertices, indices, translation, kNoOverlayTexture, operation, m_maskReference);
			if (m_maskReference < std::numeric_limits<std::uint8_t>::max())
				++m_maskReference;
			break;
		default:
			throw std::invalid_argument(
			    std::format(
			        "Overlay: {} is not an operation on the clip mask", static_cast<int>(operation)));
	}
}


void Overlay::Append(
    std::span<const OverlayVertex> vertices, std::span<const std::uint32_t> indices,
    const glm::vec2 &translation, OverlayTextureId texture, OverlayMask mask,
    std::uint8_t maskReference)
{
	if (indices.size() % 3 != 0)
		throw std::invalid_argument(
		    std::format("Overlay: {} indices are not whole triangles", indices.size()));
	for (const std::uint32_t index : indices)
		if (index >= vertices.size())
			throw std::invalid_argument(
			    std::format("Overlay: index {} is past the {} vertices drawn", index, vertices.size()));
	if (indices.empty() && mask != OverlayMask::Set && mask != OverlayMask::SetInverse)
		return;

	// A mask keeps no scissor: RmlUi draws it again only when the mask changes, not the scissor, so one
	// written through a narrow scissor would clip a later draw under a wider one to the narrow one.
	const bool writesMask =
	    mask == OverlayMask::Set || mask == OverlayMask::SetInverse || mask == OverlayMask::Intersect;
	m_draws.push_back(
	    {static_cast<std::uint32_t>(m_indices.size()), static_cast<std::uint32_t>(indices.size()),
	     static_cast<std::int32_t>(m_vertices.size()), translation, texture,
	     writesMask ? std::nullopt : m_scissor, m_transform, mask, maskReference});
	m_vertices.insert(m_vertices.end(), vertices.begin(), vertices.end());
	m_indices.insert(m_indices.end(), indices.begin(), indices.end());
}
} // namespace Jettison::Render
