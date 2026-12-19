#pragma once

#include <jettison/console/Console.h>
#include <jettison/devtools/Theme.h>

#include <array>
#include <cstddef>

struct ImFont;

namespace Jettison::DevTools
{
// What the console window keeps between frames.
struct ConsoleViewState
{
	std::array<char, 512> input{};

	Console::HistoryWalk history;

	// Set when the window opens, so typing goes straight to the input.
	bool focusInput{true};

	// Whether the key that opened the window is still held, whose text is not the input's.
	bool opening{false};

	// The mono face the lines and the input are set in, the renderer's
	// (Render::IRenderer::ConsoleFace); null, as in a run with no fonts and every test, sets them in
	// the current face.
	ImFont *monoFace{nullptr};
};

// The windows the dev tools menu opens.
struct DevToolsState
{
	bool showConsole{false};
	bool showDemo{false};
	bool showMetrics{false};

	// RmlUi's debugger over the game UI, which the shell shows while the dev tools are open.
	bool showUiDebugger{false};
	ConsoleViewState console;
};

// Inside an ImGui frame. The console window: the lines coloured by kind and severity, kept
// scrolled to the bottom as lines arrive unless the reader has scrolled up, and an input line
// with history on Up and Down and completion on Tab. The lines are a code block, in the mono face
// on the sunken ground when settings says so. *open goes false when it is closed.
void DrawConsole(
    Console::Console &console, ConsoleViewState &state, const ThemeSettings &settings, bool *open);

// The dev tools menu, the window F1 opens: a checkbox per tool, and the tools that are on, and the
// theme's controls, which write settings as the console's variables do (Theme.h).
void DrawDevTools(Console::Console &console, DevToolsState &state, ThemeSettings &settings, bool *open);
} // namespace Jettison::DevTools
