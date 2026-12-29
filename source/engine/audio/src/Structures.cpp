#include <jettison/audio/Structures.h>

#include <format>
#include <span>
#include <stdexcept>

#include <jettison/reflect/Reflect.h>
#include <jettison/sim/DefinitionRegistry.h>

namespace Jettison::Audio
{
namespace
{
// What is heard at all, as a pitch.
constexpr float kLeastHertz = 20.0f;
constexpr float kMostHertz = 20'000.0f;

// From a knock on wood to a bell.
constexpr float kLeastModeSeconds = 0.002f;
constexpr float kMostModeSeconds = 10.0f;
constexpr float kMostModeDecibels = 40.0f;

// As a room's, and as a wall's.
constexpr float kMostAmount = 4.0f;
constexpr float kMostShellDecibels = 120.0f;


bool Within(float value, float least, float most)
{
	return value >= least && value <= most;
}


std::string ProblemOf(float amount, std::span<const Acoustics::Mode> modes)
{
	if (!Within(amount, 0.0f, kMostAmount))
		return std::format("is heard by {}, not 0 to {}", amount, kMostAmount);
	if (modes.size() > Acoustics::kMostModes)
		return std::format("has {} modes, more than {}", modes.size(), Acoustics::kMostModes);
	for (const Acoustics::Mode &mode : modes)
	{
		if (!Within(mode.hertz, kLeastHertz, kMostHertz))
			return std::format(
			    "has a mode of {} hertz, not {} to {}", mode.hertz, kLeastHertz, kMostHertz);
		if (!Within(mode.seconds, kLeastModeSeconds, kMostModeSeconds))
			return std::format(
			    "has a mode that rings for {} seconds, not {} to {}", mode.seconds, kLeastModeSeconds,
			    kMostModeSeconds);
		if (!Within(mode.decibels, -kMostModeDecibels, kMostModeDecibels))
			return std::format(
			    "has a mode of {} decibels, not -{} to {}", mode.decibels, kMostModeDecibels,
			    kMostModeDecibels);
	}
	return {};
}


std::string ProblemOf(const StructureSound &structure)
{
	if (!Within(structure.below, kLeastHertz, kMostHertz))
		return std::format(
		    "carries what is below {} hertz, not {} to {}", structure.below, kLeastHertz, kMostHertz);
	return ProblemOf(structure.amount, structure.modes);
}


std::string ProblemOf(const HelmetSound &helmet)
{
	if (!Within(helmet.shellDecibels, 0.0f, kMostShellDecibels))
		return std::format(
		    "has a shell that takes {} decibels, not 0 to {}", helmet.shellDecibels,
		    kMostShellDecibels);
	if (!Within(helmet.shellMuffle, 0.0f, 1.0f))
		return std::format("has a shell that muffles by {}, not 0 to 1", helmet.shellMuffle);
	return ProblemOf(helmet.amount, helmet.modes);
}


template <typename Sound>
std::map<std::string, Sound, std::less<>> Checked(
    const Sim::DefinitionRegistry &definitions, std::string_view directory)
{
	std::map<std::string, Sound, std::less<>> sounds;
	for (const std::string &name : definitions.Names<Sound>())
	{
		const Sound &sound = *definitions.Find<Sound>(name);
		if (const std::string problem = ProblemOf(sound); !problem.empty())
			throw std::runtime_error(std::format("{}/{}: {}", directory, name, problem));
		sounds.emplace(name, sound);
	}
	return sounds;
}
} // namespace


void RegisterStructures()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<Acoustics::Mode>("Acoustics.Mode")
		    .Field<&Acoustics::Mode::hertz>("hertz", Attribute::Saved)
		    .Field<&Acoustics::Mode::seconds>("seconds", Attribute::Saved)
		    .Field<&Acoustics::Mode::decibels>("decibels", Attribute::Saved);
		RegisterType<StructureSound>("Audio.StructureSound")
		    .Field<&StructureSound::amount>("amount", Attribute::Saved)
		    .Field<&StructureSound::below>("below", Attribute::Saved)
		    .Field<&StructureSound::modes>("modes", Attribute::Saved);
		RegisterType<HelmetSound>("Audio.HelmetSound")
		    .Field<&HelmetSound::shellDecibels>("shellDecibels", Attribute::Saved)
		    .Field<&HelmetSound::shellMuffle>("shellMuffle", Attribute::Saved)
		    .Field<&HelmetSound::amount>("amount", Attribute::Saved)
		    .Field<&HelmetSound::modes>("modes", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


StructureSounds StructureSoundsOf(const Sim::DefinitionRegistry &definitions)
{
	return Checked<StructureSound>(definitions, kStructureDirectory);
}


HelmetSounds HelmetSoundsOf(const Sim::DefinitionRegistry &definitions)
{
	return Checked<HelmetSound>(definitions, kHelmetDirectory);
}
} // namespace Jettison::Audio
