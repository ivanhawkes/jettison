#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include <jettison/audio/AudioSystem.h>

namespace Jettison::Sim
{
class DefinitionRegistry;
}

namespace Jettison::Audio
{
// A DuckRule is a definition (Sim::DefinitionRegistry) under "defs/duck-rules", so a mod changes one as
// it does any.
//
//   version: 1
//   listen: voice
//   lower: [music, effects]
//   decibels: 12
//   thresholdDecibels: -40
//   attackSeconds: 0.15
//   holdSeconds: 0.6
//   releaseSeconds: 1
inline constexpr std::string_view kDuckRuleDirectory = "defs/duck-rules";
inline constexpr std::uint32_t kDuckRuleVersion = 1;

// Registers DuckRule with Reflect, and what it is made of. Safe to call again.
void RegisterDuckRules();

// Every DuckRule loaded in the registry, by name, for AudioOptions::duckRules. Throws
// std::runtime_error naming the definition for one that listens to master, lowers no bus, master or the
// bus it listens to, or has a number no rule can have.
std::vector<DuckRule> DuckRules(const Sim::DefinitionRegistry &definitions);
} // namespace Jettison::Audio
