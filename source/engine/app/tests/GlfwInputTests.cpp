#include "GlfwInput.h"

#include <RmlUi/Core/Context.h>
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include <jettison/test/Scratch.h>
#include <jettison/ui/DataModel.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>

using namespace Jettison;
using namespace Rml::Input;


// GLFW's numbers are written out: the suite does not include GLFW.
TEST_CASE(
    "GlfwInput: a key GLFW numbers is RmlUi's of the same name, and one RmlUi does not read is none")
{
	CHECK(App::RmlKey('A') == KI_A);
	CHECK(App::RmlKey('Z') == KI_Z);
	CHECK(App::RmlKey('7') == KI_7);
	CHECK(App::RmlKey(290) == KI_F1);
	CHECK(App::RmlKey(301) == KI_F12);
	CHECK(App::RmlKey(256) == KI_ESCAPE);
	CHECK(App::RmlKey(257) == KI_RETURN);
	CHECK(App::RmlKey(259) == KI_BACK);
	CHECK(App::RmlKey(335) == KI_NUMPADENTER);
	CHECK(App::RmlKey(346) == KI_RMENU);
	CHECK(App::RmlKey(302) == KI_UNKNOWN);
	CHECK(App::RmlKey(348) == KI_UNKNOWN);
}


TEST_CASE("GlfwInput: a click is the element's the cursor was over then, not where it went after")
{
	const Test::Scratch scratch{"glfw-input-tests"};
	scratch.Put(
	    "ui/pair.rml",
	    "<rml><head><style>button { display: block; position: absolute; top: 0px; width: 100px;"
	    " height: 50px; } #a { left: 0px; } #b { left: 200px; }</style></head>"
	    "<body data-model=\"pair\"><button id=\"a\" data-event-click=\"press('a')\"/>"
	    "<button id=\"b\" data-event-click=\"press('b')\"/></body></rml>");
	Vfs::FileSystem files;
	files.AddMount({"scratch", scratch.Directory(), false});
	Ui::UiSystem ui{files, 640, 480};
	std::vector<std::string> pressed;
	ui.CreateDataModel("pair").BindEvent(
	    "press", [&pressed](const Rml::VariantList &arguments)
	    { pressed.push_back(arguments[0].Get<std::string>()); });
	ui.Show(ui.LoadDocument("ui/pair.rml"));
	ui.Update(0.0);
	Rml::Context &context = ui.Context();
	const auto button = [](bool down, glm::dvec2 cursor)
	{
		App::WindowEvent event;
		event.kind = App::WindowEvent::Kind::MouseButton;
		event.pressed = down;
		event.cursor = cursor;
		return event;
	};
	const glm::dvec2 unscaled{1.0};

	// Pressed and released over A, then moved to B before the frame read them: A's.
	for (const App::WindowEvent &event : {button(true, {50, 25}), button(false, {50, 25})})
		App::FeedRml(context, event, false, unscaled);
	context.ProcessMouseMove(250, 25, 0);
	ui.Update(0.1);
	CHECK(pressed == std::vector<std::string>{"a"});

	// Pressed over A and released over B: neither's.
	for (const App::WindowEvent &event : {button(true, {50, 25}), button(false, {250, 25})})
		App::FeedRml(context, event, false, unscaled);
	ui.Update(0.2);
	CHECK(pressed == std::vector<std::string>{"a"});

	// A window half the frame's size: the cursor is scaled to the frame's pixels.
	for (const App::WindowEvent &event : {button(true, {125, 12}), button(false, {125, 12})})
		App::FeedRml(context, event, false, glm::dvec2{2.0});
	ui.Update(0.3);
	CHECK(pressed == std::vector<std::string>{"a", "b"});
}
