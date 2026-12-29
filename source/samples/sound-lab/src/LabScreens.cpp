#include "LabGame.h"

#include <RmlUi/Core/Variant.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <filesystem>
#include <format>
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

struct Knob
{
	std::string_view key;
	std::string_view name;
	std::string_view unit;
	float least;
	float most;

	// Even by its logarithm: as the ear has a time or a length.
	bool byRatio{false};
};
constexpr std::array kKnobs{
    Knob{"seconds", "Rings for", " s", 0.1f, 12.0f, true},
    Knob{"low", "Lows, beside the middle", " x", 0.25f, 4.0f, true},
    Knob{"bright", "Highs, beside the middle", " x", 0.05f, 1.0f},
    Knob{"across", "First echo, as if across", " m", 0.5f, 100.0f, true},
    Knob{"amount", "Loudness of the ring", " x", 0.0f, 1.5f},
    Knob{"reflected", "Sounds with first reflections", "", 0.0f, float{Audio::kMostReflected}},
    Knob{"wall-decibels", "Its walls take", " dB", 0.0f, 80.0f},
    Knob{"wall-muffle", "Its walls muffle", "", 0.0f, 1.0f},
    Knob{"door-decibels", "A shut door takes", " dB", 0.0f, 80.0f},
    Knob{"door-muffle", "A shut door muffles", "", 0.0f, 1.0f},
    Knob{"frame-amount", "Loudness by its frame", " x", 0.0f, 3.0f},
    Knob{"frame-below", "The frame is dull over", " Hz", 40.0f, 4000.0f, true},
    Knob{"frame-height", "The frame's pitches", " x", 0.5f, 2.0f, true},
    Knob{"frame-seconds", "And how long they ring", " x", 0.25f, 4.0f, true},
    Knob{"helmet-decibels", "The helmet takes", " dB", 0.0f, 40.0f},
    Knob{"helmet-muffle", "The helmet muffles", "", 0.0f, 1.0f},
    Knob{"helmet-amount", "Your voice in it", " x", 0.0f, 3.0f},
    Knob{"helmet-height", "The helmet's pitches", " x", 0.5f, 2.0f, true},
    Knob{"helmet-seconds", "And how long they ring", " x", 0.25f, 4.0f, true},
};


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
		    .Field<&NumberRow::byHand>("byHand");
		RegisterType<PanelScreen>("SoundLab.PanelScreen")
		    .Field<&PanelScreen::title>("title")
		    .Field<&PanelScreen::onB>("onB")
		    .Field<&PanelScreen::match>("match")
		    .Field<&PanelScreen::linings>("linings")
		    .Field<&PanelScreen::numbers>("numbers")
		    .Field<&PanelScreen::doors>("doors")
		    .Field<&PanelScreen::changes>("changes")
		    .Field<&PanelScreen::said>("said")
		    .Field<&PanelScreen::place>("place")
		    .Field<&PanelScreen::prompt>("prompt")
		    .Field<&PanelScreen::panel>("panel")
		    .Field<&PanelScreen::helmet>("helmet")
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
	on("wear", 0, [this, &shell](const Rml::VariantList &) { Wear(shell, !m_helmet); });
	on("empty", 0, [this, &shell](const Rml::VariantList &) { Empty(shell, !m_vacuum); });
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
		const std::string value = change.value.value_or("worked out");
		screen.changes.push_back(
		    std::format(
		        "{}: {} {}", change.file.filename().string(), change.key,
		        value.starts_with('\n') ? "moved" : value));
	}

	Setting setting = m_tuning->Now();
	const std::string_view here = Room();
	Audio::RoomDefinition *pRoom = here.empty() ? nullptr : &setting.rooms.find(here)->second;
	const Audio::RoomSound worked = pRoom != nullptr ? WorkedOut(shell, here) : Audio::RoomSound{};
	if (pRoom != nullptr)
		for (const auto &[key, name] : std::array<std::pair<std::string_view, std::string_view>, 3>{
		         {{"walls", "Walls"}, {"floor", "Floor"}, {"ceiling", "Ceiling"}}})
		{
			const std::string &own = *LiningOf(*pRoom, key);
			screen.linings.push_back(
			    {std::string{key}, std::string{name}, own.empty() ? pRoom->walls : own});
		}
	for (const Knob &knob : kKnobs)
	{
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
		}
		else if (const float *pValue = FixedNumber(setting, knob.key))
			value = *pValue;
		else
			continue;
		row.text = std::format("{}{}", Written(value), knob.unit);
		row.position = PositionOf(knob, value);
		screen.numbers.push_back(std::move(row));
	}
	for (std::size_t door = 0; door < Doors().size(); ++door)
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
	if (key == "reflected")
		set = std::round(set);
	if (std::optional<float> *pFree =
	        here.empty() ? nullptr : FreeNumber(setting.rooms.find(here)->second, key))
		*pFree = set;
	else if (float *pValue = FixedNumber(setting, key))
		*pValue = set;
	else
		throw std::invalid_argument{std::format("'{}' is not of this place", key)};
	Apply(shell);
}


void LabGame::SlideNumber(App::Shell &shell, std::string_view key, int position)
{
	// A slider says so too when it is moved to where the number is.
	const auto shown = std::ranges::find(m_shown.numbers, key, &NumberRow::key);
	if (shown == m_shown.numbers.end() || shown->position == position)
		return;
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
