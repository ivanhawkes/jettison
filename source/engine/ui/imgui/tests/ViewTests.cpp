#include <jettison/console/Console.h>
#include <jettison/devtools/Views.h>

#include <doctest/doctest.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <string>
#include <string_view>
#include <vector>

#include <jettison/test/HeadlessImGui.h>

using namespace Jettison::DevTools;
using Jettison::Console::Console;

TEST_CASE("Views: the dev tools and every tool they open draw a frame")
{
	Jettison::Test::HeadlessImGui imgui;
	Console console;
	console.Print("hello");
	DevToolsState state;
	ThemeSettings theme;
	state.showConsole = true;
	state.showDemo = true;
	state.showMetrics = true;
	bool open = true;
	for (int frame = 0; frame < 3; ++frame)
		imgui.Frame([&] { DrawDevTools(console, state, theme, &open); });
	CHECK(open);
	CHECK(state.showConsole);
	CHECK(ImGui::GetDrawData()->CmdListsCount > 0);
}


TEST_CASE("Views: a line typed into the console window and entered is executed")
{
	Jettison::Test::HeadlessImGui imgui;
	Console console;
	std::vector<std::string> said;
	console.RegisterCommand(
	    "say", "Says the words", [&](Console &, std::span<const std::string> words)
	    { said.assign(words.begin(), words.end()); });
	ConsoleViewState state;
	ThemeSettings theme;
	bool open = true;
	const auto frame = [&] { imgui.Frame([&] { DrawConsole(console, state, theme, &open); }); };

	// The window opens with the input focused, and what the key that opened it types is not the
	// input's, held or let go.
	Jettison::Test::HeadlessImGui::Key(ImGuiKey_GraveAccent);
	ImGui::GetIO().AddInputCharactersUTF8("`");
	frame();
	frame();
	ImGui::GetIO().AddInputCharactersUTF8("`");
	frame();
	Jettison::Test::HeadlessImGui::Release(ImGuiKey_GraveAccent);
	frame();
	CHECK(std::string{state.input.data()}.empty());

	// The same character pasted or typed into it since is.
	ImGui::GetIO().AddInputCharactersUTF8("say `hi`");
	frame();
	Jettison::Test::HeadlessImGui::Key(ImGuiKey_Enter);
	frame();
	Jettison::Test::HeadlessImGui::Release(ImGuiKey_Enter);
	frame();
	CHECK(said == std::vector<std::string>{"`hi`"});
	CHECK(console.History() == std::vector<std::string>{"say `hi`"});
	CHECK(std::string{state.input.data()}.empty());

	// Up brings the last line back.
	Jettison::Test::HeadlessImGui::Key(ImGuiKey_UpArrow);
	frame();
	Jettison::Test::HeadlessImGui::Release(ImGuiKey_UpArrow);
	frame();
	CHECK(std::string{state.input.data()} == "say `hi`");
}


TEST_CASE("Views: a full console keeps following its newest line when a line of several rows arrives")
{
	Jettison::Test::HeadlessImGui imgui;
	Console console{50};
	for (int line = 0; line < 50; ++line)
		console.Print(std::to_string(line));
	ConsoleViewState state;
	ThemeSettings theme;
	bool open = true;
	const auto frames = [&]
	{
		for (int frame = 0; frame < 3; ++frame)
			imgui.Frame([&] { DrawConsole(console, state, theme, &open); });
	};
	const auto lines = []() -> const ImGuiWindow *
	{
		for (const ImGuiWindow *window : ImGui::GetCurrentContext()->Windows)
			if (std::string_view{window->Name}.find("/lines") != std::string_view::npos)
				return window;
		return nullptr;
	};
	frames();
	REQUIRE(lines() != nullptr);
	REQUIRE(lines()->ScrollMax.y > 0.0f);
	CHECK(lines()->Scroll.y == lines()->ScrollMax.y);

	// A full console's count of lines no longer changes, and a line of three rows makes it taller.
	const float shorter = lines()->ScrollMax.y;
	console.Print("one\ntwo\nthree");
	frames();
	CHECK(lines()->ScrollMax.y > shorter);
	CHECK(lines()->Scroll.y == lines()->ScrollMax.y);
	for (int line = 0; line < 10; ++line)
		console.Print(std::to_string(line));
	frames();
	CHECK(lines()->Scroll.y == lines()->ScrollMax.y);
}
