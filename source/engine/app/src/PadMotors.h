#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>

#include <jettison/app/Rumble.h>
#include <jettison/input/Actions.h>

#include "StepThread.h"

namespace Jettison::App
{
// The gamepads' motors, turned by the kernel's force feedback on each one's event device
// (docs/ui.md, "Rumble"). A device is opened as it is first shaken, and never where nothing is.
//
// The motors stop however the run does: the kernel stops and drops a file's effects as it is closed, a
// killed process's too, and one that hangs lets go of them within kHeld, since each is asked for only
// that long at a time.
//
// Asked on a thread of its own, as an upload may block: a pad that another program makes, as Steam's
// are (uinput), answers only once that program does, and the kernel waits for it (linux/uinput.h).
// While one is under way the frame goes on, and the newest levels are what it is given next.
class PadMotors
{
  public:
	using Clock = std::chrono::steady_clock;

	// The event device of the gamepad of that number, or empty for none connected.
	using PathOf = std::function<std::string(std::uint8_t)>;

	// Turns a gamepad's motors, on the thread; a test's stands in for the devices.
	using Turn = std::function<void(std::uint8_t pad, const std::string &path, const MotorLevels &)>;

	static constexpr std::chrono::milliseconds kHeld{500};

	PadMotors();

	explicit PadMotors(Turn turn);

	PadMotors(const PadMotors &) = delete;

	PadMotors &operator=(const PadMotors &) = delete;

	// Once a frame, on the main thread: the levels each gamepad's motors are to turn at from now on.
	void Drive(const PadLevels &levels, const PathOf &pathOf, Clock::time_point now = Clock::now());

  private:
	struct Order
	{
		std::string path;
		MotorLevels levels;
	};
	struct Sent
	{
		MotorLevels levels;
		Clock::time_point at{};
	};

	Turn m_turn;
	std::array<Sent, Input::kPadCount> m_sent{};
	std::map<std::uint8_t, Order> m_orders;

	// Made as something first shakes. Last, so it is joined before what it uses goes.
	std::optional<StepThread> m_thread;
};
} // namespace Jettison::App
