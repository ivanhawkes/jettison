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


std::string_view ProblemOf(const Shake &shake)
{
	if (!Cues::IsName(shake.cue))
		return "answers no cue";
	if (shake.low + shake.high == 0.0f)
		return "turns neither motor";
	if (shake.seconds + shake.fadeSeconds == 0.0f)
		return "lasts no time";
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
		using Reflect::kShare;
		constexpr Reflect::Limits kLasting{.least = 0.0, .most = kLongestSeconds};
		Reflect::RegisterType<Shake>("App.Shake")
		    .Field<&Shake::cue>("cue", Attribute::Saved)
		    .Field<&Shake::low>("low", Attribute::Saved, kShare)
		    .Field<&Shake::high>("high", Attribute::Saved, kShare)
		    .Field<&Shake::seconds>("seconds", Attribute::Saved, kLasting)
		    .Field<&Shake::fadeSeconds>("fadeSeconds", Attribute::Saved, kLasting)
		    .Field<&Shake::swell>("swell", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


std::vector<std::string> ShakeProblems(const Sim::DefinitionRegistry &definitions)
{
	std::vector<std::string> problems;
	for (const std::string &name : definitions.Names<Shake>())
		if (const std::string_view problem = ProblemOf(*definitions.Find<Shake>(name));
		    !problem.empty())
			problems.push_back(std::format("{}/{}: {}", kShakeDirectory, name, problem));
	return problems;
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
	if (const std::vector<std::string> problems = ShakeProblems(definitions); !problems.empty())
		throw std::runtime_error(problems.front());
	for (const std::string &name : definitions.Names<Shake>())
		m_shakes.push_back(*definitions.Find<Shake>(name));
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
