#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Jettison::Console
{
class Console;
}
namespace Jettison::Ui
{
class UiSystem;
}

namespace Jettison::App
{
// Where a game is, as app.now tells it.
struct Now
{
	std::string scene;
	std::uint64_t step{0};
	bool paused{false};

	// The UI's, by their names (Ui::UiSystem::ShownDocuments).
	std::vector<std::string> documents;
};

// The commands by which a program or a model knows any game and works its panels with no picture:
// app.now, ui.elements, ui.press and console.log (docs/app-shell.md, "What every game can tell"). The
// UI is null while there is none, and a command that needs it then refuses.
void AddTellCommands(
    Console::Console &console, std::function<Now()> now, std::function<Ui::UiSystem *()> ui);
} // namespace Jettison::App
