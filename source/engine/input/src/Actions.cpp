#include <jettison/input/Actions.h>

#include <jettison/core/Config.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <iterator>
#include <ranges>
#include <stdexcept>
#include <utility>

namespace Jettison::Input
{
namespace
{
const std::vector<Binding> kNoBindings;

// How far an axis must read, and have moved, to be heard, of its travel from the centre: clear of
// kPressedAt, so an axis trembling there as it is heard gives no press edge.
constexpr float kHeardTravel = 0.6f;

// What an action must read to be pressed, and for a button action one binding of it.
constexpr float kPressedAt = 0.5f;


// A context's or action's name is a segment of its bindings' settings key (Key).
void CheckName(std::string_view name, std::string_view what)
{
	if (!Core::Config::IsKeySegment(name))
		throw std::logic_error{std::format("Input: '{}' is not a valid {} name", name, what)};
}


std::string Key(std::string_view context, std::string_view action)
{
	return std::format("input.{}.{}", context, action);
}


void AddInputs(std::vector<InputCode> &inputs, const std::vector<Binding> &bindings)
{
	for (const Binding &binding : bindings)
	{
		inputs.push_back(binding.input);
		if (binding.negative)
			inputs.push_back(*binding.negative);
	}
}
} // namespace


ActionId InputSystem::DefineAction(std::string name, ActionType type)
{
	CheckName(name, "action");
	if (std::ranges::find(m_actions, name, &ActionState::name) != m_actions.end())
		throw std::logic_error{std::format("Input: action '{}' is already defined", name)};
	m_actions.push_back({std::move(name), type, {}});
	return {static_cast<std::uint32_t>(m_actions.size() - 1)};
}


std::string ModSegment(std::string_view mod)
{
	std::string segment{mod};
	for (char &character : segment)
		if (!Core::Config::IsKeySegment({&character, 1}))
			character = '_';
	return segment;
}


ActionId InputSystem::DefineModAction(std::string_view mod, std::string_view action)
{
	const std::string segment = ModSegment(mod);
	CheckName(segment, "mod");
	CheckName(action, "action");
	Context &context = ContextNamed(kModContext);
	std::string name = std::format("{}.{}", segment, action);
	if (std::ranges::find(m_actions, name, &ActionState::name) != m_actions.end())
		throw std::logic_error{std::format("Input: action '{}' is already defined", name)};
	m_actions.push_back({std::move(name), ActionType::Button, std::string{mod}});
	const ActionId defined{static_cast<std::uint32_t>(m_actions.size() - 1)};
	context.bindings[defined.index];
	return defined;
}


std::optional<std::string> InputSystem::HolderOf(ActionId modAction, InputCode input) const
{
	constexpr bool kEarlier = true;
	return Holder(modAction, input, !kEarlier);
}


std::optional<std::string> InputSystem::GivesUpTo(ActionId modAction, const Binding &binding) const
{
	constexpr bool kEarlier = true;
	std::optional<std::string> holder = Holder(modAction, binding.input, kEarlier);
	if (!holder && binding.negative)
		holder = Holder(modAction, *binding.negative, kEarlier);
	return holder;
}


std::optional<std::string> InputSystem::Holder(ActionId modAction, InputCode input, bool earlier) const
{
	const std::string &mod = State(modAction).mod;
	for (const Context &context : m_contexts)
	{
		if (context.opaque)
			continue;
		for (const auto &[index, bound] : context.bindings)
		{
			const ActionState &other = m_actions[index];
			if (!other.mod.empty() && (other.mod == mod || (earlier && index > modAction.index)))
				continue;
			if (std::ranges::any_of(
			        Effective(bound), [input](const Binding &binding)
			        { return binding.input == input || binding.negative == input; }))
				return std::format("{}.{}", context.name, other.name);
		}
	}
	return std::nullopt;
}


std::vector<std::string> InputSystem::Contexts() const
{
	std::vector<std::string> names;
	std::ranges::transform(m_contexts, std::back_inserter(names), &Context::name);
	return names;
}


std::vector<NamedAction> InputSystem::ActionsOf(std::string_view context) const
{
	std::vector<NamedAction> actions;
	for (const auto &[index, bound] : ContextNamed(context).bindings)
		actions.push_back({{index}, m_actions[index].name});
	std::ranges::sort(actions, {}, &NamedAction::name);
	return actions;
}


ActionId InputSystem::Action(std::string_view name) const
{
	const auto found = std::ranges::find(m_actions, name, &ActionState::name);
	if (found == m_actions.end())
		throw std::logic_error{std::format("Input: there is no action '{}'", name)};
	return {static_cast<std::uint32_t>(found - m_actions.begin())};
}


void InputSystem::DefineContext(std::string name, bool opaque)
{
	CheckName(name, "context");
	if (std::ranges::find(m_contexts, name, &Context::name) != m_contexts.end())
		throw std::logic_error{std::format("Input: context '{}' is already defined", name)};
	m_contexts.push_back({std::move(name), opaque, {}});
}


InputSystem::Context &InputSystem::ContextNamed(std::string_view name)
{
	return const_cast<Context &>(std::as_const(*this).ContextNamed(name));
}


const InputSystem::Context &InputSystem::ContextNamed(std::string_view name) const
{
	const auto found = std::ranges::find(m_contexts, name, &Context::name);
	if (found == m_contexts.end())
		throw std::logic_error{std::format("Input: there is no context '{}'", name)};
	return *found;
}


const std::vector<Binding> &InputSystem::Effective(const Bound &bound)
{
	return bound.chosen ? *bound.chosen : bound.defaults;
}


const InputSystem::ActionState &InputSystem::State(ActionId action) const
{
	if (action.index >= m_actions.size())
		throw std::logic_error{std::format("Input: action {} is not defined", action.index)};
	return m_actions[action.index];
}


void InputSystem::CheckComponent(ActionId action, std::uint8_t component) const
{
	const ActionState &state = State(action);
	const std::uint8_t limit = state.type == ActionType::Vector ? 1 : 0;
	if (component > limit)
		throw std::logic_error{
		    std::format("Input: action '{}' has no component {}", state.name, component)};
}


void InputSystem::Check(ActionId action, const Binding &binding) const
{
	CheckComponent(action, binding.component);
	if (!IsDeadZone(binding.deadZone))
		throw std::logic_error{std::format(
		    "Input: a dead zone of {} for action '{}' is not from 0 up to 1", binding.deadZone,
		    State(action).name)};
}


void InputSystem::CheckPlace(std::string_view context, ActionId action) const
{
	const ActionState &state = State(action);
	if (state.mod.empty() == (context != kModContext))
		return;
	throw std::logic_error{std::format(
	    "Input: action '{}' is {}, and is not bound in context '{}'", state.name,
	    state.mod.empty() ? "the game's" : "a mod's", context)};
}


void InputSystem::Bind(std::string_view context, ActionId action, Binding binding)
{
	CheckPlace(context, action);
	Check(action, binding);
	ContextNamed(context).bindings[action.index].defaults.push_back(binding);
	++m_revision;
}


void InputSystem::SetDefaults(std::string_view context, ActionId action, std::vector<Binding> bindings)
{
	CheckPlace(context, action);
	for (const Binding &binding : bindings)
		Check(action, binding);
	ContextNamed(context).bindings[action.index].defaults = std::move(bindings);
	++m_revision;
}


void InputSystem::Rebind(std::string_view context, ActionId action, std::vector<Binding> bindings)
{
	CheckPlace(context, action);
	for (const Binding &binding : bindings)
		Check(action, binding);
	if (context == kModContext)
	{
		std::vector<InputCode> inputs;
		AddInputs(inputs, bindings);
		for (const InputCode input : inputs)
			if (const std::optional<std::string> holder = HolderOf(action, input))
				throw std::invalid_argument{std::format(
				    "Input: '{}' is not put on {}, which {} has: a mod's action takes none that the "
				    "game "
				    "or another mod has",
				    State(action).name, FormatInput(input), *holder)};
	}
	ContextNamed(context).bindings[action.index].chosen = std::move(bindings);
	++m_revision;
}


void InputSystem::ResetBindings(std::string_view context, ActionId action)
{
	(void)State(action);
	Context &found = ContextNamed(context);
	if (const auto bound = found.bindings.find(action.index); bound != found.bindings.end())
		bound->second.chosen.reset();
	++m_revision;
}


const std::vector<Binding> &InputSystem::Bindings(std::string_view context, ActionId action) const
{
	(void)State(action);
	const Context &found = ContextNamed(context);
	const auto bound = found.bindings.find(action.index);
	return bound == found.bindings.end() ? kNoBindings : Effective(bound->second);
}


std::vector<HeardInput> InputSystem::InputsOf(
    std::string_view context, ActionId action, int way, std::uint8_t component) const
{
	CheckComponent(action, component);
	const Context &found = ContextNamed(context);
	const auto bound = found.bindings.find(action.index);
	if (bound == found.bindings.end())
		throw std::logic_error{
		    std::format("Input: action '{}' is not one of context '{}'", State(action).name, context)};

	std::vector<HeardInput> inputs;
	const bool button = State(action).type == ActionType::Button;
	const auto add = [&](InputCode input, int drives)
	{
		if (!button && IsTwoWay(input))
			inputs.push_back({input, drives * way});
		else if (button || drives == way)
			inputs.push_back({input, 1});
	};
	for (const Binding &binding : Effective(bound->second))
	{
		if (binding.component != component)
			continue;
		const int drives = binding.scale < 0.0f ? -1 : 1;
		add(binding.input, drives);
		if (binding.negative)
			add(*binding.negative, -drives);
	}
	return inputs;
}


void InputSystem::PushContext(std::string_view name)
{
	const Context &context = ContextNamed(name);
	m_stack.push_back(static_cast<std::size_t>(&context - m_contexts.data()));
	m_heldThrough = true;
}


void InputSystem::PopContext()
{
	if (m_stack.empty())
		throw std::logic_error{"Input: there is no context to pop"};
	m_stack.pop_back();
	m_heldThrough = true;
}


void InputSystem::SetButton(InputCode input, bool down)
{
	Raw &raw = m_raw[input];
	raw.withheld = raw.withheld && down;
	const bool pressed = down && !raw.withheld;
	raw.value = pressed ? 1.0f : 0.0f;
	raw.latched = raw.latched || pressed;
}


void InputSystem::Withhold()
{
	const auto isButton = [](Device device)
	{
		return device == Device::Keyboard || device == Device::MouseButton ||
		       device == Device::GamepadButton || device == Device::JoystickButton;
	};
	for (auto &[input, raw] : m_raw)
		if (isButton(input.device))
		{
			raw.withheld = true;
			raw.latched = false;
			raw.value = 0.0f;
		}
	for (std::size_t number = 0; number < m_pads.size(); ++number)
	{
		m_withheldPads[number].set();
		if (m_pads[number])
			m_pads[number]->buttons.fill(false);
	}
}


void InputSystem::SetAxis(InputCode input, float value)
{
	m_raw[input].value = value;
}


void InputSystem::AddAxisDelta(InputCode input, float delta)
{
	m_raw[input].delta += delta;
}

namespace
{
void SortUnique(std::vector<InputCode> &inputs)
{
	std::ranges::sort(inputs);
	const auto duplicates = std::ranges::unique(inputs);
	inputs.erase(duplicates.begin(), duplicates.end());
}
} // namespace


std::vector<InputCode> InputSystem::BoundInputs() const
{
	std::vector<InputCode> inputs;
	for (const Context &context : m_contexts)
	{
		for (const auto &[action, bound] : context.bindings)
			AddInputs(inputs, Effective(bound));
	}
	SortUnique(inputs);
	return inputs;
}


std::vector<InputCode> InputSystem::OverriddenInputs() const
{
	std::vector<InputCode> inputs;
	for (const Context &context : m_contexts)
		for (const auto &[action, bound] : context.bindings)
			if (bound.chosen)
				AddInputs(inputs, *bound.chosen);
	SortUnique(inputs);
	return inputs;
}


namespace
{
float PadLevel(const std::optional<PadState> &pad, InputCode input)
{
	const auto index = static_cast<std::size_t>(input.code);
	if (!pad || input.code < 0)
		return 0.0f;
	if (input.device == Device::GamepadButton && index < pad->buttons.size())
		return pad->buttons[index] ? 1.0f : 0.0f;
	return input.device == Device::GamepadAxis && index < pad->axes.size() ? pad->axes[index] : 0.0f;
}
} // namespace


float InputSystem::Read(InputCode input, float deadZone, PlayerDevice device) const
{
	float level = 0.0f;
	float delta = 0.0f;
	if (device >= PlayerDevice::FirstPad)
		level = PadLevel(
		    m_pads[static_cast<std::size_t>(device) - static_cast<std::size_t>(PlayerDevice::FirstPad)],
		    input);
	else if (device == PlayerDevice::All || GroupOf(input.device) == DeviceGroup::KeyboardMouse)
	{
		const auto found = m_raw.find(input);
		if (found == m_raw.end())
			return 0.0f;
		level = found->second.Level();
		delta = found->second.delta;
	}

	// The dead zone is the level's, which starts again from 0 at its edge and still reaches 1, so the
	// fine movement just past it is kept; relative motion, the mouse's, is not a level and is whole.
	const float size = std::abs(level);
	const float live =
	    size <= deadZone ? 0.0f : std::copysign((size - deadZone) / (1.0f - deadZone), level);
	return live + delta;
}


void InputSystem::SetPad(std::uint8_t number, const std::optional<PadState> &state)
{
	m_pads.at(number) = state;
	std::bitset<PadState::kButtons> &withheld = m_withheldPads[number];
	if (!state)
	{
		withheld.reset();
		return;
	}
	for (std::size_t button = 0; button < PadState::kButtons; ++button)
	{
		withheld[button] = withheld[button] && state->buttons[button];
		m_pads[number]->buttons[button] = state->buttons[button] && !withheld[button];
	}
}


std::vector<PlayerDevice> InputSystem::ConnectedPads() const
{
	std::vector<PlayerDevice> pads;
	for (std::uint8_t number = 0; number < kPadCount; ++number)
		if (m_pads[number])
			pads.push_back(Pad(number));
	return pads;
}


void InputSystem::Listen()
{
	m_listening = true;
	DevicesChanged();
	m_heard.reset();
}


void InputSystem::StopListening()
{
	m_heldThrough = m_heldThrough || m_listening;
	m_listening = false;
	m_heard.reset();
}


std::optional<HeardInput> InputSystem::TakeHeard()
{
	return std::exchange(m_heard, std::nullopt);
}


void InputSystem::DevicesChanged()
{
	for (auto &[input, raw] : m_raw)
		raw.rest.reset();
}


void InputSystem::ReadRests()
{
	for (auto &[input, raw] : m_raw)
		if (!raw.rest || std::abs(raw.Level()) < std::abs(*raw.rest))
			raw.rest = raw.Level();
}


template <typename Predicate> std::optional<HeardInput> InputSystem::Moved(Predicate takes) const
{
	std::optional<HeardInput> found;
	float furthest = kHeardTravel;
	for (const auto &[input, raw] : m_raw)
	{
		const float level = raw.Level();
		const float moved = std::abs(level - raw.rest.value_or(level));
		if (std::abs(level) > kHeardTravel && moved > furthest && takes(input))
		{
			furthest = moved;
			found = HeardInput{input, level > 0.0f ? 1 : -1};
		}
	}
	return found;
}


void InputSystem::Hear()
{
	m_heard =
	    Moved([](InputCode input)
	          { return input.device != Device::MouseButton && input.device != Device::MouseAxis; });
	if (m_heard)
	{
		m_listening = false;
		m_heldThrough = true;
	}
}


void InputSystem::NoteDevice()
{
	// Only of the inputs bound: a source feeds the rest too while listening.
	const std::optional<HeardInput> used = Moved(
	    [this](InputCode input)
	    {
		    return GroupOf(input.device) != m_lastUsed &&
		           std::ranges::binary_search(BoundInputs(), input);
	    });
	if (!used)
		return;
	m_lastUsed = GroupOf(used->input.device);
	++m_revision;

	// What is held on the device put down is not a use of it as it is let go. Taken now rather than at
	// the next poll, whose own press would be taken for where its input rests.
	for (auto &[input, raw] : m_raw)
		raw.rest = raw.Level();
}


void InputSystem::Poll()
{
	ReadRests();
	if (m_listening)
	{
		Hear();
		for (ActionState &action : m_actions)
			action.readings.fill({});
	}
	else
		ReadActions();
	NoteDevice();
	for (auto &[input, raw] : m_raw)
	{
		raw.delta = 0.0f;
		raw.latched = false;
	}
}


void InputSystem::ReadActions()
{
	for (ActionState &action : m_actions)
		for (Reading &reading : action.readings)
			reading = {.wasPressed = reading.pressed};
	std::vector<PlayerDevice> devices = ConnectedPads();
	devices.insert(devices.end(), {PlayerDevice::All, PlayerDevice::KeyboardMouse});

	// Top of the stack first. A context's inputs are claimed once the whole context is read, so
	// one context can bind an input to two actions.
	std::vector<InputCode> claimed;
	const auto isClaimed = [&claimed](InputCode input)
	{ return std::ranges::binary_search(claimed, input); };
	for (const std::size_t position : std::ranges::reverse_view(m_stack))
	{
		const Context &context = m_contexts[position];
		std::vector<InputCode> claims;
		for (const auto &[index, bound] : context.bindings)
		{
			ActionState &action = m_actions[index];
			for (const Binding &binding : Effective(bound))
			{
				claims.push_back(binding.input);
				if (binding.negative)
					claims.push_back(*binding.negative);
				if (isClaimed(binding.input) || (binding.negative && isClaimed(*binding.negative)))
					continue;
				if (!action.mod.empty() && GivesUpTo({index}, binding))
					continue;
				for (const PlayerDevice device : devices)
				{
					float level = Read(binding.input, binding.deadZone, device);
					if (binding.negative)
						level -= Read(*binding.negative, binding.deadZone, device);
					level *= binding.scale;
					glm::vec2 &value = action.readings[static_cast<std::size_t>(device)].value;
					if (action.type != ActionType::Button)
						value[binding.component] += level;
					else if (level >= kPressedAt)
						value.x = 1.0f;
				}
			}
		}
		claimed.insert(claimed.end(), claims.begin(), claims.end());
		std::ranges::sort(claimed);
		if (context.opaque)
			break;
	}

	// A key held through a change of context, or through listening, is not a press where it lands;
	// levels and releases stand.
	const bool heldThrough = std::exchange(m_heldThrough, false);
	for (ActionState &action : m_actions)
		for (Reading &reading : action.readings)
		{
			if (action.type == ActionType::Axis)
				reading.value.x = std::clamp(reading.value.x, -1.0f, 1.0f);
			reading.pressed = glm::length(reading.value) >= kPressedAt;
			reading.wasPressed = reading.wasPressed || (heldThrough && reading.pressed);
		}
}


const InputSystem::Reading &InputSystem::ReadingOf(ActionId action, PlayerDevice device) const
{
	return State(action).readings.at(static_cast<std::size_t>(device));
}


bool InputSystem::IsPressed(ActionId action, PlayerDevice device) const
{
	return ReadingOf(action, device).pressed;
}


bool InputSystem::WasPressedThisFrame(ActionId action, PlayerDevice device) const
{
	const Reading &reading = ReadingOf(action, device);
	return reading.pressed && !reading.wasPressed;
}


bool InputSystem::WasReleasedThisFrame(ActionId action, PlayerDevice device) const
{
	const Reading &reading = ReadingOf(action, device);
	return !reading.pressed && reading.wasPressed;
}


float InputSystem::Axis(ActionId action, PlayerDevice device) const
{
	return ReadingOf(action, device).value.x;
}


glm::vec2 InputSystem::Vector(ActionId action, PlayerDevice device) const
{
	return ReadingOf(action, device).value;
}


void InputSystem::SaveBindings(Core::Config &config) const
{
	for (const Context &context : m_contexts)
	{
		for (std::uint32_t index = 0; index < m_actions.size(); ++index)
		{
			const std::string key = Key(context.name, m_actions[index].name);
			if (const auto found = context.bindings.find(index);
			    found != context.bindings.end() && found->second.chosen)
				config.Set(key, FormatBindings(*found->second.chosen));
			else
				config.Unset(key);
		}
	}
}


void InputSystem::LoadBindings(const Core::Config &config, std::string_view only)
{
	// Parsed in full before any is applied.
	std::vector<std::pair<std::size_t, std::pair<std::uint32_t, std::vector<Binding>>>> loaded;
	for (std::size_t context = 0; context < m_contexts.size(); ++context)
	{
		if (!only.empty() && m_contexts[context].name != only)
			continue;
		for (std::uint32_t action = 0; action < m_actions.size(); ++action)
		{
			const std::string key = Key(m_contexts[context].name, m_actions[action].name);
			const std::optional<std::string> text = config.GetString(key);
			if (!text)
				continue;
			std::optional<std::vector<Binding>> bindings = ParseBindings(*text);
			if (!bindings)
				throw std::runtime_error{
				    std::format("Input: {} is '{}', which is not bindings", key, *text)};

			// Data, not code: a binding that does not suit the action is the file's error.
			try
			{
				CheckPlace(m_contexts[context].name, {action});
				for (const Binding &binding : *bindings)
					Check({action}, binding);
			}
			catch (const std::logic_error &error)
			{
				throw std::runtime_error{std::format("{}: {}", key, error.what())};
			}
			loaded.push_back({context, {action, std::move(*bindings)}});
		}
	}
	for (auto &[context, entry] : loaded)
		m_contexts[context].bindings[entry.first].chosen = std::move(entry.second);
	++m_revision;
}
} // namespace Jettison::Input
