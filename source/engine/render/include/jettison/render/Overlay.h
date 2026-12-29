#pragma once

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include <jettison/scene/Components.h>

namespace Jettison::Render
{
// A vertex of the overlay, in the frame's pixels from its top left, y down. The colour is RGBA, red
// first in memory, encoded sRGB as a stylesheet gives it, with alpha premultiplied. Twenty bytes,
// laid out as RmlUi's vertex is, so the UI copies its geometry in without converting it.
struct OverlayVertex
{
	glm::vec2 position{0.0f};
	std::array<std::uint8_t, 4> color{255, 255, 255, 255};
	glm::vec2 uv{0.0f};

	friend bool operator==(const OverlayVertex &, const OverlayVertex &) = default;
};
static_assert(sizeof(OverlayVertex) == 20);

// A texture the overlay holds, by an identifier it never gives out twice, so a draw naming one that
// was removed cannot draw another in its place. None draws untextured (as white).
using OverlayTextureId = std::uint64_t;
inline constexpr OverlayTextureId kNoOverlayTexture = 0;

// RGBA8, encoded sRGB, alpha premultiplied, the top row first: a font's glyphs or an image. One
// with no texels is a layer saved (Overlay::SaveLayerAsTexture), which the renderer makes itself, or
// shows a screen's image as the screen is each frame (docs/rendering.md, "A screen in the world"), and
// draws nothing where there is no such screen, as on a screen's own overlay.
struct OverlayTexture
{
	std::uint32_t width{0};
	std::uint32_t height{0};
	std::vector<std::byte> texels{};
	Scene::ScreenHandle screen{};
};

// A rectangle of the frame, in pixels from its top left.
struct OverlayRect
{
	std::int32_t x{0};
	std::int32_t y{0};
	std::int32_t width{0};
	std::int32_t height{0};

	friend bool operator==(const OverlayRect &, const OverlayRect &) = default;
};

// What a draw does with the clip mask: a stencil over the frame, holding 0 everywhere as the frame
// begins, and a reference that a draw under the mask must find there to be drawn. RmlUi's mask for an
// element clipped by a rounded border, or clipped while transformed, is drawn in the element's
// geometry this way; a mask draw writes the stencil and no colour.
enum class OverlayMask : std::uint8_t
{
	None,       // drawn whatever the stencil holds
	Clipped,    // drawn only where the stencil holds the draw's reference
	Set,        // the stencil cleared to 0, then the reference written where the geometry covers
	SetInverse, // the stencil cleared to kOverlayMaskInside, then the reference (0) written likewise
	Intersect,  // the stencil raised by one where it holds the reference and the geometry covers
};

// What the stencil holds inside a mask just set, and what a SetInverse draw clears it to.
inline constexpr std::uint8_t kOverlayMaskInside = 1;

// What an entry of the draw list does. All but Draw are RmlUi's layers (Rml::RenderInterface's
// PushLayer and the calls after it): a layer is a target the frame's size, drawn into while it is the
// top one and composited onto another through filters. Layer 0 is the frame itself.
enum class OverlayOperation : std::uint8_t
{
	Draw,        // its triangles, or the clip mask's, as its mask says
	PushLayer,   // a new top layer, cleared to transparent within the scissor
	PopLayer,    // the layer under the top one is the top again
	Composite,   // source through the filters onto destination, within the scissor, under the mask
	SaveTexture, // the top layer within the scissor kept as the texture, its top left at the scissor's
	SaveMask,    // the top layer kept as what a MaskImage filter multiplies by
};

// The most layers pushed at once over the frame: each is a target the frame's size. RmlUi pushes one
// for an element's filters or mask, one for its backdrop's, and two to make a blurred box shadow; a
// document nests these three or four deep at most.
inline constexpr std::uint32_t kMaxOverlayLayers = 8;

// What a composite does to its source before it is blended, as CSS's filter functions do.
enum class OverlayFilterKind : std::uint8_t
{
	Opacity,      // every channel times amount
	ColourMatrix, // the colour by matrix, as encoded sRGB, the alpha kept
	Blur,         // a Gaussian of amount pixels' standard deviation
	DropShadow,   // over its own alpha in colour, moved by offset and blurred as Blur by amount
	MaskImage,    // times the alpha of the mask the last SaveMask kept
};

struct OverlayFilter
{
	OverlayFilterKind kind{OverlayFilterKind::Opacity};
	float amount{1.0f};
	glm::vec2 offset{0.0f};

	// Encoded sRGB with alpha premultiplied, as a vertex's.
	std::array<std::uint8_t, 4> color{0, 0, 0, 0};

	// Of the premultiplied colour with its alpha as the fourth component, so the fourth column, an
	// offset, is scaled by the alpha.
	glm::mat4 matrix{1.0f};

	friend bool operator==(const OverlayFilter &, const OverlayFilter &) = default;
};

enum class OverlayGradientShape : std::uint8_t
{
	Linear,
	Radial,
	Conic,
};

struct OverlayGradientStop
{
	// Along the gradient: 0 at its start, 1 at its end.
	float position{0.0f};

	// Encoded sRGB with alpha premultiplied, as a vertex's.
	std::array<std::uint8_t, 4> color{0, 0, 0, 0};

	friend bool operator==(const OverlayGradientStop &, const OverlayGradientStop &) = default;
};

// A CSS gradient, drawn over a draw's geometry by its texture coordinates, which are pixels from the
// box it fills. The colour between two stops is mixed in proportion, before a stop the first's and
// past one the last's; a repeating gradient repeats the span from its first stop to its last.
struct OverlayGradient
{
	OverlayGradientShape shape{OverlayGradientShape::Linear};
	bool repeating{false};

	// Linear: where it starts; radial and conic: the centre.
	glm::vec2 point{0.0f};

	// Linear: from its start to its end; radial: one over each radius; conic: x is the angle it starts
	// at, in radians clockwise from up.
	glm::vec2 vector{0.0f};

	// In order of position.
	std::vector<OverlayGradientStop> stops;

	friend bool operator==(const OverlayGradient &, const OverlayGradient &) = default;
};

// One draw: a run of the frame's indices, into its vertices from vertexOffset, moved by translation
// (in pixels) and then by the transform, if it has one, clipped to the scissor, if it has one, and
// to the clip mask, or writing it, as its mask says.
struct OverlayDraw
{
	std::uint32_t firstIndex{0};
	std::uint32_t indexCount{0};
	std::int32_t vertexOffset{0};
	glm::vec2 translation{0.0f};
	OverlayTextureId texture{kNoOverlayTexture};
	std::optional<OverlayRect> scissor;

	// An index into Transforms().
	std::optional<std::uint32_t> transform;
	OverlayMask mask{OverlayMask::None};

	// The stencil value the mask draw writes or compares with, or a clipped draw is drawn on.
	std::uint8_t maskReference{0};
	OverlayOperation operation{OverlayOperation::Draw};

	// A Composite's layers.
	std::uint32_t source{0};
	std::uint32_t destination{0};

	// A Composite written over its destination, not blended onto it.
	bool replace{false};

	// A Composite's filters, a run of Filters().
	std::uint32_t firstFilter{0};
	std::uint32_t filterCount{0};

	// A Draw coloured by a gradient, an index into Gradients(); its texture is not read.
	std::optional<std::uint32_t> gradient;

	friend bool operator==(const OverlayDraw &, const OverlayDraw &) = default;
};

// What a frame draws, in order, and the runs its draws index. Two that are equal draw the same, since
// an overlay gives no texture's identifier out twice.
struct OverlayDrawList
{
	std::vector<OverlayVertex> vertices;
	std::vector<std::uint32_t> indices;
	std::vector<OverlayDraw> draws;
	std::vector<glm::mat4> transforms;
	std::vector<OverlayFilter> filters;
	std::vector<OverlayGradient> gradients;

	friend bool operator==(const OverlayDrawList &, const OverlayDrawList &) = default;
};

// Two-dimensional drawing over the frame (docs/rendering.md, "The frame"): what the game UI
// (engine/ui) draws, in the output pass after tonemapping, over the scene and under the dev tools.
// It names no device and no UI library: the UI fills it, the renderer reads it, and a test reads it
// without either.
//
// The draws are the frame's, cleared as each frame's UI is laid out; the textures last until they
// are removed, and the renderer uploads one the first time a draw names it and lets its copy go
// once the overlay no longer holds it.
class Overlay
{
  public:
	// Takes the texels, which must be width x height x 4 bytes; throws std::invalid_argument for
	// any other count, or a texture of no texels that shows no screen.
	OverlayTextureId AddTexture(OverlayTexture texture);

	// Does nothing for an identifier the overlay does not hold.
	void RemoveTexture(OverlayTextureId texture);

	const OverlayTexture *FindTexture(OverlayTextureId texture) const;

	const std::map<OverlayTextureId, OverlayTexture> &Textures() const
	{
		return m_textures;
	}

	// The draws, the vertices and indices, the transforms, the filters, the gradients, the layers, the
	// scissor, the transform and the clip mask in force; not the textures.
	void Clear();

	// What the draws after this are clipped to, and moved by; none for the whole frame, unmoved.
	void SetScissor(const std::optional<OverlayRect> &scissor)
	{
		m_scissor = scissor;
	}

	void SetTransform(const std::optional<glm::mat4> &transform);

	// Whether the draws after this are clipped to the mask the mask draws before them made; a mask
	// enabled before any is drawn holds the whole frame.
	void EnableClipMask(bool enable)
	{
		m_clipMask = enable;
	}

	// Appends a draw of the geometry into the clip mask, by Set, SetInverse or Intersect, under the
	// transform in force and over the whole frame, whatever the scissor: RmlUi keeps a mask across a
	// change of scissor, and the draws under it are scissored themselves. Throws std::invalid_argument
	// for another operation, and as Draw does. A Set or SetInverse of no triangles is kept, since it
	// still clears the mask. Past 255 intersections in a row the deeper ones clip as the 255th does:
	// the stencil has 8 bits.
	void DrawClipMask(
	    OverlayMask operation, std::span<const OverlayVertex> vertices,
	    std::span<const std::uint32_t> indices, const glm::vec2 &translation);

	// Appends a draw of the vertices by the indices, which count from the first of them. Throws
	// std::invalid_argument for an index past the vertices given, or a count of indices that is not
	// whole triangles, before appending anything.
	void Draw(
	    std::span<const OverlayVertex> vertices, std::span<const std::uint32_t> indices,
	    const glm::vec2 &translation, OverlayTextureId texture);

	// Appends a draw coloured by the gradient, as Draw does.
	void DrawGradient(
	    std::span<const OverlayVertex> vertices, std::span<const std::uint32_t> indices,
	    const glm::vec2 &translation, OverlayGradient gradient);

	// Appends a new top layer, and returns its number, from 1; none past kMaxOverlayLayers.
	std::optional<std::uint32_t> PushLayer();

	// Does nothing with no layer pushed.
	void PopLayer();

	std::uint32_t TopLayer() const
	{
		return m_layers;
	}

	// Appends a composite of one layer onto another, which may be the same, within the scissor and
	// under the clip mask. Throws std::invalid_argument for a layer not pushed.
	void CompositeLayers(
	    std::uint32_t source, std::uint32_t destination, bool replace,
	    std::span<const OverlayFilter> filters);

	// Appends a save of the top layer within the scissor into a new texture the scissor's size, held
	// until it is removed. Throws std::invalid_argument with no scissor, or an empty one.
	OverlayTextureId SaveLayerAsTexture();

	void SaveLayerAsMask();

	const OverlayDrawList &DrawList() const
	{
		return m_list;
	}

	const std::vector<OverlayVertex> &Vertices() const
	{
		return m_list.vertices;
	}

	const std::vector<std::uint32_t> &Indices() const
	{
		return m_list.indices;
	}

	const std::vector<OverlayDraw> &Draws() const
	{
		return m_list.draws;
	}

	const std::vector<glm::mat4> &Transforms() const
	{
		return m_list.transforms;
	}

	const std::vector<OverlayFilter> &Filters() const
	{
		return m_list.filters;
	}

	const std::vector<OverlayGradient> &Gradients() const
	{
		return m_list.gradients;
	}

  private:
	// A layer's operation, under the scissor and clip mask in force.
	OverlayDraw &AppendOperation(OverlayOperation operation);

	void Append(
	    std::span<const OverlayVertex> vertices, std::span<const std::uint32_t> indices,
	    const glm::vec2 &translation, OverlayTextureId texture, OverlayMask mask,
	    std::uint8_t maskReference);

	std::map<OverlayTextureId, OverlayTexture> m_textures;
	OverlayTextureId m_nextTexture{1};
	OverlayDrawList m_list;

	// The layers pushed and not popped.
	std::uint32_t m_layers{0};
	std::optional<OverlayRect> m_scissor;
	std::optional<std::uint32_t> m_transform;
	bool m_clipMask{false};

	// What a clipped draw finds in the stencil inside the mask.
	std::uint8_t m_maskReference{0};
};

// Whether the list saves a layer as a texture: that save is in the one list alone, and the lists after
// it draw the texture.
bool SavesLayer(const Overlay &overlay);
} // namespace Jettison::Render
