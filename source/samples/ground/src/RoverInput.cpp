#include <jettison/sample/RoverInput.h>

#include <string>

namespace Jettison::Sample
{
namespace
{
// How far a stick or a trigger moves before it asks for anything, a share of its travel, which holds
// one worn or at rest: Manifest's helm's.
constexpr float kDeadZone = 0.1f;
} // namespace


RoverInput::RoverInput(Input::InputSystem &input)
    : m_drive{input.DefineAction("drive", Input::ActionType::Axis)},
      m_steer{input.DefineAction("steer", Input::ActionType::Axis)},
      m_handbrake{input.DefineAction("handbrake", Input::ActionType::Button)},
      m_board{input.DefineAction("board", Input::ActionType::Button)}
{
	using Input::Keys::Character;
	input.DefineContext(std::string{kContext});
	input.Bind(kContext, m_drive, {Character('w'), Character('s')});
	input.Bind(kContext, m_steer, {Character('a'), Character('d')});
	input.Bind(
	    kContext, m_drive,
	    {.input = Input::Gamepad::RightTrigger,
	     .negative = Input::Gamepad::LeftTrigger,
	     .deadZone = kDeadZone});

	// The stick reads left as less than nothing, and the rover turns left for more.
	input.Bind(
	    kContext, m_steer, {.input = Input::Gamepad::LeftX, .scale = -1.0f, .deadZone = kDeadZone});
	input.Bind(kContext, m_handbrake, {Input::Keys::Space});
	input.Bind(kContext, m_handbrake, {Input::Gamepad::A});
	input.Bind(kContext, m_board, {Character('f')});
	input.Bind(kContext, m_board, {Input::Gamepad::Y});
}


Physics::FlightControls RoverInput::Read(
    const Input::InputSystem &input, Input::PlayerDevice device) const
{
	Physics::FlightControls controls;
	controls.linear.z = -input.Axis(m_drive, device);
	controls.angular.y = input.Axis(m_steer, device);
	if (input.IsPressed(m_handbrake, device))
		controls.linear.y = -1.0f;
	return controls;
}


bool RoverInput::Joins(const Input::InputSystem &input, Input::PlayerDevice device) const
{
	return input.WasPressedThisFrame(m_handbrake, device);
}


bool RoverInput::Boards(const Input::InputSystem &input) const
{
	return input.WasPressedThisFrame(m_board);
}
} // namespace Jettison::Sample
