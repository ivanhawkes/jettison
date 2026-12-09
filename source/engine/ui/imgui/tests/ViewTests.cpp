#include <jettison/devtools/Console.h>
#include <jettison/devtools/Views.h>

#include <doctest/doctest.h>

#include <imgui.h>

#include <string>
#include <vector>

#include <jettison/test/HeadlessImGui.h>

using namespace Jettison::DevTools;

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

	// The window opens with the input focused.
	frame();
	frame();

	// The opening key is filtered out, as it would be typed by the key that opened the console.
	ImGui::GetIO().AddInputCharactersUTF8("`say hi");
	frame();
	Jettison::Test::HeadlessImGui::Key(ImGuiKey_Enter);
	frame();
	Jettison::Test::HeadlessImGui::Release(ImGuiKey_Enter);
	frame();
	CHECK(said == std::vector<std::string>{"hi"});
	CHECK(console.History() == std::vector<std::string>{"say hi"});
	CHECK(std::string{state.input.data()}.empty());

	// Up brings the last line back.
	Jettison::Test::HeadlessImGui::Key(ImGuiKey_UpArrow);
	frame();
	Jettison::Test::HeadlessImGui::Release(ImGuiKey_UpArrow);
	frame();
	CHECK(std::string{state.input.data()} == "say hi");
}
