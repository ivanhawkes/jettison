#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>

#include <jettison/audio/AudioSystem.h>

namespace Jettison::Sim
{
class DefinitionRegistry;
}

namespace Jettison::Audio
{
// SurfaceSounds are definitions (Sim::DefinitionRegistry) under "defs/surfaces", each by the name a
// shape gives its surface (docs/physics.md, "Surfaces"), so a mod changes one as it does any.
//
//   version: 1
//   wallDecibels: 45
//   wallMuffle: 1
inline constexpr std::string_view kSurfaceSoundDirectory = "defs/surfaces";
inline constexpr std::uint32_t kSurfaceSoundVersion = 1;

// Registers SurfaceSound with Reflect. Safe to call again.
void RegisterSurfaceSounds();

// Every one loaded in the registry, for AudioOptions::surfaces. Throws std::runtime_error naming the
// definition for one with a number no wall can have.
std::map<std::string, SurfaceSound, std::less<>> SurfaceSoundsOf(
    const Sim::DefinitionRegistry &definitions);
} // namespace Jettison::Audio
