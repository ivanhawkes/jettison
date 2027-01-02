#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/core/Handle.h>
#include <jettison/render/Screen.h>
#include <jettison/ui/DataModel.h>
#include <jettison/ui/PanelPlace.h>
#include <jettison/ui/StringTable.h>

#include <RmlUi/Core/Input.h>

namespace Rml
{
class Context;
}
namespace Jettison::Input
{
class InputSystem;
}
namespace Jettison::Render
{
class Overlay;
}
namespace Jettison::Resource
{
class ResourceManager;
}
namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Ui
{
// A document the UI has loaded; a handle to one closed names nothing.
using DocumentHandle = Core::Handle<struct DocumentTag>;

// A mod that has screens of its own (UiSystem::AddMod), for as long as the UI.
using ModHandle = Core::Handle<struct ModTag>;

class Published;
class ValueModel;

// Whose files a mod's documents are read from: the mod's own mount, over the mounts beneath that any
// mod may read, the engine's and the game's, by their indices in Vfs::FileSystem::Mounts.
struct ModFiles
{
	std::string name;
	std::size_t mount{0};
	std::vector<std::size_t> beneath;
};

// A panel of the HUD as it stands (UiSystem::Panel).
struct PanelInfo
{
	// As ShownDocuments names it, and its document's title, in the player's language.
	std::string path;
	std::string title;

	// What it covers, or would if the player had not hidden it.
	FrameBox box;
	PanelPlace place;

	// Whether its owner shows it, though the player may have hidden it.
	bool shown{false};
};

// A rule of a document's that is wrong and does nothing (docs/ui.md, "Rules in a document").
struct RefusedRule
{
	// "ui/wings/wings.rml, line 14, data-rule-low"
	std::string place;
	std::string why;

	bool operator==(const RefusedRule &) const = default;
};

namespace Detail
{
class UiState;
struct Surface;
} // namespace Detail

// An element of a document that a person could read or use, for a program with no picture of it
// (UiSystem::Elements).
struct ElementInfo
{
	// Its id. For one with none, or with one that an element before it has, the way to it from the
	// nearest it is in that has a name of its own, counted from 1 among those of its tag:
	// rows/tr[3]/td[2]/button[1].
	std::string name;

	// Its tag, or an input's type.
	std::string kind;

	// All that is written in it, with a space between its parts.
	std::string text;

	// A control's, on or off for a box to tick. A password's is never told.
	std::optional<std::string> value;

	// Whether a press does something now, for what is made to be pressed.
	std::optional<bool> enabled;

	// Set where it is marked as the one in use of several (base.rcss's button.chosen), and for a
	// tabset's tab in use.
	std::optional<bool> chosen;
};

// The desktop's clipboard, which a focused text field's Ctrl+V reads and Ctrl+C and Ctrl+X write, so a
// player pastes a key or a token from elsewhere. Called on the main thread.
struct Clipboard
{
	std::function<std::string()> read;
	std::function<void(const std::string &)> write;
};

// The game UI (docs/ui.md): RmlUi, with what RmlUi cannot keep by itself. Documents, stylesheets,
// templates, fonts and images are read through the VFS, so a mod's mount over the base restyles a
// screen by shadowing its stylesheet. What it draws goes into a Render::Overlay, which the renderer
// draws over the tonemapped scene and under the dev tools; the dev tools and the console stay on ImGui.
// Documents read the game's data through data models (DataModel.h), bound to presentation's copies of
// the simulation's snapshots.
//
// RmlUi is one library-wide instance, so there is one UiSystem at a time in a process; a second
// throws std::logic_error. Main thread only. Its messages go to the log under the "ui" category, and
// the warnings and errors among them are counted (Problems), which the smoke test holds at none.
class UiSystem
{
  public:
	// In the place of a screen, for the game's documents that are drawn behind every mod's windows and
	// panels: what stands in for the scene in a game played on a document. They have the mouse where no
	// other has it, and never the keyboard, and an image of a screen is not for them (NameScreen).
	static constexpr Scene::ScreenHandle kBehindMods{.index = 0xffffffffu, .generation = 1};

	// A UI over a frame of that size in pixels. The file system outlives it, and so does the resource
	// manager, which reads and decodes a document's images on its I/O worker: an image is laid out at
	// once by the size its header gives, and its element draws without it until it is there; one whose
	// file has changed size by then has its documents read again. The manager is given the loader of
	// them, so it serves one UI; with none, a test's, they are decoded on the main thread as the
	// document lays out. Throws std::logic_error for a manager that has served a UI already.
	UiSystem(
	    const Vfs::FileSystem &files, int width, int height,
	    Resource::ResourceManager *pResources = nullptr);

	~UiSystem();

	UiSystem(const UiSystem &) = delete;

	UiSystem &operator=(const UiSystem &) = delete;

	// A TrueType or OpenType face by virtual path, under the family name the file gives; a fallback
	// face is searched, in the order loaded, for a glyph no other face has. Throws std::runtime_error
	// naming the file for one that is missing or that FreeType cannot read. Once a face is loaded, a
	// character in a document's text that no face has is logged, once, and counted a problem.
	void LoadFont(std::string_view virtualPath, bool fallback = false);

	// Every TrueType and OpenType file under the directory whose topmost file is in the mount of that
	// index or one above it, as a fallback face, in path order: the faces a game or a mod supplies for
	// the scripts the engine's fonts lack, loaded after the engine's. Returns how many; throws as
	// LoadFont does.
	std::size_t LoadFallbackFonts(std::string_view virtualDirectory, std::size_t firstMount);

	// The theme the stylesheets' @media (theme: <name>) blocks are matched against: one at a time, the
	// one before it deactivated, and none for an empty name. Documents open are styled again on the
	// next Update. The shell sets the dev tools' palette's name (ui/base.rcss has a block for each
	// palette but Mocha, which its plain rules are).
	void SetTheme(std::string_view theme);

	// A screen in the world of that size in pixels (docs/ui.md, "A document on a screen"), blank until
	// a document is shown on it. Throws std::invalid_argument for a side that is not 1 to
	// Render::kMaxScreenSize, and std::runtime_error past Render::kMaxScreens.
	Scene::ScreenHandle CreateScreen(int width, int height);

	// Its documents are closed and its data models go with it, so not from an event of one of them.
	// Does nothing for one already gone.
	void DestroyScreen(Scene::ScreenHandle screen);

	// The frame's documents show the screen where they have <img src="screen:<name>">, as it is each
	// frame, from now on, whether they are open yet or not; nothing for null, or once it is destroyed.
	// Throws std::logic_error for a screen that is gone.
	void NameScreen(std::string_view name, Scene::ScreenHandle screen);

	// The screens there are, for the renderer, as the last Update left them; the overlays they point to
	// last as long as the UI.
	std::vector<Render::ScreenSource> Screens() const;

	// A data model, which every document of the frame's UI, or of the screen, that names it
	// (data-model="market") reads: two screens that show the same values each have a model of their
	// own, bound to them. Before the documents that read it are loaded; throws std::logic_error for a
	// name already made there, or a screen that is gone.
	DataModel &CreateDataModel(std::string_view name, Scene::ScreenHandle screen = {});

	// The language the documents are read in and the game's code formats its text in (StringTable),
	// its tables read through the file system. Documents already open are read again, each keeping
	// its handle and whether it is shown, since RmlUi translates a document's text as it reads it.
	// Throws as StringTable::Load does, or std::runtime_error naming a document that does not load
	// again, and the language and every document before it stay. Until it is called the
	// table is empty, and every [[key]] reads as its key.
	void SetLanguage(std::string_view language);

	const StringTable &Strings() const;

	// Loads a document, hidden, for the frame or for a screen. Throws std::runtime_error naming it for
	// one that is missing or that RmlUi cannot parse, and std::logic_error for a screen that is gone.
	DocumentHandle LoadDocument(std::string_view virtualPath, Scene::ScreenHandle screen = {});

	// A mod's screens are kept apart from the game's and from each other's (docs/ui.md, "A mod's own
	// screens"): each mod has a context of its own under the frame's documents, sees no data model but
	// its scripts', and reads no file but its own, the engine's and the game's. Throws
	// std::invalid_argument for a name that cannot be part of an address, or that another mod has.
	ModHandle AddMod(ModFiles mod);

	// What every mod's documents may read as the data model kPublishedModel, which outlives the UI.
	// Before the first AddMod; throws std::logic_error after it, or a second time.
	void Publish(Published &values);

	// A mod's value that every mod's documents may read from now on, of the data model kSharedModel, by
	// the name: a copy, which one given later takes the place of. Throws std::logic_error for a name a
	// document could not say and a type DataModel::Bind refuses, and std::invalid_argument for another
	// type than the name has.
	void Share(std::string_view name, const entt::meta_any &value);

	// The value under the name as one never set: empty, and 0.
	void Unshare(std::string_view name);

	// The mod's values under that name, for its documents to read by data-model, made the first time
	// and kept as long as the UI. Throws std::invalid_argument for kPublishedModel and kSharedModel.
	ValueModel &Values(ModHandle mod, std::string_view name);

	// Loads a document of the mod's and shows it: over the game and under the frame's documents, or on
	// a screen the game has given for it, which must hold nothing of the game's or of another mod's.
	// One over the game that takes the keyboard has it at once, in the field with autofocus; one that
	// does not is shown and waits (TakeKeyboard). Throws std::runtime_error for one that does not load,
	// and std::invalid_argument for a screen that is not free.
	DocumentHandle OpenDocument(
	    ModHandle mod, std::string_view virtualPath, bool takesKeyboard,
	    Scene::ScreenHandle screen = {});

	// Loads a document of the mod's and shows it as a panel of the HUD (docs/ui.md, "Panels on the
	// HUD"): under every window, and with neither the mouse nor the keyboard, ever. PlacePanel says
	// where. Throws std::runtime_error for one that does not load.
	DocumentHandle OpenPanel(ModHandle mod, std::string_view virtualPath);

	// The document, a mod's panel or one of the frame's that its game lets the player arrange, is a
	// panel from now on, and stands there: its body's box, held within PanelRoom at every size of the
	// frame and of itself. One hidden stays so whoever shows it, and takes no mouse. Does nothing for
	// one closed.
	void PlacePanel(DocumentHandle document, const PanelPlace &place);

	// Where panels may stand, as shares of the frame from its top left: all of it, until this is
	// called.
	void SetPanelRoom(const FrameBox &shares);

	// The same in the frame's pixels.
	FrameBox PanelRoom() const;

	// The rules of the mod's documents that are left out, as they were last read.
	std::vector<RefusedRule> RefusedRules(ModHandle mod) const;

	// What plays the sound of a rule as it turns on, by virtual path, once a frame for each sound: none
	// is heard until it is set.
	void SetSounds(std::function<void(const std::string &virtualPath)> play);

	// As the last Update left it; nothing for a document that is no panel, or is closed.
	std::optional<PanelInfo> Panel(DocumentHandle document) const;

	// Whether the handle's document is still there: closed, gone with its screen, or closed by the UI
	// for making more elements than a mod's may.
	bool IsOpen(DocumentHandle document) const;

	// The mods' documents shown over the game, the front one first: the mod the player last pressed in,
	// and the last it opened.
	std::vector<DocumentHandle> ModDocuments() const;

	// What a document of the frame's or of a mod's over it covers: itself where it takes the mouse, or
	// what is in it that does. Nothing for one that is closed.
	std::optional<FrameBox> Bounds(DocumentHandle document) const;

	// The keyboard passes to the front one of the mods' documents, or to the one named, which comes to
	// the front. False where there is no such one.
	bool TakeKeyboard(DocumentHandle document = {});

	void ReturnKeyboard();

	// Whether a mod's documents have the keyboard: the game hears no key then but the shell's own.
	bool ModHasKeyboard() const;

	// Rises as the keyboard passes from one to another. What is held as it does is let go for both, by
	// whoever feeds the keys, until it is pressed anew (App::GivenToUi, Input::InputSystem::Withhold).
	std::uint64_t KeyboardPasses() const;

	// Do nothing for a handle to a document that is closed. A document of the frame's shown takes the
	// keyboard back from a mod's.
	void Show(DocumentHandle document);

	void Hide(DocumentHandle document);

	void Close(DocumentHandle document);

	// Reads every open document again, each keeping its handle and whether it is shown, when a file
	// RmlUi has read for one has changed since (its document, a stylesheet or its patch, a template),
	// or another mount's file now shadows it: for a UI author iterating, in development, as the
	// resource manager reloads a file. The data models stay as they are, so a document read again
	// reads the values and raises the events it did before. A document that no longer loads stays as
	// it was, logged, and is tried again once a file changes again. Returns how many were read again.
	std::size_t ReloadChanged();

	// RmlUi's debugger over the documents: its menu, an element's styles, the event log and the data
	// models, drawn into the overlay with them. Made the first time it is shown, so a run that never
	// shows it draws and reads nothing of it.
	void ShowDebugger(bool shown);

	bool IsShown(DocumentHandle document) const;

	std::size_t OpenDocuments() const;

	// The documents shown, on the frame and on the screens, by their paths, a mod's with @<mod>/ before
	// its own; where others opened at the
	// same path are before it, one has #2, #3 and so on after its own.
	std::vector<std::string> ShownDocuments() const;

	// What a person could read or use of a shown document, by its name in ShownDocuments, as the last
	// Update left it; what is reached by scrolling too. Text in one that is told is told with it, and
	// apart only where it has an id or is pressed or set by itself. Throws std::invalid_argument for a
	// document that is not shown.
	std::vector<ElementInfo> Elements(std::string_view document) const;

	// Clicks an element of a document of the frame's, or of a mod's over it, by those names, as the
	// mouse would, and gives what it was. Throws std::invalid_argument, saying why, for one a player
	// could not press: there is none, it is hidden or disabled, the mouse passes through it, or no RML
	// has it or one it is in do something (data-event-click, onclick, a button or a box to tick).
	ElementInfo Press(std::string_view document, std::string_view element);

	// The frame's size in pixels, and how many pixels a density-independent pixel (dp) is.
	void SetSize(int width, int height, float pixelsPerDp = 1.0f);

	// The window's input, in the frame's pixels and with RmlUi's modifiers: the mouse to the front
	// document under it, the frame's before the mods', which keeps it from a button's press to its
	// release; and the keyboard to the frame's documents, or to a mod's that has it. A press in a mod's
	// window gives it the keyboard, and one anywhere else takes it back.
	void MouseMove(int x, int y, int modifiers);

	void MouseLeave();

	void MouseButton(int button, bool pressed, int modifiers);

	void MouseWheel(float down, int modifiers);

	void Key(Rml::Input::KeyIdentifier key, bool pressed, int modifiers);

	void Text(char32_t character);

	// RmlUi's context the frame's documents are in, or kBehindMods's or a screen's, never a mod's; used
	// through RmlUi's own interface, for what a game reads or drives of what RmlUi offers. A document
	// is loaded, shown and closed through UiSystem, whose handle would otherwise name a document RmlUi
	// has freed.
	Rml::Context &Context(Scene::ScreenHandle screen = {});

	// Whether the mouse is over a shown document's element, so a click there is not a click on the
	// scene behind it.
	bool WantsMouse() const;

	// The clipboard text fields copy to and paste from; until one is set (a test's, a run with no
	// window), the UI keeps one of its own.
	void SetClipboard(Clipboard clipboard);

	// What is on it, and a text put there.
	std::string ClipboardText() const;

	void SetClipboardText(const std::string &text);

	// Whether an element that takes text has focus, so keys typed are not the game's bindings.
	bool WantsKeyboard() const;

	// The actions a <key> names the inputs of (docs/ui.md, "Naming an input"); the input system
	// outlives the UI. Until it is set, a test's, each reads as the action's name.
	void SetInput(const Input::InputSystem &input);

	// What <key action="..." way="..." component="..."/> shows now, for code that builds a text, since
	// what a data model binds is not read as markup: the input's name, or the action's, counted a
	// problem once, for one that is not an action of the context. Changes when
	// Input::InputSystem::Revision does, or the language.
	std::string KeyName(
	    std::string_view action, std::string_view way = "+", std::string_view component = "x") const;

	// The game's clock, by which a wait it shows begins and ends (Ui::Wait): told before each Update,
	// and the presentation's until it ever is. The shell tells its world's, as far as it is shown, so a
	// wait stands while the world does.
	void SetGameTime(double seconds);

	// Once a frame, in the presentation phase: the data models' changes, layout, and the documents
	// drawn into the overlay, which is cleared first. The time drives transitions and animations. A
	// screen is laid out only when something its documents show may have changed.
	void Update(double presentationSeconds);

	const Render::Overlay &Overlay() const;

	// An element's text as the document shows it now, by its id: what a test and the smoke sequence
	// read. Empty for an element the document does not have.
	std::string ElementText(DocumentHandle document, std::string_view id) const;

	// An element's attribute as the document holds it now, a [[key]] in it translated, and its classes
	// as they are now: empty for an element or an attribute the document does not have.
	std::string ElementAttribute(
	    DocumentHandle document, std::string_view id, std::string_view name) const;

	// A click on the element, as the mouse would make one, and false for an element the document does
	// not have: the smoke sequence presses a screen's buttons with it.
	bool Click(DocumentHandle document, std::string_view id);

	// Gives the keys to the element of that identifier and brings it into view, as Tab to it does: for
	// a screen that is filled again, or read again, under the player's hands. False where there is none
	// yet.
	bool Focus(DocumentHandle document, std::string_view id);

	// Whether the keys are on an element of the document that Tab stops at. They are on none after the
	// document is read again, as at a new language, or a press on nothing.
	bool HasFocus(DocumentHandle document) const;

	// The warnings and errors RmlUi has logged, the strings asked for that no table has, the
	// translations refused, the actions a <key> names that there are not, and the characters a text has
	// that no face loaded has.
	std::size_t Problems() const;

  private:
	// A mod's document loaded onto one of its surfaces and shown.
	DocumentHandle OpenOn(
	    ModHandle mod, Detail::Surface &surface, std::string_view virtualPath, bool keyboard);

	std::unique_ptr<Detail::UiState> m_pState;
};
} // namespace Jettison::Ui
