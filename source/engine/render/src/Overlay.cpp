#include <jettison/render/Overlay.h>

#include <algorithm>
#include <format>
#include <limits>
#include <stdexcept>
#include <utility>

namespace Jettison::Render
{
OverlayTextureId Overlay::AddTexture(OverlayTexture texture)
{
	const std::size_t expected = std::size_t{texture.width} * texture.height * 4;
	if (texture.screen.IsNull() && (expected == 0 || texture.texels.size() != expected))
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
	m_list.vertices.clear();
	m_list.indices.clear();
	m_list.draws.clear();
	m_list.transforms.clear();
	m_list.filters.clear();
	m_list.gradients.clear();
	m_layers = 0;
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
	m_transform = static_cast<std::uint32_t>(m_list.transforms.size());
	m_list.transforms.push_back(*transform);
}


void Overlay::Draw(
    std::span<const OverlayVertex> vertices, std::span<const std::uint32_t> indices,
    const glm::vec2 &translation, OverlayTextureId texture)
{
	Append(
	    vertices, indices, translation, texture, m_clipMask ? OverlayMask::Clipped : OverlayMask::None,
	    m_maskReference);
}


void Overlay::DrawGradient(
    std::span<const OverlayVertex> vertices, std::span<const std::uint32_t> indices,
    const glm::vec2 &translation, OverlayGradient gradient)
{
	const std::size_t draws = m_list.draws.size();
	Draw(vertices, indices, translation, kNoOverlayTexture);
	if (m_list.draws.size() == draws)
		return;
	m_list.draws.back().gradient = static_cast<std::uint32_t>(m_list.gradients.size());
	m_list.gradients.push_back(std::move(gradient));
}


std::optional<std::uint32_t> Overlay::PushLayer()
{
	if (m_layers == kMaxOverlayLayers)
		return std::nullopt;
	AppendOperation(OverlayOperation::PushLayer);
	return ++m_layers;
}


void Overlay::PopLayer()
{
	if (m_layers == 0)
		return;
	AppendOperation(OverlayOperation::PopLayer);
	--m_layers;
}


void Overlay::CompositeLayers(
    std::uint32_t source, std::uint32_t destination, bool replace,
    std::span<const OverlayFilter> filters)
{
	if (source > m_layers || destination > m_layers)
		throw std::invalid_argument(
		    std::format(
		        "Overlay: layers {} and {} are not both pushed; {} are", source, destination,
		        m_layers));
	OverlayDraw &draw = AppendOperation(OverlayOperation::Composite);
	draw.source = source;
	draw.destination = destination;
	draw.replace = replace;
	draw.firstFilter = static_cast<std::uint32_t>(m_list.filters.size());
	draw.filterCount = static_cast<std::uint32_t>(filters.size());
	m_list.filters.insert(m_list.filters.end(), filters.begin(), filters.end());
}


OverlayTextureId Overlay::SaveLayerAsTexture()
{
	if (!m_scissor || m_scissor->width <= 0 || m_scissor->height <= 0)
		throw std::invalid_argument("Overlay: a layer is saved as a texture within a scissor");
	const OverlayTextureId id = m_nextTexture++;
	m_textures.emplace(
	    id, OverlayTexture{
	            static_cast<std::uint32_t>(m_scissor->width),
	            static_cast<std::uint32_t>(m_scissor->height),
	            {}});
	AppendOperation(OverlayOperation::SaveTexture).texture = id;
	return id;
}


void Overlay::SaveLayerAsMask()
{
	AppendOperation(OverlayOperation::SaveMask);
}


OverlayDraw &Overlay::AppendOperation(OverlayOperation operation)
{
	OverlayDraw &draw = m_list.draws.emplace_back();
	draw.operation = operation;
	draw.scissor = m_scissor;
	if (m_clipMask)
	{
		draw.mask = OverlayMask::Clipped;
		draw.maskReference = m_maskReference;
	}
	return draw;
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
	OverlayDraw &draw = m_list.draws.emplace_back();
	draw.firstIndex = static_cast<std::uint32_t>(m_list.indices.size());
	draw.indexCount = static_cast<std::uint32_t>(indices.size());
	draw.vertexOffset = static_cast<std::int32_t>(m_list.vertices.size());
	draw.translation = translation;
	draw.texture = texture;
	draw.scissor = writesMask ? std::nullopt : m_scissor;
	draw.transform = m_transform;
	draw.mask = mask;
	draw.maskReference = maskReference;
	m_list.vertices.insert(m_list.vertices.end(), vertices.begin(), vertices.end());
	m_list.indices.insert(m_list.indices.end(), indices.begin(), indices.end());
}


bool SavesLayer(const Overlay &overlay)
{
	return std::ranges::any_of(
	    overlay.Draws(),
	    [](const OverlayDraw &draw) { return draw.operation == OverlayOperation::SaveTexture; });
}
} // namespace Jettison::Render
