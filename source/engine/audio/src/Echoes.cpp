#include <jettison/audio/Echoes.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace Jettison::Audio
{
namespace
{
// How far a face is looked for, in metres, and how near one is no echo: under 50 ms there and back it
// is heard as one with its sound.
constexpr double kFarthestFace = 300.0;
constexpr double kNearestFace = 8.5;

// How steeply the two rounds of rays go up: the one meets what stands on a plain, and the other what is
// high.
constexpr std::array kRises{0.07, 0.25};

// A face is judged by the rays so many to each side of its middle as well, those that meet something
// within this share of its distance: some 55 degrees. One alone is a post.
constexpr std::size_t kSide = 2;
constexpr std::size_t kLeastRays = 2;
constexpr double kSameFace = 0.3;

// How much of the rays about it, by the square of how squarely each is met, a face must send back to be
// one, and to be one in full. Ground that rises one in five is no face.
constexpr double kLeastBack = 0.06;
constexpr double kFullBack = 0.12;

// What rock, earth and trunks send back of what meets them square, a best guess.
constexpr double kSentBack = 0.7;

// Two faces are two if they are so far apart, by the cosine of the angle between them: 50 degrees.
constexpr double kApart = 0.64;

// A face is the same as one held if it is within that angle and this share of its distance. One held is
// kept until another is this much louder: 3 dB.
constexpr double kSameDistance = 0.25;
constexpr double kKept = std::numbers::sqrt2;

// Farther than this from where its last step would have taken it, in metres, the listener was put where
// it is, by a cut or a door that leads elsewhere, and did not go there.
constexpr double kLeap = 1.0;

// How much an echo's strength moves a call at most, and how much of the way its face goes to what was
// last found.
constexpr float kStrengthStep = 0.04f;
constexpr double kFaceShare = 0.1;
} // namespace


std::span<const EchoFace, kEchoesHeard> Echoes::Look(const glm::dvec3 &listener, const EchoRay &ray)
{
	const glm::dvec3 step = listener - m_from;
	const bool put = m_step && glm::distance(step, *m_step) > kLeap;
	m_from = listener;
	m_step = put ? std::nullopt : std::optional{step};
	if (!ray || put)
	{
		m_met = {};
		m_aims = {};
	}
	if (put)
	{
		m_faces = {};
		m_next = 0;
	}
	if (ray)
		for (std::size_t cast = 0; cast < (put ? m_met.size() : kRaysALook); ++cast)
		{
			const double bearing =
			    2.0 * std::numbers::pi * static_cast<double>(m_next / kRounds) / kBearings;
			const glm::dvec3 way = glm::normalize(
			    glm::dvec3{std::sin(bearing), kRises[m_next % kRounds], std::cos(bearing)});
			Met &met = m_met[m_next];
			met = {};
			if (const std::optional<EchoHit> hit = ray(listener, way, kFarthestFace))
				met = {
				    listener + way * hit->metres, hit->metres,
				    std::max(-glm::dot(way, hit->normal), 0.0)};
			m_next = (m_next + 1) % m_met.size();
			if (m_next == 0)
				Choose(listener);
		}
	if (put)
		m_faces = m_aims;
	for (std::size_t slot = 0; slot < m_faces.size(); ++slot)
	{
		EchoFace &face = m_faces[slot];
		const EchoFace &aim = m_aims[slot];
		if (face.strength == 0.0f)
			face = {aim.point, aim.normal, 0.0f};
		if (aim.strength > 0.0f)
		{
			face.point = glm::mix(face.point, aim.point, kFaceShare);
			face.normal = glm::normalize(glm::mix(face.normal, aim.normal, kFaceShare));
		}
		face.strength =
		    std::clamp(aim.strength, face.strength - kStrengthStep, face.strength + kStrengthStep);
	}
	return m_faces;
}


// What the rays about a bearing say stands there.
std::optional<Echoes::Found> Echoes::FaceAt(const glm::dvec3 &listener, std::size_t bearing) const
{
	const auto metAt = [this](std::size_t at) -> const Met &
	{
		const Met &low = m_met[at % kBearings * kRounds];
		const Met &high = m_met[at % kBearings * kRounds + 1];
		return high.facing > low.facing ? high : low;
	};
	const double middle = metAt(bearing).metres;
	if (!(middle > kNearestFace))
		return std::nullopt;
	double back = 0.0;
	std::size_t rays = 0;
	glm::dvec3 point{0.0};
	for (std::size_t at = bearing + kBearings - kSide; at <= bearing + kBearings + kSide; ++at)
	{
		const Met &met = metAt(at);
		if (std::abs(met.metres - middle) > kSameFace * middle)
			continue;
		const double share = met.facing * met.facing;
		back += share;
		rays += share > 0.0 ? 1 : 0;
		point += share * met.point;
	}
	if (rays < kLeastRays)
		return std::nullopt;
	point /= back;

	// How squarely it is met, all in all: the same wall further along is no farther a face.
	const double square = std::sqrt(back / static_cast<double>(rays));
	back /= 2.0 * kSide + 1.0;
	const double whole = std::clamp((back - kLeastBack) / (kFullBack - kLeastBack), 0.0, 1.0);
	const double metres = glm::distance(listener, point);
	if (!(whole > 0.0) || !(metres * square > kNearestFace))
		return std::nullopt;
	const double strength = kSentBack * whole * std::sqrt(back);
	return Found{
	    {point, (listener - point) / metres, static_cast<float>(strength)}, strength / metres, bearing};
}


// The loudest, apart from one another, those held already a little favoured.
std::array<Echoes::Found, kEchoesHeard> Echoes::Loudest(const glm::dvec3 &listener) const
{
	std::array<Found, kEchoesHeard> loudest{};
	for (std::size_t place = 0; place < loudest.size(); ++place)
		for (std::size_t bearing = 0; bearing < kBearings; ++bearing)
		{
			std::optional<Found> found = FaceAt(listener, bearing);
			if (!found)
				continue;
			const glm::dvec3 &normal = found->face.normal;
			const auto near = [&normal](const EchoFace &face)
			{ return face.strength > 0.0f && glm::dot(face.normal, normal) > kApart; };
			if (std::ranges::any_of(
			        std::span{loudest}.first(place), near, [](const Found &one) { return one.face; }))
				continue;
			if (std::ranges::any_of(m_aims, near))
				found->loudness *= kKept;
			if (found->loudness > loudest[place].loudness)
				loudest[place] = *found;
		}
	return loudest;
}


// Each slot goes on with the face that is its own, and those with none take what is left.
void Echoes::Choose(const glm::dvec3 &listener)
{
	std::array<Found, kEchoesHeard> found = Loudest(listener);
	std::array<bool, kEchoesHeard> held{};
	for (std::size_t slot = 0; slot < m_aims.size(); ++slot)
	{
		const EchoFace &face = m_faces[slot];
		const double metres = glm::distance(listener, face.point);
		const auto same = std::ranges::find_if(
		    found,
		    [&](const Found &one)
		    {
			    return one.loudness > 0.0 &&
			           std::abs(glm::distance(listener, one.face.point) - metres) <
			               kSameDistance * metres &&
			           glm::dot(one.face.normal, (listener - face.point) / metres) > kApart;
		    });
		held[slot] = face.strength > 0.0f && same != found.end();
		if (held[slot])
			m_aims[slot] = std::exchange(*same, Found{}).face;
		else
			m_aims[slot].strength = 0.0f;
	}
	for (std::size_t slot = 0; slot < m_aims.size(); ++slot)
	{
		if (held[slot] || m_faces[slot].strength > 0.0f)
			continue;
		const auto left = std::ranges::max_element(found, {}, &Found::loudness);
		if (left->loudness > 0.0)
			m_aims[slot] = std::exchange(*left, Found{}).face;
	}
}
} // namespace Jettison::Audio
