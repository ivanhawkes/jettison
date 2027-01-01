#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::App
{
// How far something of the player's, a mod or an AI model, may go in a part of the game: each is the
// one before it and more.
enum class Allowance : std::uint8_t
{
	Nothing,

	// It sees what there is and hears what happens.
	Look,

	// It gives commands too.
	Act,
};

// By Allowance: as the console and the files have them, and the string tables' "areas.allow.<name>".
inline constexpr std::array<std::string_view, 3> kAllowanceNames{"nothing", "look", "act"};

// Mods are trusted until the player says otherwise (docs/decisions.md, "Files, packs and mods"). It is
// of mods alone: where anything else of the player's begins is its own to say.
inline constexpr Allowance kModsBegin = Allowance::Act;

// A part of the game that the player allows or not (Game::Areas), such as trade or flight: the
// commands, components and events that are of it, by their registered names. A type of no area is not
// asked about, nor one of a game with no areas.
struct Area
{
	// Lower-case letters, digits and '_'. Its words are the string tables' "areas.name.<name>", or
	// this.
	std::string name;
	std::vector<std::string> types;

	// How far a mod may go in it until the player says otherwise, and the most the player may let it:
	// Nothing closes the area to mods.
	Allowance mods{kModsBegin};
	Allowance modsMost{Allowance::Act};
};

// What the player has set for one area.
struct AreaAllowance
{
	std::string area;
	Allowance allow{Allowance::Nothing};

	bool operator==(const AreaAllowance &) const = default;
};
} // namespace Jettison::App
