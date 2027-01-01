#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/app/PanelDefinition.h>
#include <jettison/script/Screens.h>
#include <jettison/script/ScriptDefinition.h>
#include <jettison/script/ScriptEvents.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/ui/ValueModel.h>
#include <jettison/vfs/FileSystem.h>

#include <entt/entt.hpp>

namespace Jettison::Script
{
class ScriptHost;
}
namespace Jettison::Sim
{
struct SimEvent;
}

namespace Jettison::App
{
class HudPanels;

using Script::ModName;

// The name that documents show a mod's published value by, under data-model="mods": "tally_total".
std::string SharedName(std::string_view mod, std::string_view value);

// The values after a press from the console, as a document's own. Throws std::invalid_argument for more
// than a press has.
std::vector<Script::ScreenArgument> PressedValues(std::span<const std::string> values);

// The place a script opens a panel of the HUD in, which no game gives another by.
inline constexpr std::string_view kPanelPlace = "panel";

// How long a mod may open no window by itself once the player has put one of its away: long enough that
// one opened again at every event does not keep the player from the game.
inline constexpr double kReopenSeconds = 2.0;

// The most panels a mod may define; more than a screen has room for.
inline constexpr std::size_t kMaxDefinedPanels = 16;

// The most presses and typed values that wait for the scripts in one frame; more than a hand makes.
inline constexpr std::size_t kMaxWaitingEvents = 256;

// The scripts' screens on the game UI (docs/scripts.md, "A screen of the mod's own"): it joins the
// script host, which knows no UI, to the UI, which knows no script. Each mod's documents are the UI's
// (Ui::UiSystem::OpenDocument) with one set of values a script, under the script's name; what the
// player does in them waits for Deliver, so no script is called from inside RmlUi.
class ModScreens final : public Script::Screens
{
  public:
	// Shows the host's scripts their screens from now on, until it is destroyed, before the UI and the
	// host. The files are those the UI reads, and the panels where the player has those of the HUD.
	ModScreens(
	    Ui::UiSystem &ui, const Vfs::FileSystem &files, Script::ScriptHost &scripts, HudPanels &panels);

	~ModScreens() override;

	ModScreens(const ModScreens &) = delete;

	ModScreens &operator=(const ModScreens &) = delete;

	// A screen the game made, which mods may open a document on by that name, one mod at a time, or
	// null to have it back. Throws std::invalid_argument for kPanelPlace.
	void GivePlace(std::string_view name, Scene::ScreenHandle screen);

	// The panels the mods define with no code (PanelDefinition), read and opened: once as the UI is
	// ready, and again whenever a file may have changed, since one changed, added or taken away is
	// followed. One that cannot be opened is logged, naming its mod and its file, and tried again once
	// its file or its document changes.
	void ReadPanels();

	// The event to every script with a handler for it. A window one opens as it hears an event the
	// player asked for has the keyboard at once; any other waits for the player to go to it.
	void Dispatch(const Sim::SimEvent &event, bool asked);

	// Once a frame, before the UI lays out: the scripts' time and timers (Script::ScriptHost::Advance),
	// and then what waits is told to them, with the time the UI is updated by.
	void Deliver(double presentationSeconds);

	// The mods, by their mounts' names, whose windows take the keyboard as they open by themselves:
	// none, until the player says so of one.
	void LetKeyboard(std::set<std::string, std::less<>> mounts);

	// The front window of the mods' closed by the player. False where there is none.
	bool CloseFront();

	// A press the player makes without a window, by a script's name: Screen.Pressed with no document.
	// Throws std::invalid_argument for a script that is not loaded or has no screens.
	void Press(std::string_view script, std::string_view name, std::span<const std::string> values);

	// An action of the mod's own, by its key or from the console: told to that script at the next
	// Deliver, as the player's asking, so a window it opens has the keyboard at once.
	void Act(std::string_view script, Script::ActionPressed pressed);

	// A line for each document open, the front one first.
	std::vector<std::string> Describe() const;

	// The mount's panels with no code that are not open, and why.
	struct RefusedPanel
	{
		std::string path;
		std::string why;
	};

	std::vector<RefusedPanel> Refused(std::string_view mount) const;

	// The rules of the mount's documents that are left out.
	std::vector<Ui::RefusedRule> RefusedRules(std::string_view mount) const;

	bool Open(
	    const Script::ScreenOwner &owner, std::string_view document, std::string_view place) override;

	void Close(const Script::ScreenOwner &owner, std::string_view document) override;

	void SetText(
	    const Script::ScreenOwner &owner, std::string_view name, std::uint32_t row,
	    std::string_view text) override;

	void SetNumber(
	    const Script::ScreenOwner &owner, std::string_view name, std::uint32_t row,
	    double number) override;

	void SetFlag(
	    const Script::ScreenOwner &owner, std::string_view name, std::uint32_t row, bool flag) override;

	void SetRows(const Script::ScreenOwner &owner, std::string_view list, std::uint32_t count) override;

	void Publish(
	    const Script::ScreenOwner &owner, std::string_view name, const entt::meta_any &value) override;

	void Forget(std::string_view script) override;

  private:
	// The sign over the front window while it waits for the keyboard, naming the key that gives it.
	void ShowSign();

	struct Shown
	{
		std::string path;
		std::string place;
		Ui::DocumentHandle handle;
	};

	struct Mod
	{
		// The mount's name without the prefix every mod's has, as the log and the UI name it.
		std::string name;
		Ui::ModHandle handle;

		// The mount in the UI's file system.
		std::size_t mount{0};

		// Until when it may open no window by itself.
		double closedUntil{0.0};
	};

	struct Owner
	{
		std::string mount;
		Ui::ValueModel *pValues{nullptr};
		std::vector<Shown> shown;

		// What it has been told once why it goes without.
		std::set<std::string> told;
	};

	// A panel with no code.
	struct Defined
	{
		std::string mount;
		std::string path;
		Vfs::FileInfo info;
		PanelDefinition definition;
		Ui::DocumentHandle handle;

		// Why it is not open, and its document as it then was: tried again once that changes.
		std::string refused;
		std::optional<Vfs::FileInfo> document;
	};

	struct Waiting
	{
		std::string script;
		entt::meta_any event;
		bool asked{false};
	};

	// Throws std::invalid_argument for a mod that can have no screens.
	Mod &ModOf(std::string_view mount);

	Owner &OwnerOf(const Script::ScreenOwner &owner);

	// Refuses a document that is not one of the mod's own, saying whose it is.
	void CheckOwn(const Mod &mod, std::string_view document) const;

	// The other mod that has a document on the place, or none.
	std::optional<std::string_view> HolderOf(std::string_view place, std::string_view mount) const;

	Defined ReadPanel(std::size_t mount, const std::string &path) const;

	static void TellRefused(const Defined &panel);

	// Those not open yet whose place there is.
	void OpenDefined();

	void OpenPanel(Defined &panel);

	// Whether a window of the mount's that opens now has the keyboard.
	bool TakesKeyboard(std::string_view mount) const;

	void Wait(std::string_view script, entt::meta_any event, bool asked);

	void Tell(const Waiting &waiting);

	Ui::UiSystem &m_ui;
	const Vfs::FileSystem &m_files;
	Script::ScriptHost &m_scripts;
	HudPanels &m_panels;

	// By the mounts' names, and by the scripts'.
	std::map<std::string, Mod, std::less<>> m_mods;
	std::map<std::string, Owner, std::less<>> m_owners;
	std::map<std::string, Scene::ScreenHandle, std::less<>> m_places;
	std::vector<Defined> m_defined;

	// What is shown to every mod, by its name there, and the script it is of.
	std::map<std::string, std::string, std::less<>> m_shared;
	std::set<std::string, std::less<>> m_keyboard;
	std::vector<Waiting> m_waiting;
	double m_seconds{0.0};

	// While a script hears what the player asked for.
	bool m_asked{false};

	Ui::DocumentHandle m_sign;
	Ui::DataModel &m_signModel;
	Ui::FrameBox m_signAt;
};
} // namespace Jettison::App
