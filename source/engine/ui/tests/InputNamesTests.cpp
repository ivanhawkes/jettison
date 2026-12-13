#include <jettison/ui/InputNames.h>

#include <jettison/input/Actions.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/test/Scratch.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>

#include <doctest/doctest.h>

#include <array>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison;
using Input::ActionType;
using Input::Device;
using Input::InputCode;

namespace
{
constexpr std::array<std::string_view, 4> kLanguages{"en", "fr", "de", "ja"};
constexpr InputCode kPadA{Device::GamepadButton, 0};
constexpr InputCode kPadLeftY{Device::GamepadAxis, 1};
constexpr InputCode kMouseX{Device::MouseAxis, 0};

struct Row
{
	std::string action;
	std::string way;
};

struct Rows
{
	std::vector<Row> rows;
};


void RegisterRows()
{
	static const bool registered = []
	{
		Reflect::RegisterType<Row>("InputNamesTests.Row")
		    .Field<&Row::action>("action")
		    .Field<&Row::way>("way");
		Reflect::RegisterType<Rows>("InputNamesTests.Rows").Field<&Rows::rows>("rows");
		return true;
	}();
	(void)registered;
}

// A pilot's actions on the keyboard, the mouse and a gamepad, and a UI over the engine's assets.
class Fixture : public Test::Scratch
{
  public:
	Fixture() : Test::Scratch{"input-names-tests"}
	{
		files.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
		std::filesystem::create_directories(Path("base"));
		files.AddMount({"base", Path("base"), false});
		input.DefineContext("helm");
		input.DefineContext("menu");
		input.Bind("helm", dock, {Input::Keys::Character('g')});
		input.Bind("helm", dock, {kPadA});
		input.Bind("helm", lift, {Input::Keys::Character('r'), Input::Keys::Character('f')});
		input.Bind("helm", lift, {.input = kPadLeftY, .scale = -1.0f});
		input.Bind("helm", look, {.input = kMouseX});
		input.Bind("helm", look, {.input = Input::Keys::Up, .component = 1});
		input.Bind("menu", pick, {kPadA});
		input.PushContext("helm");
	}


	// A document of the body, read but not drawn, which would want a font.
	Ui::DocumentHandle Open(Ui::UiSystem &ui, std::string_view body, std::string_view model = "")
	{
		Put("base/ui/keys.rml",
		    std::format(
		        "<rml><head><link type=\"text/rcss\" "
		        "href=\"base.rcss\"/></head><body{}><div style=\"display: none\">{}</div></body></rml>",
		        model.empty() ? "" : std::format(" data-model=\"{}\"", model), body));
		const Ui::DocumentHandle document = ui.LoadDocument("ui/keys.rml");
		ui.Show(document);
		ui.Update(0.0);
		return document;
	}


	void Press(InputCode code)
	{
		for (const bool down : {false, true, false})
		{
			input.SetButton(code, down);
			input.Poll();
		}
	}

	Vfs::FileSystem files;
	Input::InputSystem input;
	Input::ActionId dock = input.DefineAction("dock", ActionType::Button);
	Input::ActionId lift = input.DefineAction("lift", ActionType::Axis);
	Input::ActionId look = input.DefineAction("look", ActionType::Vector);
	Input::ActionId pick = input.DefineAction("pick", ActionType::Button);
};


std::string TextOf(Ui::UiSystem &ui, std::string_view id)
{
	const Rml::Element *pElement = ui.Context().GetDocument(0)->GetElementById(Rml::String{id});
	REQUIRE(pElement != nullptr);
	return pElement->GetInnerRML();
}
} // namespace


TEST_CASE("InputNames: every input the settings name has a name in every language the engine ships")
{
	Fixture fixture;
	Ui::UiSystem ui{fixture.files, 400, 300};
	for (const std::string_view language : kLanguages)
	{
		CAPTURE(language);
		ui.SetLanguage(language);
		const std::string unnamed = ui.Strings().Format("input.numbered", 0);
		const std::string numbered = unnamed.substr(0, unnamed.size() - 1);
		const auto check = [&](InputCode code)
		{
			const std::string setting = Input::FormatInput(code);
			CAPTURE(setting);
			if (setting.find('#') != std::string::npos)
				return;
			for (const int direction : {1, -1})
			{
				const std::string name = Ui::InputName(ui.Strings(), {code, direction});
				CHECK_FALSE(name.empty());
				CHECK_FALSE(name.starts_with(numbered));
			}
		};
		constexpr int kLastKey = 348;
		for (int code = 0; code <= kLastKey; ++code)
			for (const Device device :
			     {Device::Keyboard, Device::MouseButton, Device::MouseAxis, Device::GamepadButton,
			      Device::GamepadAxis})
				check({device, code});
	}
	ui.SetLanguage("en");
	const Ui::StringTable &strings = ui.Strings();
	CHECK(Ui::InputName(strings, {Input::Keys::Character('w'), 1}) == "W");
	CHECK(Ui::InputName(strings, {Input::Keys::F3, 1}) == "F3");
	CHECK(Ui::InputName(strings, {{Device::Keyboard, 327}, 1}) == "Keypad 7");
	CHECK(Ui::InputName(strings, {{Device::MouseButton, 3}, 1}) == "Mouse button 4");
	CHECK(Ui::InputName(strings, {{Device::MouseAxis, 3}, -1}) == "Wheel down");
	CHECK(Ui::InputName(strings, {Input::Joysticks::Axis(1, 2), 1}) == "Joystick 2 axis 2");
	CHECK(ui.Problems() == 0);
}


TEST_CASE("InputNames: a key in a string is the input its action is on, in each language, live")
{
	Fixture fixture;
	for (const std::string_view language : kLanguages)
		fixture.Put(
		    std::format("base/strings/{}/keys.yaml", language),
		    std::format("version: 1\nkeys:\n  dock: '{}: <key action=\"helm.dock\"/>!'\n", language));
	Ui::UiSystem ui{fixture.files, 400, 300};
	ui.SetInput(fixture.input);
	ui.SetLanguage("en");
	(void)fixture.Open(
	    ui, "<p id=\"text\">[[keys.dock]]</p><p><key id=\"up\" action=\"helm.lift\"/>"
	        "<key id=\"down\" action=\"helm.lift\" way=\"-\"/><key id=\"x\" action=\"helm.look\"/>"
	        "<key id=\"y\" action=\"helm.look\" component=\"y\"/>"
	        "<key id=\"pick\" action=\"menu.pick\"/></p>");
	CHECK(TextOf(ui, "text") == "en: <key action=\"helm.dock\">G</key>!");
	CHECK(TextOf(ui, "up") == "R");
	CHECK(TextOf(ui, "down") == "F");
	CHECK(TextOf(ui, "x") == "Mouse right");
	CHECK(TextOf(ui, "y") == "Up arrow");

	// On the gamepad alone, so its name there, whatever is in hand.
	CHECK(TextOf(ui, "pick") == "A / Cross");

	// Remapped, reset, on nothing, and on the gamepad once the player has picked it up.
	const auto shown = [&ui](std::string_view id)
	{
		ui.Update(0.0);
		return TextOf(ui, id);
	};
	fixture.input.Rebind("helm", fixture.dock, {{Input::Keys::Space}});
	CHECK(shown("text") == "en: <key action=\"helm.dock\">Space</key>!");
	fixture.input.Rebind("helm", fixture.dock, {});
	CHECK(shown("text") == "en: <key action=\"helm.dock\">not set</key>!");
	fixture.input.ResetBindings("helm", fixture.dock);
	CHECK(shown("text") == "en: <key action=\"helm.dock\">G</key>!");
	fixture.Press(kPadA);
	CHECK(shown("text") == "en: <key action=\"helm.dock\">A / Cross</key>!");
	CHECK(shown("up") == "Left stick up");
	CHECK(shown("down") == "Left stick down");
	CHECK(shown("x") == "Mouse right");
	CHECK(ui.KeyName("helm.lift", "-") == "Left stick down");
	fixture.Press(Input::Keys::Character('g'));
	CHECK(shown("down") == "F");

	for (const std::string_view language : kLanguages)
	{
		CAPTURE(language);
		ui.SetLanguage(language);
		ui.Update(0.0);
		CHECK(
		    ui.Context().GetDocument(0)->GetElementById("text")->GetInnerRML() ==
		    std::format("{}: <key action=\"helm.dock\">G</key>!", language));
		CHECK(TextOf(ui, "y") == Ui::InputName(ui.Strings(), {Input::Keys::Up, 1}));
	}
	CHECK(ui.Problems() == 0);
}


TEST_CASE("InputNames: a key is written again only when a binding or the device in hand changes")
{
	Fixture fixture;
	Ui::UiSystem ui{fixture.files, 400, 300};
	ui.SetInput(fixture.input);
	ui.SetLanguage("en");
	(void)fixture.Open(ui, "<key id=\"dock\" action=\"helm.dock\"/>");

	// What a test writes into it stays, so no frame wrote it since.
	ui.Context().GetDocument(0)->GetElementById("dock")->SetInnerRML("untouched");
	for (int frame = 0; frame < 3; ++frame)
	{
		fixture.input.AddAxisDelta(kMouseX, 5.0f);
		fixture.Press(Input::Keys::Character('g'));
		ui.Update(0.0);
	}
	CHECK(TextOf(ui, "dock") == "untouched");
	fixture.input.Rebind("helm", fixture.lift, {});
	ui.Update(0.0);
	CHECK(TextOf(ui, "dock") == "G");
}


TEST_CASE("InputNames: a key's action may be bound by a data model, in each row of a table")
{
	RegisterRows();
	Fixture fixture;
	Rows rows{{{"helm.dock", "+"}, {"helm.lift", "-"}}};
	Ui::UiSystem ui{fixture.files, 400, 300};
	ui.SetInput(fixture.input);
	ui.SetLanguage("en");
	Ui::DataModel &model = ui.CreateDataModel("rows");
	model.Bind("screen", &rows);
	(void)fixture.Open(
	    ui,
	    "<p data-for=\"row, i : screen.rows\"><key data-attr-id=\"'key-' + i\" "
	    "data-attr-action=\"row.action\" data-attr-way=\"row.way\"/></p>",
	    "rows");
	CHECK(TextOf(ui, "key-0") == "G");
	CHECK(TextOf(ui, "key-1") == "F");
	rows.rows[0] = {"helm.lift", "+"};
	model.Changed("screen");
	ui.Update(0.0);
	CHECK(TextOf(ui, "key-0") == "R");
	CHECK(ui.Problems() == 0);
}


TEST_CASE("InputNames: a key of no action is a problem, counted once, and shows what it was given")
{
	Fixture fixture;
	Ui::UiSystem ui{fixture.files, 400, 300};
	ui.SetLanguage("en");

	// With no input system there is nothing to hold it to.
	CHECK(ui.KeyName("helm.dokc") == "helm.dokc");
	CHECK(ui.Problems() == 0);
	ui.SetInput(fixture.input);
	(void)fixture.Open(
	    ui, "<key id=\"one\" action=\"helm.dokc\"/><key id=\"two\" action=\"helm.dokc\"/>");
	CHECK(TextOf(ui, "one") == "helm.dokc");
	CHECK(ui.Problems() == 1);
	fixture.input.Rebind("helm", fixture.dock, {});
	ui.Update(0.0);
	CHECK(ui.Problems() == 1);

	// Another context's action, a context there is not, no context, and an axis or a way it has not.
	CHECK(ui.KeyName("menu.dock") == "menu.dock");
	CHECK(ui.KeyName("helmet.dock") == "helmet.dock");
	CHECK(ui.KeyName("dock") == "dock");
	CHECK(ui.KeyName("helm.lift", "+", "y") == "helm.lift");
	CHECK(ui.KeyName("helm.lift", "up") == "helm.lift");
	CHECK(ui.Problems() == 6);
}
