#include <jettison/sample/RoverInput.h>

#include <cmath>
#include <string>

namespace Jettison::Sample
{
namespace
{
// How far a stick or a trigger moves before it asks for anything, a share of its travel, which holds
// one worn or at rest: Manifest's helm's.
constexpr float kDeadZone = 0.1f;
} // namespace


float EaseSteer(float from, float asked, float seconds)
{
	const float goal = from * asked < 0.0f ? 0.0f : asked;
	const bool centring = std::abs(goal) < std::abs(from);
	const float reach = seconds / (centring ? kCentringSeconds : kFullLockSeconds);
	return std::abs(goal - from) <= reach ? goal : from + std::copysign(reach, goal - from);
}


RoverInput::RoverInput(Input::InputSystem &input)
    : m_drive{input.DefineAction("drive", Input::ActionType::Axis)},
      m_steer{input.DefineAction("steer", Input::ActionType::Axis)}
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
}


Physics::FlightControls RoverInput::Read(const Input::InputSystem &input) const
{
	Physics::FlightControls controls;
	controls.linear.z = -input.Axis(m_drive);
	controls.angular.y = input.Axis(m_steer);
	return controls;
}
} // namespace Jettison::Sample
