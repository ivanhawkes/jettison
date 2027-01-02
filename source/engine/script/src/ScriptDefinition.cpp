#include <jettison/script/ScriptDefinition.h>

#include <jettison/core/Log.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/script/Midi.h>
#include <jettison/script/Screens.h>
#include <jettison/script/ScriptEvents.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/DefinitionRegistry.h>

namespace Jettison::Script
{
namespace
{
constexpr Core::Category kScript{"script"};
} // namespace


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		constexpr Attribute kDefined = Attribute::Saved;
		RegisterType<EventHandler>("Script.EventHandler")
		    .Field<&EventHandler::event>("event", kDefined)
		    .Field<&EventHandler::function>("function", kDefined);
		RegisterType<InputFunction>("Script.InputFunction")
		    .Field<&InputFunction::input>("input", kDefined)
		    .Field<&InputFunction::function>("function", kDefined);
		RegisterType<FunctionOffer>("Script.FunctionOffer")
		    .Field<&FunctionOffer::name>("name", kDefined)
		    .Field<&FunctionOffer::function>("function", kDefined)
		    .Field<&FunctionOffer::takes>("takes", kDefined)
		    .Field<&FunctionOffer::answers>("answers", kDefined);
		RegisterType<NamedShape>("Script.NamedShape")
		    .Field<&NamedShape::name>("name", kDefined)
		    .Field<&NamedShape::type>("type", kDefined);
		RegisterType<ScriptDefinition>("Script.ScriptDefinition")
		    .Field<&ScriptDefinition::module>("module", kDefined)
		    .Field<&ScriptDefinition::fuel>("fuel", kDefined)
		    .Field<&ScriptDefinition::memoryPages>("memoryPages", kDefined)
		    .Field<&ScriptDefinition::capabilities>("capabilities", kDefined)
		    .Field<&ScriptDefinition::events>("events", kDefined)
		    .Field<&ScriptDefinition::inputs>("inputs", kDefined)
		    .Field<&ScriptDefinition::actions>("actions", kDefined)
		    .Field<&ScriptDefinition::offers>("offers", kDefined)
		    .Field<&ScriptDefinition::tells>("tells", kDefined)
		    .Field<&ScriptDefinition::publishes>("publishes", kDefined);
		RegisterType<ScriptReady>("Script.Ready", Attribute::Script);
		RegisterType<ModReady>("Mod.Ready", Attribute::Script).Field<&ModReady::mod>("mod");
		RegisterType<TimerDue>("Time.Due", Attribute::Script).Field<&TimerDue::name>("name");
		RegisterType<ScreenReady>("Screen.Ready", Attribute::Script);
		RegisterType<ScreenArgument>("Screen.Argument")
		    .Field<&ScreenArgument::text>("text")
		    .Field<&ScreenArgument::number>("number");
		RegisterType<ScriptValues>("Script.Values", Attribute::Script)
		    .Field<&ScriptValues::values>("values");
		RegisterType<ActionPressed>("Action.Pressed", Attribute::Script)
		    .Field<&ActionPressed::name>("name")
		    .Field<&ActionPressed::arguments>("arguments");
		RegisterType<ScreenPressed>("Screen.Pressed", Attribute::Script)
		    .Field<&ScreenPressed::document>("document")
		    .Field<&ScreenPressed::name>("name")
		    .Field<&ScreenPressed::arguments>("arguments");
		RegisterType<ScreenTyped>("Screen.Typed", Attribute::Script)
		    .Field<&ScreenTyped::name>("name")
		    .Field<&ScreenTyped::row>("row")
		    .Field<&ScreenTyped::text>("text")
		    .Field<&ScreenTyped::number>("number")
		    .Field<&ScreenTyped::flag>("flag");
		RegisterType<ScreenClosed>("Screen.Closed", Attribute::Script)
		    .Field<&ScreenClosed::document>("document")
		    .Field<&ScreenClosed::byPlayer>("byPlayer");
		RegisterType<MidiPort>("Midi.Port", Attribute::Script)
		    .Field<&MidiPort::port>("port")
		    .Field<&MidiPort::listens>("listens")
		    .Field<&MidiPort::sends>("sends");
		RegisterType<MidiHeard>("Midi.Heard", Attribute::Script)
		    .Field<&MidiHeard::port>("port")
		    .Field<&MidiHeard::size>("size")
		    .Field<&MidiHeard::seconds>("seconds");
		RegisterEnum<MidiReply>("Midi.Reply")
		    .Value<MidiReply::More>("More")
		    .Value<MidiReply::Last>("Last")
		    .Value<MidiReply::Nothing>("Nothing")
		    .Value<MidiReply::Stopped>("Stopped")
		    .Value<MidiReply::Lost>("Lost");
		RegisterType<MidiAnswered>("Midi.Answered", Attribute::Script)
		    .Field<&MidiAnswered::question>("question")
		    .Field<&MidiAnswered::reply>("reply")
		    .Field<&MidiAnswered::which>("which")
		    .Field<&MidiAnswered::size>("size")
		    .Field<&MidiAnswered::seconds>("seconds");
		RegisterEnum<MidiEnd>("Midi.End")
		    .Value<MidiEnd::Gone>("Gone")
		    .Value<MidiEnd::Stopped>("Stopped")
		    .Value<MidiEnd::Lost>("Lost");
		RegisterType<MidiSent>("Midi.Sent", Attribute::Script)
		    .Field<&MidiSent::number>("number")
		    .Field<&MidiSent::end>("end");
		return true;
	}();
	(void)registered;
}


std::string_view ModName(std::string_view mount)
{
	return mount.substr(mount.find(':') + 1);
}


void LoadDefinitions(Sim::DefinitionRegistry &definitions, std::string_view directory)
{
	RegisterTypes();
	definitions.Load<ScriptDefinition>(
	    directory, Serialise::FormatVersion{kScriptVersion}, [](const Serialise::FormatError &error)
	    { Core::Log(Core::Severity::Error, kScript, "{}; the script is left out", error.what()); });
}
} // namespace Jettison::Script
