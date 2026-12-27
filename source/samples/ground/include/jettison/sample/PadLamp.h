#pragma once

#include <entt/entt.hpp>

#include <string_view>

namespace Jettison::App
{
class Shell;
}

namespace Jettison::Sample
{
// The sample's own cue and its own answer, neither known to the engine (docs/cues.md): the lander come
// down onto its pad is sent as lander.landed, from where it stands, and a lamp of the sample's lights
// there and fades. Presentation's alone.
inline constexpr std::string_view kLandedCue = "lander.landed";

class PadLamp
{
  public:
	// Once, as the game is made (App::Game::Register): the answer.
	void Listen(App::Shell &shell);

	// Once a frame, before the scene's update: sends the cue as the lander comes down from the air, and
	// fades the lamp.
	void Update(entt::registry &scene, App::Shell &shell, entt::entity lander, double deltaTime);

	// The lamp lit, a built entity of the scene's, or null for none.
	entt::entity Lamp() const
	{
		return m_lamp;
	}

  private:
	entt::entity m_lamp{entt::null};
	bool m_airborne{false};
};
} // namespace Jettison::Sample
