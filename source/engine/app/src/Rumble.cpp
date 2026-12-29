#include <jettison/app/Rumble.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <stdexcept>

#include <jettison/cues/CueQueue.h>
#include <jettison/cues/Tags.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/sim/DefinitionRegistry.h>

namespace Jettison::App
{
namespace
{
// Longer than anything that happens once is felt for, so that a wrong number does not shake a gamepad
// until its battery is flat.
constexpr float kLongestSeconds = 10.0f;


// Written so NaN is out of range too.
bool IsWithin(float value, float most)
{
	return value >= 0.0f && value <= most;
}


std::string_view ProblemOf(const Shake &shake)
{
	if (!Cues::IsName(shake.cue))
		return "answers no cue";
	if (!IsWithin(shake.low, 1.0f) || !IsWithin(shake.high, 1.0f) || shake.low + shake.high == 0.0f)
		return "turns neither motor, or one by what is not from 0 to 1";
	if (!IsWithin(shake.seconds, kLongestSeconds) || !IsWithin(shake.fadeSeconds, kLongestSeconds) ||
	    shake.seconds + shake.fadeSeconds == 0.0f)
		return "lasts no time, or more than 10 s";
	return Audio::ProblemOf(shake.swell);
}


// The share of itself a shake is at, 0 once it is over.
float ShareAt(const Shake &shake, double age)
{
	if (age < double{shake.seconds})
		return 1.0f;
	const double left = double{shake.seconds} + double{shake.fadeSeconds} - age;
	return left > 0.0 ? static_cast<float>(left / double{shake.fadeSeconds}) : 0.0f;
}
} // namespace


void RegisterShakeTypes()
{
	// The swell's among them.
	Audio::RegisterTypes();
	static const bool registered = []
	{
		using Reflect::Attribute;
		Reflect::RegisterType<Shake>("App.Shake")
		    .Field<&Shake::cue>("cue", Attribute::Saved)
		    .Field<&Shake::low>("low", Attribute::Saved)
		    .Field<&Shake::high>("high", Attribute::Saved)
		    .Field<&Shake::seconds>("seconds", Attribute::Saved)
		    .Field<&Shake::fadeSeconds>("fadeSeconds", Attribute::Saved)
		    .Field<&Shake::swell>("swell", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


std::optional<std::uint8_t> PadOf(
    std::optional<Input::PlayerDevice> device, const Input::InputSystem &input)
{
	if (device == Input::PlayerDevice::All)
	{
		const std::vector<Input::PlayerDevice> pads = input.ConnectedPads();
		device = input.LastUsed() == Input::DeviceGroup::Gamepad && !pads.empty()
		             ? std::optional{pads.front()}
		             : std::nullopt;
	}
	if (!device || *device < Input::PlayerDevice::FirstPad)
		return std::nullopt;
	return static_cast<std::uint8_t>(
	    static_cast<std::uint8_t>(*device) - static_cast<std::uint8_t>(Input::PlayerDevice::FirstPad));
}


Rumble::Rumble(const Sim::DefinitionRegistry &definitions)
{
	for (const std::string &name : definitions.Names<Shake>())
	{
		const Shake &shake = *definitions.Find<Shake>(name);
		if (const std::string_view problem = ProblemOf(shake); !problem.empty())
			throw std::runtime_error(std::format("{}/{}: {}", kShakeDirectory, name, problem));
		m_shakes.push_back(shake);
	}
}


std::vector<std::string> Rumble::CueNames() const
{
	std::vector<std::string> names;
	std::ranges::transform(m_shakes, std::back_inserter(names), &Shake::cue);
	std::ranges::sort(names);
	const auto repeated = std::ranges::unique(names);
	names.erase(repeated.begin(), repeated.end());
	return names;
}


void Rumble::Answer(std::string_view listened, const Cues::Cue &cue, std::uint8_t pad)
{
	for (std::size_t index = 0; index < m_shakes.size(); ++index)
		if (m_shakes[index].cue == listened)
			m_shaking.push_back({index, Audio::ShareOf(m_shakes[index].swell, cue), pad});
}


void Rumble::Stop()
{
	m_shaking.clear();
}


PadLevels Rumble::Update(double seconds, float strength)
{
	PadLevels levels{};
	for (Shaking &shaking : m_shaking)
	{
		const Shake &shake = m_shakes[shaking.shake];
		const float share = shaking.share * ShareAt(shake, shaking.age);
		levels[shaking.pad].low += shake.low * share;
		levels[shaking.pad].high += shake.high * share;
		shaking.age += seconds;
	}
	std::erase_if(
	    m_shaking,
	    [&](const Shaking &shaking) { return ShareAt(m_shakes[shaking.shake], shaking.age) == 0.0f; });
	for (MotorLevels &pad : levels)
		pad = {std::min(pad.low, 1.0f) * strength, std::min(pad.high, 1.0f) * strength};
	return levels;
}
} // namespace Jettison::App
