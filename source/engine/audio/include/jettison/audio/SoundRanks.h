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
// SoundRanks are definitions (Sim::DefinitionRegistry) under "defs/sound-ranks", each a set by its
// file's name, so a mod changes them as it does any. None is in force until a level or the game asks
// (AudioSystem::SetLevelRanks, AskForRanks).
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

// Every set loaded in the registry, for AudioOptions::soundRanks. Throws std::runtime_error naming the
// definition for one called kNoRanks, one of no buses, no ranks or a rank of no places, or one with a
// number no ranks can have.
SoundRankSets SoundRankSetsOf(const Sim::DefinitionRegistry &definitions);
} // namespace Jettison::Audio
