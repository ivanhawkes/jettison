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
// StructureSounds and HelmetSounds are definitions (Sim::DefinitionRegistry), so a mod changes one as
// it does any. A structure's, under "defs/structures", is what a scene's entity names
// (Scene::StructureComponent):
//
//   version: 1
//   amount: 0.5
//   below: 250
//   modes: [{hertz: 48, seconds: 0.9, decibels: 6}, {hertz: 117, seconds: 0.5, decibels: 3}]
//
// and a helmet's, under "defs/helmets", what AudioSystem::SetHelmet does:
//
//   version: 1
//   shellDecibels: 6
//   shellMuffle: 0.8
//   amount: 0.5
//   modes: [{hertz: 620, seconds: 0.03, decibels: 2}, {hertz: 1150, seconds: 0.025}]
inline constexpr std::string_view kStructureDirectory = "defs/structures";
inline constexpr std::uint32_t kStructureVersion = 1;
inline constexpr std::string_view kHelmetDirectory = "defs/helmets";
inline constexpr std::uint32_t kHelmetVersion = 1;

// The structures there are, by name.
using StructureSounds = std::map<std::string, StructureSound, std::less<>>;

// Registers both with Reflect, and what they are made of. Safe to call again.
void RegisterStructures();

// What that one has that no structure or helmet can, for a message, or empty for nothing.
std::string ProblemOf(const StructureSound &structure);
std::string ProblemOf(const HelmetSound &helmet);

// Every one loaded in the registry. Throws std::runtime_error naming the definition for one with a
// number no structure, helmet or pitch can have, or more pitches than Acoustics::kMostModes.
StructureSounds StructureSoundsOf(const Sim::DefinitionRegistry &definitions);
HelmetSounds HelmetSoundsOf(const Sim::DefinitionRegistry &definitions);
} // namespace Jettison::Audio
