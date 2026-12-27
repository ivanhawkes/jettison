#pragma once

#include <string_view>

#include <jettison/input/Actions.h>
#include <jettison/physics/Flight.h>

namespace Jettison::Sample
{
// How long the steer takes from centre to full lock, and back to centre, in seconds: a wheel turned by
// hand, let go of faster than it is wound on. Best guesses, for driving to settle.
inline constexpr float kFullLockSeconds = 0.4f;
inline constexpr float kCentringSeconds = 0.25f;

// The steer after the seconds given, from where it is towards what is asked, each from -1 to 1: away
// from centre and back to it at the rates above, whatever asks. It comes to exactly what is asked, and
// asked for the other side it stops at centre on the way.
float EaseSteer(float from, float asked, float seconds);

// What drives the ground sample's rover, in the game's input context (kContext), which the game takes
// as its scene loads: W and S ahead and astern and A and D to either side, or a gamepad's right and
// left triggers and its left stick, each by how far it is moved.
class RoverInput
{
  public:
	static constexpr std::string_view kContext = "rover";

	// Defines the actions and the context, and binds the keys and the pad. Throws std::logic_error as
	// the input system's setup does, for actions already defined.
	explicit RoverInput(Input::InputSystem &input);

	// The rover's controls asked for this frame, its steer not yet eased (EaseSteer). Ahead is the
	// rover's -Z, and turning left a turn about +Y.
	Physics::FlightControls Read(const Input::InputSystem &input) const;

  private:
	Input::ActionId m_drive;
	Input::ActionId m_steer;
};
} // namespace Jettison::Sample
