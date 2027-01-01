#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>

namespace Jettison::Audio
{
// The most echoes heard at once.
inline constexpr std::size_t kEchoesHeard = 2;

// What a ray for echoes meets: how far off, and its face's normal.
struct EchoHit
{
	double metres{0.0};
	glm::dvec3 normal{0.0};
};

// The first thing a ray meets within so many metres, or nothing.
using EchoRay =
    std::function<std::optional<EchoHit>(const glm::dvec3 &from, const glm::dvec3 &way, double metres)>;

// Something large that answers: a place on it, the way it faces, and what share of a sound that comes
// square to it comes back, from 0, for none, to 1.
struct EchoFace
{
	glm::dvec3 point{0.0};
	glm::dvec3 normal{0.0, 0.0, 1.0};
	float strength{0.0f};
};

// What answers round the listener out of doors (docs/audio.md, "Outdoors"): a few rays a frame, going
// round and round, find what is large, faces the listener and is far enough for its echo to be told
// from the sound. A cliff, a hill's side and a wood's trunks answer, each by how much of the rays about
// it come back to; open ground, met aslant, does not. The main thread's.
class Echoes
{
  public:
	// The rays of a call, but for the one that finds the listener put somewhere else, which looks all
	// round at once.
	static constexpr std::size_t kRaysALook = 2;

	// The echoes from where the listener is, called once a frame, up being +Y of the frame: a slot
	// keeps its face as the listener goes, and gives it up eased to nothing before it takes another;
	// but one put somewhere else, by a cut, has what answers there from that call on. An empty ray
	// finds nothing. Good until the next call.
	std::span<const EchoFace, kEchoesHeard> Look(const glm::dvec3 &listener, const EchoRay &ray);

  private:
	static constexpr std::size_t kBearings = 32;
	static constexpr std::size_t kRounds = 2;

	// What the last ray that way met, facing being the cosine to its normal, 0 for nothing met.
	struct Met
	{
		glm::dvec3 point{0.0};
		double metres{0.0};
		double facing{0.0};
	};

	struct Found
	{
		EchoFace face;
		double loudness{0.0};
		std::size_t bearing{0};
	};

	std::array<Found, kEchoesHeard> Loudest(const glm::dvec3 &listener) const;
	std::optional<Found> FaceAt(const glm::dvec3 &listener, std::size_t bearing) const;
	void Choose(const glm::dvec3 &listener);

	std::array<Met, kBearings * kRounds> m_met{};
	std::size_t m_next{0};

	// Where the listener was, and how it last went, none since it was put there.
	glm::dvec3 m_from{0.0};
	std::optional<glm::dvec3> m_step{glm::dvec3{0.0}};

	// What is heard, and what each is going to.
	std::array<EchoFace, kEchoesHeard> m_faces{};
	std::array<EchoFace, kEchoesHeard> m_aims{};
};
} // namespace Jettison::Audio
