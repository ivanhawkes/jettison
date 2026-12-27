#include "Landform.h"

#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/mat4x4.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <stdexcept>
#include <utility>

#include <jettison/geometry/Terrain.h>
#include <jettison/math/Vector.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

#include "Bake.h"

namespace Jettison::Cook
{
namespace
{
constexpr Serialise::FormatVersion kLandformVersion{1};

// The ways looked for the sky from a corner, how far, and how far off its surface from, in metres.
constexpr int kSkyWays = 256;
constexpr double kSkyReach = 256.0;
constexpr double kSkyLift = 0.05;

// How often a way that meets something is followed on from there, and the share of the light that is
// sent on each time: more than dry earth's or rock's own, for the sun is on some of it (a best guess).
constexpr int kSkyTurns = 4;
constexpr double kSentOn = 0.4;

// How far apart in the list the ways of one turn and the next are, sharing no factor with their number,
// so that all of them are taken in every turn.
constexpr std::size_t kSkyStride = 97;

// What stands between a name that is of the ground and the material it is laid of.
constexpr char kGroundMark = '-';


// The ways from a surface that faces up, more of them the more they face it, as the light it takes is:
// so the share of them that are open is the share of the light.
std::array<glm::dvec3, kSkyWays> SkyWays()
{
	std::array<glm::dvec3, kSkyWays> ways;
	for (int way = 0; way < kSkyWays; ++way)
	{
		const double out = (way + 0.5) / kSkyWays;
		const double turn = way * glm::two_pi<double>() / glm::golden_ratio<double>();
		ways[static_cast<std::size_t>(way)] = {
		    std::sqrt(out) * std::cos(turn), std::sqrt(1.0 - out), std::sqrt(out) * std::sin(turn)};
	}
	return ways;
}


// Axes with their Y along a surface's normal.
glm::dmat3 AxesOn(const glm::dvec3 &up)
{
	const glm::dvec3 across = glm::normalize(
	    glm::cross(up, std::abs(up.y) < 0.9 ? glm::dvec3{0.0, 1.0, 0.0} : glm::dvec3{1.0, 0.0, 0.0}));
	return {across, up, glm::cross(across, up)};
}


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<LandformSource>("Cook.LandformSource")
		    .Field<&LandformSource::model>("model", Attribute::Saved)
		    .Field<&LandformSource::place>("place", Attribute::Saved)
		    .Field<&LandformSource::turn>("turn", Attribute::Saved)
		    .Field<&LandformSource::surface>("surface", Attribute::Saved);
		return true;
	}();
	(void)registered;
}
} // namespace


LandformSource ReadLandform(std::string_view text, const std::string &path)
{
	RegisterTypes();
	LandformSource landform;
	try
	{
		landform = Serialise::YamlArchive::Read<LandformSource>(text, kLandformVersion);
	}
	catch (const std::exception &error)
	{
		throw std::runtime_error(std::format("{}: it is not a landform: {}", path, error.what()));
	}
	landform.path = path;
	if (landform.model.empty() || !Math::IsFinite(landform.place) || !std::isfinite(landform.turn))
		throw std::runtime_error(
		    std::format("{}: a landform needs a model, and a place and a turn that are finite", path));
	return landform;
}


std::optional<std::string> GroundNamed(std::string_view material)
{
	if (!material.starts_with(Geometry::kTerrainMaterial))
		return std::nullopt;
	material.remove_prefix(Geometry::kTerrainMaterial.size());
	if (material.empty())
		return std::string{};
	if (material.front() != kGroundMark || material.size() == 1)
		return std::nullopt;
	return std::string{material.substr(1)};
}


std::vector<Geometry::ModelPart> LandformParts(
    const Geometry::GltfFile &model, const glm::dmat3 &turn, const glm::dvec3 &place)
{
	const fastgltf::Asset &asset = model.Asset();
	std::vector<Geometry::ModelPart> parts;
	fastgltf::iterateSceneNodes(
	    asset, asset.defaultScene.value_or(0), fastgltf::math::fmat4x4{},
	    [&](const fastgltf::Node &node, const fastgltf::math::fmat4x4 &matrix)
	    {
		    if (!node.meshIndex || std::string_view{node.name}.starts_with(Bake::kCollisionPrefix))
			    return;
		    const glm::dmat4 at{glm::make_mat4(matrix.data())};
		    const glm::dmat3 shape = turn * glm::dmat3{at};
		    const glm::dmat3 facing = glm::transpose(glm::inverse(shape));
		    for (const fastgltf::Primitive &primitive : asset.meshes[*node.meshIndex].primitives)
		    {
			    const auto normal = primitive.findAttribute("NORMAL");
			    if (node.skinIndex || normal == primitive.attributes.end() ||
			        !primitive.materialIndex || !primitive.indicesAccessor)
				    throw std::runtime_error(
				        std::format(
				            "{}: a landform is of parts that are not posed, each with normals and a "
				            "material, and '{}' has one that is not",
				            model.Name(), node.name));
			    Geometry::ModelPart &part = parts.emplace_back();
			    part.material = asset.materials[*primitive.materialIndex].name;
			    fastgltf::iterateAccessor<glm::vec3>(
			        asset, asset.accessors[primitive.findAttribute("POSITION")->accessorIndex],
			        [&](const glm::vec3 &corner)
			        {
				        part.positions.emplace_back(
				            place + (turn * glm::dvec3{at * glm::dvec4{corner, 1.0}}));
			        });
			    fastgltf::iterateAccessor<glm::vec3>(
			        asset, asset.accessors[normal->accessorIndex], [&](const glm::vec3 &up)
			        { part.normals.emplace_back(glm::normalize(facing * glm::dvec3{up})); });
			    if (const auto uv = primitive.findAttribute("TEXCOORD_0");
			        uv != primitive.attributes.end())
				    fastgltf::iterateAccessor<glm::vec2>(
				        asset, asset.accessors[uv->accessorIndex],
				        [&](const glm::vec2 &coordinate) { part.uvs.push_back(coordinate); });
			    fastgltf::iterateAccessor<std::uint32_t>(
			        asset, asset.accessors[*primitive.indicesAccessor],
			        [&](std::uint32_t corner) { part.triangles.push_back(corner); });

			    // A mirrored node's triangles are turned back to face out.
			    if (glm::determinant(shape) < 0.0)
				    for (std::size_t corner = 0; corner < part.triangles.size(); corner += 3)
					    std::swap(part.triangles[corner + 1], part.triangles[corner + 2]);
		    }
	    });
	return parts;
}


void ShadeBySky(
    std::span<Geometry::ModelPart> parts, const Physics::ShapeDefinition &cluster,
    const glm::dvec3 &origin)
{
	const std::array<glm::dvec3, kSkyWays> ways = SkyWays();
	const std::string name{kLandformsDirectory};
	Sim::RegisterTypes();
	Sim::SimWorld world{1.0, 0};
	world.RegisterComponent<Sim::Transform>();
	world.RegisterComponent<Sim::InFrame>();
	Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world);
	physics.DefineShape(name, cluster);
	for (Geometry::ModelPart &part : parts)
	{
		if (part.colors.empty())
			continue;

		// Towards the middle of a triangle each corner is of, since one in the angle of two surfaces
		// looks out between them.
		std::vector<glm::dvec3> inwards(part.positions.size());
		for (std::size_t first = 0; first < part.triangles.size(); first += 3)
		{
			const auto corners = std::span{part.triangles}.subspan(first, 3);
			const glm::dvec3 middle =
			    (glm::dvec3{part.positions[corners[0]]} + glm::dvec3{part.positions[corners[1]]} +
			     glm::dvec3{part.positions[corners[2]]}) /
			    3.0;
			for (const std::uint32_t corner : corners)
				inwards[corner] = middle - glm::dvec3{part.positions[corner]};
		}
		for (std::size_t corner = 0; corner < part.colors.size(); ++corner)
		{
			// Every corner takes the same ways, so that what they miss differs little from one to the
			// next.
			const glm::dvec3 up{part.normals[corner]};
			const double far = glm::length(inwards[corner]);
			const glm::dvec3 on =
			    origin + glm::dvec3{part.positions[corner]} +
			    (far > 0.0 ? inwards[corner] * std::min(0.5, kSkyLift / far) : glm::dvec3{0.0});
			double light = 0.0;
			for (std::size_t first = 0; first < ways.size(); ++first)
			{
				glm::dvec3 normal = up;
				glm::dvec3 from = on + (up * kSkyLift);
				double share = 1.0;
				for (std::size_t turn = 0; turn <= kSkyTurns; ++turn, share *= kSentOn)
				{
					const glm::dvec3 way =
					    AxesOn(normal) * ways[(first + (turn * kSkyStride)) % ways.size()];
					const auto hit = physics.CastRayOnShape(name, from, way, kSkyReach);
					if (!hit)
					{
						light += share;
						break;
					}
					normal = glm::dvec3{hit->normal};
					from += (way * hit->distance) + (normal * kSkyLift);
				}
			}
			part.colors[corner] = glm::vec3{static_cast<float>(light / kSkyWays)};
		}
	}
}
} // namespace Jettison::Cook
