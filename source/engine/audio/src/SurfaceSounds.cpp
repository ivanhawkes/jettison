#include <jettison/audio/SurfaceSounds.h>

#include <format>
#include <initializer_list>
#include <stdexcept>

#include <jettison/reflect/Reflect.h>
#include <jettison/sim/DefinitionRegistry.h>

namespace Jettison::Audio
{
namespace
{
// The most a wall takes, past which nothing of the loudest sound is left to hear.
constexpr float kMostWallDecibels = 120.0f;
} // namespace


void RegisterSurfaceSounds()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<Acoustics::Absorption>("Acoustics.Absorption")
		    .Field<&Acoustics::Absorption::low>("low", Attribute::Saved)
		    .Field<&Acoustics::Absorption::middle>("middle", Attribute::Saved)
		    .Field<&Acoustics::Absorption::high>("high", Attribute::Saved);
		RegisterType<SurfaceSound>("Audio.SurfaceSound")
		    .Field<&SurfaceSound::wallDecibels>("wallDecibels", Attribute::Saved)
		    .Field<&SurfaceSound::wallMuffle>("wallMuffle", Attribute::Saved)
		    .Field<&SurfaceSound::absorbs>("absorbs", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


std::map<std::string, SurfaceSound, std::less<>> SurfaceSoundsOf(
    const Sim::DefinitionRegistry &definitions)
{
	std::map<std::string, SurfaceSound, std::less<>> surfaces;
	for (const std::string &name : definitions.Names<SurfaceSound>())
	{
		const SurfaceSound &surface = *definitions.Find<SurfaceSound>(name);
		if (!(surface.wallDecibels >= 0.0f && surface.wallDecibels <= kMostWallDecibels))
			throw std::runtime_error(
			    std::format(
			        "{}/{}: a wall of it takes {} decibels, not 0 to {}", kSurfaceSoundDirectory, name,
			        surface.wallDecibels, kMostWallDecibels));
		if (!(surface.wallMuffle >= 0.0f && surface.wallMuffle <= 1.0f))
			throw std::runtime_error(
			    std::format(
			        "{}/{}: a wall of it muffles by {}, not 0 to 1", kSurfaceSoundDirectory, name,
			        surface.wallMuffle));
		for (const float share : {surface.absorbs.low, surface.absorbs.middle, surface.absorbs.high})
			if (!(share >= 0.0f && share <= 1.0f))
				throw std::runtime_error(
				    std::format("{}/{}: absorbs {}, not 0 to 1", kSurfaceSoundDirectory, name, share));
		surfaces.emplace(name, surface);
	}
	return surfaces;
}
} // namespace Jettison::Audio
