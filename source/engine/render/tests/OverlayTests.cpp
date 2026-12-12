#include <jettison/render/Overlay.h>

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

using Jettison::Render::kMaxOverlayLayers;
using Jettison::Render::kNoOverlayTexture;
using Jettison::Render::Overlay;
using Jettison::Render::OverlayFilter;
using Jettison::Render::OverlayFilterKind;
using Jettison::Render::OverlayGradient;
using Jettison::Render::OverlayGradientShape;
using Jettison::Render::OverlayMask;
using Jettison::Render::OverlayOperation;
using Jettison::Render::OverlayRect;
using Jettison::Render::OverlayTexture;
using Jettison::Render::OverlayVertex;

namespace
{
const std::array<OverlayVertex, 4> kQuad{{
    {{0.0f, 0.0f}},
    {{10.0f, 0.0f}},
    {{10.0f, 10.0f}},
    {{0.0f, 10.0f}},
}};
const std::array<std::uint32_t, 6> kQuadIndices{0, 1, 2, 0, 2, 3};


OverlayTexture Texels(std::uint32_t width, std::uint32_t height)
{
	return {width, height, std::vector<std::byte>(std::size_t{width} * height * 4, std::byte{255})};
}
} // namespace


TEST_CASE("Overlay: each draw runs over its own indices, counted from its own vertices")
{
	Overlay overlay;
	overlay.Draw(kQuad, kQuadIndices, {1.0f, 2.0f}, kNoOverlayTexture);
	overlay.Draw(kQuad, kQuadIndices, {3.0f, 4.0f}, kNoOverlayTexture);

	REQUIRE(overlay.Draws().size() == 2);
	CHECK(overlay.Vertices().size() == 8);
	CHECK(overlay.Indices().size() == 12);
	CHECK(overlay.Draws()[1].firstIndex == 6);
	CHECK(overlay.Draws()[1].indexCount == 6);
	CHECK(overlay.Draws()[1].vertexOffset == 4);
	CHECK(overlay.Draws()[1].translation.x == 3.0f);

	// The indices are kept as given: the draw's vertex offset is what moves them.
	CHECK(overlay.Indices()[6] == 0);

	overlay.Clear();
	CHECK(overlay.Draws().empty());
	CHECK(overlay.Vertices().empty());
	CHECK(overlay.Indices().empty());
}


TEST_CASE("Overlay: a draw keeps the scissor and the transform in force when it was made")
{
	Overlay overlay;
	overlay.SetScissor(OverlayRect{5, 6, 7, 8});
	overlay.SetTransform(glm::mat4{2.0f});
	overlay.Draw(kQuad, kQuadIndices, {}, kNoOverlayTexture);
	overlay.SetScissor(std::nullopt);
	overlay.SetTransform(std::nullopt);
	overlay.Draw(kQuad, kQuadIndices, {}, kNoOverlayTexture);

	REQUIRE(overlay.Draws().size() == 2);
	CHECK(overlay.Draws()[0].scissor == OverlayRect{5, 6, 7, 8});
	REQUIRE(overlay.Draws()[0].transform.has_value());
	CHECK(overlay.Transforms()[*overlay.Draws()[0].transform][0][0] == 2.0f);
	CHECK_FALSE(overlay.Draws()[1].scissor.has_value());
	CHECK_FALSE(overlay.Draws()[1].transform.has_value());

	// Clearing goes back to the whole frame, unmoved.
	overlay.SetScissor(OverlayRect{1, 1, 1, 1});
	overlay.Clear();
	overlay.Draw(kQuad, kQuadIndices, {}, kNoOverlayTexture);
	CHECK_FALSE(overlay.Draws()[0].scissor.has_value());
}


TEST_CASE("Overlay: a mask is written over the whole frame, and the draw under it is scissored")
{
	// RmlUi sets a mask under a narrow scissor, then draws a sibling under a wider one through the
	// same mask without setting it again.
	Overlay overlay;
	overlay.EnableClipMask(true);
	overlay.SetScissor(OverlayRect{40, 40, 70, 50});
	overlay.DrawClipMask(OverlayMask::Set, kQuad, kQuadIndices, {});
	overlay.DrawClipMask(OverlayMask::Intersect, kQuad, kQuadIndices, {});
	overlay.DrawClipMask(OverlayMask::SetInverse, kQuad, {}, {});
	overlay.Draw(kQuad, kQuadIndices, {}, kNoOverlayTexture);
	overlay.SetScissor(OverlayRect{40, 40, 180, 160});
	overlay.Draw(kQuad, kQuadIndices, {}, kNoOverlayTexture);

	const auto &draws = overlay.Draws();
	REQUIRE(draws.size() == 5);
	for (std::size_t index = 0; index < 3; ++index)
	{
		CAPTURE(index);
		CHECK_FALSE(draws[index].scissor.has_value());
	}
	CHECK(draws[3].scissor == OverlayRect{40, 40, 70, 50});
	CHECK(draws[4].scissor == OverlayRect{40, 40, 180, 160});
}


TEST_CASE("Overlay: the clip mask's draws set, invert and narrow it, and the draws under it test it")
{
	Overlay overlay;
	overlay.Draw(kQuad, kQuadIndices, {}, kNoOverlayTexture);

	// Enabled before any mask is drawn, it holds the whole frame: the stencil's 0.
	overlay.EnableClipMask(true);
	overlay.Draw(kQuad, kQuadIndices, {}, kNoOverlayTexture);
	overlay.DrawClipMask(OverlayMask::Set, kQuad, kQuadIndices, {});
	overlay.Draw(kQuad, kQuadIndices, {}, kNoOverlayTexture);
	overlay.DrawClipMask(OverlayMask::Intersect, kQuad, kQuadIndices, {});
	overlay.DrawClipMask(OverlayMask::Intersect, kQuad, kQuadIndices, {});
	overlay.Draw(kQuad, kQuadIndices, {}, kNoOverlayTexture);
	overlay.DrawClipMask(OverlayMask::SetInverse, kQuad, kQuadIndices, {});
	overlay.Draw(kQuad, kQuadIndices, {}, kNoOverlayTexture);
	overlay.EnableClipMask(false);
	overlay.Draw(kQuad, kQuadIndices, {}, kNoOverlayTexture);

	const auto &draws = overlay.Draws();
	REQUIRE(draws.size() == 10);
	const std::array<std::pair<OverlayMask, int>, 10> expected{{
	    {OverlayMask::None, 0},
	    {OverlayMask::Clipped, 0},
	    {OverlayMask::Set, 1},
	    {OverlayMask::Clipped, 1},
	    {OverlayMask::Intersect, 1},
	    {OverlayMask::Intersect, 2},
	    {OverlayMask::Clipped, 3},
	    {OverlayMask::SetInverse, 0},
	    {OverlayMask::Clipped, 1},
	    {OverlayMask::None, 1},
	}};
	for (std::size_t index = 0; index < draws.size(); ++index)
	{
		CAPTURE(index);
		CHECK(draws[index].mask == expected[index].first);
		CHECK(draws[index].maskReference == expected[index].second);
	}

	// A mask of no triangles still clears the mask, so it is kept; only the mask's own operations
	// draw into it.
	overlay.DrawClipMask(OverlayMask::Set, kQuad, {}, {});
	CHECK(overlay.Draws().size() == 11);
	CHECK(overlay.Draws().back().indexCount == 0);
	CHECK_THROWS_AS(
	    overlay.DrawClipMask(OverlayMask::Clipped, kQuad, kQuadIndices, {}), std::invalid_argument);

	// Clearing goes back to no mask.
	overlay.EnableClipMask(true);
	overlay.Clear();
	overlay.Draw(kQuad, kQuadIndices, {}, kNoOverlayTexture);
	CHECK(overlay.Draws()[0].mask == OverlayMask::None);
	CHECK(overlay.Draws()[0].maskReference == 0);
}


TEST_CASE("Overlay: a draw that reads past its vertices, or is not whole triangles, is refused")
{
	Overlay overlay;
	const std::array<std::uint32_t, 3> past{0, 1, 4};
	CHECK_THROWS_AS(overlay.Draw(kQuad, past, {}, kNoOverlayTexture), std::invalid_argument);
	const std::array<std::uint32_t, 2> partial{0, 1};
	CHECK_THROWS_AS(overlay.Draw(kQuad, partial, {}, kNoOverlayTexture), std::invalid_argument);
	CHECK(overlay.Draws().empty());
	CHECK(overlay.Vertices().empty());
}


TEST_CASE("Overlay: textures outlive the frame's draws, and an identifier is never given twice")
{
	Overlay overlay;
	const auto first = overlay.AddTexture(Texels(2, 2));
	const auto second = overlay.AddTexture(Texels(1, 1));
	CHECK(first != kNoOverlayTexture);
	CHECK(first != second);

	overlay.Clear();
	REQUIRE(overlay.FindTexture(first) != nullptr);
	CHECK(overlay.FindTexture(first)->width == 2);

	overlay.RemoveTexture(first);
	CHECK(overlay.FindTexture(first) == nullptr);
	const auto third = overlay.AddTexture(Texels(1, 1));
	CHECK(third != first);
	CHECK(third != second);
	CHECK(overlay.Textures().size() == 2);

	// The texels have to be the size the texture says.
	CHECK_THROWS_AS(overlay.AddTexture({2, 2, std::vector<std::byte>(15)}), std::invalid_argument);
	CHECK_THROWS_AS(overlay.AddTexture({0, 0, {}}), std::invalid_argument);
}


TEST_CASE("Overlay: layers are numbered as pushed, composited between those pushed, and cleared")
{
	Overlay overlay;
	const OverlayRect scissor{1, 2, 30, 40};
	overlay.SetScissor(scissor);
	REQUIRE(overlay.PushLayer() == 1u);
	REQUIRE(overlay.PushLayer() == 2u);
	overlay.EnableClipMask(true);
	overlay.DrawClipMask(OverlayMask::Set, kQuad, kQuadIndices, {0.0f, 0.0f});
	const std::array<OverlayFilter, 2> filters{{
	    {.kind = OverlayFilterKind::Blur, .amount = 3.0f},
	    {.kind = OverlayFilterKind::Opacity, .amount = 0.5f},
	}};
	overlay.CompositeLayers(2, 1, false, filters);
	CHECK_THROWS_AS(overlay.CompositeLayers(3, 0, false, {}), std::invalid_argument);

	// One pop too many does nothing.
	overlay.PopLayer();
	overlay.PopLayer();
	overlay.PopLayer();
	CHECK(overlay.TopLayer() == 0);

	const std::array<OverlayOperation, 6> expected{
	    OverlayOperation::PushLayer, OverlayOperation::PushLayer, OverlayOperation::Draw,
	    OverlayOperation::Composite, OverlayOperation::PopLayer,  OverlayOperation::PopLayer};
	REQUIRE(overlay.Draws().size() == expected.size());
	for (std::size_t index = 0; index < expected.size(); ++index)
		CHECK(overlay.Draws()[index].operation == expected[index]);

	// The composite is clipped to the scissor and the mask in force, and its filters are its own run.
	const auto &composite = overlay.Draws()[3];
	CHECK(composite.source == 2);
	CHECK(composite.destination == 1);
	CHECK_FALSE(composite.replace);
	CHECK(composite.scissor == scissor);
	CHECK(composite.mask == OverlayMask::Clipped);
	CHECK(composite.maskReference == 1);
	CHECK(composite.firstFilter == 0);
	REQUIRE(composite.filterCount == 2);
	CHECK(overlay.Filters()[1].kind == OverlayFilterKind::Opacity);

	// Past the limit a layer is refused, not numbered.
	for (std::uint32_t layer = 1; layer <= kMaxOverlayLayers; ++layer)
		CHECK(overlay.PushLayer() == layer);
	CHECK_FALSE(overlay.PushLayer().has_value());

	overlay.Clear();
	CHECK(overlay.TopLayer() == 0);
	CHECK(overlay.Filters().empty());
	CHECK(overlay.Draws().empty());
}


TEST_CASE("Overlay: a layer saved as a texture is held at the scissor's size, drawn by the renderer")
{
	Overlay overlay;
	CHECK_THROWS_AS(overlay.SaveLayerAsTexture(), std::invalid_argument);
	overlay.SetScissor(OverlayRect{5, 5, 20, 10});
	const auto saved = overlay.SaveLayerAsTexture();
	const OverlayTexture *texture = overlay.FindTexture(saved);
	REQUIRE(texture != nullptr);
	CHECK(texture->width == 20);
	CHECK(texture->height == 10);
	CHECK(texture->texels.empty());
	CHECK(overlay.Draws().back().operation == OverlayOperation::SaveTexture);
	CHECK(overlay.Draws().back().texture == saved);

	// It outlives the frame, as any texture does.
	overlay.Clear();
	CHECK(overlay.FindTexture(saved) != nullptr);
	overlay.RemoveTexture(saved);
	CHECK(overlay.FindTexture(saved) == nullptr);
}


TEST_CASE("Overlay: a gradient's draw names its gradient, and one of no triangles draws nothing")
{
	Overlay overlay;
	OverlayGradient gradient;
	gradient.shape = OverlayGradientShape::Radial;
	gradient.stops = {{0.0f, {255, 0, 0, 255}}, {1.0f, {0, 0, 255, 255}}};
	overlay.DrawGradient({}, {}, {0.0f, 0.0f}, gradient);
	CHECK(overlay.Draws().empty());
	CHECK(overlay.Gradients().empty());

	overlay.Draw(kQuad, kQuadIndices, {0.0f, 0.0f}, kNoOverlayTexture);
	overlay.DrawGradient(kQuad, kQuadIndices, {0.0f, 0.0f}, gradient);
	REQUIRE(overlay.Draws().size() == 2);
	CHECK_FALSE(overlay.Draws()[0].gradient.has_value());
	REQUIRE(overlay.Draws()[1].gradient == 0u);
	CHECK(overlay.Gradients()[0].shape == OverlayGradientShape::Radial);
	CHECK(overlay.Gradients()[0].stops.size() == 2);

	overlay.Clear();
	CHECK(overlay.Gradients().empty());
}
