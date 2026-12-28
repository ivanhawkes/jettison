#pragma once

#include <cstdint>
#include <string_view>

#include <jettison/audio/AudioSystem.h>

namespace Jettison::Sim
{
class DefinitionRegistry;
}

namespace Jettison::Audio
{
// SoundRanks are a definition (Sim::DefinitionRegistry) under "defs/sound-ranks", one at most, so a mod
// changes them as it does any.
//
//   version: 1
//   buses: [effects]
//   ranks: [{places: 4}, {places: 8, decibels: 4}, {places: 20, decibels: 10}]
//   keepDecibels: 3
//   easeSeconds: 0.3
inline constexpr std::string_view kSoundRanksDirectory = "defs/sound-ranks";
inline constexpr std::uint32_t kSoundRanksVersion = 1;

// Registers SoundRanks with Reflect, and what they are made of. Safe to call again.
void RegisterSoundRanks();

// The ranks loaded in the registry, for AudioOptions::soundRanks; of no ranks where there are none.
// Throws std::runtime_error naming the definition for a second one, one of no buses, no ranks or a rank
// of no places, or one with a number no ranks can have.
SoundRanks SoundRanksOf(const Sim::DefinitionRegistry &definitions);
} // namespace Jettison::Audio
