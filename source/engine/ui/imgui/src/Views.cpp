#include <jettison/devtools/Views.h>

#include <jettison/console/Console.h>
#include <jettison/devtools/Theme.h>

#include <imgui.h>

#include <algorithm>
#include <cstring>
#include <span>
#include <string>
#include <vector>

#include "Palette.h"

namespace Jettison::DevTools
{
namespace
{
struct InputContext
{
	Console::Console &console;
	ConsoleViewState &state;
};

// One face for the scope, which is what the console's lines and its input want, and for the height
// measured between them. A null face keeps the current one (ImGui::PushFont's word), so the callers
// that have no fonts loaded, which is every test, ask for mono and get the UI face.
class FontScope
{
  public:
	explicit FontScope(ImFont *font, float fontSizeBase) : m_font{font}
	{
		ImGui::PushFont(m_font, fontSizeBase);
	}


	~FontScope()
	{
		ImGui::PopFont();
	}


	FontScope(const FontScope &) = delete;


	FontScope &operator=(const FontScope &) = delete;

  private:
	ImFont *m_font;
};


ImVec4 LineColour(const Console::ConsoleLine &line)
{
	return ColourOf(LineToken(line));
}


ImVec4 CategoryColour()
{
	return ColourOf(Token::Accent);
}


// The palette names, one after the other and the list ended, as a combo's items want them.
const char *PaletteItems()
{
	static const std::string items = []
	{
		std::string names;
		for (const Palette palette : PaletteVariants())
			names += std::string{PaletteName(palette)} + '\0';
		names += '\0';
		return names;
	}();
	return items.c_str();
}


int PaletteIndex(Palette palette)
{
	const std::span variants = PaletteVariants();
	const auto found = std::ranges::find(variants, palette);
	return found == variants.end() ? 0 : static_cast<int>(found - variants.begin());
}


bool KeyboardKeyDown()
{
	for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_GamepadStart; ++key)
		if (ImGui::IsKeyDown(static_cast<ImGuiKey>(key)))
			return true;
	return false;
}


void Replace(ImGuiInputTextCallbackData *data, const std::string &text)
{
	data->DeleteChars(0, data->BufTextLen);
	data->InsertChars(0, text.c_str());
}


int OnInput(ImGuiInputTextCallbackData *data)
{
	auto &context = *static_cast<InputContext *>(data->UserData);
	switch (data->EventFlag)
	{
		case ImGuiInputTextFlags_CallbackCompletion:
		{
			const std::string line{data->Buf, static_cast<std::size_t>(data->BufTextLen)};
			if (const std::string completed = context.console.Tab(line); completed != line)
				Replace(data, completed);
			return 0;
		}
		case ImGuiInputTextFlags_CallbackHistory:
		{
			const int step = data->EventKey == ImGuiKey_UpArrow     ? 1
			                 : data->EventKey == ImGuiKey_DownArrow ? -1
			                                                        : 0;
			const std::string_view current{data->Buf, static_cast<std::size_t>(data->BufTextLen)};
			if (const std::optional<std::string> line =
			        context.console.Recall(context.state.history, step, current))
				Replace(data, *line);
			return 0;
		}
		default: return 0;
	}
}
} // namespace


void DrawConsole(
    Console::Console &console, ConsoleViewState &state, const ThemeSettings &settings, bool *open)
{
	ImGui::SetNextWindowSize({720.0f, 360.0f}, ImGuiCond_FirstUseEver);
	if (!ImGui::Begin("Console", open))
	{
		ImGui::End();
		return;
	}

	// What is read, not written, is set in mono and on the ground a code block has, ringed by the
	// hairline. The input line below is in mono too, whatever the setting: what is typed there is a
	// command, and it is read back a character at a time when it is edited.
	const float fontSizeBase = ImGui::GetStyle().FontSizeBase;
	ImFont *mono = state.monoFace;
	float inputHeight = 0.0f;
	{
		// Measured in the face the input is drawn in, so the lines above it are not crowded out when
		// mono is the taller face of the two, as Hack at 16 px is of Roboto Medium.
		const FontScope inputFont{mono, fontSizeBase};
		inputHeight = ImGui::GetFrameHeightWithSpacing();
	}
	{
		const FontScope linesFont{settings.consoleMono ? mono : nullptr, fontSizeBase};
		if (ImGui::BeginChild(
		        "lines", {0.0f, -inputHeight}, ImGuiChildFlags_Borders,
		        ImGuiWindowFlags_HorizontalScrollbar))
		{
			for (const Console::ConsoleLine &line : console.Lines())
			{
				if (!line.category.empty())
				{
					ImGui::PushStyleColor(ImGuiCol_Text, CategoryColour());
					ImGui::Text("[%s]", line.category.c_str());
					ImGui::PopStyleColor();
					ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
				}
				ImGui::PushStyleColor(ImGuiCol_Text, LineColour(line));
				ImGui::TextUnformatted(line.text.c_str());
				ImGui::PopStyleColor();
			}

			// A reader at the bottom stays there as lines arrive, whatever their height; a scrollbar or
			// the wheel moves the scroll before this reads it, so a reader who scrolled up is left
			// there.
			if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
				ImGui::SetScrollHereY(1.0f);
		}
		ImGui::EndChild();
	}

	InputContext context{console, state};
	constexpr ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue |
	                                      ImGuiInputTextFlags_CallbackCompletion |
	                                      ImGuiInputTextFlags_CallbackHistory;
	if (state.focusInput)
	{
		ImGui::SetKeyboardFocusHere();
		state.focusInput = false;
		state.opening = true;
	}

	// The key that opens the console, whichever it is bound to, is not typed into it, however long it
	// is held.
	state.opening = state.opening && KeyboardKeyDown();
	if (state.opening)
		ImGui::GetIO().InputQueueCharacters.clear();

	// The scope closes before End(): a window's font pushes are inherited by Begin and must be
	// popped before it ends, which ImGui checks (measured: the smoke run asserts "Missing PopFont()"
	// when the pop lands after End, in a build with ImGui's assertions on).
	{
		const FontScope inputFont{mono, fontSizeBase};
		ImGui::SetNextItemWidth(-1.0f);
		if (ImGui::InputText(
		        "##input", state.input.data(), state.input.size(), flags, &OnInput, &context))
		{
			console.Execute(state.input.data());
			state.input.fill('\0');
			state.history = {};

			// Enter takes the focus away; give it back for the next line.
			ImGui::SetKeyboardFocusHere(-1);
		}
	}
	ImGui::End();
}


void DrawDevTools(Console::Console &console, DevToolsState &state, ThemeSettings &settings, bool *open)
{
	ImGui::SetNextWindowSize({240.0f, 0.0f}, ImGuiCond_FirstUseEver);
	if (ImGui::Begin("Dev tools", open, ImGuiWindowFlags_AlwaysAutoResize))
	{
		if (ImGui::Checkbox("Console", &state.showConsole) && state.showConsole)
			state.console.focusInput = true;
		ImGui::Checkbox("ImGui demo", &state.showDemo);
		ImGui::Checkbox("ImGui metrics", &state.showMetrics);
		ImGui::Checkbox("Game UI debugger", &state.showUiDebugger);

		ImGui::SeparatorText("Theme");
		int index = PaletteIndex(settings.palette);
		if (ImGui::Combo("Palette", &index, PaletteItems()) && index >= 0 &&
		    static_cast<std::size_t>(index) < PaletteVariants().size())
			settings.palette = PaletteVariants()[static_cast<std::size_t>(index)];
		ImGui::Checkbox("Console mono", &settings.consoleMono);

		// The design's root font size, which the spacing and the radii go with: a dev on a 4K panel
		// reads the console without squinting, and the whole style stays in proportion. The band is
		// what a developer is offered; `dev.ui_scale` answers to any number, and ApplyTheme keeps the
		// style inside the band a style survives (Theme.cpp measures what happens outside it).
		ImGui::SliderFloat("Scale", &settings.uiScale, 0.75f, 2.0f, "%.2f");
	}
	ImGui::End();

	if (state.showConsole)
		DrawConsole(console, state.console, settings, &state.showConsole);
	if (state.showDemo)
		ImGui::ShowDemoWindow(&state.showDemo);
	if (state.showMetrics)
		ImGui::ShowMetricsWindow(&state.showMetrics);
}
} // namespace Jettison::DevTools
