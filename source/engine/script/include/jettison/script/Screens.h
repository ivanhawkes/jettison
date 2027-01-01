#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <entt/entt.hpp>

namespace Jettison::Script
{
// Who asks for a screen: the script, by its name, and the name of the mount its module was read from
// (Vfs::Mount::name), which is the mod it speaks for.
struct ScreenOwner
{
	std::string_view script;
	std::string_view mount;
};

// What a script's ui imports do (docs/scripts.md, "A screen of the mod's own"), given to the host by
// what has a screen (ScriptHost::ShowOn): the shell, over the game UI. The host knows no UI, and a
// server gives none. What a script passes is its own and unchecked but for being within its memory, and
// its text UTF-8: each call throws a std::exception, saying what and whose, to refuse, which traps the
// script's call. Never calls into the host.
class Screens
{
  public:
	virtual ~Screens() = default;

	// Opens a document of the owner's mod: over the game for an empty place, or in the place the game
	// gives by that name. True once it is open, as it is for one open already; false, with the reason
	// logged, for what a script should go on without: too many open, a place not given or taken, a
	// player who has just put the mod's screen away.
	virtual bool Open(const ScreenOwner &owner, std::string_view document, std::string_view place) = 0;

	virtual void Close(const ScreenOwner &owner, std::string_view document) = 0;

	// What the owner's documents show under a name: "title", or "bids.who" for the row of the list
	// "bids", counted from 0; the row is passed over for a name in no list.
	virtual void SetText(
	    const ScreenOwner &owner, std::string_view name, std::uint32_t row, std::string_view text) = 0;

	virtual void SetNumber(
	    const ScreenOwner &owner, std::string_view name, std::uint32_t row, double number) = 0;

	virtual void SetFlag(
	    const ScreenOwner &owner, std::string_view name, std::uint32_t row, bool flag) = 0;

	// How many rows a list has: those past it go, and those it gains are empty.
	virtual void SetRows(const ScreenOwner &owner, std::string_view list, std::uint32_t count) = 0;

	// What every mod's documents may show by the owner's mod and the name: a value of a registered
	// type, which is copied, in place of the one before.
	virtual void Publish(
	    const ScreenOwner &owner, std::string_view name, const entt::meta_any &value) = 0;

	// The script trapped, stopped or was unloaded: its documents are closed, and what it set and
	// published is gone.
	virtual void Forget(std::string_view script) = 0;
};

// The events a script granted "ui" hears of its own screens, registered with Reflect as the names they
// have in a definition's events, and given to that script alone (ScriptHost::Tell).

// The script may open its screens from now on: once there is something to show them on, and again each
// time its instance is made afresh for a reload or a loaded save, when what it held is gone. Not after
// a trap, which would trap again. "Screen.Ready".
struct ScreenReady
{
};

// One of the values a document gave with a press: as text, and as a number where it is one, 0 where
// not. "Screen.Argument".
struct ScreenArgument
{
	std::string text;
	double number{0.0};

	bool operator==(const ScreenArgument &) const = default;
};

// An element's data-event-click="press('bid', row.id)", or another event's, in one of its documents.
// "Screen.Pressed".
struct ScreenPressed
{
	// The document's path, as the script opened it.
	std::string document;

	// press's first argument, and the rest.
	std::string name;
	std::vector<ScreenArgument> arguments;

	bool operator==(const ScreenPressed &) const = default;
};

// The player changed a value a control is bound to (data-value="offer", data-checked="mine"), which the
// documents show already: as text, as a number where it is one, and whether it is true. "Screen.Typed".
struct ScreenTyped
{
	std::string name;
	std::uint32_t row{0};
	std::string text;
	double number{0.0};
	bool flag{false};

	bool operator==(const ScreenTyped &) const = default;
};

// One of its documents is closed: by the player, or as its place went, not by the script's own asking.
// "Screen.Closed".
struct ScreenClosed
{
	std::string document;

	// The player put it away, and the mod may open none for a moment.
	bool byPlayer{false};

	bool operator==(const ScreenClosed &) const = default;
};
} // namespace Jettison::Script
