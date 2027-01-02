#pragma once

#include "Mods.h"
#include "SetupText.h"

#include <deque>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/ui/UiSystem.h>

namespace Jettison::Input
{
class InputSystem;
}

namespace Jettison::App
{
inline constexpr std::string_view kModsDocument = "ui/mods.rml";

// What the screen's document reads (assets/ui/mods.rml), registered with Reflect.
struct ModRow
{
	std::string mod;
	std::string name;
	std::string state;

	// The text role the state is in: "faint", "warning", "danger" or none.
	std::string tone;
	bool enabled{false};
	bool chosen{false};

	bool operator==(const ModRow &) const = default;
};

struct ModKey
{
	std::string name;

	// As a document's key element names it: "mods.meter.toggle".
	std::string action;

	bool operator==(const ModKey &) const = default;
};

struct ModAreaRow
{
	std::string area;
	std::string name;

	// Of kAllowanceNames.
	std::string allow;

	// Whether the game lets a mod look, and act.
	bool mayLook{true};
	bool mayAct{true};

	bool operator==(const ModAreaRow &) const = default;
};

struct ModDetail
{
	std::string name;
	std::string byline;
	std::string about;
	std::string why;
	bool failed{false};
	bool asked{false};
	bool live{false};

	// What it needs is there and off, or after it.
	bool needy{false};
	bool broke{false};

	// It is screens with no script, which may be copied as a text.
	bool text{false};

	// It opens windows, and whether they take the keyboard by themselves.
	bool windows{false};
	bool keyboard{false};
	std::vector<ModAreaRow> areas;
	std::vector<std::string> lacks;
	std::vector<std::string> asks;

	// What it has done by the mods it leans on, a line for each of them.
	std::vector<std::string> through;
	std::vector<std::string> news;
	std::vector<std::string> required;
	std::vector<ModKey> keys;

	bool operator==(const ModDetail &) const = default;
};

struct ModQuestion
{
	bool asked{false};
	std::string title;
	std::vector<std::string> lines;
	std::string yes;

	bool operator==(const ModQuestion &) const = default;
};

struct ModsView
{
	std::vector<ModRow> rows;
	ModDetail detail;
	ModQuestion question;
	std::string message;

	// What was done, where the message is what was not.
	std::string done;
	std::string server;
	bool none{false};
	bool hasBack{false};
	bool orderWaits{false};

	bool operator==(const ModsView &) const = default;
};

void RegisterModsScreenTypes();

// The player's mods on a screen (docs/files-and-mods.md, "The screen of the mods"): the list, what the
// one chosen is and does and why it is not loaded, and the deeds of ModDeed. What is done in the
// document waits for Update, since it may have every document read again.
class ModsScreen
{
  public:
	// All outlive it; the types are registered first.
	ModsScreen(
	    Ui::UiSystem &ui, Mods &mods, const Vfs::FileSystem &files, const Input::InputSystem &input,
	    ModWays ways);

	ModsScreen(const ModsScreen &) = delete;

	ModsScreen &operator=(const ModsScreen &) = delete;

	void Show(bool shown);

	// A step back: a question is answered no, and with none asked the screen closes.
	void Back();

	bool Shown() const
	{
		return m_shown;
	}

	// The mods a save just loaded was made with: those of them that are here and could be turned on are
	// offered, on the screen, once a run for the same ones. Nothing to offer shows nothing.
	void OfferSave(std::span<const Sim::ModVersion> mods);

	// The mods the server the player is on asks for, by their identifiers; none where there is no
	// server.
	void SetServerMods(std::optional<std::vector<std::string>> mods);

	// The mod as a text on the clipboard, and the set-up the text holds offered to the player with what
	// it asks for. What came of it is said on the screen, and returned.
	std::string Copy(std::string_view mod);

	std::string Paste(std::string_view text);

	// Once a frame before the UI lays out: what was asked in the document is done, and the document
	// filled.
	void Update();

  private:
	void Do(ModDeed deed, std::string_view mod);

	// The player's yes to the question, or what needs none.
	void Carry(ModDeed deed, const std::string &mod, const ModPlan &plan);

	// A setting of the chosen one's, by what sets it.
	void Set(const std::function<void(Mods &mods)> &set);

	// The player's yes to a set-up pasted.
	void PutIn(Setup setup);

	void FillSetup(const Setup &setup, ModQuestion &question) const;

	void Choose(std::string mod);

	// The keys to the element of that identifier, once the UI has laid it out.
	void GiveKeys(std::string element);

	void ClearWords();

	void Fill();

	void FillDetail(const ModStatus &mod, ModDetail &detail) const;

	std::string Named(std::string_view mod) const;

	std::string NamesOf(const std::vector<std::string> &mods) const;

	// The reason, with the other mods it names by their own names.
	std::string Words(const ModReason &reason) const;

	std::string Text(std::string_view key) const;

	std::string Text(std::string_view key, const std::string &name) const;

	std::string Text(const SetupError &problem) const;

	struct Question
	{
		ModDeed deed{ModDeed::On};
		std::string mod;
		ModPlan plan;

		// Of a save's: those to turn on, and what to say of the others.
		std::vector<std::string> saved{};
		std::vector<std::string> lines{};
		std::optional<Setup> setup{};
	};

	Ui::UiSystem &m_ui;
	Mods &m_mods;
	const Vfs::FileSystem &m_files;
	const Input::InputSystem &m_input;
	ModWays m_ways;
	Ui::DataModel &m_model;
	Ui::DocumentHandle m_document;
	ModsView m_view;
	bool m_shown{false};

	std::string m_find;
	std::string m_chosen;
	std::string m_message;
	std::string m_done;
	std::optional<Question> m_question;
	std::set<std::string> m_offered;
	std::optional<std::vector<std::string>> m_server;
	std::deque<std::function<void()>> m_waiting;

	// The element to have the keys, and how many frames more it is looked for.
	std::string m_keysTo;
	int m_keysFrames{0};
};
} // namespace Jettison::App
