#pragma once

#include <glm/vec2.hpp>

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/input/InputCode.h>

namespace Jettison::Core
{
class Config;
}

namespace Jettison::Input
{
// An action is what the game asks about: "throttle up", "select", "map pan". Bindings map
// device inputs to actions. Contexts (flight, map, UI, console) are pushed and popped; the top
// context's bindings win.
enum class ActionType : std::uint8_t
{
	Button, // Pressed, held, released.
	Axis,   // -1 to 1.
	Vector  // A 2D axis pair: mouse motion, a stick.
};

// An action as the game holds it: looked up by name once, at start-up, and queried every frame
// without a string compare.
struct ActionId
{
	std::uint32_t index{0};

	friend bool operator==(const ActionId &, const ActionId &) = default;
};

// An input heard by listening (InputSystem::Listen), and the way an axis moved: 1 for a button, and
// 1 or -1 for an axis, by the sign it then read.
struct HeardInput
{
	InputCode input{};
	int direction{1};

	friend bool operator==(const HeardInput &, const HeardInput &) = default;
};

// Whose devices an action is read from: all there are, for a game with one player, whose gamepad is the
// first connected; or, for a game with several at one screen, those one of them holds.
enum class PlayerDevice : std::uint8_t
{
	All,
	KeyboardMouse,

	// The gamepad numbered 0, the rest after it (Pad).
	FirstPad,
};

// GLFW's joystick slots, any of which may hold a gamepad.
inline constexpr std::uint8_t kPadCount = kJoystickCount;
inline constexpr std::size_t kPlayerDevices =
    static_cast<std::size_t>(PlayerDevice::FirstPad) + kPadCount;

// A gamepad by its number, which it keeps while it is connected, whatever else comes and goes.
constexpr PlayerDevice Pad(std::uint8_t number)
{
	return static_cast<PlayerDevice>(static_cast<std::uint8_t>(PlayerDevice::FirstPad) + number);
}

// A gamepad's readings, by the codes of Gamepad's names: an axis from -1 to 1, a trigger from 0 to 1.
struct PadState
{
	static constexpr std::size_t kButtons = 15;
	static constexpr std::size_t kAxes = 6;

	std::array<bool, kButtons> buttons{};
	std::array<float, kAxes> axes{};
};

// The context of the mods' actions, which a mod adds and the player binds
// (InputSystem::DefineModAction). It is pushed first, under every other.
inline constexpr std::string_view kModContext = "mods";

// A mod's name as a segment of a settings key: what such a segment may not hold, as a hyphen, is an
// underscore.
std::string ModSegment(std::string_view mod);

// An action of a context's, by the name the settings and a <key> element have for it.
struct NamedAction
{
	ActionId action;
	std::string name;
};

// Main thread only.
//
// The platform layer feeds raw input (SetButton, SetAxis, AddAxisDelta) as it arrives, and Poll()
// turns it into the frame's actions. A context higher on the stack claims the inputs it binds: a
// lower context does not see them, so the map's W can pan while the flight context under it binds
// W to throttle. An opaque context, the console, hides everything below it. The poll after a push
// or a pop gives no press edge: a key held through it is held, not pressed, in the context it lands
// in, so the E that opened a menu does not also confirm in it.
//
// A context's bindings are its defaults (Bind, SetDefaults) unless they are overridden (Rebind, or
// LoadBindings from the user's settings); SaveBindings writes only the overrides, so a default
// changed in a later version still reaches a player who did not touch it.
//
// Several players share the actions, the bindings and the contexts, and each read names the devices of
// the player it is for (PlayerDevice). A binding on a gamepad is then on that player's.
//
// Action and context names are letters, digits and underscores, since they are segments of a
// settings key, "input.flight.throttle". Every setup call throws std::logic_error for a name
// that is not valid, defined twice, or not defined.
class InputSystem
{
  public:
	ActionId DefineAction(std::string name, ActionType type);

	ActionId Action(std::string_view name) const;

	// An action of a mod's: a button, named "<mod>.<action>" (ModSegment) in kModContext, on nothing
	// until the player binds it. It never takes an input from the game or from another mod (HolderOf):
	// Rebind refuses one that is theirs, and where theirs comes to be on its input later, or the
	// settings had them both there, it gives the input up for as long as that lasts and its binding is
	// kept. Between two mods the action defined first has it. An action is a mod's or the game's: each
	// is bound in its own contexts alone.
	ActionId DefineModAction(std::string_view mod, std::string_view action);

	// Which action of the game's, or of another mod's, has the input an action of a mod's would be on,
	// as
	// "<context>.<action>"; none where it is free. An opaque context's are passed over, since no action
	// of a mod's is read under one.
	std::optional<std::string> HolderOf(ActionId modAction, InputCode input) const;

	// What an action of a mod's gives this binding of its up to, as HolderOf names it; none while it
	// acts.
	std::optional<std::string> GivesUpTo(ActionId modAction, const Binding &binding) const;

	// The contexts in the order they were defined, and a context's actions in the order of their names,
	// a mod's so under the mod's: what a screen that lists the bindings goes through.
	std::vector<std::string> Contexts() const;

	std::vector<NamedAction> ActionsOf(std::string_view context) const;

	void DefineContext(std::string name, bool opaque = false);

	// Throws std::logic_error for a binding that does not suit the action's type: a component
	// other than 0 on anything but a vector, or above 1 on one.
	void Bind(std::string_view context, ActionId action, Binding binding);

	// The action's defaults in the context from now on, in place of those Bind gave it: how a game puts
	// an action of the shell's on keys of its own (docs/ui.md, "The shell's actions"). An override
	// stands, and ResetBindings goes back to these. Refuses what Bind does, changing nothing.
	void SetDefaults(std::string_view context, ActionId action, std::vector<Binding> bindings);

	void Rebind(std::string_view context, ActionId action, std::vector<Binding> bindings);

	// Drops the override, back to the defaults.
	void ResetBindings(std::string_view context, ActionId action);

	const std::vector<Binding> &Bindings(std::string_view context, ActionId action) const;

	// What the action is on in the context, in its bindings' order: each input with the way it is
	// moved, for a button action the inputs alone, for an axis those that drive it the way asked, 1 or
	// -1, of a vector's component. Throws std::logic_error as Bindings does, and for a context the
	// action was never bound in or a component it does not have.
	std::vector<HeardInput> InputsOf(
	    std::string_view context, ActionId action, int way = 1, std::uint8_t component = 0) const;

	// The device the player last used, the keyboard's until another is: one pressed, or an axis moved
	// as far as listening hears one, so a stick that drifts or a throttle left forward is not used, and
	// neither is the mouse by moving. Of the inputs bound (BoundInputs), those fed for listening aside.
	DeviceGroup LastUsed() const
	{
		return m_lastUsed;
	}

	// Rises when a binding or the device last used changes, so what shows an input's name reads it
	// again only then.
	std::uint64_t Revision() const
	{
		return m_revision;
	}

	// For the source, as a device is plugged in or pulled out: the next poll takes the readings as they
	// then stand for where each input rests, so a throttle that arrives forward is neither heard nor
	// used.
	void DevicesChanged();

	void PushContext(std::string_view name);

	// Throws std::logic_error on an empty stack.
	void PopContext();

	// Raw input. A button pressed and released between two polls counts as pressed for one
	// frame, so a tap shorter than a frame is not lost.
	void SetButton(InputCode input, bool down);

	// An absolute reading, a stick's or a trigger's.
	void SetAxis(InputCode input, float value);

	// Relative motion, the mouse's, summed until the next poll.
	void AddAxisDelta(InputCode input, float delta);

	// The gamepad of that number as it stands, or nothing for none connected, which reads as released
	// from the next poll. It is what Pad's reads take; those of All take SetButton's and SetAxis's, so
	// the first gamepad is fed by them too.
	void SetPad(std::uint8_t number, const std::optional<PadState> &state);

	// The gamepads connected, by number. One plugged in or pulled out is this changing.
	std::vector<PlayerDevice> ConnectedPads() const;

	// What is down now reads as let go, for every action of every player's, until it is let go and
	// pressed anew: as the keyboard passes to a window over the game or back from it, so no figure goes
	// on walking by a key held for another. The mouse's buttons too; a stick is where it is held.
	void Withhold();

	// Listens for the next key, gamepad or joystick input, for a screen that binds what the player
	// presses; the mouse is not listened to, since the pointer works the screen. The source feeds every
	// input while Listening, not only the bound ones. The next poll takes the readings as they stand,
	// and from then a button going down is heard, or an axis moved past 0.6 of its travel: one held, or
	// a throttle left forward, must come back before it is heard. Until then, and for the poll that
	// hears, every action reads nothing; what is held when listening ends, the input heard included,
	// gives no press edge. Listen again to go on listening past an input not wanted.
	void Listen();

	void StopListening();

	bool Listening() const
	{
		return m_listening;
	}

	// What the last poll heard, which ended the listening; nothing once taken.
	std::optional<HeardInput> TakeHeard();

	// Every input an action is on in any context, sorted, for a source that polls rather than listens:
	// not a default that an override has replaced.
	std::vector<InputCode> BoundInputs() const;

	// Every input the overrides bind, sorted: the ones the player chose.
	std::vector<InputCode> OverriddenInputs() const;

	// Once per frame, before the Input phase's systems read the actions.
	void Poll();

	bool IsPressed(ActionId action, PlayerDevice device = PlayerDevice::All) const;

	bool WasPressedThisFrame(ActionId action, PlayerDevice device = PlayerDevice::All) const;

	bool WasReleasedThisFrame(ActionId action, PlayerDevice device = PlayerDevice::All) const;

	// A button reads 1 while pressed; a vector's axis is its x.
	float Axis(ActionId action, PlayerDevice device = PlayerDevice::All) const;

	glm::vec2 Vector(ActionId action, PlayerDevice device = PlayerDevice::All) const;

	// Under "input.<context>.<action>", in the user layer, as FormatBindings writes them; an action
	// with no override is taken out of the layer, so one reset to its defaults stays reset.
	void SaveBindings(Core::Config &config) const;

	// Takes every "input.<context>.<action>" the config has as an override. Throws
	// std::runtime_error naming the key for text that is not bindings; nothing is applied then. With a
	// context, that one's alone: the mods' once their actions are defined, after the game's.
	void LoadBindings(const Core::Config &config, std::string_view only = {});

  private:
	struct Reading
	{
		glm::vec2 value{0.0f};
		bool pressed{false};
		bool wasPressed{false};
	};
	struct ActionState
	{
		std::string name;
		ActionType type;

		// The mod's it is, empty for the game's and the shell's.
		std::string mod;

		// By PlayerDevice.
		std::array<Reading, kPlayerDevices> readings{};
	};
	// An action's bindings in a context: its defaults, and the override that replaces them if the
	// player chose one.
	struct Bound
	{
		std::vector<Binding> defaults;
		std::optional<std::vector<Binding>> chosen;
	};
	struct Context
	{
		std::string name;
		bool opaque{false};

		// By action index; ordered so Poll and SaveBindings walk them the same way every time.
		std::map<std::uint32_t, Bound> bindings;
	};
	struct Raw
	{
		float value{0.0f};

		// The reading nearest its centre since the rests were last taken (DevicesChanged, Listen, a
		// device used): what a press or a movement is measured from.
		std::optional<float> rest;
		float delta{0.0f};
		bool latched{false};

		// Down since Withhold, a button's.
		bool withheld{false};

		// Latched only by a button pressed since the last poll, which reads as held for this one.
		float Level() const
		{
			return latched ? 1.0f : value;
		}
	};

	Context &ContextNamed(std::string_view name);

	const Context &ContextNamed(std::string_view name) const;

	const ActionState &State(ActionId action) const;

	static const std::vector<Binding> &Effective(const Bound &bound);

	void CheckComponent(ActionId action, std::uint8_t component) const;

	void Check(ActionId action, const Binding &binding) const;

	// Throws std::logic_error for an action of a mod's in a context of the game's, or the other way.
	void CheckPlace(std::string_view context, ActionId action) const;

	// HolderOf; with earlier, of the other mods' actions only those defined before it.
	std::optional<std::string> Holder(ActionId modAction, InputCode input, bool earlier) const;

	const Reading &ReadingOf(ActionId action, PlayerDevice device) const;

	float Read(InputCode input, float deadZone, PlayerDevice device) const;

	void ReadActions();

	void ReadRests();

	// The input the predicate takes that went down or moved past kHeardTravel from its rest, the
	// furthest of them.
	template <typename Predicate> std::optional<HeardInput> Moved(Predicate takes) const;

	void Hear();

	void NoteDevice();

	std::vector<ActionState> m_actions;
	std::vector<Context> m_contexts;

	// Indices into m_contexts, bottom first.
	std::vector<std::size_t> m_stack;

	// Set by a push, a pop or the end of listening, so the next poll gives no press edge to what was
	// held through it.
	bool m_heldThrough{false};
	std::map<InputCode, Raw> m_raw;
	std::array<std::optional<PadState>, kPadCount> m_pads;
	std::array<std::bitset<PadState::kButtons>, kPadCount> m_withheldPads;

	DeviceGroup m_lastUsed{DeviceGroup::KeyboardMouse};
	std::uint64_t m_revision{0};

	bool m_listening{false};
	std::optional<HeardInput> m_heard;
};
} // namespace Jettison::Input
