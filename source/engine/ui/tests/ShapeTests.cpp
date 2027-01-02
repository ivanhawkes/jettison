#include <jettison/ui/Amount.h>
#include <jettison/ui/Published.h>
#include <jettison/ui/UiSystem.h>

#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <string>
#include <string_view>

using namespace Jettison;

TEST_CASE(
    "Shapes: a share is an arc, a sweep and a place on a circle, in a game's document and in a mod's")
{
	Ui::RegisterAmountTypes();
	const Test::Scratch scratch{"shape-tests"};
	const Test::LogCapture log{{}, Core::Severity::Warning};
	Vfs::FileSystem files;
	scratch.Put(
	    "mod/ui/a.rml", "<rml><head/><body data-model=\"game\">"
	                    "<p id=\"arc\" data-attr-is=\"health.share | arc(215, 325)\"/>"
	                    "<p id=\"back\" data-attr-is=\"health.share | arc(145, 35, 100, 50)\"/>"
	                    "<p id=\"none\" data-attr-is=\"0 | arc(215, 325)\"/>"
	                    "<p id=\"over\" data-attr-is=\"7 | arc(0, 360)\"/>"
	                    "<p id=\"sweep\" data-attr-is=\"health.share | sweep('#000c')\"/>"
	                    "<p id=\"swept\" data-attr-is=\"0 | sweep('#000c')\"/>"
	                    "<p id=\"whole\" data-attr-is=\"3 | ceil\"/>"
	                    "<p id=\"more\" data-attr-is=\"2.01 | ceil\"/>"
	                    "<p id=\"little\" data-attr-is=\"0.01 | ceil\"/>"
	                    "<p id=\"no\" data-attr-is=\"0 | ceil\"/>"
	                    "<p id=\"first\" data-attr-is=\"0 | along(5, 210, 330, 120)\"/>"
	                    "<p id=\"last\" data-attr-is=\"4 | along(5, 210, 330, 120)\"/>"
	                    "<p id=\"alone\" data-attr-is=\"0 | along(1, 210, 330, 120)\"/>"
	                    "</body></rml>");
	scratch.Put(
	    "mod/ui/b.rml",
	    "<rml><head/><body data-model=\"game\"><p data-attr-is=\"1 | arc(2)\"/></body></rml>");
	files.AddMount({"mod", scratch.Path("mod"), false});
	Ui::Amount health{.now = 25.0, .most = 100.0};
	Ui::Published published;
	published.Bind("health", &health, "What is left of the player");
	Ui::UiSystem ui{files, 640, 480};
	ui.Publish(published);
	const Ui::ModHandle mod = ui.AddMod({"copper", 0, {}});
	const Ui::DocumentHandle panel = ui.OpenPanel(mod, "ui/a.rml");
	ui.Update(0.0);
	const auto is = [&](std::string_view id) { return ui.ElementAttribute(panel, id, "is"); };

	CHECK(
	    is("arc") == "conic-gradient(from 215.000deg at 50.000% 50.000%, #ffff 0deg, #ffff 27.500deg, "
	                 "#fff0 27.500deg)");
	CHECK(
	    is("back") == "conic-gradient(from 117.500deg at 100.000% 50.000%, #ffff 0deg, #ffff "
	                  "27.500deg, #fff0 27.500deg)");
	CHECK(
	    is("none") == "conic-gradient(from 215.000deg at 50.000% 50.000%, #ffff 0deg, #ffff 0.000deg, "
	                  "#fff0 0.000deg)");
	CHECK(
	    is("over") == "conic-gradient(from 0.000deg at 50.000% 50.000%, #ffff 0deg, #ffff 360.000deg, "
	                  "#fff0 360.000deg)");
	CHECK(is("sweep") == "conic-gradient(#0000 0deg, #0000 270.000deg, #000c 270.000deg)");
	CHECK(is("swept") == "none");
	CHECK(is("whole") == "3");
	CHECK(is("more") == "3");
	CHECK(is("little") == "1");
	CHECK(is("no") == "0");
	CHECK(is("first") == "rotate(210.000deg) translateY(-120.000dp) rotate(-210.000deg)");
	CHECK(is("last") == "rotate(330.000deg) translateY(-120.000dp) rotate(-330.000deg)");
	CHECK(is("alone") == "rotate(270.000deg) translateY(-120.000dp) rotate(-270.000deg)");
	CHECK(ui.Problems() == 0);

	ui.OpenPanel(mod, "ui/b.rml");
	CHECK(ui.Problems() > 0);
	CHECK(log.Contains("It is written share | arc(from, to), in degrees clockwise from the top"));
}
