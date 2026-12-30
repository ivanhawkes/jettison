#include "Garments.h"

#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>
#include <glm/glm.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <jettison/animation/Rig.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/geometry/Garment.h>
#include <jettison/geometry/GltfFile.h>

namespace Jettison::Cook
{
namespace
{
// The longest side of a garment for a person, in metres: a glove's to a train's, well inside a factor
// of a hundred either way.
constexpr float kSmallest = 0.05f;
constexpr float kLargest = 10.0f;

// How far a finished mesh may be from the one it follows: a lining, a collar and a button are nearer.
constexpr float kFurthestFollowed = 0.2f;

// How deep in a rod cloth may start: past the first it is told, and past the second it is thrown out so
// hard that it bursts.
constexpr float kInside = 0.01f;
constexpr float kDeepInside = 0.1f;

// How far the body may stand out of its rods beneath the cloth, which is kept off the rods alone.
constexpr float kPastRods = 0.03f;

// How far beneath the cloth the body is looked for, so that a hand beside a coat is none of it.
constexpr float kBeneath = 0.15f;

// The share of what is free of a garment that follows a bone, from which it lies on that part of the
// body.
constexpr float kFollowed = 0.01f;

// Two edges of the cloth nearer than this, and not together, are a seam that was meant to be closed.
constexpr float kOpenSeam = 0.002f;


// A place as Blender's 3D cursor gives it, its Z up.
std::string At(const glm::vec3 &position)
{
	return std::format(
	    "({:.3f}, {:.3f}, {:.3f}) in Blender", position.x, 0.0f - position.z, position.y);
}


std::vector<glm::vec3> Positions(const Geometry::GltfFile &file, std::size_t mesh)
{
	const fastgltf::Asset &asset = file.Asset();
	std::vector<glm::vec3> positions;
	for (const fastgltf::Primitive &primitive : asset.meshes[mesh].primitives)
		if (const auto found = primitive.findAttribute("POSITION"); found != primitive.attributes.end())
			fastgltf::iterateAccessor<glm::vec3>(
			    asset, asset.accessors[found->accessorIndex],
			    [&](glm::vec3 position) { positions.push_back(position); });
	return positions;
}


// The joint each of a skinned mesh's vertices follows most, among its skin's, in Positions' order.
std::vector<std::size_t> Followed(const Geometry::GltfFile &file, std::size_t mesh)
{
	const fastgltf::Asset &asset = file.Asset();
	std::vector<std::size_t> followed;
	for (const fastgltf::Primitive &primitive : asset.meshes[mesh].primitives)
	{
		const std::size_t base = followed.size();
		followed.resize(
		    base + asset.accessors[primitive.findAttribute("POSITION")->accessorIndex].count);
		const auto joints = primitive.findAttribute("JOINTS_0");
		const auto weights = primitive.findAttribute("WEIGHTS_0");
		if (joints == primitive.attributes.end() || weights == primitive.attributes.end())
			continue;
		std::vector<glm::length_t> most;
		fastgltf::iterateAccessor<glm::vec4>(
		    asset, asset.accessors[weights->accessorIndex],
		    [&](glm::vec4 value)
		    {
			    glm::length_t largest = 0;
			    for (glm::length_t influence = 1; influence < value.length(); ++influence)
				    if (value[influence] > value[largest])
					    largest = influence;
			    most.push_back(largest);
		    });
		fastgltf::iterateAccessorWithIndex<glm::u16vec4>(
		    asset, asset.accessors[joints->accessorIndex], [&](glm::u16vec4 value, std::size_t vertex)
		    { followed[base + vertex] = value[most[vertex]]; });
	}
	return followed;
}


// How far outside the rod a place is, less than 0 within it.
float Outside(const Animation::RigCapsule &rod, const glm::vec3 &place)
{
	const glm::vec3 along = rod.to - rod.from;
	const float squared = glm::dot(along, along);
	const float share =
	    squared > 0.0f ? std::clamp(glm::dot(place - rod.from, along) / squared, 0.0f, 1.0f) : 0.0f;
	return glm::distance(place, rod.from + share * along) - rod.radius;
}


// The rod a place is furthest into or nearest to, and how far outside it that is.
std::pair<const Animation::RigCapsule *, float> NearestRod(
    std::span<const Animation::RigCapsule> body, const glm::vec3 &place)
{
	std::pair<const Animation::RigCapsule *, float> nearest{
	    nullptr, std::numeric_limits<float>::infinity()};
	for (const Animation::RigCapsule &rod : body)
		if (const float outside = Outside(rod, place); outside < nearest.second)
			nearest = {&rod, outside};
	return nearest;
}


// Where two free edges of the cloth nearly meet; none where every seam is closed or plainly open.
std::optional<glm::vec3> OpenSeam(const Geometry::Garment &shape)
{
	std::map<std::pair<std::uint32_t, std::uint32_t>, int> sides;
	for (const auto &[a, b, c] : shape.triangles)
		for (const auto &[from, to] : {std::pair{a, b}, std::pair{b, c}, std::pair{c, a}})
			++sides[std::minmax(from, to)];
	std::vector<std::uint32_t> rim;
	for (const auto &[ends, count] : sides)
		if (count == 1)
			rim.insert(rim.end(), {ends.first, ends.second});
	std::ranges::sort(rim);
	const auto [first, last] = std::ranges::unique(rim);
	rim.erase(first, last);
	const auto height = [&](std::uint32_t vertex) { return shape.vertices[vertex].position.y; };
	std::ranges::sort(rim, {}, height);
	for (std::size_t one = 0; one < rim.size(); ++one)
		for (std::size_t other = one + 1;
		     other < rim.size() && height(rim[other]) - height(rim[one]) < kOpenSeam; ++other)
		{
			const glm::vec3 &place = shape.vertices[rim[one]].position;
			if (glm::distance(place, shape.vertices[rim[other]].position) < kOpenSeam &&
			    !sides.contains(std::minmax(rim[one], rim[other])))
				return place;
		}
	return std::nullopt;
}


// One garment of the model, looked over.
class Check
{
  public:
	Check(
	    const Geometry::GltfFile &file, const Animation::Rig &rig, const Animation::RigGarment &garment,
	    std::vector<std::string> &warnings)
	    : m_file{file}, m_rig{rig}, m_garment{garment}, m_warnings{warnings}, m_surface{garment.shape},
	      m_name{Name(garment.mesh)}
	{
	}

	void Run()
	{
		Size();
		for (const std::size_t follower : m_garment.followers)
			Follower(follower);
		if (const std::optional<glm::vec3> open = OpenSeam(m_garment.shape))
			Warn(
			    "has a seam left open at {}, which will part as it moves: weld it (Close the Seams)",
			    At(*open));
		if (m_garment.body.empty())
			Warn(
			    "has no body to lie on, so it will hang through its wearer: add a rod to each bone "
			    "beneath it (Add a Rod)");
		else
		{
			Starts();
			Body();
		}
	}

  private:
	std::string Name(std::size_t mesh) const
	{
		return std::string{m_file.Asset().meshes[m_rig.meshes[mesh].meshIndex].name};
	}

	template <typename... Values>
	std::string Say(std::format_string<Values...> what, Values &&...values) const
	{
		return std::format(
		    "{}: the garment '{}' {}", m_file.Name(), m_name,
		    std::format(what, std::forward<Values>(values)...));
	}

	template <typename... Values> void Warn(std::format_string<Values...> what, Values &&...values)
	{
		m_warnings.push_back(Say(what, std::forward<Values>(values)...));
	}

	template <typename... Values>
	[[noreturn]] void Refuse(std::format_string<Values...> what, Values &&...values) const
	{
		throw std::runtime_error(Say(what, std::forward<Values>(values)...));
	}

	// The bone a rod is on.
	const std::string &Bone(const Animation::RigCapsule &rod) const
	{
		return m_rig.nodeNames[m_rig.meshes[m_garment.mesh].joints[rod.joint].nodeIndex];
	}

	void Size() const
	{
		glm::vec3 low{std::numeric_limits<float>::infinity()};
		glm::vec3 high{-std::numeric_limits<float>::infinity()};
		for (const glm::vec3 &position : Positions(m_file, m_rig.meshes[m_garment.mesh].meshIndex))
		{
			low = glm::min(low, position);
			high = glm::max(high, position);
		}
		const glm::vec3 size = high - low;
		const float longest = std::max({size.x, size.y, size.z});
		if (longest > kLargest || longest < kSmallest)
			Refuse(
			    "is {:.4g} m at its longest, and a garment is from {} to {} m: it was brought in at "
			    "another scale, so scale it and apply that (Object, Apply, Scale)",
			    longest, kSmallest, kLargest);
	}

	void Follower(std::size_t follower) const
	{
		for (const glm::vec3 &position : Positions(m_file, m_rig.meshes[follower].meshIndex))
			if (const Geometry::GarmentHold hold = m_surface.At(position);
			    !(hold.away <= kFurthestFollowed))
				Refuse(
				    "is followed by '{}', which is {:.2f} m from it at {}: make the simulated mesh "
				    "again "
				    "from the finished one (Make the Simulated Mesh)",
				    Name(follower), hold.away, At(position));
	}

	void Starts()
	{
		const Geometry::Garment &shape = m_garment.shape;
		const Animation::RigCapsule *pDeepest = nullptr;
		float deepest = -kInside;
		glm::vec3 place{0.0f};
		for (const Geometry::GarmentVertex &vertex :
		     std::span{shape.vertices}.first(shape.freeVertices))
			if (const auto [pRod, outside] = NearestRod(m_garment.body, vertex.position);
			    outside < deepest)
			{
				pDeepest = pRod;
				deepest = outside;
				place = vertex.position;
			}
		if (pDeepest == nullptr)
			return;
		constexpr float kCentimetres = 100.0f;
		if (deepest < -kDeepInside)
			Refuse(
			    "starts {:.0f} cm inside the rod on '{}' at {}, and would burst out of it: move the "
			    "cloth "
			    "off the body there, or make the rod narrower",
			    -deepest * kCentimetres, Bone(*pDeepest), At(place));
		Warn(
		    "starts {:.0f} cm inside the rod on '{}' at {}, and will be pushed out of it: move the "
		    "cloth "
		    "off the body there, or make the rod narrower",
		    -deepest * kCentimetres, Bone(*pDeepest), At(place));
	}

	// The body beneath the cloth where it stands furthest out of its rods.
	void Body()
	{
		// A hand that hangs inside a coat at rest is none of what it lies on.
		const std::vector<Animation::SkinJoint> &joints = m_rig.meshes[m_garment.mesh].joints;
		std::vector<float> worn(m_rig.nodes.size(), 0.0f);
		float free = 0.0f;
		for (const Geometry::GarmentVertex &vertex :
		     std::span{m_garment.shape.vertices}.first(m_garment.shape.freeVertices))
		{
			free += vertex.free;
			for (std::size_t influence = 0; influence < vertex.weights.size(); ++influence)
				worn[joints[vertex.joints[influence]].nodeIndex] +=
				    vertex.free * vertex.weights[influence];
		}
		const Animation::RigCapsule *pNearest = nullptr;
		float furthest = kPastRods;
		glm::vec3 place{0.0f};
		for (std::size_t mesh = 0; mesh < m_rig.meshes.size(); ++mesh)
		{
			const std::size_t index = m_rig.meshes[mesh].meshIndex;
			if (m_rig.meshes[mesh].joints.empty() || m_file.GarmentMarkOf(index))
				continue;
			const std::vector<glm::vec3> positions = Positions(m_file, index);
			const std::vector<std::size_t> followed = Followed(m_file, index);
			for (std::size_t vertex = 0; vertex < positions.size(); ++vertex)
			{
				const glm::vec3 &position = positions[vertex];
				if (worn[m_rig.meshes[mesh].joints[followed[vertex]].nodeIndex] <= kFollowed * free)
					continue;
				if (const auto [pRod, outside] = NearestRod(m_garment.body, position);
				    outside > furthest && IsBeneath(position))
				{
					pNearest = pRod;
					furthest = outside;
					place = position;
				}
			}
		}
		if (pNearest != nullptr)
			Warn(
			    "is over a body that stands {:.0f} cm out past its rods at {}, where the cloth will "
			    "sink "
			    "into it: widen the rod on '{}', or add one",
			    furthest * 100.0f, At(place), Bone(*pNearest));
	}

	// Whether the free cloth is over a place of the body, near by and with its back to it.
	bool IsBeneath(const glm::vec3 &position) const
	{
		const Geometry::GarmentHold hold = m_surface.At(position);
		if (!hold.free || hold.away > kBeneath)
			return false;
		const Geometry::Garment &shape = m_garment.shape;
		glm::vec3 on{0.0f};
		glm::vec3 normal{0.0f};
		for (std::size_t corner = 0; corner < hold.joints.size(); ++corner)
		{
			const Geometry::GarmentVertex &vertex =
			    shape.vertices[hold.joints[corner] - shape.skinJoints];
			on += hold.shares[corner] * vertex.position;
			normal += hold.shares[corner] * vertex.normal;
		}
		return glm::dot(position - on, normal) < 0.0f;
	}

	const Geometry::GltfFile &m_file;
	const Animation::Rig &m_rig;
	const Animation::RigGarment &m_garment;
	std::vector<std::string> &m_warnings;
	Geometry::GarmentSurface m_surface;
	std::string m_name;
};
} // namespace


std::vector<std::string> CheckGarments(const Geometry::GltfFile &file)
{
	std::vector<std::string> warnings;
	bool any = false;
	for (std::size_t mesh = 0; mesh < file.Asset().meshes.size(); ++mesh)
		any = any || file.GarmentOf(mesh) != nullptr;
	if (!any)
		return warnings;
	const Animation::Rig rig = Animation::ReadGltfRig(file);
	for (const Animation::RigGarment &garment : rig.garments)
		Check{file, rig, garment, warnings}.Run();
	return warnings;
}
} // namespace Jettison::Cook
