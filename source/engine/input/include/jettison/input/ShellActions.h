#pragma once

#include <jettison/input/Actions.h>

namespace Jettison::Input
{
// The app shell's own actions (docs/ui.md, "The shell's actions"). Here rather than with the shell, so
// a game's suites hold their bindings to the shell's with no window or renderer built.
struct ShellActions
{
	ActionId toggleUi;
	ActionId toggleConsole;
	ActionId back;
	ActionId toggleDebugDraw;

	// The next debug view (Render::NextDebugView).
	ActionId cycleDebugView;

	// The orbit camera: the keys turn it and zoom it, a drag and the wheel do too, and the last moves
	// it to the next target.
	ActionId cameraOrbit;
	ActionId cameraZoom;
	ActionId cameraDrag;
	ActionId cameraLook;
	ActionId cameraWheel;
	ActionId cameraNext;

	// The saved games, shown and hidden, and the quick save's two.
	ActionId toggleSaves;
	ActionId quickSave;
	ActionId quickLoad;

	// What is under the cursor, picked.
	ActionId pick;
};

// Defines them in the contexts "shell" and the opaque "console", which binds the three that work while
// it is open, on their defaults. Pushes neither context.
ShellActions DefineShellActions(InputSystem &input);
} // namespace Jettison::Input
