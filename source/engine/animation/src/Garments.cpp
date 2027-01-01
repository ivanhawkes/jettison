#include <jettison/animation/Garments.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <tuple>
#include <utility>

#include <jettison/animation/PlacedRod.h>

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

// What no wearer does, who is then taken to have been put there: going faster than this, in metres a
// second, turning faster, in radians, or coming to another speed by so much from one frame to the next.
constexpr double kFastest = 15.0;
constexpr double kFastestTurn = 20.0;
constexpr double kJumpSpeed = 5.0;

// How much faster or slower one put somewhere else goes there, in metres a second, for the garments to
// be put on anew. Of less they swing as little as when one stops walking.
constexpr double kSetDownSpeed = 1.0;

// The longest a frame is taken for, in seconds: what is over it is not stepped through.
constexpr float kLongest = 0.1f;

// How long the body takes from the shape the garment was cut on to its pose as it is first put on: as
// many steps as a frame may take, in which no leg passes the cloth.
constexpr float kDressSeconds = static_cast<float>(kMostSteps) * kStepSeconds;

// How fast cloth of a kilogram a square metre that faces the air takes on its speed, a second, at an
// air of 1.
constexpr float kAirHold = 12.0f;

// How much of the wearer's own speed the air about them goes at, as it does within a coat and behind
// it.
constexpr float kCarriedAir = 0.8f;

// Past the speed someone runs at, in metres a second, at which the cloths' air is set, what a square
// metre meets of the air holds it too, by the weight of a cubic metre in kilograms: so a wind's push
// goes by the square of its speed, and a light cloth streams in one that a heavy one hangs in.
constexpr float kRuns = 4.0f;
constexpr float kAirWeight = 1.2f;

// How far off the body the cloth is kept beyond its own thickness, in metres: a finished mesh lies
// within the coarse one it follows by as much, where that bends.
constexpr float kClear = 0.004f;

// How far past what it moves in a frame a vertex is looked for near the body, in metres.
constexpr float kNearMargin = 0.02f;

// A fold is stiffer the narrower it is, by the square of how far across it is: what a cloth's bend is
// given at.
constexpr float kFoldAcross = 0.08f;

// How fast two vertices kFoldAcross apart come to move alike, a second, in a cloth whose damping is 1.
constexpr float kSettling = 30.0f;

// How many times the place of a triangle that is furthest into a rod is looked for, how often each
// look halves the way it goes, and what a look must be able to gain, in metres.
constexpr int kLooks = 3;
constexpr int kHalvings = 5;
constexpr float kLookEnough = 0.0005f;

// The least that is taken to move of a triangle that is pushed, so that one held but for a corner far
// from the push does not throw that corner.
constexpr float kLeastShare = 0.25f;

// Cloth over an arm that goes over it: how near the arm it is looked for, in metres, how much it must
// face as it is from the arm, and how far a step draws it in.
constexpr float kOverReach = 0.05f;
constexpr float kFacesAway = 0.5f;
constexpr float kDrawn = 0.005f;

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


bool Within(const glm::vec3 &away, float reach)
{
	return glm::dot(away, away) < reach * reach;
}


Rod Between(const Rod &from, const Rod &to, float share)
{
	Rod rod = to;
	rod.from = glm::mix(from.from, to.from, share);
	rod.to = glm::mix(from.to, to.to, share);
	rod.across = glm::mix(from.across, to.across, share);
	rod.deep = glm::mix(from.deep, to.deep, share);
	return rod;
}


Rod Posed(const Rod &rod, const glm::mat4 &matrix)
{
	Rod posed = rod;
	posed.from = Point(matrix, rod.from);
	posed.to = Point(matrix, rod.to);
	posed.across = glm::mat3{matrix} * rod.across;
	posed.deep = glm::mat3{matrix} * rod.deep;
	return posed;
}


// A garment's step from one frame to the next.
class Step
{
  public:
	Step(const Geometry::Garment &garment, const Cloth &cloth, GarmentState &state)
	    : m_garment{garment}, m_cloth{cloth}, m_state{state}, m_free{garment.freeVertices},
	      m_keep{cloth.thickness + kClear}
	{
	}

	// down is gravity, and air how fast the scene's goes at each vertex, none where it is still, in the
	// model's space.
	void Run(
	    std::span<const glm::vec3> skinned, std::span<const Rod> body, const glm::vec3 &down,
	    std::span<const glm::vec3> air, float seconds)
	{
		const int steps =
		    std::clamp(static_cast<int>(std::ceil(seconds / kStepSeconds - 0.5f)), 1, kMostSteps);
		const float step = seconds / static_cast<float>(steps);
		m_rods.resize(body.size());
		m_rodsWere.resize(body.size());
		Place(body, 0.0f, m_rods);
		FindGives(step);
		m_all.assign(skinned.begin(), skinned.end());
		std::ranges::copy(m_state.positions, m_all.begin());
		FindNear(body, skinned, seconds);
		m_before.resize(m_free);
		m_held.resize(m_all.size() - m_free);
		for (std::size_t vertex = m_free; vertex < m_all.size(); ++vertex)
			m_held[vertex - m_free] = (skinned[vertex] - m_state.skinned[vertex]) / seconds;
		glm::vec3 wearer{0.0f};
		for (const glm::vec3 &speed : m_held)
			wearer += speed / static_cast<float>(m_held.size());
		for (int index = 0; index < steps; ++index)
		{
			const float now = static_cast<float>(index + 1) / static_cast<float>(steps);
			for (std::size_t vertex = m_free; vertex < m_all.size(); ++vertex)
				m_all[vertex] = glm::mix(m_state.skinned[vertex], skinned[vertex], now);
			for (glm::vec3 &velocity : m_state.velocities)
				velocity += step * down;
			HoldAir(wearer, air, step);
			for (std::size_t vertex = 0; vertex < m_free; ++vertex)
			{
				const glm::vec3 &velocity = m_state.velocities[vertex];
				m_before[vertex] = m_all[vertex];
				m_all[vertex] += step * velocity;
			}
			HoldLinks();
			HoldFolds();
			HoldTethers();
			HoldReach(skinned, now);
			std::swap(m_rods, m_rodsWere);
			Place(body, now, m_rods);
			KeepOut();
			for (std::size_t vertex = 0; vertex < m_free; ++vertex)
				m_state.velocities[vertex] = (m_all[vertex] - m_before[vertex]) / step;
			Settle(step);
		}
		std::copy_n(m_all.begin(), m_free, m_state.positions.begin());
	}

  private:
	// The rods each free vertex and each triangle may meet in the frame: those it is near to half way
	// through it, by how far the two then go apart or together.
	void FindNear(std::span<const Rod> body, std::span<const glm::vec3> skinned, float seconds)
	{
		m_nearVertices.clear();
		m_nearTriangles.clear();
		m_goes.resize(m_all.size());
		m_places.resize(m_all.size());
		for (std::uint32_t vertex = 0; vertex < m_all.size(); ++vertex)
		{
			const bool free = vertex < m_free;
			m_goes[vertex] =
			    free ? m_state.velocities[vertex] * seconds : skinned[vertex] - m_state.skinned[vertex];
			m_places[vertex] = glm::vec4{m_all[vertex] + 0.5f * m_goes[vertex], 0.0f};
		}
		for (const auto &[a, b, c] : m_garment.triangles)
		{
			const glm::vec4 middle = (m_places[a] + m_places[b] + m_places[c]) / 3.0f;
			float size = 0.0f;
			for (const std::uint32_t corner : {a, b, c})
				size = std::max(size, glm::distance(middle, m_places[corner]));
			m_places.emplace_back(glm::vec3{middle}, size);
			m_goes.push_back((m_goes[a] + m_goes[b] + m_goes[c]) / 3.0f);
		}
		if (std::ranges::any_of(body, &Rod::over))
			FindNormals();
		for (std::uint32_t index = 0; index < body.size(); ++index)
		{
			const Rod &from = m_state.body[index];
			const Rod &to = body[index];
			const PlacedRod rod{Between(from, to, 0.5f)};
			const std::array<glm::vec3, 2> goes{to.from - from.from, to.to - from.to};
			const glm::vec3 centre = 0.25f * (from.from + from.to + to.from + to.to);
			const float size = 0.5f * glm::distance(to.from, to.to) +
			                   std::max(Around(to, 0), Around(to, 1)) + m_keep + kNearMargin;
			const auto near = [&](std::size_t place, float further)
			{
				const glm::vec3 at{m_places[place]};
				const glm::vec3 apart = m_goes[place] - goes[0];
				const glm::vec3 apartThere = m_goes[place] - goes[1];
				const float reach =
				    further + m_places[place].w +
				    0.5f *
				        std::sqrt(std::max(glm::dot(apart, apart), glm::dot(apartThere, apartThere)));
				return Within(at - centre, size + reach) &&
				       rod.Outside(at).first < m_keep + kNearMargin + reach;
			};
			for (std::uint32_t vertex = 0; vertex < m_free; ++vertex)
				if (near(vertex, to.over ? kOverReach : 0.0f))
					m_nearVertices.emplace_back(vertex, index);
			for (std::uint32_t triangle = 0; triangle < m_garment.triangles.size(); ++triangle)
				if (near(m_all.size() + triangle, 0.0f))
					m_nearTriangles.emplace_back(triangle, index);
		}
	}

	// How far from its line the rod goes at one end.
	static float Around(const Rod &rod, std::size_t end)
	{
		return rod.radius[end] + glm::length(rod.section[end]);
	}

	// Which way each free vertex faces where the skin has it, one long: out from the body, however the
	// cloth itself is folded.
	void FindNormals()
	{
		m_normals.assign(m_free, glm::vec3{0.0f});
		const std::vector<glm::vec3> &at = m_state.skinned;
		for (const auto &[a, b, c] : m_garment.triangles)
		{
			const glm::vec3 cross = glm::cross(at[b] - at[a], at[c] - at[a]);
			for (const std::uint32_t corner : {a, b, c})
				if (corner < m_free)
					m_normals[corner] += cross;
		}
		for (glm::vec3 &normal : m_normals)
			normal /= std::max(glm::length(normal), kSamePlace);
	}

	// The body's rods part of the way through the frame.
	void Place(std::span<const Rod> body, float now, std::vector<PlacedRod> &placed) const
	{
		for (std::size_t index = 0; index < body.size(); ++index)
			placed[index] = PlacedRod{Between(m_state.body[index], body[index], now)};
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
			// Held by HoldFolds.
			if (link.kind == Geometry::GarmentLinkKind::Bend)
				continue;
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

	// A fold is held by how far its edge is out of line, which the lengths across it hardly tell while
	// it is shallow (Bergou et al., "A quadratic bending model for inextensible surfaces", 2006).
	void HoldFolds()
	{
		for (const Geometry::GarmentFold &fold : m_garment.folds)
		{
			glm::vec3 out{0.0f};
			float moving = m_bend * fold.across * fold.across;
			for (std::size_t each = 0; each < fold.vertices.size(); ++each)
			{
				out += fold.shares[each] * m_all[fold.vertices[each]];
				if (fold.vertices[each] < m_free)
					moving += fold.shares[each] * fold.shares[each];
			}
			if (fold.rise != 0.0f)
			{
				const glm::vec3 normal = glm::cross(
				    m_all[fold.vertices[1]] - m_all[fold.vertices[0]],
				    m_all[fold.vertices[3]] - m_all[fold.vertices[2]]);
				if (const float length = glm::length(normal); length > 0.0f)
					out -= (fold.rise / length) * normal;
			}
			for (std::size_t each = 0; each < fold.vertices.size(); ++each)
				if (fold.vertices[each] < m_free)
					m_all[fold.vertices[each]] -= (fold.shares[each] / moving) * out;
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

	void KeepOut()
	{
		DrawIn();
		for (const auto &[vertex, index] : m_nearVertices)
		{
			const auto [outside, normal] = m_rods[index].Outside(m_all[vertex]);
			const float depth = m_keep - outside;
			if (depth <= 0.0f)
				continue;
			m_all[vertex] += depth * normal;

			// Rubbed along by what it lies on, as that moves, and no further than it slid.
			const glm::vec3 carried =
			    m_all[vertex] - m_rods[index].On(m_rodsWere[index], m_all[vertex]);
			glm::vec3 slid = (m_all[vertex] - m_before[vertex]) - carried;
			slid -= glm::dot(slid, normal) * normal;
			if (const float far = glm::length(slid); far > 0.0f)
				m_all[vertex] -= slid * std::min(m_cloth.friction * depth / far, 1.0f);
		}

		// And the flat of the cloth between its vertices, which a knee or a corner of a body goes
		// through.
		for (const auto &[triangle, index] : m_nearTriangles)
			KeepOut(m_garment.triangles[triangle], m_rods[index]);
	}

	// An arm the cloth lies over, which should be outside it, as a coat is cut around the hands and is
	// swung over one by a sharp turn: what is over it is drawn in through it.
	void DrawIn()
	{
		for (const auto &[vertex, index] : m_nearVertices)
		{
			// They come first.
			if (!m_rods[index].IsOver())
				break;
			const auto [outside, normal] = m_rods[index].Outside(m_all[vertex]);
			if (outside < kOverReach && glm::dot(normal, m_normals[vertex]) > kFacesAway)
				m_all[vertex] -= kDrawn * m_normals[vertex];
		}
	}

	// Pushes a triangle out by its place that is furthest into the rod. That is found by going down to
	// it, as how far a place is outside a rod has one low and no other: from the middle straight for
	// the corner that is most against the way out, as far as that helps, and again from there (Frank
	// and Wolfe, 1956).
	void KeepOut(const std::array<std::uint32_t, 3> &corners, const PlacedRod &rod)
	{
		const std::array<glm::vec3, 3> at{m_all[corners[0]], m_all[corners[1]], m_all[corners[2]]};
		const glm::vec3 middle = (at[0] + at[1] + at[2]) / 3.0f;
		glm::vec3 shares{1.0f / 3.0f};
		glm::vec3 place = middle;
		auto [outside, normal] = rod.Outside(place);
		if (const float past = outside - m_keep; past > 0.0f)
			if (std::ranges::all_of(
			        at, [&](const glm::vec3 &corner) { return Within(corner - middle, past); }))
				return;
		for (int look = 0; look < kLooks; ++look)
		{
			glm::length_t against = 0;
			for (glm::length_t corner = 1; corner < 3; ++corner)
				if (glm::dot(normal, at[static_cast<std::size_t>(corner)]) <
				    glm::dot(normal, at[static_cast<std::size_t>(against)]))
					against = corner;
			const glm::vec3 way = at[static_cast<std::size_t>(against)] - place;

			// Nowhere on it is further in than this by more than the way there against the way out.
			const float gain = -glm::dot(normal, way);
			if (outside - gain >= m_keep)
				return;
			if (gain < kLookEnough)
				break;
			float near = 0.0f;
			float far = 1.0f;
			for (int half = 0; half < kHalvings; ++half)
			{
				const float middleOfWay = 0.5f * (near + far);
				(glm::dot(rod.Outside(place + middleOfWay * way).second, way) < 0.0f ? near : far) =
				    middleOfWay;
			}
			const float gone = far == 1.0f ? 1.0f : 0.5f * (near + far);
			glm::vec3 corner{0.0f};
			corner[against] = 1.0f;
			shares += gone * (corner - shares);
			place += gone * way;
			std::tie(outside, normal) = rod.Outside(place);
		}
		const float depth = m_keep - outside;
		if (depth <= 0.0f ||
		    (rod.IsOver() && glm::dot(normal, glm::cross(at[1] - at[0], at[2] - at[0])) > 0.0f))
			return;
		float moving = 0.0f;
		for (glm::length_t corner = 0; corner < 3; ++corner)
			if (corners[static_cast<std::size_t>(corner)] < m_free)
				moving += shares[corner] * shares[corner];
		moving = std::max(moving, kLeastShare);
		for (glm::length_t corner = 0; corner < 3; ++corner)
			if (const std::uint32_t vertex = corners[static_cast<std::size_t>(corner)]; vertex < m_free)
				m_all[vertex] += (depth * shares[corner] / moving) * normal;
	}

	// The air's hold: each triangle goes on more nearly at the air's speed the way it faces, and slips
	// through it edge on. What the wearer carries of the air is not the scene's to blow, so that to
	// stand in a wind is to run as fast through still air.
	void HoldAir(const glm::vec3 &wearer, std::span<const glm::vec3> air, float step)
	{
		if (!(m_cloth.air > 0.0f))
			return;

		// A corner has a third of the triangle's hold, and the weight FindGives has a vertex be.
		const float each = step * static_cast<float>(m_free) / (6.0f * m_cloth.weight * m_garment.area);
		const auto speed = [&](std::uint32_t vertex) -> const glm::vec3 &
		{ return vertex < m_free ? m_state.velocities[vertex] : m_held[vertex - m_free]; };
		for (const auto &[a, b, c] : m_garment.triangles)
		{
			const glm::vec3 cross = glm::cross(m_all[b] - m_all[a], m_all[c] - m_all[a]);
			const float twice = glm::length(cross);
			if (twice < kSamePlace * kSamePlace)
				continue;
			const glm::vec3 normal = cross / twice;

			// Solved for, not stepped, so that no hold is too much.
			const glm::vec3 blows = air.empty() ? glm::vec3{0.0f} : (air[a] + air[b] + air[c]) / 3.0f;
			const float faster = std::max(glm::distance(blows, wearer) - kRuns, 0.0f);
			const float held = each * twice * (m_cloth.air * kAirHold + kAirWeight * faster);
			const glm::vec3 about = glm::mix(blows, wearer, kCarriedAir);
			const float past = glm::dot((speed(a) + speed(b) + speed(c)) / 3.0f - about, normal);
			const glm::vec3 slowed = (held / (1.0f + held) * past) * normal;
			for (const std::uint32_t corner : {a, b, c})
				if (corner < m_free)
					m_state.velocities[corner] -= slowed;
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

	// How far outside a rod the cloth is kept.
	float m_keep;
	float m_stretch{};
	float m_shear{};
	float m_bend{};

	// Every vertex's place in the step, the free ones' first, and the free ones' as it began.
	std::vector<glm::vec3> m_all;
	std::vector<glm::vec3> m_before;

	// How fast each held one goes.
	std::vector<glm::vec3> m_held;
	std::vector<std::pair<std::uint32_t, std::uint32_t>> m_nearVertices;
	std::vector<std::pair<std::uint32_t, std::uint32_t>> m_nearTriangles;

	// Where each vertex and then each triangle's middle is half way through the frame, with how large
	// that is about it, and the way each goes in the frame.
	std::vector<glm::vec4> m_places;
	std::vector<glm::vec3> m_goes;
	std::vector<glm::vec3> m_normals;

	// The body at the step's end, and at its beginning.
	std::vector<PlacedRod> m_rods;
	std::vector<PlacedRod> m_rodsWere;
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


// A garment's matrices written after its skin's joints, and as its finished meshes'.
void Put(const RigGarment &garment, std::span<const glm::mat4> matrices, SkeletonComponent &skeleton)
{
	std::vector<glm::mat4> &joints = skeleton.meshes[garment.mesh].jointMatrices;
	joints.insert(joints.end(), matrices.begin(), matrices.end());
	for (const std::size_t follower : garment.followers)
		skeleton.meshes[follower].jointMatrices = joints;
}


// The garment put on: from where it was cut, all of it outside the body, the body moved to its pose.
// Started where the skin has it instead, a leg that is in it then is in it for good.
GarmentState Dress(
    const RigGarment &garment, const Cloth &cloth, std::span<const glm::vec3> skinned,
    std::span<const Rod> body, const glm::vec3 &down)
{
	const Geometry::Garment &shape = garment.shape;
	GarmentState state;
	for (const Geometry::GarmentVertex &vertex : shape.vertices)
		state.skinned.push_back(vertex.position);
	state.positions.assign(
	    state.skinned.begin(), state.skinned.begin() + static_cast<std::ptrdiff_t>(shape.freeVertices));
	state.velocities.assign(shape.freeVertices, glm::vec3{0.0f});
	for (const RigRod &rod : garment.body)
		state.body.push_back(rod.rod);
	Step{shape, cloth, state}.Run(skinned, body, down, {}, kDressSeconds);
	std::ranges::fill(state.velocities, glm::vec3{0.0f});
	state.skinned.assign(skinned.begin(), skinned.end());
	state.body.assign(body.begin(), body.end());
	return state;
}


// How a point of the model's space on the frame before is seen from this one's, as the wearer moved.
// One put somewhere else, or turned about, in a frame, or whose frame is longer than is stepped
// through, goes on as fast as before and takes the garments along as they hang: for that frame alone,
// or one who starts so fast would never feel it. Who started goes on so; who by the next frame goes
// neither so nor as before was set down there, and has the garments put on anew, or a coat that
// streamed behind a runner would swing on past one who stands.
glm::mat4 Carried(GarmentsComponent &worn, const glm::dmat4 &now, float seconds, float step)
{
	const glm::dmat4 before = std::exchange(worn.world, now);
	if (!(seconds > 0.0f))
		return glm::mat4{1.0f};
	const glm::dmat4 back = glm::inverse(now) * before;
	const glm::dvec3 speed = glm::dvec3{back[3]} / -double{seconds};
	const double scale = glm::length(glm::dvec3{now[1]});
	const glm::dquat turn = glm::normalize(glm::quat_cast(glm::dmat3{back}));
	const double turned = 2.0 * std::acos(std::min(std::abs(turn.w), 1.0));
	const auto changed = [&](const glm::dvec3 &from) { return scale * glm::distance(speed, from); };
	const bool jumped = scale * glm::length(speed) > kFastest || turned > kFastestTurn * seconds ||
	                    (!worn.jumped && changed(worn.speed) > kJumpSpeed);
	const std::optional<glm::dvec3> last =
	    std::exchange(worn.jumped, jumped ? std::optional{speed} : std::nullopt);
	if (!jumped)
	{
		if (last && changed(*last) > kJumpSpeed && changed(worn.speed) > kSetDownSpeed)
			worn.garments.assign(worn.garments.size(), {});
		worn.speed = speed;
	}
	if (before == now && !jumped)
		return glm::mat4{1.0f};
	return jumped || step < seconds
	           ? glm::mat4{glm::translate(glm::dmat4{1.0}, -double{step} * worn.speed)}
	           : glm::mat4{back};
}


// Garments that wait to be stepped go along with a wearer put somewhere else: spread over the wait, the
// way there would pass for a speed they went at.
void TakeAlong(GarmentsComponent &worn, const glm::dmat4 &now, float seconds)
{
	const glm::dmat4 last = std::exchange(worn.stood, now);
	if (worn.waited > 0.0f && glm::distance(now[3], last[3]) > kFastest * seconds)
		worn.world = now * glm::inverse(last) * worn.world;
}
} // namespace


void StepGarments(
    const Rig &rig, std::span<const Cloth *const> cloths, const glm::dmat4 &world, float seconds,
    SkeletonComponent &skeleton, GarmentsComponent &worn, const SceneAir &air)
{
	if (worn.source != rig.source || worn.garments.size() != rig.garments.size())
	{
		worn.garments.assign(rig.garments.size(), {});
		worn.source = rig.source;
		worn.world = world;
		worn.speed = {};
	}
	TakeAlong(worn, world, seconds);
	const float step = std::min(seconds, kLongest);
	const glm::mat4 carried = Carried(worn, world, seconds + std::exchange(worn.waited, 0.0f), step);
	const glm::dmat3 toModel = glm::inverse(glm::dmat3{world});
	std::vector<glm::mat4> matrices;
	std::vector<glm::vec3> blowing;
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
		std::vector<Rod> body;
		body.reserve(garment.body.size());
		for (const RigRod &rod : garment.body)
			body.push_back(Posed(rod.rod, joints[rod.joint]));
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
				for (Rod &rod : state.body)
					rod = Posed(rod, carried);
			}
			if (step > 0.0f)
			{
				blowing.clear();
				if (air)
					for (std::size_t vertex = 0; vertex < skinned.size(); ++vertex)
					{
						const glm::vec3 &place =
						    vertex < shape.freeVertices ? state.positions[vertex] : skinned[vertex];
						blowing.emplace_back(
						    toModel * glm::dvec3{air(glm::dvec3{world * glm::dvec4{place, 1.0}})});
					}
				Step{shape, *pCloth, state}.Run(skinned, body, down, blowing, step);
				state.skinned = skinned;
				state.body = std::move(body);
			}
			if (worn.share >= 1.0f)
				PoseFree(shape, state.positions, skinned, matrices);
			else if (worn.share > 0.0f)
			{
				std::vector<glm::vec3> between(state.positions.size());
				for (std::size_t vertex = 0; vertex < between.size(); ++vertex)
					between[vertex] = glm::mix(skinned[vertex], state.positions[vertex], worn.share);
				PoseFree(shape, between, skinned, matrices);
			}
		}
		Put(garment, matrices, skeleton);
	}
}


void SkinGarments(
    const Rig &rig, const glm::dmat4 &world, float seconds, SkeletonComponent &skeleton,
    GarmentsComponent &worn)
{
	TakeAlong(worn, world, seconds);
	worn.waited += seconds;
	std::vector<glm::mat4> matrices;
	for (const RigGarment &garment : rig.garments)
	{
		std::vector<glm::mat4> &joints = skeleton.meshes[garment.mesh].jointMatrices;
		joints.resize(garment.shape.skinJoints);
		Skin(garment.shape, joints, matrices);
		Put(garment, matrices, skeleton);
	}
}
} // namespace Jettison::Animation
