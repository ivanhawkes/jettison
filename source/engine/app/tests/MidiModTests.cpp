// An instrument controlled from a mod's window (docs/midi-mods.md): the test mods' scripts over the
// exchange, a made-up instrument at a port of the suite's own, which is the only one they are shown.
#include "HudPanels.h"
#include "ModFiles.h"
#include "ModMidi.h"
#include "ModScreens.h"
#include "ModSettings.h"

#include "TestTypes.h"
#include "input/tests/Fixture.h"

#include <jettison/core/Config.h>
#include <jettison/host/Package.h>
#include <jettison/input/MidiExchange.h>
#include <jettison/input/MidiOutput.h>
#include <jettison/script/ScriptDefinition.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/time/MusicClock.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>

#include <RmlUi/Core/Input.h>
#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <map>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace Jettison;
using namespace std::chrono_literals;

namespace
{
using Names = std::vector<std::string>;
using Bytes = std::vector<std::uint8_t>;
using Input::HasSequencer;
using Input::Instrument;
using Input::Within;

constexpr int kSounds = 384;
constexpr int kNameSize = 16;
constexpr double kFrame = 1.0 / 60.0;


// Seven bytes as eight, as the instrument has its own way of it: written here apart from the library.
Bytes Packed(const Bytes &data)
{
	Bytes packed;
	for (std::size_t group = 0; group < data.size(); group += 7)
	{
		const std::size_t high = packed.size();
		packed.push_back(0);
		for (std::size_t place = 0; place < 7 && group + place < data.size(); ++place)
		{
			packed[high] |= static_cast<std::uint8_t>((data[group + place] >> 7) << place);
			packed.push_back(data[group + place] & 0x7F);
		}
	}
	return packed;
}


Bytes Unpacked(const Bytes &packed)
{
	Bytes data;
	for (std::size_t group = 0; group < packed.size(); group += 8)
		for (std::size_t place = 0; place < 7 && group + 1 + place < packed.size(); ++place)
			data.push_back(
			    static_cast<std::uint8_t>(
			        ((packed[group] >> place) & 1) << 7 | packed[group + 1 + place]));
	return data;
}


std::uint8_t SumOf(const Bytes &bytes)
{
	return static_cast<std::uint8_t>(std::accumulate(bytes.begin(), bytes.end(), 0) & 0x7F);
}


// The instrument that src/synth.rs says there is, by what its comment says alone.
class MadeUp
{
  public:
	enum class Mood : std::uint8_t
	{
		Well,

		// Says nothing at all.
		Silent,

		// Its memory is protected.
		Protected,

		// Its cable is out as it is half way through an answer.
		Halved,

		// An answer damaged on the way.
		Noisy
	};

	explicit MadeUp(const std::string &name) : m_name{name}
	{
		for (int number = 0; number < kSounds; ++number)
		{
			std::string sound = std::format("{} {}", number % 3 == 0 ? "Bass" : "Strings", number);
			sound.resize(kNameSize, ' ');
			Bytes data{sound.begin(), sound.end()};
			for (int fader = 0; fader < 4; ++fader)
				data.push_back(static_cast<std::uint8_t>((number + fader * 20) % 128));

			// No text, so the packing is put to use.
			data[kNameSize - 1] = number == 5 ? 0xC1 : ' ';
			sounds.push_back(std::move(data));
		}
		Plug();
	}


	void Plug()
	{
		m_instrument.emplace(m_name);
	}


	void Pull()
	{
		m_instrument.reset();
		m_coming.clear();
	}


	void Say(const Bytes &message) const
	{
		m_instrument->Exclusive(message);
	}


	void Answer()
	{
		if (!m_instrument)
			return;
		for (const Input::MidiMessage &message : m_instrument->Heard())
		{
			m_coming.insert(m_coming.end(), message.bytes.begin(), message.bytes.end());
			if (m_coming.back() != 0xF7)
				continue;
			heard.push_back(std::exchange(m_coming, {}));
			if (mood != Mood::Silent)
				Answer(heard.back());
			if (!m_instrument)
				return;
		}
	}


	// How many of what it heard were of a kind.
	std::ptrdiff_t Count(std::uint8_t kind) const
	{
		return std::ranges::count_if(
		    heard, [&](const Bytes &message) { return message.size() > 4 && message[3] == kind; });
	}

	Mood mood{Mood::Well};
	std::vector<Bytes> sounds;
	std::vector<Bytes> heard;
	std::map<int, int> faders;

	// Says it has done what a fader asks only once this is off, as a slow one would.
	bool slow{false};

  private:
	static Bytes SoundMessage(std::uint8_t high, std::uint8_t low, const Bytes &data)
	{
		const Bytes packed = Packed(data);
		Bytes message{0xF0, 0x7D, 0x00, 0x44, high, low};
		message.insert(message.end(), packed.begin(), packed.end());
		message.push_back(SumOf(packed));
		message.push_back(0xF7);
		return message;
	}


	void Answer(const Bytes &message)
	{
		const Bytes done{0xF0, 0x7D, 0x00, 0x7F, 0xF7};
		const Bytes refused{0xF0, 0x7D, 0x00, 0x7E, 0x01, 0xF7};
		if (message == Bytes{0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7})
			return Say({0xF0, 0x7E, 0x00, 0x06, 0x02, 0x7D, 0x01, 0x00, 0x02, 0x00, 1, 0, 0, 0, 0xF7});
		switch (message[3])
		{
			case 0x01: Say({0xF0, 0x7D, 0x00, 0x41, 'M', 'U', '-', '1', 0xF7}); break;
			case 0x02:
				for (int number = 0; number < kSounds; ++number)
				{
					Bytes one{
					    0xF0,
					    0x7D,
					    0x00,
					    0x42,
					    static_cast<std::uint8_t>(number >> 7),
					    static_cast<std::uint8_t>(number & 0x7F)};
					const Bytes &sound = sounds[static_cast<std::size_t>(number)];
					one.insert(one.end(), sound.begin(), sound.begin() + kNameSize - 1);
					one.push_back(0xF7);
					if (mood == Mood::Halved && number == kSounds / 2)
					{
						one.resize(9);
						Say(one);
						return Pull();
					}
					Say(one);
				}
				Say({0xF0, 0x7D, 0x00, 0x43, 0xF7});
				break;
			case 0x03:
			{
				Bytes sound = SoundMessage(
				    message[4], message[5],
				    sounds[static_cast<std::size_t>(message[4] * 128 + message[5])]);
				if (mood == Mood::Noisy)
					sound[10] ^= 1;
				Say(sound);
				break;
			}
			case 0x05:
				faders[message[4]] = message[5];
				if (!slow)
					Say(done);
				break;
			case 0x06:
			{
				const Bytes packed{message.begin() + 6, message.end() - 2};
				if (mood == Mood::Protected || SumOf(packed) != message[message.size() - 2])
					return Say(refused);
				sounds[static_cast<std::size_t>(message[4] * 128 + message[5])] = Unpacked(packed);
				Say(done);
				break;
			}
			default: Say(refused);
		}
	}

	std::string m_name;
	std::optional<Instrument> m_instrument;
	Bytes m_coming;
};


// A player's run with the mod, over their files, and what the shell has of it.
struct Run
{
	Vfs::FileSystem files;
	Input::MidiInput input;
	Input::MidiOutput output;
	Input::MidiExchange exchange{input, output};
	std::string port{Input::NameOf("made up") + " MIDI 1"};
	Core::Config panelSettings;
	std::optional<Ui::UiSystem> ui;
	std::optional<Script::ScriptHost> scripts;
	std::optional<App::ModSettings> kept;
	std::optional<App::ModFiles> keptFiles;
	std::optional<App::ModMidi> midi;
	std::optional<App::HudPanels> panels;
	std::optional<App::ModScreens> screens;
	MadeUp *pMadeUp{nullptr};
	Input::Clock::time_point began{Input::Clock::now()};
	std::string document;


	Run(const Test::Scratch &scratch, MadeUp &madeUp, const std::string &mod)
	    : pMadeUp{&madeUp}, document{std::format("@{}/ui/{}/{}.rml", mod, mod, mod)}
	{
		// None of the machine's own, whatever is plugged in.
		exchange.LeaveOut([this](std::string_view name) { return name != port; });
		ScriptTest::RegisterTypes();
		App::RegisterArrangeScreenTypes();
		if (!std::filesystem::exists(scratch.Path(mod)))
		{
			std::filesystem::copy(
			    std::filesystem::path{JETTISON_TEST_MODS_DIR} / mod, scratch.Path(mod),
			    std::filesystem::copy_options::recursive);
			std::filesystem::copy_file(
			    std::filesystem::path{JETTISON_TEST_MOD_SCRIPTS} / (mod + ".wasm"),
			    scratch.Path(std::format("{}/ui/scripts/{}.wasm", mod, mod)));
		}
		files.AddMount({"engine", JETTISON_ASSET_SOURCE_DIR, false});
		files.AddMount({"mod:" + mod, scratch.Path(mod), false});
		files.AddMount({"user", scratch.Path("user"), true});
		ui.emplace(files, 1280, 720);
		ui->LoadFont("fonts/Roboto-Medium.ttf");
		ui->LoadFont("fonts/Hack-Regular.ttf");
		ui->SetLanguage("en");
		scripts.emplace(files);
		Sim::DefinitionRegistry definitions{files};
		Script::LoadDefinitions(definitions, Script::kScreenScriptDirectory);
		REQUIRE(scripts->LoadAll(definitions, {}, Script::Reach::Screen) == 1);
		kept.emplace(scratch.Path("user/mod-settings.bin"), *scripts);
		keptFiles.emplace(files, *scripts);
		midi.emplace(exchange, *scripts);
		panels.emplace(*ui, panelSettings, [] {});
		screens.emplace(*ui, files, *scripts, *panels);
		Frame();
		screens->Press(mod, "open", {});
		Frame();
	}


	~Run()
	{
		kept->Write();
	}


	Run(const Run &) = delete;

	Run &operator=(const Run &) = delete;


	void Frame()
	{
		pMadeUp->Answer();
		output.Update(Time::MusicClock{});
		exchange.Update();
		midi->Deliver(began);
		screens->Deliver(m_seconds += kFrame);
		ui->Update(m_seconds);
	}


	template <typename Until> bool Comes(Until until)
	{
		return Within(
		    [&]
		    {
			    Frame();
			    return until();
		    });
	}


	std::optional<Ui::ElementInfo> Find(std::string_view element) const
	{
		for (Ui::ElementInfo &each : ui->Elements(document))
			if (each.name == element)
				return std::move(each);
		return std::nullopt;
	}


	std::string Shown(std::string_view element) const
	{
		const std::optional<Ui::ElementInfo> found = Find(element);
		return found ? found->text : "none";
	}


	bool Says(std::string_view words)
	{
		return Comes([&] { return State().find(words) != std::string::npos; });
	}


	// What the window says is going on, in whichever of its words is shown.
	std::string State() const
	{
		for (const Ui::ElementInfo &each : ui->Elements(document))
			if (each.name.starts_with("state/"))
				return each.text;
		return "nothing";
	}


	void Press(std::string_view element)
	{
		ui->Press(document, element);
		Frame();
	}


	void Key(int key)
	{
		ui->Key(static_cast<Rml::Input::KeyIdentifier>(key), true, 0);
		ui->Key(static_cast<Rml::Input::KeyIdentifier>(key), false, 0);
		Frame();
	}

  private:
	double m_seconds{0.0};
};
} // namespace


TEST_CASE("MIDI mod: a port chosen in the window, and its sounds listed, found, got and told of")
{
	if (!HasSequencer())
	{
		MESSAGE("No sequencer here (/dev/snd/seq): nothing is plugged in");
		return;
	}
	const Test::Scratch scratch{"midi-mod-tests"};
	const Test::LogCapture log{"script"};
	MadeUp madeUp{Input::NameOf("made up")};
	Run run{scratch, madeUp, "synth"};
	CHECK(run.State() == "Choose the port that your instrument is at.");
	CHECK(run.Shown("port-0") == run.port);
	CHECK(run.Shown("port-1") == "none");

	// Nothing is sent by a window that opens.
	for (int frame = 0; frame < 10; ++frame)
		run.Frame();
	CHECK(madeUp.heard.empty());
	run.Press("use-0");
	CHECK(run.Says("Ready."));
	CHECK(run.Shown("instrument") == "MU-1");
	run.Press("tab-sounds");
	CHECK(run.Find("tab-sounds")->chosen == true);
	CHECK(run.Shown("port-0") == "none");
	CHECK(run.Shown("count") == std::to_string(kSounds));
	CHECK(run.Shown("sound-0") == "Bass 0");
	CHECK(run.Shown(std::format("sound-{}", kSounds - 1)) == "Strings 383");

	// Found by a part of the name, typed.
	REQUIRE(run.ui->Focus(run.ui->ModDocuments().front(), "find"));
	for (const char letter : {'b', 'a', 's', 's', ' ', '3', '6'})
		run.ui->Text(static_cast<char32_t>(letter));
	CHECK(run.Comes([&] { return run.Shown("sound-5") == "none"; }));
	CHECK(run.Shown("sound-0") == "Bass 36");
	CHECK(run.Shown("sound-1") == "Bass 360");
	CHECK(run.Shown("sound-3") == "Bass 366");
	run.Press("get-2");
	CHECK(run.Comes([&] { return madeUp.Count(3) == 1; }));
	CHECK(run.Says("Ready."));
	run.Press("tab-edit");
	CHECK(run.Shown("number") == "363");
	CHECK(run.Shown("sound") == "Bass 363");
	CHECK(run.Shown("cutoff-is") == std::to_string(363 % 128));
	CHECK(run.Find("release")->value.value_or("") == std::format("{}.000000", (363 + 60) % 128));
	CHECK_FALSE(log.Contains("trapped"));
}


TEST_CASE(
    "MIDI mod: a fader sends its newest place once it is answered, and follows the instrument's own")
{
	if (!HasSequencer())
		return;
	const Test::Scratch scratch{"midi-mod-tests"};
	MadeUp madeUp{Input::NameOf("made up")};
	Run run{scratch, madeUp, "synth"};
	run.Press("use-0");
	REQUIRE(run.Says("Ready."));
	run.screens->Press("synth", "get", std::vector<std::string>{"10"});
	REQUIRE(run.Comes([&] { return run.Shown("number") == "none" && madeUp.Count(3) == 1; }));
	run.Press("tab-edit");
	REQUIRE(run.Comes([&] { return run.Shown("cutoff-is") == "10"; }));

	// Dragged over forty places while the instrument takes its time over the first.
	madeUp.slow = true;
	REQUIRE(run.ui->Focus(run.ui->ModDocuments().front(), "cutoff"));
	for (int step = 0; step < 40; ++step)
		run.Key(Rml::Input::KI_RIGHT);
	CHECK(run.Shown("cutoff-is") == "50");
	REQUIRE(run.Comes([&] { return madeUp.Count(5) == 1; }));
	madeUp.slow = false;
	madeUp.Say({0xF0, 0x7D, 0x00, 0x7F, 0xF7});
	CHECK(run.Comes([&] { return madeUp.faders[0] == 50; }));
	CHECK(madeUp.Count(5) == 2);
	CHECK(run.Says("Changed"));

	// Moved on the instrument itself: followed, and not sent back.
	madeUp.Say({0xF0, 0x7D, 0x00, 0x05, 0, 99, 0xF7});
	madeUp.Say({0xF0, 0x7D, 0x00, 0x05, 2, 7, 0xF7});
	CHECK(run.Comes([&] { return run.Shown("attack-is") == "7"; }));
	CHECK(run.Find("cutoff")->value.value_or("") == "99.000000");
	for (int frame = 0; frame < 20; ++frame)
		run.Frame();
	CHECK(madeUp.Count(5) == 2);
}


TEST_CASE("MIDI mod: what is stored over is kept in a file first, and can be put back after a restart")
{
	if (!HasSequencer())
		return;
	const Test::Scratch scratch{"midi-mod-tests"};
	MadeUp madeUp{Input::NameOf("made up")};
	const Bytes before = madeUp.sounds[5];
	{
		Run run{scratch, madeUp, "synth"};
		run.Press("use-0");
		REQUIRE(run.Says("Ready."));
		run.screens->Press("synth", "get", std::vector<std::string>{"5"});
		REQUIRE(run.Comes([&] { return madeUp.Count(3) == 1; }));
		run.Press("tab-edit");
		REQUIRE(run.Comes([&] { return run.Shown("cutoff-is") == "5"; }));
		REQUIRE(run.ui->Focus(run.ui->ModDocuments().front(), "cutoff"));
		run.Key(Rml::Input::KI_RIGHT);
		REQUIRE(run.Comes([&] { return madeUp.faders[0] == 6; }));

		// A memory that is protected says no, and nothing is lost by it.
		madeUp.mood = MadeUp::Mood::Protected;
		run.Press("store");
		CHECK(run.Says("It said no."));
		CHECK(madeUp.sounds[5] == before);
		madeUp.mood = MadeUp::Mood::Well;
		run.Press("store");
		CHECK(run.Says("Stored."));
		CHECK(madeUp.sounds[5][kNameSize] == 6);
		CHECK(
		    Bytes{madeUp.sounds[5].begin(), madeUp.sounds[5].begin() + kNameSize} ==
		    Bytes{before.begin(), before.begin() + kNameSize});
		CHECK(std::filesystem::file_size(scratch.Path("user/mod-files/synth/sound 005-01.syx")) == 31);
	}
	Run run{scratch, madeUp, "synth"};
	REQUIRE(run.Says("Ready."));
	run.Press("tab-copies");
	CHECK(run.Shown("copy-0") == "sound 005-00.syx");
	CHECK(run.Shown("copy-1") == "sound 005-01.syx");
	run.Press("restore-1");
	CHECK(run.Comes([&] { return madeUp.faders[0] == 5 && madeUp.faders[3] == 65; }));
	run.Press("tab-edit");
	CHECK(run.Shown("cutoff-is") == "5");
	run.Press("store");
	CHECK(run.Says("Stored."));
	CHECK(madeUp.sounds[5] == before);
}


TEST_CASE(
    "MIDI mod: no answer, a damaged one, and a cable pulled half way are each said, and it goes on")
{
	if (!HasSequencer())
		return;
	const Test::Scratch scratch{"midi-mod-tests"};
	const Test::LogCapture log{"script"};
	MadeUp madeUp{Input::NameOf("made up")};
	madeUp.mood = MadeUp::Mood::Silent;
	Run run{scratch, madeUp, "synth"};
	run.Press("use-0");
	CHECK(run.Says("Asking it."));
	CHECK(run.Says("Nothing came from it."));
	CHECK(madeUp.Count(1) == 2);

	// Out as it tells of its sounds, and in again.
	madeUp.mood = MadeUp::Mood::Halved;
	madeUp.Pull();
	REQUIRE(run.Says("It is not plugged in"));
	madeUp.Plug();
	REQUIRE(run.Comes([&] { return madeUp.Count(2) == 1; }));
	CHECK(run.Says("It is not plugged in"));
	madeUp.mood = MadeUp::Mood::Well;
	madeUp.Plug();
	CHECK(run.Says("Ready."));
	run.Press("tab-sounds");
	CHECK(run.Shown("count") == std::to_string(kSounds));
	madeUp.mood = MadeUp::Mood::Noisy;
	run.Press("get-3");
	CHECK(run.Says("damaged on the way"));
	madeUp.mood = MadeUp::Mood::Well;
	run.Press("get-3");
	CHECK(run.Says("Ready."));
	CHECK_FALSE(log.Contains("trapped"));
}


TEST_CASE("MIDI mod: its tabs are gone through by the keyboard alone")
{
	if (!HasSequencer())
		return;
	const Test::Scratch scratch{"midi-mod-tests"};
	MadeUp madeUp{Input::NameOf("made up")};
	Run run{scratch, madeUp, "synth"};
	REQUIRE(run.ui->Focus(run.ui->ModDocuments().front(), "tab-port"));
	run.Key(Rml::Input::KI_RIGHT);
	run.Key(Rml::Input::KI_RETURN);
	CHECK(run.Find("tab-sounds")->chosen == true);
	run.Key(Rml::Input::KI_TAB);
	run.Key(Rml::Input::KI_SPACE);
	CHECK(run.Find("tab-edit")->chosen == true);
	run.Key(Rml::Input::KI_LEFT);
	run.Key(Rml::Input::KI_LEFT);
	run.Key(Rml::Input::KI_RETURN);
	CHECK(run.Find("tab-port")->chosen == true);

	// Down from the tab in use to what is under it.
	run.Key(Rml::Input::KI_DOWN);
	run.Key(Rml::Input::KI_RETURN);
	run.Key(Rml::Input::KI_DOWN);
	run.Key(Rml::Input::KI_RETURN);
	CHECK(run.Says("Ready."));
}


TEST_CASE("MIDI mod: the guide's asks who is there, and says so when nothing answers")
{
	if (!HasSequencer())
		return;
	const Test::Scratch scratch{"midi-mod-tests"};
	MadeUp madeUp{Input::NameOf("made up")};
	Run run{scratch, madeUp, "who"};
	CHECK(madeUp.heard.empty());
	run.Press("ask-0");
	CHECK(run.Comes([&]
	                { return run.Shown("answer") == "F0 7E 00 06 02 7D 01 00 02 00 01 00 00 00 F7"; }));
	madeUp.mood = MadeUp::Mood::Silent;
	run.Press("ask-0");
	CHECK(run.Shown("answer") == "Asking.");
	CHECK(run.Comes([&] { return run.Shown("answer").starts_with("Nothing came."); }));
	CHECK(madeUp.heard.size() == 3);
}


TEST_CASE("Mod MIDI: two scripts at one port both hear it, and an answer is its asker's alone")
{
	if (!HasSequencer())
		return;
	const Test::Scratch scratch{"midi-mod-tests"};
	MadeUp madeUp{Input::NameOf("made up")};
	Run run{scratch, madeUp, "who"};
	App::ModMidi &midi = *run.midi;
	const std::uint32_t port = midi.Open("who", run.port).value();
	CHECK(midi.Open("other", run.port) == port);
	CHECK(midi.Open("who", run.port) == port);
	CHECK_FALSE(midi.Open("who", "MidiSport 4x4 MIDI 1"));
	CHECK_THROWS_AS(midi.Send("nobody", port, Bytes{0x90, 1, 1}), std::invalid_argument);
	CHECK_THROWS_AS(midi.Send("who", port, Bytes{1, 2}), std::invalid_argument);
	CHECK_THROWS_AS(midi.SetPace("who", port, 0, 0.01, 0.0), std::invalid_argument);
	CHECK_THROWS_AS(midi.SetPace("who", port, 28, std::nan(""), 0.0), std::invalid_argument);
	REQUIRE(run.Comes([&] { return run.exchange.Sends(port) && run.exchange.Listens(port); }));
	const Bytes ask{0xF0, 0x7D, 0x00, 0x01, 0xF7};
	const Bytes last{0xF0, 0x7D, 0x00, 0x41};
	const std::uint32_t mine =
	    midi.Ask("who", {.port = port, .message = ask, .last = last, .more = {}});
	const std::uint32_t theirs =
	    midi.Ask("other", {.port = port, .message = ask, .last = last, .more = {}});
	CHECK(mine != theirs);

	// No more waits than may, and what one has does not count for another.
	Bytes dump(3 * 1024 * 1024, 1);
	dump.front() = 0xF0;
	dump.back() = 0xF7;
	CHECK(midi.Send("other", port, dump) != 0);
	CHECK(midi.Send("other", port, dump) == 0);
	CHECK(midi.Send("who", port, dump) != 0);
	CHECK(midi.Describe().size() == 3);
	CHECK(run.Comes([&] { return madeUp.Count(1) == 2; }));

	// A player who takes it from a mod stops what that sends, and no other's.
	midi.Still("who");
	midi.Forget("other");
	CHECK(run.Comes([&]
	                { return midi.Describe().back().find("0 of its messages") != std::string::npos; }));
}


TEST_CASE("Mod MIDI: what was under way as the shell closed is told of to nobody")
{
	if (!HasSequencer())
		return;
	const Test::Scratch scratch{"midi-mod-tests"};
	MadeUp madeUp{Input::NameOf("made up")};
	Run run{scratch, madeUp, "who"};
	const std::uint32_t port = run.midi->Open("who", run.port).value();
	REQUIRE(run.Comes([&] { return run.exchange.Sends(port); }));
	Bytes dump(64 * 1024, 1);
	dump.front() = 0xF0;
	dump.back() = 0xF7;
	REQUIRE(run.midi->Send("who", port, dump) != 0);
	REQUIRE(run.midi->Ask("who", {.port = port, .message = dump, .last = dump, .more = {}}) != 0);
	CHECK(run.Comes([&] { return run.midi->Gone("who", 1) > 0; }));
	run.midi.reset();
	CHECK(Within(
	    [&]
	    {
		    madeUp.Answer();
		    run.output.Update(Time::MusicClock{});
		    run.exchange.Update();
		    return !madeUp.heard.empty();
	    }));
	run.exchange.Update();
}


// Not a check, so skipped: run by hand, with --no-skip, beside a program that has the mod, as the sound
// lab.
TEST_CASE("MIDI mod: the made-up instrument for a minute, to try the mod with" * doctest::skip())
{
	REQUIRE(HasSequencer());
	MadeUp madeUp{Input::NameOf("made up")};
	for (const Input::Clock::time_point end = Input::Clock::now() + 1min; Input::Clock::now() < end;)
	{
		madeUp.Answer();
		std::this_thread::sleep_for(1ms);
	}
}
