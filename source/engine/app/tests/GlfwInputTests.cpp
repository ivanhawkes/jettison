#include "GlfwInput.h"

#include <doctest/doctest.h>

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
