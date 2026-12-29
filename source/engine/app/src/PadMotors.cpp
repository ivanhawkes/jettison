#include "PadMotors.h"

#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cerrno>
#include <climits>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <set>
#include <utility>

#include <jettison/core/Descriptor.h>
#include <jettison/core/Log.h>

namespace Jettison::App
{
namespace
{
constexpr Core::Category kPads{"pads"};

// How far apart a gamepad's levels are sent while they change: near a frame at 60 Hz, as often as a
// motor can be felt to change, and a rate a Bluetooth link carries beside the pad's own readings.
constexpr std::chrono::milliseconds kApart{15};

// Levels that do not change are sent again this often, well inside kHeld.
constexpr std::chrono::milliseconds kAgain{200};

// The number the kernel takes for an effect it is to number itself.
constexpr std::int16_t kNoEffect = -1;


bool IsStill(const MotorLevels &levels)
{
	return levels == MotorLevels{};
}


std::uint16_t Magnitude(float level)
{
	return static_cast<std::uint16_t>(
	    std::lround(level * float{std::numeric_limits<std::uint16_t>::max()}));
}


// One event device, open for its motors, and the effect of ours it holds.
struct Device
{
	std::string path;
	Core::UniqueDescriptor file;
	std::int16_t effect{kNoEffect};
};


// Each returns 0, or the error that stopped it.
int Open(Device &device, const std::string &path)
{
	device = {path, Core::UniqueDescriptor{open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC)}};
	if (device.file.Get() < 0)
		return errno;
	constexpr std::size_t kBits = CHAR_BIT * sizeof(unsigned long);
	std::array<unsigned long, FF_MAX / kBits + 1> kinds{};
	if (ioctl(device.file.Get(), EVIOCGBIT(EV_FF, sizeof(kinds)), kinds.data()) < 0)
		return errno;
	return (kinds[FF_RUMBLE / kBits] >> (FF_RUMBLE % kBits) & 1) != 0 ? 0 : ENOTSUP;
}


int SetLevels(Device &device, const MotorLevels &levels)
{
	const std::uint16_t low = Magnitude(levels.low);
	const std::uint16_t high = Magnitude(levels.high);
	const bool still = low == 0 && high == 0;
	if (!still)
	{
		ff_effect effect{};
		effect.type = FF_RUMBLE;
		effect.id = device.effect;
		effect.replay.length = static_cast<std::uint16_t>(PadMotors::kHeld.count());
		effect.u.rumble.strong_magnitude = low;
		effect.u.rumble.weak_magnitude = high;
		if (ioctl(device.file.Get(), EVIOCSFF, &effect) < 0)
			return errno;
		device.effect = effect.id;
	}
	else if (device.effect == kNoEffect)
		return 0;
	input_event play{};
	play.type = EV_FF;
	play.code = static_cast<std::uint16_t>(device.effect);
	play.value = still ? 0 : 1;
	return write(device.file.Get(), &play, sizeof(play)) == sizeof(play) ? 0 : errno;
}


class EventDevices
{
  public:
	void Turn(std::uint8_t pad, const std::string &path, const MotorLevels &levels)
	{
		Device &device = m_open[pad];
		int error = ENODEV;
		if (device.path == path)
			error = SetLevels(device, levels);

		// One pulled out and put back may have its name again, and wants opening again.
		if (error != 0 && !IsStill(levels))
		{
			error = Open(device, path);
			if (error == 0)
				error = SetLevels(device, levels);
		}
		if (error == 0)
			return;
		device = {};
		if (!IsStill(levels) && m_said.insert(path).second)
			Core::Log(
			    Core::Severity::Warning, kPads, "The gamepad at {} cannot be shaken: {}", path,
			    Core::ErrnoText(error));
	}

  private:
	std::map<std::uint8_t, Device> m_open;

	// The devices whose failure has been logged.
	std::set<std::string> m_said;
};
} // namespace


PadMotors::PadMotors()
    : PadMotors{[devices = std::make_shared<EventDevices>()](
                    std::uint8_t pad, const std::string &path, const MotorLevels &levels)
                { devices->Turn(pad, path, levels); }}
{
}


PadMotors::PadMotors(Turn turn) : m_turn{std::move(turn)}
{
}


void PadMotors::Drive(const PadLevels &levels, const PathOf &pathOf, Clock::time_point now)
{
	for (std::uint8_t pad = 0; pad < Input::kPadCount; ++pad)
	{
		const MotorLevels &wanted = levels[pad];
		Sent &sent = m_sent[pad];
		const bool same = wanted == sent.levels;
		if ((same && IsStill(wanted)) || now - sent.at < (same ? kAgain : kApart))
			continue;
		std::string path = pathOf(pad);

		// Pulled out, its effects gone with it.
		if (path.empty())
		{
			sent = {};
			m_orders.erase(pad);
			continue;
		}
		m_orders.insert_or_assign(pad, Order{std::move(path), wanted});
		sent = {wanted, now};
	}
	if (m_orders.empty())
		return;
	if (!m_thread)
		m_thread.emplace("pad motors");
	if (!m_thread->Busy())
		m_thread->Start(
		    [this, orders = std::exchange(m_orders, {})]
		    {
			    for (const auto &[pad, order] : orders)
				    m_turn(pad, order.path, order.levels);
		    });
}
} // namespace Jettison::App
