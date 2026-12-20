#include <jettison/input/ShellActions.h>

#include <jettison/input/InputCode.h>

namespace Jettison::Input
{
ShellActions DefineShellActions(InputSystem &input)
{
	constexpr const char *kShell = "shell";
	constexpr const char *kConsole = "console";
	ShellActions actions;
	actions.toggleUi = input.DefineAction("toggle_ui", ActionType::Button);
	actions.toggleConsole = input.DefineAction("toggle_console", ActionType::Button);
	actions.back = input.DefineAction("back", ActionType::Button);
	actions.toggleDebugDraw = input.DefineAction("toggle_debug_draw", ActionType::Button);
	actions.cycleDebugView = input.DefineAction("cycle_debug_view", ActionType::Button);
	actions.cameraOrbit = input.DefineAction("camera_orbit", ActionType::Vector);
	actions.cameraZoom = input.DefineAction("camera_zoom", ActionType::Axis);
	actions.cameraDrag = input.DefineAction("camera_drag", ActionType::Button);
	actions.cameraLook = input.DefineAction("camera_look", ActionType::Vector);
	actions.cameraNext = input.DefineAction("camera_next", ActionType::Button);
	actions.cameraWheel = input.DefineAction("camera_wheel", ActionType::Vector);
	actions.pick = input.DefineAction("pick", ActionType::Button);
	actions.toggleSaves = input.DefineAction("toggle_saves", ActionType::Button);
	actions.quickSave = input.DefineAction("quicksave", ActionType::Button);
	actions.quickLoad = input.DefineAction("quickload", ActionType::Button);
	input.DefineContext(kShell);
	input.DefineContext(kConsole, true);
	for (const char *context : {kShell, kConsole})
	{
		input.Bind(context, actions.toggleUi, {Keys::F1});
		input.Bind(context, actions.toggleConsole, {Keys::GraveAccent});
		input.Bind(context, actions.back, {Keys::Escape});
	}
	input.Bind(kShell, actions.toggleDebugDraw, {Keys::F2});
	input.Bind(kShell, actions.cycleDebugView, {Keys::F3});
	using Keys::Character;
	input.Bind(kShell, actions.cameraOrbit, {Character('d'), Character('a'), 1.0f, 0.0f, 0});
	input.Bind(kShell, actions.cameraOrbit, {Character('w'), Character('s'), 1.0f, 0.0f, 1});
	input.Bind(kShell, actions.cameraZoom, {Character('e'), Character('q')});
	input.Bind(kShell, actions.cameraDrag, {{Device::MouseButton, 1}});
	input.Bind(kShell, actions.cameraLook, {{Device::MouseAxis, 0}, {}, 1.0f, 0.0f, 0});
	input.Bind(kShell, actions.cameraLook, {{Device::MouseAxis, 1}, {}, 1.0f, 0.0f, 1});
	input.Bind(kShell, actions.cameraNext, {Character('c')});
	input.Bind(kShell, actions.cameraWheel, {{Device::MouseAxis, 3}});
	input.Bind(kShell, actions.pick, {{Device::MouseButton, 0}});
	input.Bind(kShell, actions.toggleSaves, {Character('l')});
	input.Bind(kShell, actions.quickSave, {Keys::F5});
	input.Bind(kShell, actions.quickLoad, {Keys::F9});
	return actions;
}
} // namespace Jettison::Input
