#pragma once

#include <string_view>

#include <jettison/input/Actions.h>
#include <jettison/physics/Flight.h>

namespace Jettison::Sample
{
// What drives the ground sample's vehicles, in the game's input context (kContext), which the game
// takes as its scene loads: W and S ahead and astern and A and D to either side, or a gamepad's right
// and left triggers and its left stick, each by how far it is moved. Space, or the pad's A (a PS5's
// cross), is the handbrake, and F, or its Y (triangle), gets into the next vehicle.
class RoverInput
{
  public:
	static constexpr std::string_view kContext = "rover";

	// Defines the actions and the context, and binds the keys and the pad. Throws std::logic_error as
	// the input system's setup does, for actions already defined.
	explicit RoverInput(Input::InputSystem &input);

	// The controls asked for this frame, as Physics::Wheels has them, the steer not yet eased
	// (Physics::EaseSteer), on all the devices there are or on one player's.
	Physics::FlightControls Read(
	    const Input::InputSystem &input, Input::PlayerDevice device = Input::PlayerDevice::All) const;

	// Whether the device's handbrake went on this frame, by which its player joins.
	bool Joins(const Input::InputSystem &input, Input::PlayerDevice device) const;

	// Whether the next vehicle was asked for this frame.
	bool Boards(const Input::InputSystem &input) const;

  private:
	Input::ActionId m_drive;
	Input::ActionId m_steer;
	Input::ActionId m_handbrake;
	Input::ActionId m_board;
};
} // namespace Jettison::Sample
