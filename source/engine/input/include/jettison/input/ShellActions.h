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

	// The next debug view, then each overlay by itself (App::ViewList::Step).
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

	// The screen of the player's mods, shown and hidden.
	ActionId toggleMods;

	// What is under the cursor, picked.
	ActionId pick;

	// The keyboard to the front window of a mod's that waits for it, and back to the game.
	ActionId takeWindow;

	// While a mod's window has the keyboard, a gamepad's way about it: the arrows, choosing, the next
	// field and the one before, and closing it.
	ActionId windowUp;
	ActionId windowDown;
	ActionId windowLeft;
	ActionId windowRight;
	ActionId windowChoose;
	ActionId windowNext;
	ActionId windowPrevious;
	ActionId windowClose;

	// Arranging the HUD's panels begun and ended, and while it is: the chosen one moved, or sized while
	// the second is held, hidden or shown, and put back. windowNext and windowPrevious choose another,
	// and windowClose ends it.
	ActionId arrange;
	ActionId arrangeMove;
	ActionId arrangeSize;
	ActionId arrangeHide;
	ActionId arrangePutBack;
};

// Defines them on their defaults, after the mods' context (kModContext), in the context "shell" and in
// three opaque ones, "windows", while a mod's window has the keyboard, "arranging", while the HUD's
// panels are arranged, and "console", which each bind those that work while they are up. Pushes none of
// the four.
ShellActions DefineShellActions(InputSystem &input);
} // namespace Jettison::Input
