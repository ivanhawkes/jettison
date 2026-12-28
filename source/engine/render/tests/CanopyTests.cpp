#include <doctest/doctest.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/packing.hpp>
#include <glm/gtc/type_precision.hpp>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <vector>

#include <jettison/render/Canopy.h>

using namespace Jettison;
using doctest::Approx;

namespace Jettison::Render::Tests::Glsl
{
using namespace glm;
#include "canopy.glsl"
} // namespace Jettison::Render::Tests::Glsl

namespace
{
namespace Glsl = Render::Tests::Glsl;

constexpr Render::CanopyTree kTree{{0.0f, 6.0f, 0.0f}, 200.0f, 4.0f, 8.0f, 10.0f};

// Light under so much leaf everywhere, on a surface that faces a way.
glm::vec3 LightUnder(float above, float whole, const glm::vec3 &normal)
{
	const Glsl::Shelter shelter = Glsl::ShelterOf(
	    above, glm::vec4{above}, whole, glm::vec4{whole}, glm::vec3{400.0f}, glm::vec3{1000.0f}, 0.77f);
	return Glsl::ShelteredLight(shelter, normal, glm::vec3{400.0f});
}


glm::vec4 TexelAt(const Render::Canopy &canopy, std::size_t level, std::size_t x, std::size_t z)
{
	glm::u16vec4 texel{};
	const std::size_t index = (((level * Render::kCanopySide) + z) * Render::kCanopySide) + x;
	std::memcpy(&texel, canopy.Texels().data() + (index * sizeof(texel)), sizeof(texel));
	return glm::unpackHalf(texel);
}


double Area(const Render::Canopy &canopy, std::size_t level, double texel)
{
	double area = 0.0;
	for (std::size_t z = 0; z < Render::kCanopySide; ++z)
		for (std::size_t x = 0; x < Render::kCanopySide; ++x)
			area += double{TexelAt(canopy, level, x, z).x} * texel * texel;
	return area;
}
} // namespace


TEST_CASE("A tree's canopy is the area of its triangles, about their middle")
{
	// Two level squares a metre across, at 2 and at 4 m, the upper 6 m along x.
	std::vector<glm::vec3> corners;
	for (const glm::vec3 at : {glm::vec3{0.0f, 2.0f, 0.0f}, glm::vec3{6.0f, 4.0f, 0.0f}})
		for (const glm::vec3 corner :
		     {glm::vec3{0, 0, 0}, glm::vec3{1, 0, 0}, glm::vec3{1, 0, 1}, glm::vec3{0, 0, 0},
		      glm::vec3{1, 0, 1}, glm::vec3{0, 0, 1}})
			corners.push_back(at + corner);
	const Render::CanopyTree tree = Render::MeasureCanopy(corners);
	CHECK(tree.area == Approx(2.0f));
	CHECK(glm::distance(tree.middle, glm::vec3{3.5f, 3.0f, 0.5f}) < 1e-4f);
	CHECK(tree.half == Approx(std::sqrt(3.0f)));
	CHECK(tree.top == Approx(3.0f + std::sqrt(3.0f)));
	CHECK(tree.reach > 6.0f);
	CHECK(Render::MeasureCanopy({}).area == 0.0f);

	const Render::CanopyTree placed = Render::Placed(
	    tree, glm::scale(glm::translate(glm::mat4{1.0f}, {10.0f, 1.0f, 0.0f}), glm::vec3{2.0f}), 2.0f);
	CHECK(placed.area == Approx(8.0f));
	CHECK(placed.middle.y == Approx(7.0f));
	CHECK(placed.top == Approx(2.0f * tree.top));
}


TEST_CASE("The canopy holds every tree's leaves on both squares, where the camera is not still")
{
	Render::Canopy canopy;
	CHECK_FALSE(canopy.Draw({100.0, 2.0, 50.0}, {}));
	CHECK(canopy.Empty());
	CHECK(canopy.Squares({100.0, 2.0, 50.0})[0].w == 0.0f);

	const glm::dvec3 tree{120.0, 0.0, 40.0};
	const auto draw = [&](const glm::dvec3 &camera)
	{
		Render::CanopyTree placed = kTree;
		placed.middle += glm::vec3{tree - camera};
		return canopy.Draw(camera, {&placed, 1});
	};
	const glm::dvec3 camera{100.0, 2.0, 50.0};
	CHECK(draw(camera));
	CHECK(Area(canopy, 0, 2.0) == Approx(200.0).epsilon(0.01));
	CHECK(Area(canopy, 1, 16.0) == Approx(200.0).epsilon(0.01));

	// Looked up as canopy_map.glsl does it, the most of it is over the tree, between its heights.
	const auto over = [&](const glm::dvec3 &from)
	{
		const glm::vec4 square = canopy.Squares(from)[0];
		const glm::vec3 at{tree - from};
		const auto side = static_cast<float>(Render::kCanopySide);
		const auto x = static_cast<std::size_t>((at.x - square.x) * square.w * side);
		const auto z = static_cast<std::size_t>((at.z - square.z) * square.w * side);
		const glm::vec4 texel = TexelAt(canopy, 0, x, z);
		const float height = at.y - square.y;
		CHECK(Glsl::LeavesAbove(glm::vec3{texel}, height + 11.0f) == 0.0f);
		CHECK(
		    Glsl::LeavesAbove(glm::vec3{texel}, height + 6.0f) == Approx(texel.x / 2.0f).epsilon(0.02));
		CHECK(Glsl::LeavesAbove(glm::vec3{texel}, height) == Approx(texel.x));
		return texel.x;
	};
	const float most = over(camera);
	CHECK(most > 2.0f);
	CHECK(canopy.Over(camera) == 0.0f);

	// A step on nothing is drawn again, and a way off it is, the same; and so once the tree has gone.
	const glm::dvec3 near = camera + glm::dvec3{0.37, 0.1, -0.21};
	CHECK_FALSE(draw(near));
	CHECK(over(near) == most);
	const glm::dvec3 far = camera + glm::dvec3{31.3, 4.0, 60.0};
	CHECK(draw(far));
	CHECK(over(far) == most);
	CHECK(canopy.Draw(far, {}));
	CHECK(canopy.Empty());

	// Of trees that stand still nothing need be given again while the squares stay, and they stay
	// drawn; the same leaves whichever way they are given.
	Render::CanopyTree placed = kTree;
	placed.middle += glm::vec3{tree - far};
	const std::span<const Render::CanopyTree> one{&placed, 1};
	CHECK(canopy.Draw(far, {}, one));
	CHECK(over(far) == most);
	CHECK(canopy.Stays(far));
	CHECK_FALSE(canopy.Stays(camera));
	CHECK_FALSE(canopy.Draw(far, {}, std::nullopt));
	CHECK(over(far) == most);
	CHECK(canopy.Draw(far, one));
	CHECK(over(far) == most);
}


TEST_CASE("The light under trees is the open sky's with none, and falls with the leaves above")
{
	const glm::vec3 up{0.0f, 1.0f, 0.0f};
	const glm::vec3 level{1.0f, 0.0f, 0.0f};
	for (const glm::vec3 &normal : {up, level, glm::normalize(glm::vec3{1.0f, -2.0f, 0.5f})})
		CHECK(LightUnder(0.0f, 0.0f, normal).g == Approx(400.0f).epsilon(0.002));

	// On the leaves at the top of a wood the light is the open sky's.
	CHECK(LightUnder(0.0f, 6.0f, up).g == Approx(400.0f).epsilon(0.002));

	// The floor of a closed wood: a few hundredths of the open sky's and the sun's, as beech woods have
	// (docs/forest-light.md).
	float last = 400.0f;
	for (const float leaves : {1.0f, 2.0f, 4.0f, 6.0f})
	{
		const float light = LightUnder(leaves, leaves, up).g;
		CHECK(light < last);
		last = light;
	}
	CHECK(last / 1400.0f > 0.01f);
	CHECK(last / 1400.0f < 0.05f);

	// Green comes further down than blue, and what faces down has less than what faces up.
	const glm::vec3 floor = LightUnder(4.0f, 4.0f, up);
	CHECK(floor.g > floor.b);
	CHECK(LightUnder(4.0f, 6.0f, -up).g < LightUnder(4.0f, 6.0f, up).g);
}


TEST_CASE("At a wood's edge light comes in from the side that is open")
{
	const Glsl::Shelter edge = Glsl::ShelterOf(
	    4.0f, {0.0f, 6.0f, 6.0f, 6.0f}, 4.0f, {0.0f, 6.0f, 6.0f, 6.0f}, glm::vec3{400.0f},
	    glm::vec3{1000.0f}, 0.77f);
	const glm::vec3 open{400.0f};
	const float out = Glsl::ShelteredLight(edge, {1.0f, 0.0f, 0.0f}, open).g;
	const float in = Glsl::ShelteredLight(edge, {-1.0f, 0.0f, 0.0f}, open).g;
	CHECK(out > 3.0f * in);
}


TEST_CASE("What is seen from the open has the sky on that side, and from under trees has not")
{
	const Glsl::Shelter within = Glsl::ShelterOf(
	    4.0f, glm::vec4{4.0f}, 6.0f, glm::vec4{6.0f}, glm::vec3{400.0f}, glm::vec3{1000.0f}, 0.77f);
	const glm::vec3 way = glm::normalize(glm::vec3{1.0f, 0.2f, 0.0f});
	const glm::vec3 open{400.0f};
	const float unseen = Glsl::ShelteredLight(within, way, open).g;
	const float fromOutside = Glsl::ShelteredLight(Glsl::SeenShelter(within, way, 0.0f), way, open).g;
	const float fromWithin = Glsl::ShelteredLight(Glsl::SeenShelter(within, way, 6.0f), way, open).g;
	CHECK(fromOutside > 3.0f * unseen);
	CHECK(fromOutside <= 400.0f);
	CHECK(fromWithin < 1.2f * unseen);

	// A leaf there loses less to its neighbours too.
	CHECK(
	    Glsl::AccessAmongLeaves(Glsl::SeenShelter(within, way, 0.0f), 0.8f) >
	    Glsl::AccessAmongLeaves(within, 0.8f));
}
