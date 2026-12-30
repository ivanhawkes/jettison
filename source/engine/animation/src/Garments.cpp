#include <jettison/animation/Garments.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace Jettison::Animation
{
namespace
{
constexpr float kGravity = 9.81f;

// A step's length: four to a frame at 60, at which no leg of a running coat is seen through it and an
// edge in a hundred is stretched by a sixth (J204's trial).
constexpr float kStepSeconds = 1.0f / 240.0f;

// The most steps a frame takes, a long one's being longer.
constexpr int kMostSteps = 16;

// The fastest a wearer goes and its clothes feel it, in metres a second: past a sprint, and short of
// being put somewhere else.
constexpr double kFastest = 15.0;

// How long the body takes from the shape the garment was cut on to its pose as it is first put on: as
// many steps as a frame may take, in which no leg passes the cloth.
constexpr float kDressSeconds = static_cast<float>(kMostSteps) * kStepSeconds;

// How fast cloth of a kilogram a square metre takes on the air's speed, a second, at an air of 1.
constexpr float kAirHold = 0.5f;

// How far past what it moves in a frame a vertex is looked for near the body, in metres.
constexpr float kNearMargin = 0.05f;

// A fold is stiffer the narrower it is, by the square of how far across it is: what a cloth's bend is
// given at.
constexpr float kFoldAcross = 0.08f;

// How fast two vertices kFoldAcross apart come to move alike, a second, in a cloth whose damping is 1.
constexpr float kSettling = 30.0f;

// Shorter than this, in metres, two places are one and give no way between them.
constexpr float kSamePlace = 1e-6f;


glm::vec3 Point(const glm::mat4 &matrix, const glm::vec3 &point)
{
	return glm::vec3{matrix * glm::vec4{point, 1.0f}};
}


// Each of the garment's vertices' matrix as the skin poses it.
void Skin(
    const Geometry::Garment &garment, std::span<const glm::mat4> joints,
    std::vector<glm::mat4> &matrices)
{
	matrices.resize(garment.vertices.size());
	for (std::size_t index = 0; index < garment.vertices.size(); ++index)
	{
		const Geometry::GarmentVertex &vertex = garment.vertices[index];
		glm::mat4 matrix{0.0f};
		for (std::size_t influence = 0; influence < Geometry::kGarmentInfluences; ++influence)
			if (vertex.weights[influence] > 0.0f)
				matrix += vertex.weights[influence] * joints[vertex.joints[influence]];
		matrices[index] = matrix;
	}
}


// A garment's step from one frame to the next.
class Step
{
  public:
	Step(const Geometry::Garment &garment, const Cloth &cloth, GarmentState &state)
	    : m_garment{garment}, m_cloth{cloth}, m_state{state}, m_free{garment.freeVertices}
	{
	}

	// down is gravity, and air the air's speed, in the model's space.
	void Run(
	    std::span<const glm::vec3> skinned, std::span<const Capsule> body, const glm::vec3 &down,
	    const glm::vec3 &air, float seconds)
	{
		const int steps =
		    std::clamp(static_cast<int>(std::ceil(seconds / kStepSeconds - 0.5f)), 1, kMostSteps);
		const float step = seconds / static_cast<float>(steps);
		FindNear(body, seconds);
		FindGives(step);
		m_all.assign(skinned.begin(), skinned.end());
		std::ranges::copy(m_state.positions, m_all.begin());
		m_before.resize(m_free);
		m_held.resize(m_all.size() - m_free);
		const float hold = m_cloth.air * kAirHold / m_cloth.weight;
		for (int index = 0; index < steps; ++index)
		{
			const float was = static_cast<float>(index) / static_cast<float>(steps);
			const float now = static_cast<float>(index + 1) / static_cast<float>(steps);
			for (std::size_t vertex = m_free; vertex < m_all.size(); ++vertex)
				m_all[vertex] = glm::mix(m_state.skinned[vertex], skinned[vertex], now);
			for (std::size_t vertex = 0; vertex < m_free; ++vertex)
			{
				glm::vec3 &velocity = m_state.velocities[vertex];

				// The air's hold solved for, not stepped, so a cloth that is nearly all air stays still
				// in it.
				velocity = (velocity + step * (down + hold * air)) / (1.0f + step * hold);
				m_before[vertex] = m_all[vertex];
				m_all[vertex] += step * velocity;
			}
			HoldLinks();
			HoldTethers();
			HoldReach(skinned, now);
			KeepOut(body, was, now);
			for (std::size_t vertex = 0; vertex < m_free; ++vertex)
				m_state.velocities[vertex] = (m_all[vertex] - m_before[vertex]) / step;
			for (std::size_t vertex = m_free; vertex < m_all.size(); ++vertex)
				m_held[vertex - m_free] = (skinned[vertex] - m_state.skinned[vertex]) / seconds;
			Settle(step);
		}
		std::copy_n(m_all.begin(), m_free, m_state.positions.begin());
	}

  private:
	// The capsules each free vertex may meet in the frame.
	void FindNear(std::span<const Capsule> body, float seconds)
	{
		m_near.clear();
		for (std::uint32_t capsule = 0; capsule < body.size(); ++capsule)
		{
			const Capsule &to = body[capsule];
			const Capsule &from = m_state.body[capsule];
			const float moved =
			    std::max(glm::distance(from.from, to.from), glm::distance(from.to, to.to));
			const glm::vec3 centre = 0.5f * (to.from + to.to);
			const float size = Keep(to) + kNearMargin + moved + 0.5f * glm::distance(to.from, to.to);
			for (std::uint32_t vertex = 0; vertex < m_free; ++vertex)
			{
				const float reach = size + glm::length(m_state.velocities[vertex]) * seconds;
				const glm::vec3 away = m_state.positions[vertex] - centre;
				if (glm::dot(away, away) < reach * reach)
					m_near.emplace_back(vertex, capsule);
			}
		}
	}

	// How far from the capsule's bone a vertex is kept. The cloth is flat between two of them, and dips
	// towards what is round by the square of the way over eight times the radius: that way is a
	// square's diagonal, whose own square is four of its triangles' areas.
	float Keep(const Capsule &capsule) const
	{
		const float dip =
		    m_garment.area / (2.0f * static_cast<float>(m_garment.triangles.size()) * capsule.radius);
		return capsule.radius + m_cloth.thickness + dip;
	}

	// Each link's give over a step as a share of what moves, by the weight of the cloth about a vertex,
	// taken as the same for every one.
	void FindGives(float step)
	{
		const float weight = m_cloth.weight * m_garment.area / static_cast<float>(m_free);
		const float share = weight / (step * step);
		m_stretch = m_cloth.stretch * share;
		m_shear = m_cloth.shear * share;
		m_bend = m_cloth.bend * share / (kFoldAcross * kFoldAcross);
	}

	void HoldLinks()
	{
		for (const Geometry::GarmentLink &link : m_garment.links)
		{
			const bool freeA = link.a < m_free;
			const bool freeB = link.b < m_free;
			const glm::vec3 along = m_all[link.b] - m_all[link.a];
			const float length = std::sqrt(glm::dot(along, along));
			if (length < kSamePlace)
				continue;
			const float give = link.kind == Geometry::GarmentLinkKind::Edge ? m_stretch
			                   : link.kind == Geometry::GarmentLinkKind::Shear
			                       ? m_shear
			                       : m_bend * link.length * link.length;
			const auto moving = static_cast<float>(static_cast<int>(freeA) + static_cast<int>(freeB));
			const glm::vec3 pull = along * ((length - link.length) / (length * (moving + give)));
			if (freeA)
				m_all[link.a] += pull;
			if (freeB)
				m_all[link.b] -= pull;
		}
	}

	// One pass does not carry a pull from the waist to the hem, and this does.
	void HoldTethers()
	{
		for (const Geometry::GarmentTether &tether : m_garment.tethers)
		{
			const glm::vec3 along = m_all[tether.free] - m_all[tether.held];
			const float squared = glm::dot(along, along);
			if (squared > tether.length * tether.length)
				m_all[tether.free] = m_all[tether.held] + along * (tether.length / std::sqrt(squared));
		}
	}

	void HoldReach(std::span<const glm::vec3> skinned, float now)
	{
		for (std::size_t vertex = 0; vertex < m_free; ++vertex)
		{
			const glm::vec3 place = glm::mix(m_state.skinned[vertex], skinned[vertex], now);
			const float most = m_garment.vertices[vertex].free * m_garment.mark.reach;
			const glm::vec3 away = m_all[vertex] - place;
			const float squared = glm::dot(away, away);
			if (squared > most * most)
				m_all[vertex] = place + away * (most / std::sqrt(squared));
		}
	}

	void KeepOut(std::span<const Capsule> body, float was, float now)
	{
		for (const auto &[vertex, index] : m_near)
		{
			const Capsule &first = m_state.body[index];
			const Capsule &last = body[index];
			const glm::vec3 from = glm::mix(first.from, last.from, now);
			const glm::vec3 bone = glm::mix(first.to, last.to, now) - from;
			const float share = glm::clamp(
			    glm::dot(m_all[vertex] - from, bone) / std::max(glm::dot(bone, bone), kSamePlace), 0.0f,
			    1.0f);
			const glm::vec3 nearest = from + share * bone;
			const glm::vec3 out = m_all[vertex] - nearest;
			const float keep = Keep(last);
			const float squared = glm::dot(out, out);
			if (squared >= keep * keep || squared < kSamePlace * kSamePlace)
				continue;
			const float distance = std::sqrt(squared);
			const glm::vec3 normal = out / distance;
			const float depth = keep - distance;
			m_all[vertex] += depth * normal;

			// Rubbed along by what it lies on, as that moves, and no further than it slid.
			const glm::vec3 nearestWas =
			    glm::mix(glm::mix(first.from, last.from, was), glm::mix(first.to, last.to, was), share);
			glm::vec3 slid = (m_all[vertex] - m_before[vertex]) - (nearest - nearestWas);
			slid -= glm::dot(slid, normal) * normal;
			if (const float far = glm::length(slid); far > 0.0f)
				m_all[vertex] -= slid * std::min(m_cloth.friction * depth / far, 1.0f);
		}
	}

	// What the cloth loses of a swing: each two vertices that are linked go on more nearly alike, by
	// what one does and the other does not, so that falling and being carried cost it nothing.
	void Settle(float step)
	{
		if (!(m_cloth.damping > 0.0f))
			return;
		const auto speed = [&](std::uint32_t vertex) -> const glm::vec3 &
		{ return vertex < m_free ? m_state.velocities[vertex] : m_held[vertex - m_free]; };
		for (const Geometry::GarmentLink &link : m_garment.links)
		{
			// Solved for, not stepped, so that no damping is too much.
			const float narrower = kFoldAcross / std::max(link.length, kSamePlace);
			const float settled = m_cloth.damping * kSettling * narrower * narrower * step;
			const float share = settled / (1.0f + settled);
			const bool freeA = link.a < m_free;
			const bool freeB = link.b < m_free;
			const glm::vec3 apart =
			    (speed(link.b) - speed(link.a)) *
			    (share / static_cast<float>(static_cast<int>(freeA) + static_cast<int>(freeB)));
			if (freeA)
				m_state.velocities[link.a] += apart;
			if (freeB)
				m_state.velocities[link.b] -= apart;
		}
	}

	const Geometry::Garment &m_garment;
	const Cloth &m_cloth;
	GarmentState &m_state;
	std::size_t m_free;
	float m_stretch{};
	float m_shear{};
	float m_bend{};

	// Every vertex's place in the step, the free ones' first, and the free ones' as it began.
	std::vector<glm::vec3> m_all;
	std::vector<glm::vec3> m_before;

	// How fast each held one goes.
	std::vector<glm::vec3> m_held;
	std::vector<std::pair<std::uint32_t, std::uint32_t>> m_near;
};


// The matrix of each free vertex: its place, and about it the cloth turned and stretched as its
// neighbours have it, from what they were at rest.
void PoseFree(
    const Geometry::Garment &garment, std::span<const glm::vec3> free,
    std::span<const glm::vec3> skinned, std::vector<glm::mat4> &matrices)
{
	const auto at = [&](std::uint32_t vertex) -> const glm::vec3 &
	{ return vertex < free.size() ? free[vertex] : skinned[vertex]; };
	std::vector<glm::vec3> normals(free.size(), glm::vec3{0.0f});
	for (const auto &[a, b, c] : garment.triangles)
	{
		const glm::vec3 cross = glm::cross(at(b) - at(a), at(c) - at(a));
		for (const std::uint32_t corner : {a, b, c})
			if (corner < free.size())
				normals[corner] += cross;
	}
	std::vector<glm::mat3> turned(free.size(), glm::mat3{0.0f});
	for (const Geometry::GarmentPull &pull : garment.pulls)
		turned[pull.vertex] += glm::outerProduct(at(pull.neighbour) - free[pull.vertex], pull.pull);
	for (std::size_t vertex = 0; vertex < free.size(); ++vertex)
	{
		const Geometry::GarmentVertex &rest = garment.vertices[vertex];
		glm::mat3 turn = turned[vertex];
		if (const float length = glm::length(normals[vertex]); length > 0.0f)
			turn += glm::outerProduct(normals[vertex] / length, rest.normalPull);
		matrices[vertex] = glm::mat4{turn};
		matrices[vertex][3] = glm::vec4{free[vertex] - turn * rest.position, 1.0f};
	}
}


// The garment put on: from where it was cut, all of it outside the body, the body moved to its pose.
// Started where the skin has it instead, a leg that is in it then is in it for good.
GarmentState Dress(
    const RigGarment &garment, const Cloth &cloth, std::span<const glm::vec3> skinned,
    std::span<const Capsule> body, const glm::vec3 &down)
{
	const Geometry::Garment &shape = garment.shape;
	GarmentState state;
	for (const Geometry::GarmentVertex &vertex : shape.vertices)
		state.skinned.push_back(vertex.position);
	state.positions.assign(
	    state.skinned.begin(), state.skinned.begin() + static_cast<std::ptrdiff_t>(shape.freeVertices));
	state.velocities.assign(shape.freeVertices, glm::vec3{0.0f});
	for (const RigCapsule &capsule : garment.body)
		state.body.push_back({capsule.from, capsule.to, capsule.radius});
	Step{shape, cloth, state}.Run(skinned, body, down, glm::vec3{0.0f}, kDressSeconds);
	std::ranges::fill(state.velocities, glm::vec3{0.0f});
	state.skinned.assign(skinned.begin(), skinned.end());
	state.body.assign(body.begin(), body.end());
	return state;
}


// How a point of the model's space on the frame before is seen from this one's: as the wearer moved, or
// as it is where that was no motion of its own.
glm::mat4 Carried(const glm::dmat4 &before, const glm::dmat4 &now, float seconds)
{
	const double moved = glm::distance(glm::dvec3{before[3]}, glm::dvec3{now[3]});
	if (before == now || moved > kFastest * double{seconds})
		return glm::mat4{1.0f};
	return glm::mat4{glm::inverse(now) * before};
}
} // namespace


void StepGarments(
    const Rig &rig, std::span<const Cloth *const> cloths, const glm::dmat4 &world, float seconds,
    SkeletonComponent &skeleton, GarmentsComponent &worn)
{
	if (worn.source != rig.source || worn.garments.size() != rig.garments.size())
	{
		worn.garments.assign(rig.garments.size(), {});
		worn.source = rig.source;
		worn.world = world;
	}
	const glm::mat4 carried = Carried(worn.world, world, seconds);
	const glm::dmat3 toModel = glm::inverse(glm::dmat3{world});
	worn.world = world;
	std::vector<glm::mat4> matrices;
	for (std::size_t index = 0; index < rig.garments.size(); ++index)
	{
		const RigGarment &garment = rig.garments[index];
		const Geometry::Garment &shape = garment.shape;
		std::vector<glm::mat4> &joints = skeleton.meshes[garment.mesh].jointMatrices;
		joints.resize(shape.skinJoints);
		Skin(shape, joints, matrices);
		std::vector<glm::vec3> skinned(shape.vertices.size());
		for (std::size_t vertex = 0; vertex < skinned.size(); ++vertex)
			skinned[vertex] = Point(matrices[vertex], shape.vertices[vertex].position);
		std::vector<Capsule> body;
		body.reserve(garment.body.size());
		for (const RigCapsule &capsule : garment.body)
			body.push_back(
			    {Point(joints[capsule.joint], capsule.from), Point(joints[capsule.joint], capsule.to),
			     capsule.radius});
		GarmentState &state = worn.garments[index];
		const Cloth *pCloth = cloths[index];
		if (pCloth == nullptr)
			state = {};
		else
		{
			const glm::vec3 down{toModel * glm::dvec3{0.0, -kGravity, 0.0}};
			if (state.positions.empty())
				state = Dress(garment, *pCloth, skinned, body, down);
			else if (carried != glm::mat4{1.0f})
			{
				for (std::vector<glm::vec3> *pPlaces : {&state.positions, &state.skinned})
					for (glm::vec3 &place : *pPlaces)
						place = Point(carried, place);
				for (glm::vec3 &velocity : state.velocities)
					velocity = glm::mat3{carried} * velocity;
				for (Capsule &capsule : state.body)
				{
					capsule.from = Point(carried, capsule.from);
					capsule.to = Point(carried, capsule.to);
				}
			}
			if (seconds > 0.0f)
			{
				Step{shape, *pCloth, state}.Run(skinned, body, down, glm::vec3{0.0f}, seconds);
				state.skinned = skinned;
				state.body = std::move(body);
			}
			PoseFree(shape, state.positions, skinned, matrices);
		}
		joints.insert(joints.end(), matrices.begin(), matrices.end());
		for (const std::size_t follower : garment.followers)
			skeleton.meshes[follower].jointMatrices = joints;
	}
}
} // namespace Jettison::Animation
