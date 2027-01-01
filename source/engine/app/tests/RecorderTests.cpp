#include "Recorder.h"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>
#include <vector>

#include <jettison/audio/AudioSystem.h>
#include <jettison/core/File.h>
#include <jettison/render/Camera.h>
#include <jettison/render/Screenshot.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>

using namespace Jettison;
using namespace Jettison::App;

namespace
{
constexpr double kStep = 1.0 / 60.0;

// What a sample is found wanting.
constexpr std::array<std::string_view, 1> kPage{"a mesh's page"};


Render::Screenshot Picture(std::uint8_t shade)
{
	return {
	    .width = 2,
	    .height = 2,
	    .order = Render::PixelOrder::Bgra,
	    .pixels = std::vector<std::uint8_t>(16, shade)};
}


std::uint32_t WordAt(const std::vector<std::byte> &bytes, std::size_t at)
{
	std::uint32_t word = 0;
	std::memcpy(&word, bytes.data() + at, sizeof(word));
	return word;
}


// A run recorded, a picture of each tick's own shade and a tone in the sound, until it ends.
void Run(Recorder &recorder)
{
	std::uint8_t shade = 0;
	while (!recorder.Tick().last)
	{
		recorder.Advance(false);
		recorder.TakeSound(std::vector<float>(recorder.SoundFrames() * Audio::kMixChannels, 0.5f));
		if (!recorder.Tick().sample)
			continue;
		REQUIRE(recorder.Keep({}, false));
		if (!recorder.Tick().sample->written)
			continue;
		Render::Screenshot picture = Picture(shade++);
		recorder.Write(picture);
	}
}
} // namespace


TEST_CASE("a recording's pictures are of the times asked for, after a lead that is not written")
{
	RecordTimeline timeline{{.from = 10.0, .to = 10.5, .pictures = "pictures"}, kStep};
	CHECK(timeline.Pictures() == 30);
	int undrawn = 0;
	int lead = 0;
	std::vector<double> written;
	int sounds = 0;
	for (RecordTick tick; !tick.last;)
	{
		const double before = tick.time;
		tick = timeline.Next();
		CHECK(tick.time - before < kStep * 1.001);
		sounds += tick.sounds ? 1 : 0;
		CHECK(tick.skipped == (tick.time < 299.5 * kStep));
		if (!tick.sample)
			++undrawn;
		else if (!tick.sample->written)
			++lead;
		else
			written.push_back(tick.time);
	}

	// The run to 5 s, and its last tick, whose sound is the last picture's.
	CHECK(undrawn == 300 + 1);
	CHECK(lead == 300);
	REQUIRE(written.size() == 30);
	CHECK(written.front() == 600.0 * kStep);
	CHECK(written.back() == 629.0 * kStep);
	CHECK(sounds == 30);
}


TEST_CASE(
    "a recording from the run's start has its first moment, and one of the sound alone draws nothing")
{
	RecordTimeline timeline{{.from = 0.0, .to = 1.0, .pictures = "pictures"}, kStep};
	const RecordTick first = timeline.Next();
	CHECK(first.time == 0.0);
	REQUIRE(first.sample);
	CHECK(first.sample->written);
	CHECK_FALSE(first.sounds);

	RecordTimeline sound{{.from = 0.0, .to = 1.0, .sound = "sound"}, kStep};
	for (RecordTick tick; !tick.last;)
	{
		tick = sound.Next();
		CHECK_FALSE(tick.sample);
	}
}


TEST_CASE("a picture that is the mean of many is of times spread over the shutter, from its own")
{
	RecordTimeline timeline{
	    {.from = 6.0, .to = 6.05, .pictures = "pictures", .samples = 4, .shutter = 0.5}, kStep};
	std::vector<RecordTick> drawn;
	double before = 0.0;
	double sounded = 0.0;
	int within = 0;
	for (RecordTick tick; !tick.last;)
	{
		tick = timeline.Next();
		REQUIRE(tick.time >= before);
		if (tick.sounds)
			sounded += tick.time - before;
		before = tick.time;

		// What falls on a frame does so in a tick of its own, before the first sample.
		if (!tick.whole)
			++within;
		else if (!tick.skipped && tick.time > 5.99)
			CHECK_FALSE(tick.sample);
		if (tick.sample)
			drawn.push_back(tick);
	}
	CHECK(within == 3 * 4);
	CHECK(sounded == doctest::Approx(0.05));

	// Five seconds of one a frame, unwritten, and then three pictures of four.
	REQUIRE(drawn.size() == 300 + 12);
	CHECK(drawn[299].sample->count == 1);
	CHECK_FALSE(drawn[299].sample->written);
	CHECK(drawn[299].sample->turn == 359);
	for (std::size_t picture = 0; picture < 3; ++picture)
		for (std::uint32_t sample = 0; sample < 4; ++sample)
		{
			const RecordTick &tick = drawn[300 + picture * 4 + sample];
			CHECK(tick.sample->index == sample);
			CHECK(tick.sample->count == 4);
			CHECK(tick.sample->written == (sample == 3));
			CHECK(tick.sample->turn == (360 + picture) * 4 + sample);
			const double along = (tick.time / kStep) - 360.0 - static_cast<double>(picture);
			CHECK(along == doctest::Approx((sample + 0.5) / 8.0));
		}
}


TEST_CASE("the pictures and the sound of a run are as long as each other, at a step no sample divides")
{
	const Test::Scratch scratch{"recorder-tests"};
	const RecordArguments recording{
	    .from = 1.0,
	    .to = 11.0,
	    .pictures = scratch.Path("pictures"),
	    .sound = scratch.Path("sound.wav")};
	constexpr double kFilmStep = 1001.0 / 60000.0;
	Recorder recorder{recording, kFilmStep};
	Run(recorder);
	recorder.Finish();

	const std::vector<std::byte> pictures = Core::ReadFile(recording.pictures);
	CHECK(pictures.size() == 599 * 16);
	for (std::size_t picture = 0; picture < 599; ++picture)
		REQUIRE(
		    std::to_integer<std::uint8_t>(pictures[picture * 16]) ==
		    static_cast<std::uint8_t>(picture));

	// 599 pictures of 800.8 frames of sound.
	const std::vector<std::byte> sound = Core::ReadFile(recording.sound);
	const std::size_t frames = (sound.size() - 44) / 8;
	CHECK(frames >= 479679);
	CHECK(frames <= 479680);
	CHECK(WordAt(sound, 40) == sound.size() - 44);
	CHECK(WordAt(sound, 4) == sound.size() - 8);
}


TEST_CASE("a picture drawn before it is whole is drawn again, and never twice once it is kept")
{
	const Test::Scratch scratch{"recorder-tests"};
	Recorder recorder{{.from = 0.0, .to = 1.0, .pictures = scratch.Path("pictures")}, kStep};

	// Nothing is drawn while the scene loads, and no time goes by.
	recorder.Advance(true);
	CHECK_FALSE(recorder.Tick().sample);
	recorder.Advance(false);
	REQUIRE(recorder.Tick().sample);
	CHECK_FALSE(recorder.Keep(kPage, false));
	recorder.Advance(false);
	CHECK(recorder.Seconds() == 0.0);
	REQUIRE(recorder.Tick().sample);

	// What it wants is on its way, however long; then in.
	for (int read = 0; read < 10; ++read)
		CHECK_FALSE(recorder.Keep(kPage, true));
	CHECK(recorder.Keep({}, false));

	// Something loads after: the time stands, and the picture kept is not drawn again.
	recorder.Advance(true);
	CHECK(recorder.Seconds() == 0.0);
	CHECK_FALSE(recorder.Tick().sample);
	CHECK_FALSE(recorder.Tick().skipped);
	recorder.Advance(false);
	CHECK(recorder.Seconds() == kStep);

	// With nothing on its way, what is wanted has no room: the picture is as whole as it will be.
	CHECK_FALSE(recorder.Keep(kPage, false));
	CHECK_FALSE(recorder.Keep(kPage, false));
	CHECK(recorder.Keep(kPage, false));
}


TEST_CASE("samples found wanting are told of as they are kept, and counted at the recording's end")
{
	const Test::Scratch scratch{"recorder-tests"};
	const Test::LogCapture log;
	Recorder recorder{
	    {.from = 1.0, .to = 1.0 + 2.0 * kStep, .pictures = scratch.Path("pictures"), .samples = 2},
	    kStep};

	// One in the lead is drawn twice; both of the second picture's are, the last never whole.
	int samples = 0;
	int drawn = 0;
	while (!recorder.Tick().last)
	{
		recorder.Advance(false);
		if (!recorder.Tick().sample)
			continue;
		++drawn;
		const bool second = recorder.Tick().sample->count == 2 && recorder.Tick().time > 1.0 + kStep;
		const bool wants = (samples == 5 && drawn == 1) || (second && drawn == 1) ||
		                   (second && recorder.Tick().sample->written);
		if (!recorder.Keep(
		        wants ? std::span<const std::string_view>{kPage} : std::span<const std::string_view>{},
		        false))
			continue;
		++samples;
		drawn = 0;
		Render::Screenshot picture = Picture(0);
		if (recorder.Tick().sample->written)
			recorder.Write(picture);
	}
	recorder.Finish();
	std::vector<std::string> said;
	for (const Test::CapturedRecord &record : log.Records())
		if (record.message.starts_with("Found") || record.message.starts_with("Samples"))
			said.push_back(record.message);
	REQUIRE(said.size() == 5);
	CHECK(said[0].ends_with("in the lead: a mesh's page; whole when drawn 1 more"));
	CHECK(said[1].ends_with("sample 1 of picture 2: a mesh's page; whole when drawn 1 more"));
	CHECK(said[2].ends_with("sample 2 of picture 2: a mesh's page; kept without it, drawn 2 more"));
	CHECK(
	    said[3] ==
	    "Samples in the lead: 60 drawn, 1 found wanting, in 1 pictures, and drawn 1 times more");
	CHECK(
	    said[4] == "Samples after it: 4 drawn, 2 found wanting, in 1 pictures, and drawn 3 times more");
}


TEST_CASE("the samples that ask for much at once are waited for, and the others are not")
{
	const Test::Scratch scratch{"recorder-tests"};
	const RecordArguments recording{
	    .from = 1.0, .to = 1.0 + 4.0 * kStep, .pictures = scratch.Path("pictures"), .samples = 2};
	std::vector<bool> careful;
	Recorder recorder{recording, kStep};
	bool wanted = false;
	while (!recorder.Tick().last)
	{
		recorder.Advance(false);

		// Cut at the third picture.
		Render::CameraView view;
		if (recorder.Tick().time > 1.0 + 1.5 * kStep)
			view.orientation = {0.0, 0.0, 1.0, 0.0};
		(void)recorder.See(view);
		if (!recorder.Tick().sample)
		{
			CHECK(recorder.Careful());
			continue;
		}
		if (recorder.Tick().time < 1.0)
			CHECK(recorder.Careful());
		else
			careful.push_back(recorder.Careful());

		// The last sample lacks something, and is drawn again.
		if (careful.size() == 8 && !std::exchange(wanted, true))
			CHECK_FALSE(recorder.Keep(kPage, false));
		else
			CHECK(recorder.Keep({}, false));
	}
	CHECK(careful == std::vector<bool>{true, false, false, false, true, false, false, false, true});

	RecordArguments told = recording;
	told.careful = true;
	Recorder every{told, kStep};
	while (!every.Tick().last)
	{
		every.Advance(false);
		CHECK(every.Careful());
		if (every.Tick().sample)
			CHECK(every.Keep({}, false));
	}
}


TEST_CASE("a sample found wanting late ends the run before the picture it is in is written")
{
	const Test::Scratch scratch{"recorder-tests"};
	const std::filesystem::path pictures = scratch.Path("pictures");
	{
		Recorder recorder{{.from = 0.0, .to = 1.0, .pictures = pictures, .samples = 2}, kStep};
		Render::Screenshot picture = Picture(1);
		recorder.Take({.sample = {.index = 0, .count = 2}});
		recorder.Take({.sample = {.written = true, .index = 1, .count = 2}, .pPicture = &picture});
		picture = Picture(2);
		CHECK_THROWS_WITH_AS(
		    recorder.Take(
		        {.sample = {.written = true, .index = 1, .count = 2},
		         .wanting = true,
		         .pPicture = &picture}),
		    doctest::Contains("found wanting late: sample 2 of picture 2"), std::runtime_error);
	}
	CHECK(Core::ReadFile(pictures) == std::vector<std::byte>(16, std::byte{1}));
}


TEST_CASE(
    "a cut within a recording is told of at the picture it falls on, and nothing before or after is")
{
	const Test::Scratch scratch{"recorder-tests"};
	Recorder recorder{
	    {.from = 1.0, .to = 2.0, .sound = scratch.Path("sound.wav"), .samples = 4}, kStep};
	std::vector<double> cuts;
	while (!recorder.Tick().last)
	{
		recorder.Advance(false);

		// Turned right round at 0.5 s and 1.5 s, and carried at a kilometre a second all the while.
		Render::CameraView view;
		const double time = recorder.Tick().time;
		view.frameOrigin.x = view.position.x = time * 1000.0;
		if (time > 0.5 - kStep / 2.0 && time < 1.5 - kStep / 2.0)
			view.orientation = {0.0, 0.0, 1.0, 0.0};
		if (recorder.See(view))
			cuts.push_back(time);
	}
	REQUIRE(cuts.size() == 1);
	CHECK(cuts[0] == doctest::Approx(1.5));
}


TEST_CASE("a timed line is in its own frame's picture, and begins at its time, at any sample count")
{
	struct Ran
	{
		std::string line;
		double time;

		// The drawn pictures begun before it, those of the lead too.
		int pictures;

		bool operator==(const Ran &) const = default;
	};

	const Test::Scratch scratch{"recorder-tests"};
	for (const std::uint32_t samples : {1u, 4u})
	{
		CAPTURE(samples);
		const auto run = [&](double from, std::vector<RunCommand> pending, std::vector<double> &cuts)
		{
			Recorder recorder{
			    {.from = from,
			     .to = from + 4.0 * kStep,
			     .pictures = scratch.Path("pictures"),
			     .samples = samples,
			     .lead = 2.0 * kStep},
			    kStep};
			std::vector<Ran> ran;
			int pictures = 0;
			bool again = false;
			bool waited = false;
			while (!recorder.Tick().last)
			{
				// As the shell's tick has them: the lines, the time, and the view and the drawing.
				if (recorder.TakesLines())
					for (std::string &line :
					     TakeDueCommands(pending, recorder.Tick().frame, recorder.LinesTime()))
					{
						ran.push_back({std::move(line), recorder.Tick().time, pictures});
						waited = false;
					}

				// What a line asks for takes a tick to load.
				recorder.Advance(!ran.empty() && !std::exchange(waited, true), pending);
				Render::CameraView view;
				if (ran.size() % 2 == 1)
					view.orientation = {0.0, 0.0, 1.0, 0.0};
				if (recorder.See(view))
					cuts.push_back(recorder.Tick().time);
				if (!recorder.Tick().sample)
					continue;

				// And every sample is drawn twice.
				again = !again;
				if (again && recorder.Tick().sample->index == 0)
					++pictures;
				CHECK(
				    recorder.Keep(
				        again ? std::span<const std::string_view>{kPage}
				              : std::span<const std::string_view>{},
				        false) != again);
			}
			CHECK(pending.empty());
			return ran;
		};

		// From the run's start, whose first frame is before every picture.
		std::vector<double> cuts;
		CHECK(
		    run(0.0, {{"first", 1, {}}, {"second", 2, {}}, {"third", 0, 2.0 * kStep}}, cuts) ==
		    std::vector<Ran>{{"first", 0.0, 0}, {"second", kStep, 1}, {"third", 2.0 * kStep, 2}});
		CHECK(cuts == std::vector<double>{kStep, 2.0 * kStep});

		// Undrawn, in the lead, and at the first picture of a stretch that begins with the change,
		// whose time in decimals is a rounding past the frame's.
		static_assert(222.0 * kStep < 3.7);
		cuts.clear();
		CHECK(
		    run(3.7,
		        {{"undrawn", 0, 2.0}, {"lead", 222, {}}, {"the change", 0, 3.7}, {"the next", 224, {}}},
		        cuts) == std::vector<Ran>{
		                     {"undrawn", 120.0 * kStep, 0},
		                     {"lead", 221.0 * kStep, 1},
		                     {"the change", 222.0 * kStep, 2},
		                     {"the next", 223.0 * kStep, 3}});
		CHECK(cuts == std::vector<double>{223.0 * kStep});
	}
}


TEST_CASE("a recording that cannot be written ends the run, saying so")
{
	const Test::Scratch scratch{"recorder-tests"};

	// Nothing reads it any more.
	int ends[2]{};
	REQUIRE(::pipe(ends) == 0);
	const std::string end = "/dev/fd/" + std::to_string(ends[1]);
	{
		Recorder recorder{{.from = 0.0, .to = 1.0, .pictures = end}, kStep};
		::close(ends[0]);
		recorder.Advance(false);
		Render::Screenshot large = Picture(0);
		large.width = large.height = 256;
		large.pixels.resize(std::size_t{256} * 256 * 4);

		// The thread that writes it finds out, and the next picture hears.
		recorder.Write(large);
		CHECK_THROWS_WITH_AS(
		    recorder.Write(large), doctest::Contains("Broken pipe"), std::runtime_error);
	}
	::close(ends[1]);

	// A disk with no room.
	{
		Recorder recorder{{.from = 0.0, .to = 0.05, .pictures = "/dev/full"}, kStep};
		Run(recorder);
		CHECK_THROWS_WITH_AS(recorder.Finish(), doctest::Contains("No space left"), std::runtime_error);
	}

	// A run that something closed before its recording was done.
	{
		Recorder recorder{{.from = 0.0, .to = 1.0, .pictures = scratch.Path("pictures")}, kStep};
		recorder.Advance(false);
		CHECK_THROWS_WITH_AS(
		    recorder.Finish(), doctest::Contains("before its recording did"), std::runtime_error);
	}
	CHECK_THROWS_AS(
	    (Recorder{{.from = 0.0, .to = 1.0, .pictures = scratch.Path("none/pictures")}, kStep}),
	    std::runtime_error);
}
