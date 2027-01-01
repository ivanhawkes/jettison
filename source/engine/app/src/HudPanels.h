#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <glm/vec2.hpp>

#include <jettison/ui/UiSystem.h>

namespace Jettison::Core
{
class Config;
}

namespace Jettison::App
{
inline constexpr std::string_view kArrangeDocument = "ui/arrange.rml";

// A panel as the arranging screen outlines it, in the frame's pixels.
struct ArrangedPanel
{
	std::string name;
	float left{0.0f};
	float top{0.0f};
	float width{0.0f};
	float height{0.0f};
	bool hidden{false};
	bool chosen{false};

	// At the frame's top, where its name has no room over it.
	bool nameWithin{false};

	bool operator==(const ArrangedPanel &) const = default;
};

struct ArrangeScreen
{
	std::vector<ArrangedPanel> panels;

	bool operator==(const ArrangeScreen &) const = default;
};

void RegisterArrangeScreenTypes();

// The HUD's panels as the player arranges them (docs/ui.md, "Panels on the HUD"): the mods', and those
// of the game's it allows. Each stands where the player last had it, which the settings hold by its
// document (KeyOf). While they are arranged a screen of the shell's lies over everything and has the
// mouse; the keys' and the gamepad's ways are the calls below, which the console has too.
class HudPanels
{
  public:
	// The settings outlive it; save writes them to their file, and does not throw.
	HudPanels(Ui::UiSystem &ui, Core::Config &settings, std::function<void()> save);

	// The document is a panel from now on, until it is closed. Whose it is, a mod's name, is told with
	// its title; empty for the game's own.
	void Add(Ui::DocumentHandle document, std::string_view whose);

	bool Arranging() const;

	// Begins arranging, or ends it. False where there is no panel to arrange.
	bool Arrange(bool arranging);

	// The next panel chosen, or the one before for -1.
	void Choose(int step);

	// The chosen one moved, or its far corner, by so many density-independent pixels.
	void Move(const glm::vec2 &by);

	void Size(const glm::vec2 &by);

	void ToggleHidden();

	// Where its document has it, in its own size, and seen.
	void PutBack();

	// Once a frame before the UI lays out: the arranging screen filled, and what has come to rest kept.
	void Update();

	// Saves what Update has not yet, as it waits for a drag to end: for the run's end.
	void Flush();

	// The console's: [arrange | done | move <panel> <across> <down> | size <panel> <width> <height> |
	// hide <panel> | show <panel> | reset <panel>], a panel by its document as Describe names it.
	// Throws std::invalid_argument, saying why, for anything else.
	void Command(std::span<const std::string> arguments);

	// A line a panel.
	std::vector<std::string> Describe() const;

	// The settings' map a document's place is in: "panels." and its path, where every character but a
	// letter or a digit is an underscore and its code in hexadecimal, so no two paths have one key.
	static std::string KeyOf(std::string_view path);

  private:
	struct Entry
	{
		Ui::DocumentHandle document;
		std::string whose;
		std::string key;
	};

	// The mouse's hold of a panel, by its corner or its far corner, and how far that is from the mouse.
	struct Hold
	{
		std::size_t panel{0};
		bool sizing{false};
		glm::vec2 offset{0.0f};
	};

	Ui::PanelPlace Kept(const std::string &key) const;

	// The panel there, and kept in the settings.
	void Place(const Entry &entry, const Ui::PanelPlace &place);

	void MoveTo(const Entry &entry, const glm::vec2 &corner);

	void SizeTo(const Entry &entry, const glm::vec2 &size);

	// The whole pixels of the steps so far, the rest carried on, so that a slow move at a high frame
	// rate is not rounded away.
	glm::vec2 WholePixels(const glm::vec2 &by);

	const Entry *Chosen() const;

	const Entry &Named(std::string_view path) const;

	std::string NameOf(const Entry &entry, const Ui::PanelInfo &info) const;

	void BindScreen();

	void Fill();

	Ui::UiSystem &m_ui;
	Core::Config &m_settings;
	std::function<void()> m_save;
	Ui::DataModel &m_model;
	ArrangeScreen m_screen;
	Ui::DocumentHandle m_document;
	std::vector<Entry> m_panels;
	std::size_t m_chosen{0};
	std::optional<Hold> m_hold;
	glm::vec2 m_carried{0.0f};

	// Something moved since the last Update, and something is not in the settings' file yet.
	bool m_moved{false};
	bool m_unsaved{false};
};
} // namespace Jettison::App
