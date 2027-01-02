#include "LabGame.h"

#include <RmlUi/Core/Variant.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <filesystem>
#include <format>
#include <functional>
#include <limits>
#include <stdexcept>
#include <utility>

#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/Rooms.h>
#include <jettison/core/Log.h>
#include <jettison/input/Actions.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/ui/DataModel.h>
#include <jettison/ui/UiSystem.h>

#include "LabWorld.h"

// The sound lab's panel and its plinths: what they show, and what the panel's sliders set.

namespace Jettison::SoundLab
{
namespace
{
constexpr Core::Category kLab{"lab"};

// A plinth's screen in pixels, two to the millimetre of its glass (LabGame.cpp, kScreen).
constexpr int kScreenWidth = 1000;
constexpr int kScreenHeight = 700;

// How often the plinths read what is heard, in seconds: a level is read by eye, not by ear.
constexpr double kShowSeconds = 0.2;

// The most sounds a plinth has room for, and the quietest one it lists, in decibels.
constexpr std::size_t kMostRows = 5;
constexpr float kQuietest = -80.0f;

// How near a sound is to a loudspeaker or a door to be its, in metres.
constexpr double kAt = 1.0;

constexpr std::string_view kDoorSurface = "door";

// What each is called and does is in the guide's words (docs/tuning-rooms.md, "The controls").
struct Knob
{
	std::string_view key;
	std::string_view name;
	std::string_view unit;
	float least;
	float most;

	// Even by its logarithm: as the ear has a time or a length.
	bool byRatio;
	std::string_view help;
};
constexpr std::array kKnobs{
    Knob{
        "seconds", "Rings for", " s", 0.1f, 12.0f, true,
        "How long a clap takes to die away. Lower: small, furnished, close. Higher: large, bare, "
        "empty. "
        "Mostly 0.2 to 0.8 s where people live, 1 to 3 where they work, 3 to 8 in halls."},
    Knob{
        "amount", "Loudness of the ring", " x", 0.0f, 1.5f, false,
        "How much of the ring there is beside the sound itself. Lower: dry, near, clear. Higher: wet, "
        "far "
        "off, hard to follow. Mostly 0.25 to 0.5."},
    Knob{
        "low", "Rumble", " x", 0.25f, 4.0f, true,
        "How long the low notes last, against the rest. Lower: thin walls, tight. Higher: solid walls, "
        "heavy, "
        "and at last boomy. Mostly 0.7 to 1.4."},
    Knob{
        "bright", "Sparkle", " x", 0.05f, 1.0f, false,
        "How long the hiss and sparkle last, against the rest. Lower: soft or very large, dark. "
        "Higher: "
        "hard and small, bright, and at last harsh. Mostly 0.4 to 0.9."},
    Knob{
        "across", "First echo, as if across", " m", 0.5f, 100.0f, true,
        "How far apart the walls seem, by when the first echo comes. Lower: a cupboard. Higher: a "
        "hangar. "
        "Leave it, unless the box is not the size of the place."},
    Knob{
        "reflected", "Sounds with first reflections", "", 0.0f, float{Audio::kMostReflected}, false,
        "How many sounds the walls give back one by one, before the ring. It tells you how near a wall "
        "is. "
        "Lower: none, at 0. Higher: all there are, at 8. It is for the whole game and is not saved."},
    Knob{
        "wall-decibels", "Its walls take", " dB", 0.0f, 80.0f, false,
        "How much quieter a sound is through the wall. Lower: thin metal or boards, 25 dB. Higher: "
        "brick or "
        "concrete 45, rock 60. It changes every wall of this material."},
    Knob{
        "wall-muffle", "Its walls muffle", "", 0.0f, 1.0f, false,
        "How dull a sound is through the wall. Lower: clear, at 0. Higher: only a thump, at 1. It "
        "changes "
        "every wall of this material."},
    Knob{
        "door-decibels", "A shut door takes", " dB", 0.0f, 80.0f, false,
        "How much quieter a sound is through a shut door. Lower: a light inside door, 15 to 20 dB. "
        "Higher: "
        "a solid one 25 to 30, an airlock 45. It is for all the lab's doors."},
    Knob{
        "door-muffle", "A shut door muffles", "", 0.0f, 1.0f, false,
        "How dull a sound is through a shut door. Lower: a light door, 0.6. Higher: a solid one 0.8, "
        "an "
        "airlock 1. It is for all the lab's doors."},
    Knob{
        "frame-amount", "Loudness by its frame", " x", 0.0f, 3.0f, false,
        "How loud the engine comes through the steel. Lower: well mounted, on rubber. Higher: bolted "
        "straight to it."},
    Knob{
        "frame-below", "The frame is dull over", " Hz", 40.0f, 4000.0f, true,
        "Lower: only a hum comes through. Higher: more of the engine itself can be told. Silent while "
        "it is "
        "dragged: let go, then listen."},
    Knob{
        "frame-height", "The frame's pitches", " x", 0.5f, 2.0f, true,
        "Lower: a larger, heavier frame. Higher: a smaller, lighter one. Silent while it is dragged: "
        "let "
        "go, then listen."},
    Knob{
        "frame-seconds", "And how long they ring", " x", 0.25f, 4.0f, true,
        "Lower: padded, damped. Higher: bare steel that sings. Silent while it is dragged: let go, "
        "then "
        "listen."},
    Knob{
        "helmet-decibels", "The helmet takes", " dB", 0.0f, 40.0f, false,
        "How much quieter all outside it is. Lower: a thin or open helmet. Higher: a sealed one."},
    Knob{
        "helmet-muffle", "The helmet muffles", "", 0.0f, 1.0f, false,
        "How dull all outside it is. Lower: clear. Higher: as if under water."},
    Knob{
        "helmet-amount", "Your voice in it", " x", 0.0f, 3.0f, false,
        "Press Voice to hear it. Lower: hardly an answer from the visor. Higher: boxed in."},
    Knob{
        "helmet-height", "The helmet's pitches", " x", 0.5f, 2.0f, true,
        "Press Voice to hear them. Lower: a large helmet. Higher: a tight one. Silent while it is "
        "dragged."},
    Knob{
        "helmet-seconds", "And how long they ring", " x", 0.25f, 4.0f, true,
        "Press Voice to hear them. Lower: padded inside. Higher: bare plastic. Silent while it is "
        "dragged."},
    Knob{
        "head-size", "Head size", " %", 100.0f * Acoustics::kLeastFit.size,
        100.0f * Acoustics::kMostFit.size, false,
        "How much later the far ear hears. Have the voice stand left or right. Too low: it stops short "
        "of your side, or is inside your head. Too high: it smears, or clings to the ear. 100 is the "
        "head as measured."},
    Knob{
        "head-shadow", "The far ear's shadow", " %", 100.0f * Acoustics::kLeastFit.shadow,
        100.0f * Acoustics::kMostFit.shadow, false,
        "How much quieter and duller the far ear has it. Lower: both ears share it, nearer the middle. "
        "Higher: further out, and at last as if one ear were stopped. 100 is the head as measured."},
};

// The first so many are shown always, the rest under "More".
constexpr std::size_t kFirst = 4;

// What the rest of the panel does, by the keys its document names it by.
struct Topic
{
	std::string_view key;
	std::string_view name;
	std::string_view help;
};
constexpr std::array kTopics{
    Topic{
        "start", "Start from",
        "A common room to tune from: it sets what this one is of and the four numbers of its ring. The "
        "first is the room as it was. First echo, under More, stays this room's own."},
    Topic{
        "lining", "What it is of",
        "Choose this first. It alone sets how long the room rings, how deep and how bright, but for "
        "the "
        "numbers that are by hand."},
    Topic{
        "listen", "Listen",
        "A clap tells you the length, a voice how clear it is. Both come from where you stand. With "
        "Clap "
        "as I slide on, there is one every two seconds while a slider moves."},
    Topic{"door", "Doors", "How far each stands open, to listen with. It is not saved."},
    Topic{
        "headphones", "Headphones",
        "For headphones alone: each sound comes from its own side, and one behind you from behind. On "
        "speakers it only colours the sound. Start a voice, turn your back on it, and press P."},
    Topic{
        "head", "Whose head",
        "A dummy's, and three people's by size. Have the voice go round, eyes shut, and keep the head "
        "whose circle is evenest: no jump, no hole at the sides, outside your head. Then set the two "
        "numbers."},
    Topic{
        "guide", "A sound about you",
        "It goes round you in 12 seconds, or stands to a side of where you face as you press, and "
        "stays "
        "there as you turn. Point at it with your eyes shut. Stand in the middle of a room. G steps "
        "through these, and J through what it plays."},
    Topic{
        "compare", "A and B",
        "Change A only and leave B alone. X goes between the two at equal loudness, so the louder does "
        "not win."},
};
constexpr Topic kFirstTopic{
    "", "In short",
    "Start from the room most like yours, clap, then set Rings for and Loudness of the ring: those two "
    "are most of it. Point at anything to read what it does."};


const Knob &KnobOf(std::string_view key)
{
	const auto knob = std::ranges::find(kKnobs, key, &Knob::key);
	if (knob == kKnobs.end())
		throw std::invalid_argument{std::format("there is no number '{}'", key)};
	return *knob;
}


int PositionOf(const Knob &knob, float value)
{
	const float within = std::clamp(value, knob.least, knob.most);
	const float share = knob.byRatio ? std::log(within / knob.least) / std::log(knob.most / knob.least)
	                                 : (within - knob.least) / (knob.most - knob.least);
	return static_cast<int>(std::lround(share * float{kSliderSteps}));
}


float ValueAt(const Knob &knob, int position)
{
	const float share = static_cast<float>(position) / float{kSliderSteps};
	return knob.byRatio ? knob.least * std::pow(knob.most / knob.least, share)
	                    : std::lerp(knob.least, knob.most, share);
}


std::optional<float> *FreeNumber(Audio::RoomDefinition &room, std::string_view key)
{
	return key == "seconds"  ? &room.seconds
	       : key == "low"    ? &room.low
	       : key == "bright" ? &room.bright
	       : key == "across" ? &room.across
	                         : nullptr;
}


float NumberOf(const Audio::RoomSound &sound, std::string_view key)
{
	return key == "seconds"  ? sound.seconds
	       : key == "low"    ? sound.low
	       : key == "bright" ? sound.bright
	                         : sound.across;
}


std::string *LiningOf(Audio::RoomDefinition &room, std::string_view key)
{
	return key == "walls"     ? &room.walls
	       : key == "floor"   ? &room.floor
	       : key == "ceiling" ? &room.ceiling
	                          : nullptr;
}


Audio::RoomSound AsSet(const Audio::RoomDefinition &room, const Audio::RoomSound &workedOut)
{
	return {
	    .seconds = room.seconds.value_or(workedOut.seconds),
	    .bright = room.bright.value_or(workedOut.bright),
	    .low = room.low.value_or(workedOut.low),
	    .amount = room.amount,
	    .across = room.across.value_or(workedOut.across)};
}


RingRow RowOf(std::string name, const Audio::RoomSound &sound)
{
	return {
	    std::move(name), std::format("{:.2f} s", sound.seconds * sound.low),
	    std::format("{:.2f} s", sound.seconds), std::format("{:.2f} s", sound.seconds * sound.bright),
	    std::format("{:.2f}", sound.amount)};
}


std::string DecibelText(float decibels)
{
	return decibels > kQuietest ? std::format("{:.0f} dB", decibels) : std::string{"-"};
}


std::string TitleOf(const DoorPlan &door, std::size_t from)
{
	const std::optional<std::size_t> to = Beyond(door, from);
	return std::format("To the {}", Places()[to.value_or(from)].title);
}


// By name: "hall-door" as a player reads it.
std::string Spoken(std::string_view name)
{
	std::string text{name};
	std::ranges::replace(text, '-', ' ');
	return text;
}


template <typename T> void Update(Ui::DataModel &model, T &shown, T now)
{
	if (now == shown)
		return;
	shown = std::move(now);
	model.Changed("screen");
}
} // namespace


void RegisterScreens()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<LiningRow>("SoundLab.LiningRow")
		    .Field<&LiningRow::key>("key")
		    .Field<&LiningRow::name>("name")
		    .Field<&LiningRow::surface>("surface");
		RegisterType<NumberRow>("SoundLab.NumberRow")
		    .Field<&NumberRow::key>("key")
		    .Field<&NumberRow::name>("name")
		    .Field<&NumberRow::text>("text")
		    .Field<&NumberRow::position>("position")
		    .Field<&NumberRow::free>("free")
		    .Field<&NumberRow::byHand>("byHand")
		    .Field<&NumberRow::changed>("changed");
		RegisterType<MidiRow>("SoundLab.MidiRow")
		    .Field<&MidiRow::time>("time")
		    .Field<&MidiRow::what>("what")
		    .Field<&MidiRow::since>("since")
		    .Field<&MidiRow::music>("music")
		    .Field<&MidiRow::shown>("shown")
		    .Field<&MidiRow::from>("from");
		RegisterType<WireRow>("SoundLab.WireRow")
		    .Field<&WireRow::time>("time")
		    .Field<&WireRow::sent>("sent")
		    .Field<&WireRow::port>("port")
		    .Field<&WireRow::size>("size")
		    .Field<&WireRow::bytes>("bytes");
		RegisterType<ClockRow>("SoundLab.ClockRow")
		    .Field<&ClockRow::said>("said")
		    .Field<&ClockRow::onBeat>("onBeat");
		RegisterType<KeyRow>("SoundLab.KeyRow")
		    .Field<&KeyRow::left>("left")
		    .Field<&KeyRow::black>("black")
		    .Field<&KeyRow::colour>("colour");
		RegisterType<LampRow>("SoundLab.LampRow")
		    .Field<&LampRow::name>("name")
		    .Field<&LampRow::colour>("colour");
		RegisterType<PlayedRow>("SoundLab.PlayedRow")
		    .Field<&PlayedRow::title>("title")
		    .Field<&PlayedRow::sent>("sent")
		    .Field<&PlayedRow::last>("last")
		    .Field<&PlayedRow::channels>("channels")
		    .Field<&PlayedRow::pedals>("pedals")
		    .Field<&PlayedRow::bend>("bend")
		    .Field<&PlayedRow::modulation>("modulation")
		    .Field<&PlayedRow::keys>("keys");
		RegisterType<PanelScreen>("SoundLab.PanelScreen")
		    .Field<&PanelScreen::played>("played")
		    .Field<&PanelScreen::midi>("midi")
		    .Field<&PanelScreen::notes>("notes")
		    .Field<&PanelScreen::clocks>("clocks")
		    .Field<&PanelScreen::watches>("watches")
		    .Field<&PanelScreen::wire>("wire")
		    .Field<&PanelScreen::send>("send")
		    .Field<&PanelScreen::music>("music")
		    .Field<&PanelScreen::live>("live")
		    .Field<&PanelScreen::meter>("meter")
		    .Field<&PanelScreen::warning>("warning")
		    .Field<&PanelScreen::title>("title")
		    .Field<&PanelScreen::onB>("onB")
		    .Field<&PanelScreen::match>("match")
		    .Field<&PanelScreen::start>("start")
		    .Field<&PanelScreen::linings>("linings")
		    .Field<&PanelScreen::numbers>("numbers")
		    .Field<&PanelScreen::more>("more")
		    .Field<&PanelScreen::others>("others")
		    .Field<&PanelScreen::doors>("doors")
		    .Field<&PanelScreen::claps>("claps")
		    .Field<&PanelScreen::helpName>("helpName")
		    .Field<&PanelScreen::help>("help")
		    .Field<&PanelScreen::changes>("changes")
		    .Field<&PanelScreen::said>("said")
		    .Field<&PanelScreen::place>("place")
		    .Field<&PanelScreen::prompt>("prompt")
		    .Field<&PanelScreen::panel>("panel")
		    .Field<&PanelScreen::helmet>("helmet")
		    .Field<&PanelScreen::headphones>("headphones")
		    .Field<&PanelScreen::head>("head")
		    .Field<&PanelScreen::ears>("ears")
		    .Field<&PanelScreen::guide>("guide")
		    .Field<&PanelScreen::guideSound>("guideSound")
		    .Field<&PanelScreen::vacuum>("vacuum");
		RegisterType<RingRow>("SoundLab.RingRow")
		    .Field<&RingRow::name>("name")
		    .Field<&RingRow::low>("low")
		    .Field<&RingRow::middle>("middle")
		    .Field<&RingRow::high>("high")
		    .Field<&RingRow::amount>("amount");
		RegisterType<SoundRow>("SoundLab.SoundRow")
		    .Field<&SoundRow::name>("name")
		    .Field<&SoundRow::way>("way")
		    .Field<&SoundRow::itself>("itself")
		    .Field<&SoundRow::rings>("rings");
		RegisterType<PlinthScreen>("SoundLab.PlinthScreen")
		    .Field<&PlinthScreen::title>("title")
		    .Field<&PlinthScreen::size>("size")
		    .Field<&PlinthScreen::linings>("linings")
		    .Field<&PlinthScreen::rings>("rings")
		    .Field<&PlinthScreen::doors>("doors")
		    .Field<&PlinthScreen::sounds>("sounds")
		    .Field<&PlinthScreen::note>("note");
		return true;
	}();
	(void)registered;
}


void LabGame::OpenUi(Ui::UiSystem &ui, App::Shell &shell)
{
	m_pUi = &ui;
	m_pModel = &ui.CreateDataModel("lab");
	m_pModel->Bind("screen", &m_shown);
	shell.GiveModsMidi(&m_modsMidi);
	const auto on = [&](std::string_view event, std::size_t count, auto act)
	{
		m_pModel->BindEvent(
		    event,
		    [count, act](const Rml::VariantList &arguments)
		    {
			    if (arguments.size() != count)
				    throw std::logic_error("the panel's document passes other arguments");
			    act(arguments);
		    });
	};
	on("line", 2, [this, &shell](const Rml::VariantList &arguments)
	   { StepLining(shell, arguments[0].Get<Rml::String>(), arguments[1].Get<int>()); });
	on("slide", 2,
	   [this, &shell](const Rml::VariantList &arguments)
	   {
		   SlideNumber(
		       shell, arguments[0].Get<Rml::String>(),
		       static_cast<int>(std::lround(arguments[1].Get<float>())));
	   });
	on("door", 2,
	   [this, &shell](const Rml::VariantList &arguments)
	   {
		   const auto door = static_cast<std::size_t>(arguments[0].Get<int>());
		   const auto position = static_cast<int>(std::lround(arguments[1].Get<float>()));
		   const std::string key = std::to_string(door);
		   const auto shown = std::ranges::find(m_shown.doors, key, &NumberRow::key);
		   if (shown == m_shown.doors.end() || shown->position == position)
			   return;
		   shown->position = position;
		   shell.World().Commands().Push(
		       MoveDoor{static_cast<std::uint32_t>(door), double(position) / double{kSliderSteps}});
	   });
	on("hand", 1, [this, &shell](const Rml::VariantList &arguments)
	   { ByHand(shell, arguments[0].Get<Rml::String>()); });
	on("back", 1, [this, &shell](const Rml::VariantList &arguments)
	   { PutBack(shell, arguments[0].Get<Rml::String>()); });
	on("start", 1, [this, &shell](const Rml::VariantList &arguments)
	   { StepStart(shell, arguments[0].Get<int>()); });
	on("about", 1,
	   [this](const Rml::VariantList &arguments) { m_help = arguments[0].Get<Rml::String>(); });
	on("more", 0, [this](const Rml::VariantList &) { m_more = !m_more; });
	on("clap", 0, [this, &shell](const Rml::VariantList &) { Clap(shell); });
	on("talk", 0, [this, &shell](const Rml::VariantList &) { Talk(shell); });
	on("claps", 0, [this](const Rml::VariantList &) { m_claps = !m_claps; });
	on("wear", 0, [this, &shell](const Rml::VariantList &) { Wear(shell, !m_helmet); });
	on("empty", 0, [this, &shell](const Rml::VariantList &) { Empty(shell, !m_vacuum); });
	on("headphones", 0, [&shell](const Rml::VariantList &) { SwitchHeadphones(shell); });
	on("head", 1,
	   [this, &shell](const Rml::VariantList &arguments) { StepHead(shell, arguments[0].Get<int>()); });
	on("guide", 1,
	   [this](const Rml::VariantList &arguments)
	   {
		   const auto place = static_cast<std::size_t>(arguments[0].Get<int>());
		   PutGuide(m_guideAt == place ? std::nullopt : std::optional{place});
	   });
	on("another", 0, [this](const Rml::VariantList &)
	   { m_guide.programme = (m_guide.programme + 1) % m_programmes.size(); });
	on("swap", 0, [this, &shell](const Rml::VariantList &) { Swap(shell); });
	on("away", 0,
	   [this, &shell](const Rml::VariantList &)
	   {
		   m_tuning->ThrowAway();
		   Apply(shell);
	   });
	on("save", 0, [this](const Rml::VariantList &) { Save(); });
	ui.Show(ui.LoadDocument("ui/lab.rml"));

	m_screens = std::vector<Plinth>(Places().size());
	for (Plinth &plinth : m_screens)
	{
		plinth.screen = ui.CreateScreen(kScreenWidth, kScreenHeight);
		plinth.pModel = &ui.CreateDataModel("plinth", plinth.screen);
		plinth.pModel->Bind("screen", &plinth.shown);
		ui.Show(ui.LoadDocument("ui/plinth.rml", plinth.screen));
	}
}


void LabGame::UpdateUi(App::Shell &shell)
{
	m_modsOut.Update({});
	m_modsMidi.Update();
	if (!m_tuning || m_pModel == nullptr)
		return;
	Update(*m_pModel, m_shown, BuildPanel(shell));

	// The interface opens after the first scene is loaded, and each scene has plinths of its own.
	entt::registry &scene = shell.Scene().Registry();
	for (std::size_t place = 0; place < m_screens.size(); ++place)
		if (!scene.all_of<Scene::ScreensComponent>(m_plinths[place]))
			scene.emplace<Scene::ScreensComponent>(m_plinths[place]).places = {
			    {"face", m_screens[place].screen, 1.0f}};
	if (m_sinceShown < kShowSeconds)
		return;
	m_sinceShown = 0.0;
	for (std::size_t place = 0; place < m_screens.size(); ++place)
		Update(*m_screens[place].pModel, m_screens[place].shown, BuildPlinth(shell, place));
}


const std::string &LabGame::WallsHere() const
{
	return m_tuning->Now().rooms.find(Room())->second.walls;
}


Audio::RoomSound LabGame::WorkedOut(App::Shell &shell, std::string_view room)
{
	const auto kept = m_workedOut.find(room);
	if (kept != m_workedOut.end())
		return kept->second;
	const Audio::Rooms *rooms = shell.Rooms();
	const std::optional<Audio::RoomSound> sound =
	    rooms != nullptr ? rooms->WorkedOut(room) : std::nullopt;

	// Without sound, or before it has been looked for, there is nothing to say of it.
	if (!sound)
		return {};
	return m_workedOut.emplace(std::string{room}, *sound).first->second;
}


std::string LabGame::OpenText(const App::Shell &shell, std::size_t door) const
{
	const auto *leaf = shell.Snapshot().Get<Leaf>(m_leaves[door]);
	const double open = leaf != nullptr ? leaf->open : 0.0;
	return open <= 0.0 ? "shut" : std::format("{:.0f} % open", open * 100.0);
}


PanelScreen LabGame::BuildPanel(App::Shell &shell)
{
	PanelScreen screen;
	const Place &place = Places()[m_place];
	screen.place = place.title;
	screen.panel = m_panel;
	screen.helmet = m_helmet;
	screen.vacuum = m_vacuum;
	screen.headphones = shell.Audio() != nullptr && shell.Audio()->Headphones();
	screen.midi = m_midi.Said(shell.Audio());
	screen.notes = m_midi.Rows();
	screen.clocks = m_midi.Clocks();
	screen.watches = m_wire.Shows();
	screen.wire = m_wire.Rows();
	screen.send = m_send.Said();
	screen.music = m_music.Said(shell.Audio(), m_midi.Followed());
	const LabKeys::Clock::time_point now = LabKeys::Clock::now();
	if (!screen.midi.empty())
		screen.played.push_back(m_midi.Keys().Shown("Received", false, now));
	if (const LabKeys *pSent = m_send.Keys())
		screen.played.push_back(pSent->Shown("Sent", true, now));
	if (const Audio::AudioSystem *audio = shell.Audio())
		screen.live = m_live.Said(*audio);
	screen.meter = m_live.Meter();
	screen.warning = m_live.Warning();
	if (const std::optional<Aim> aim = Aimed())
	{
		if (aim->door)
			screen.prompt =
			    std::format("E  {}: {}", Spoken(Doors()[aim->index].name), OpenText(shell, aim->index));
		else
			screen.prompt = std::format(
			    "E  {} {} · F  play something else", m_speakers[aim->index].on ? "stop" : "play",
			    m_programmes[m_speakers[aim->index].programme].name);
	}
	screen.onB = m_tuning->OnB();
	if (!m_panel)
		return screen;

	screen.title = place.title;
	screen.said = m_said;
	if (m_turned != 1.0f)
		screen.match =
		    std::format("{:+.1f} dB, to be as loud as the other", 20.0f * std::log10(m_turned));
	for (const Change &change : m_tuning->Changes())
	{
		// Pitches are several lines, which the sliders have said.
		const std::string value = change.value.value_or(
		    change.key == "floor" || change.key == "ceiling" ? "as the walls" : "worked out");
		screen.changes.push_back(
		    std::format(
		        "{}: {} {}", change.file.filename().string(), change.key,
		        value.starts_with('\n') ? "moved" : value));
	}

	screen.more = m_more;
	screen.claps = m_claps;
	Setting setting = m_tuning->Now();
	Setting loaded = m_tuning->Loaded();
	const std::string_view here = Room();
	Audio::RoomDefinition *pRoom = here.empty() ? nullptr : &setting.rooms.find(here)->second;
	const Audio::RoomSound worked = pRoom != nullptr ? WorkedOut(shell, here) : Audio::RoomSound{};
	if (pRoom != nullptr)
	{
		const std::optional<std::size_t> start = StartHere();
		screen.start = !start ? "your own" : *start == 0 ? "as it was" : m_starts[*start - 1].name;
		for (const auto &[key, name] : std::array<std::pair<std::string_view, std::string_view>, 3>{
		         {{"walls", "Walls"}, {"floor", "Floor"}, {"ceiling", "Ceiling"}}})
		{
			const std::string &own = *LiningOf(*pRoom, key);
			screen.linings.push_back(
			    {std::string{key}, std::string{name}, own.empty() ? pRoom->walls : own});
		}
	}
	screen.head = setting.head;
	screen.guide = m_guideAt ? kGuidePlaces[*m_guideAt].name : std::string_view{};
	screen.guideSound = m_programmes[m_guide.programme].name;
	for (std::size_t index = 0; index < kKnobs.size(); ++index)
	{
		const Knob &knob = kKnobs[index];
		const bool ears = knob.key.starts_with("head");
		if (ears ? !screen.headphones : index >= kFirst && !m_more)
			continue;
		if (knob.key.starts_with("helmet") && !m_helmet)
			continue;
		NumberRow row{.key = std::string{knob.key}, .name = std::string{knob.name}};
		float value = 0.0f;
		std::optional<float> *pFree = pRoom != nullptr ? FreeNumber(*pRoom, knob.key) : nullptr;
		if (pFree != nullptr)
		{
			row.free = true;
			row.byHand = pFree->has_value();
			value = pFree->value_or(NumberOf(worked, knob.key));
			row.changed = *pFree != *FreeNumber(loaded.rooms.find(here)->second, knob.key);
		}
		else if (const float *pValue = FixedNumber(setting, knob.key))
		{
			value = *pValue;
			row.changed = value != *FixedNumber(loaded, knob.key);
		}
		else
			continue;
		row.text = std::format("{}{}", Written(value), knob.unit);
		row.position = PositionOf(knob, value);
		(ears             ? screen.ears
		 : index < kFirst ? screen.numbers
		                  : screen.others)
		    .push_back(std::move(row));
	}
	const auto knob = std::ranges::find(kKnobs, m_help, &Knob::key);
	const auto topic = std::ranges::find(kTopics, m_help, &Topic::key);
	screen.helpName = knob != kKnobs.end()     ? knob->name
	                  : topic != kTopics.end() ? topic->name
	                                           : kFirstTopic.name;
	screen.help = HelpText();
	for (std::size_t door = 0; m_more && door < Doors().size(); ++door)
		if (Beyond(Doors()[door], m_place))
		{
			const auto *leaf = shell.Snapshot().Get<Leaf>(m_leaves[door]);
			const double open = leaf != nullptr ? leaf->toOpen : 0.0;
			screen.doors.push_back(
			    {.key = std::to_string(door),
			     .name = TitleOf(Doors()[door], m_place),
			     .text = OpenText(shell, door),
			     .position = static_cast<int>(std::lround(open * double{kSliderSteps}))});
		}
	return screen;
}


std::string LabGame::HelpText() const
{
	const auto knob = std::ranges::find(kKnobs, m_help, &Knob::key);
	if (knob != kKnobs.end())
		return std::format("{} Click its name to put it back as it was.", knob->help);
	const auto topic = std::ranges::find(kTopics, m_help, &Topic::key);
	const std::string_view help = topic != kTopics.end() ? topic->help : kFirstTopic.help;
	const std::optional<std::size_t> start = StartHere();
	if (m_help != "start" || !start || *start == 0)
		return std::string{help};
	const RoomStart &room = m_starts[*start - 1];
	return std::format(
	    "{}, {} by {} by {} m. {}", room.name, Written(room.metres.x), Written(room.metres.y),
	    Written(room.metres.z), help);
}


PlinthScreen LabGame::BuildPlinth(App::Shell &shell, std::size_t index)
{
	const Place &place = Places()[index];
	PlinthScreen screen;
	screen.title = place.title;
	const glm::dvec3 size = place.greatest - place.least;
	for (std::size_t door = 0; door < Doors().size(); ++door)
		if (Beyond(Doors()[door], index))
			screen.doors.push_back({"", TitleOf(Doors()[door], index), OpenText(shell, door)});
	if (place.room.empty())
	{
		screen.size = std::format("{:.0f} by {:.0f} m, open to the sky", size.x, size.z);
		screen.note = m_vacuum ? "A vacuum: nothing is heard out here but what you wear."
		                       : "Nothing rings out here. What comes back is off the buildings: clap.";
	}
	else
	{
		screen.size = std::format(
		    "{:.1f} by {:.1f} m, {:.1f} m high: {:.0f} cubic metres", size.x, size.z, size.y,
		    size.x * size.y * size.z);
		const Audio::RoomDefinition &room = m_tuning->Now().rooms.find(place.room)->second;
		const auto own = [&](const std::string &surface)
		{ return surface.empty() ? room.walls : surface; };
		screen.linings = {
		    {"", "Walls", room.walls},
		    {"", "Floor", own(room.floor)},
		    {"", "Ceiling", own(room.ceiling)}};
		if (shell.Rooms() != nullptr)
		{
			const Audio::RoomSound worked = WorkedOut(shell, place.room);
			screen.rings = {RowOf("Worked out", worked), RowOf("As set", AsSet(room, worked))};
			screen.rings.front().amount = "";
		}
	}
	if (place.room == kCabin)
		screen.note = std::format(
		    "A frame of its own, an engine bolted outside; {} about it.",
		    m_vacuum ? "a vacuum" : "air");
	const Audio::AudioSystem *audio = shell.Audio();
	if (index != m_place || audio == nullptr)
		return screen;

	for (const Audio::HeardSound &sound : audio->Heard())
	{
		if (screen.sounds.size() == kMostRows ||
		    std::max(sound.decibels, sound.ringDecibels) < kQuietest)
			break;
		SoundRow row{.name = Spoken(std::filesystem::path{sound.path}.stem().string())};
		for (std::size_t speaker = 0; speaker < Speakers().size(); ++speaker)
		{
			const glm::dvec3 &foot = Speakers()[speaker].foot;
			if (glm::distance(foot + glm::dvec3{0.0, kSpeakerHeight, 0.0}, sound.position) < kAt)
				row.name = std::format(
				    "{}, {}", m_programmes[m_speakers[speaker].programme].name,
				    Places()[PlaceAt(foot)].title);
		}
		switch (sound.by)
		{
			case Audio::SoundPath::Straight: row.way = "straight"; break;
			case Audio::SoundPath::Doors: row.way = "by a door"; break;
			case Audio::SoundPath::Wall: row.way = "through the wall"; break;
			case Audio::SoundPath::Structure: row.way = "by the structure"; break;
		}
		if (sound.by == Audio::SoundPath::Doors && sound.door)
			for (const DoorPlan &door : Doors())
				if (glm::distance(door.sill + glm::dvec3{0.0, door.height / 2.0, 0.0}, *sound.door) <
				    door.height)
					row.way = std::format("by the {}", Spoken(door.name));
		row.way += std::format(", {:.0f} m", sound.metres);
		row.itself = DecibelText(sound.decibels);
		row.rings = DecibelText(sound.ringDecibels);
		screen.sounds.push_back(std::move(row));
	}
	return screen;
}


float *LabGame::FixedNumber(Setting &setting, std::string_view key) const
{
	if (key == "reflected")
		return &setting.reflected;
	if (key == "head-size")
		return &setting.headSize;
	if (key == "head-shadow")
		return &setting.headShadow;
	if (key == "helmet-decibels")
		return &setting.helmet.shellDecibels;
	if (key == "helmet-muffle")
		return &setting.helmet.shellMuffle;
	if (key == "helmet-amount")
		return &setting.helmet.amount;
	if (key == "helmet-height")
		return &setting.helmetPitches.height;
	if (key == "helmet-seconds")
		return &setting.helmetPitches.seconds;
	const std::string_view here = Room();
	if (key.starts_with("frame"))
		return here != kCabin          ? nullptr
		       : key == "frame-amount" ? &setting.frame.amount
		       : key == "frame-below"  ? &setting.frame.below
		       : key == "frame-height" ? &setting.framePitches.height
		                               : &setting.framePitches.seconds;
	if (key == "amount")
		return here.empty() ? nullptr : &setting.rooms.find(here)->second.amount;
	if (!key.starts_with("door") && here.empty())
		return nullptr;
	const auto surface = setting.surfaces.find(key.starts_with("door") ? kDoorSurface : WallsHere());
	if (surface == setting.surfaces.end())
		return nullptr;
	return key.ends_with("muffle") ? &surface->second.wallMuffle : &surface->second.wallDecibels;
}


void LabGame::SetLining(App::Shell &shell, std::string_view key, std::string_view surface)
{
	const std::string_view here = Room();
	if (here.empty())
		throw std::invalid_argument{"what is out of doors is not tuned"};
	std::string *pLining = LiningOf(m_tuning->Now().rooms.find(here)->second, key);
	if (pLining == nullptr || std::ranges::find(m_surfaces, surface) == m_surfaces.end())
		throw std::invalid_argument{std::format("there is no '{}' of '{}'", key, surface)};
	*pLining = surface;
	Apply(shell);
}


void LabGame::StepLining(App::Shell &shell, std::string_view key, int by)
{
	const std::string_view here = Room();
	if (here.empty())
		return;
	Audio::RoomDefinition &room = m_tuning->Now().rooms.find(here)->second;
	const std::string *pLining = LiningOf(room, key);
	if (pLining == nullptr)
		return;
	const auto count = static_cast<int>(m_surfaces.size());
	const auto at = std::ranges::find(m_surfaces, pLining->empty() ? room.walls : *pLining);
	const int next = (static_cast<int>(at - m_surfaces.begin()) + by + count) % count;
	SetLining(shell, key, m_surfaces[static_cast<std::size_t>(next)]);
}


void LabGame::SetNumber(App::Shell &shell, std::string_view key, float value)
{
	const Knob &knob = KnobOf(key);
	Setting &setting = m_tuning->Now();
	const std::string_view here = Room();
	float set = AsWritten(std::clamp(value, knob.least, knob.most));
	if (key == "reflected" || key.starts_with("head"))
		set = std::round(set);
	if (std::optional<float> *pFree =
	        here.empty() ? nullptr : FreeNumber(setting.rooms.find(here)->second, key))
		*pFree = set;
	else if (float *pValue = FixedNumber(setting, key))
		*pValue = set;
	else
		throw std::invalid_argument{std::format("'{}' is not of this place", key)};
	m_help = key;
	Apply(shell);
}


void LabGame::PutBack(App::Shell &shell, std::string_view key)
{
	Setting &setting = m_tuning->Now();
	Setting loaded = m_tuning->Loaded();
	const std::string_view here = Room();
	if (std::optional<float> *pFree =
	        here.empty() ? nullptr : FreeNumber(setting.rooms.find(here)->second, key))
		*pFree = *FreeNumber(loaded.rooms.find(here)->second, key);
	else if (float *pValue = FixedNumber(setting, KnobOf(key).key))
		*pValue = *FixedNumber(loaded, key);
	else
		throw std::invalid_argument{std::format("'{}' is not of this place", key)};
	Apply(shell);
}


Audio::RoomDefinition LabGame::StartAt(std::size_t start) const
{
	return Like(
	    m_tuning->Now().rooms.find(Room())->second,
	    start == 0 ? m_tuning->Loaded().rooms.find(Room())->second : m_starts.at(start - 1).Room());
}


std::optional<std::size_t> LabGame::StartHere() const
{
	const std::string_view here = Room();
	if (here.empty())
		return std::nullopt;
	const Audio::RoomDefinition &room = m_tuning->Now().rooms.find(here)->second;
	for (std::size_t start = 0; start <= m_starts.size(); ++start)
		if (StartAt(start) == room)
			return start;
	return std::nullopt;
}


void LabGame::StartFrom(App::Shell &shell, std::size_t start)
{
	const std::string_view here = Room();
	if (here.empty())
		throw std::invalid_argument{"what is out of doors is not tuned"};
	m_tuning->Now().rooms.find(here)->second = StartAt(start);
	m_start = start;
	m_help = "start";
	Apply(shell);
}


void LabGame::StepStart(App::Shell &shell, int by)
{
	if (Room().empty())
		return;
	const auto count = static_cast<int>(m_starts.size()) + 1;
	const auto at = static_cast<int>(StartHere().value_or(m_start));
	m_sinceMoved = 0.0;
	StartFrom(shell, static_cast<std::size_t>((at + by + count) % count));
}


void LabGame::SlideNumber(App::Shell &shell, std::string_view key, int position)
{
	// A slider says so too when it is moved to where the number is.
	for (const std::vector<NumberRow> &rows : {std::cref(m_shown.numbers), std::cref(m_shown.others)})
		for (const NumberRow &row : rows)
			if (row.key == key && row.position == position)
				return;
	m_sinceMoved = 0.0;
	SetNumber(shell, key, ValueAt(KnobOf(key), position));
}


void LabGame::ByHand(App::Shell &shell, std::string_view key)
{
	const std::string_view here = Room();
	std::optional<float> *pFree =
	    here.empty() ? nullptr : FreeNumber(m_tuning->Now().rooms.find(here)->second, key);
	if (pFree == nullptr)
		throw std::invalid_argument{std::format("'{}' is never worked out", key)};
	if (pFree->has_value())
		pFree->reset();
	else
		*pFree = AsWritten(NumberOf(WorkedOut(shell, here), key));
	Apply(shell);
}


void LabGame::Save()
{
	try
	{
		std::string files;
		for (const std::filesystem::path &file : m_tuning->Save())
			files += std::format("{}{}", files.empty() ? "" : ", ", file.filename().string());
		m_said = files.empty() ? "Nothing to write" : std::format("Written: {}", files);
		Core::Log(Core::Severity::Info, kLab, "{}", m_said);
	}
	catch (const std::exception &error)
	{
		m_said = error.what();
		Core::Log(Core::Severity::Error, kLab, "{}", m_said);
	}
}
} // namespace Jettison::SoundLab
