// GLFW's own record of the device a joystick's slot is, which its interface does not give: compiled into
// GLFW, whose internal header it reads, so a version that keeps it elsewhere fails the build
// (docs/decisions.md, "UI, input and localisation"). Declared where it is called (app/src/GlfwInput.cpp).
#include "internal.h"

const char *jettisonGlfwJoystickPath(int joystick);

// "/dev/input/event<N>" for a slot with a device in it, until GLFW next polls; NULL for an empty slot
// and on a platform whose joysticks have no such path. Main thread only, as GLFW's own are.
const char *jettisonGlfwJoystickPath(int joystick)
{
#if defined(GLFW_BUILD_LINUX_JOYSTICK)
	if (_glfw.joysticks[joystick].connected)
		return _glfw.joysticks[joystick].linjs.path;
#endif
	(void)joystick;
	return NULL;
}
