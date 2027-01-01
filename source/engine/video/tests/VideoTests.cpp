#include <jettison/video/Film.h>
#include <jettison/video/Films.h>

#include <jettison/audio/AudioSystem.h>
#include <jettison/core/File.h>
#include <jettison/scene/Components.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace Jettison;
using Video::Film;
using Video::FilmClock;
using Video::FilmOptions;
using Video::FilmState;

namespace
{
// The test content's films (scripts/make-test-films.sh): 160 x 120, 30 pictures a second for 2 s, a
// key picture each second, each picture flat with luma 16 + 3 x its number; one with a 440 Hz tone.
constexpr const char *kFilm = "test-pattern.webm";
constexpr const char *kSilent = "test-pattern-silent.webm";

// 3840 x 2160, five pictures of columns a pixel wide, luma 60 and 200, that change places each picture.
constexpr const char *kLarge = "test-pattern-3840.webm";
constexpr double kPictureSeconds = 1.0 / 30.0;
constexpr int kPictures = 60;


// The films, and a scratch mount beside them for broken ones a test writes.
class Scratch : public Test::Scratch
{
  public:
	Scratch() : Test::Scratch{"video-tests"}
	{
		m_files.AddMount({"films", std::filesystem::path(JETTISON_TEST_CONTENT_DIR) / "films", false});
		m_files.AddMount({"scratch", Directory(), false});
	}


	const Vfs::FileSystem &Files() const
	{
		return m_files;
	}


	std::vector<std::byte> Bytes(const char *name) const
	{
		return *m_files.Read(name);
	}


	void Write(const std::string &name, std::span<const std::byte> bytes) const
	{
		Core::WriteFileDurably(Directory() / name, bytes);
	}

  private:
	Vfs::FileSystem m_files;
};


// Which picture a film shows, by its luma at the centre.
int Shown(const Film &film)
{
	const Render::Picture *pPicture = film.Picture();
	REQUIRE(pPicture != nullptr);
	const std::uint8_t luma =
	    pPicture
	        ->planes[0][std::size_t{pPicture->height / 2} * pPicture->strides[0] + pPicture->width / 2];
	return static_cast<int>(std::lround((luma - 16.0) / 3.0));
}


FilmOptions Waiting(bool loop = false)
{
	FilmOptions options;
	options.loop = loop;
	options.waitForPictures = true;
	return options;
}


// The film refused, with the reason given.
void CheckRefused(
    const Vfs::FileSystem &files, const char *path, const FilmOptions &options, const char *why)
{
	try
	{
		Film film{files, path, options};
		FAIL("the film opened");
	}
	catch (const std::runtime_error &error)
	{
		CAPTURE(error.what());
		CHECK(std::string{error.what()}.starts_with(std::string{"Film "} + path + ": "));
		CHECK(std::string{error.what()}.find(why) != std::string::npos);
	}
}


// Plays it to its end or its failure, waiting for each picture.
FilmState PlayThrough(Film &film)
{
	for (int frame = 0; frame < 4 * kPictures && film.State() == FilmState::Playing; ++frame)
		film.Update(kPictureSeconds);
	return film.State();
}
} // namespace


TEST_CASE("A film says what it holds as it opens")
{
	const Scratch scratch;
	const Film film{scratch.Files(), kFilm};
	CHECK(film.Width() == 160);
	CHECK(film.Height() == 120);
	CHECK(film.Duration() == doctest::Approx(2.0).epsilon(0.01));
	CHECK(film.HasSound());
	CHECK(film.Sound() != nullptr);
	CHECK(film.Clock() == FilmClock::Presentation);

	const Film silent{scratch.Files(), kSilent};
	CHECK_FALSE(silent.HasSound());
	CHECK(silent.Sound() == nullptr);
	FilmOptions sound;
	sound.clock = FilmClock::Sound;
	CHECK(Film{scratch.Files(), kSilent, sound}.Clock() == FilmClock::Presentation);
}


TEST_CASE("A film shows the picture due by the presentation clock, the same every run")
{
	const Scratch scratch;
	for (const char *path : {kFilm, kSilent})
	{
		CAPTURE(path);
		Film film{scratch.Files(), path, Waiting()};
		CHECK(film.Picture() == nullptr);
		film.Update(kPictureSeconds / 2);
		CHECK(Shown(film) == 0);
		CHECK(film.Picture()->matrix == Render::ColourMatrix::Bt709);
		CHECK_FALSE(film.Picture()->fullRange);
		for (int picture = 1; picture < kPictures; ++picture)
		{
			film.Update(kPictureSeconds);
			REQUIRE(Shown(film) == picture);
		}
		CHECK(film.PicturesShown() == kPictures);
		CHECK(film.PicturesDropped() == 0);
		CHECK(PlayThrough(film) == FilmState::Ended);
		CHECK(Shown(film) == kPictures - 1);
	}
}


TEST_CASE("A film as large as a screen may be plays, each of its pixels its own")
{
	const Scratch scratch;
	Film film{scratch.Files(), kLarge, Waiting()};
	CHECK(film.Width() == Render::kMaxScreenSize);
	CHECK(film.Height() == 2160);
	for (std::uint32_t picture = 0; picture < 5; ++picture)
	{
		film.Update(picture == 0 ? kPictureSeconds / 2 : kPictureSeconds);
		REQUIRE(film.Picture() != nullptr);
		const Render::Picture &shown = *film.Picture();
		for (const std::uint32_t row : {0u, shown.height - 1})
			for (const std::uint32_t column : {0u, 1u, 1919u, shown.width - 1})
				CHECK(
				    int{shown.planes[0][std::size_t{row} * shown.strides[0] + column]} ==
				    ((column + picture) % 2 == 0 ? 60 : 200));
	}
	CHECK(film.PicturesDropped() == 0);
}


TEST_CASE("A film passes over the pictures a long step goes past")
{
	const Scratch scratch;
	Film film{scratch.Files(), kSilent, Waiting()};
	film.Update(kPictureSeconds / 2);
	film.Update(10.0 * kPictureSeconds);
	CHECK(Shown(film) == 10);
	CHECK(film.PicturesShown() == 2);
	CHECK(film.PicturesDropped() == 9);
}


TEST_CASE("A long step past every picture decoded wakes the decoder for the one due")
{
	const Scratch scratch;
	Film film{scratch.Files(), kSilent, Waiting()};
	film.Update(kPictureSeconds / 2);
	// Long enough for the decoder to queue all it keeps ahead, and sleep.
	std::this_thread::sleep_for(std::chrono::milliseconds{250});
	film.Update(20.0 * kPictureSeconds);
	CHECK(Shown(film) == 20);
	CHECK(film.PicturesDropped() == 19);
}


TEST_CASE("A looping film plays on past its end")
{
	const Scratch scratch;
	Film film{scratch.Files(), kFilm, Waiting(true)};
	film.Update(kPictureSeconds / 2);
	for (int frame = 0; frame < 2 * kPictures + 15; ++frame)
		film.Update(kPictureSeconds);
	CHECK(Shown(film) == 15);
	// The sound runs 8 ms past the last picture, so the film is 2.008 s long, and loops so.
	CHECK(film.Time() == doctest::Approx(135.5 * kPictureSeconds - 2 * film.Duration()));
	CHECK(film.State() == FilmState::Playing);
}


TEST_CASE("A film starts, pauses and seeks where the game says")
{
	const Scratch scratch;
	FilmOptions options = Waiting();
	options.from = 1.5 + kPictureSeconds / 2;
	Film film{scratch.Files(), kFilm, options};
	film.Update(0.0);
	CHECK(Shown(film) == 45);

	film.Pause();
	CHECK(film.State() == FilmState::Paused);
	film.Update(0.25);
	CHECK(Shown(film) == 45);
	film.Resume();
	film.Update(kPictureSeconds);
	CHECK(Shown(film) == 46);

	// Back before the key picture at 1 s, and on past it.
	film.Seek(0.5 + kPictureSeconds / 2);
	film.Update(0.0);
	CHECK(Shown(film) == 15);
	CHECK(film.Time() == doctest::Approx(0.5 + kPictureSeconds / 2));
	film.Update(0.5);
	CHECK(Shown(film) == 30);

	CHECK_THROWS_WITH_AS(
	    Film(
	        scratch.Files(), kFilm,
	        []
	        {
		        FilmOptions late;
		        late.from = 3.0;
		        return late;
	        }()),
	    doctest::Contains("cannot start at 3 s"), std::runtime_error);
}


TEST_CASE("A film whose screen no one sees decodes no picture, and catches up from a key picture")
{
	// Its sound goes on being decoded, and the pictures beside it in the file are passed over.
	const Scratch scratch;
	Film film{scratch.Files(), kFilm, Waiting()};
	film.Update(kPictureSeconds / 2);
	CHECK(Shown(film) == 0);
	film.SetSeen(false);
	film.Update(0.4);
	CHECK(Shown(film) == 0);
	CHECK(film.PicturesShown() == 1);

	// Time for the decoding thread to read on for the sound, past the pictures due meanwhile.
	std::this_thread::sleep_for(std::chrono::milliseconds{300});

	// Seen again between key pictures: the last picture stays until the next key one, at 1 s.
	film.SetSeen(true);
	film.Update(0.1);
	CHECK(Shown(film) == 0);
	film.Update(0.5);
	CHECK(Shown(film) == 30);
	film.Update(0.2);
	CHECK(Shown(film) == 36);
}


TEST_CASE("A film seen again over a second before a key picture holds the last one, and no frame waits")
{
	const Scratch scratch;
	const Test::LogCapture log{"video"};
	Film film{scratch.Files(), kFilm, Waiting(true)};
	film.Update(kPictureSeconds / 2);
	film.SetSeen(false);
	film.Update(0.8);

	// Its sound read on past 1 s, so the key picture there is passed over and the next is the loop's;
	// the read moves the clock only until the next Update.
	constexpr std::size_t kBlock = 480;
	constexpr int kBlocksToKey = 20;
	const std::shared_ptr<Audio::StreamFeed> sound = film.Sound();
	std::vector<float> block(kBlock);
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
	for (int read = 0;
	     read < kBlocksToKey || std::ranges::all_of(block, [](float s) { return s == 0.0f; }); ++read)
	{
		REQUIRE(std::chrono::steady_clock::now() < deadline);
		sound->Read(block);
		std::this_thread::sleep_for(std::chrono::milliseconds{1});
	}

	film.SetSeen(true);
	while (film.Time() + kPictureSeconds < film.Duration())
	{
		film.Update(kPictureSeconds);
		REQUIRE(Shown(film) == 0);
		REQUIRE(film.PicturesShown() == 1);
	}
	film.Update(4 * kPictureSeconds);
	CHECK(Shown(film) > 0);
	CHECK(Shown(film) < 5);
	CHECK_FALSE(log.Contains("no picture due"));
}


TEST_CASE("A film's sound leads its clock, and its pictures keep within 40 ms of it for ten minutes")
{
	const Scratch scratch;
	Audio::AudioSystem audio{scratch.Files(), {.output = Audio::Output::None}};
	FilmOptions options = Waiting(true);
	options.clock = FilmClock::Sound;
	Film film{scratch.Files(), kFilm, options};
	REQUIRE(film.Clock() == FilmClock::Sound);
	const Audio::SourceHandle sound =
	    audio.PlayStream(film.Sound(), Audio::Bus::Effects, glm::dvec3{0.0});
	REQUIRE_FALSE(sound.IsNull());

	// A frame's worth of the mixer at 30 frames a second, for ten minutes.
	constexpr std::size_t kFrameSamples = 1600;
	constexpr int kFrames = 10 * 60 * 30;
	std::vector<float> mixed(kFrameSamples * 2);

	// Silence, its clock still, until its first sound is decoded on a thread of its own, which a busy
	// machine may run late.
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
	while (film.Time() == 0.0 && std::chrono::steady_clock::now() < deadline)
	{
		REQUIRE(audio.Mix(mixed) == kFrameSamples);
		film.Update(0.0);
		std::this_thread::sleep_for(std::chrono::milliseconds{1});
	}
	REQUIRE(film.Time() > 0.0);
	double loudest = 0.0;
	double worst = 0.0;
	std::optional<double> before;
	int mismatched = 0;
	double moved = 0.0;
	int moving = 0;
	for (int frame = 0; frame < kFrames; ++frame)
	{
		REQUIRE(audio.Mix(mixed) == kFrameSamples);
		film.Update(0.0);
		for (const float sample : mixed)
			loudest = std::max(loudest, double{std::abs(sample)});
		if (film.Picture() == nullptr)
			continue;

		// Once the sound plays, the clock moves by what the mixer read, in its own blocks.
		const double time = film.Time();
		if (before && (moving > 0 || time != *before))
		{
			moved += std::fmod(time - *before + film.Duration(), film.Duration());
			++moving;
		}
		before = time;

		// The picture shown is the one due: the last whose time, in whole milliseconds as the file
		// has it, is not past the clock by more than half of one.
		int due = 0;
		while (due + 1 < kPictures &&
		       std::round((due + 1) * 1000.0 / 30.0) / 1000.0 <= time + 0.0005 + 1e-9)
			++due;
		const int shown = Shown(film);
		if (shown != due && ++mismatched < 5)
			MESSAGE("frame ", frame, " at ", time, " shows ", shown, " where ", due, " is due");
		worst = std::max(worst, time - std::round(shown * 1000.0 / 30.0) / 1000.0);
	}
	CHECK(mismatched == 0);
	CHECK(worst < 0.042);

	// Ten minutes on, the clock is where the sound mixed is, within the mixer's block read ahead.
	CHECK(std::abs(moved - moving * (kFrameSamples / 48000.0)) < 0.040);
	CHECK(moving > kFrames - 30);
	CHECK(loudest > 0.1);
	CHECK(before.has_value());
	CHECK(film.State() == FilmState::Playing);

	// Paused, its sound is silence and its clock holds.
	film.Pause();
	REQUIRE(audio.Mix(mixed) == kFrameSamples);
	film.Update(0.0);
	const double held = film.Time();
	REQUIRE(audio.Mix(mixed) == kFrameSamples);
	film.Update(0.0);
	CHECK(film.Time() == held);
	CHECK(std::ranges::all_of(mixed, [](float sample) { return sample == 0.0f; }));
}


TEST_CASE("A film that is missing, not WebM, of other codecs or past its limits is refused with why")
{
	const Scratch scratch;
	CheckRefused(scratch.Files(), "nowhere.webm", {}, "there is no such file");

	const std::string text = "not a film at all";
	scratch.Write("text.webm", std::as_bytes(std::span{text}));
	CheckRefused(scratch.Files(), "text.webm", {}, "not a WebM file that can be read");

	// The codec's name in its track, VP9's in AV1's place, the same length.
	std::vector<std::byte> bytes = scratch.Bytes(kFilm);
	const std::string av1 = "V_AV1";
	const auto found = std::search(
	    bytes.begin(), bytes.end(), reinterpret_cast<const std::byte *>(av1.data()),
	    reinterpret_cast<const std::byte *>(av1.data() + av1.size()));
	REQUIRE(found != bytes.end());
	const std::string vp9 = "V_VP9";
	std::ranges::copy(std::as_bytes(std::span{vp9}), found);
	scratch.Write("vp9.webm", bytes);
	CheckRefused(scratch.Files(), "vp9.webm", {}, "its pictures are VP9, not AV1");

	FilmOptions limits;
	limits.limits.maxWidth = 100;
	CheckRefused(scratch.Files(), kFilm, limits, "its pictures are 160 x 120, not within 100 x 3840");
	limits = {};
	limits.limits.maxSeconds = 1.0;
	CheckRefused(scratch.Files(), kFilm, limits, "past the 1 s a film may be");
	limits = {};
	limits.limits.maxTracks = 1;
	CheckRefused(scratch.Files(), kFilm, limits, "it has 2 tracks, past the 1 a film may have");
}


TEST_CASE("A film cut off or of a packet past its limit stops with why, and its last picture stays")
{
	const Scratch scratch;
	const std::vector<std::byte> bytes = scratch.Bytes(kSilent);

	// Its head alone: refused as it opens.
	scratch.Write("head.webm", std::span{bytes}.first(64));
	CheckRefused(scratch.Files(), "head.webm", {}, "not a WebM file that can be read");

	// Cut part-way through its pictures: played as far as it goes.
	scratch.Write("cut.webm", std::span{bytes}.first(bytes.size() * 2 / 3));
	Film cut{scratch.Files(), "cut.webm", Waiting()};
	const FilmState state = PlayThrough(cut);
	CHECK((state == FilmState::Failed || state == FilmState::Ended));
	if (state == FilmState::Failed)
		CHECK(cut.Failure().starts_with("Film cut.webm: "));
	REQUIRE(cut.Picture() != nullptr);
	CHECK(Shown(cut) > 0);

	FilmOptions options = Waiting();
	options.limits.maxPacketBytes = 16;
	Film large{scratch.Files(), kSilent, options};
	CHECK(PlayThrough(large) == FilmState::Failed);
	CHECK(large.Failure().find("past the 16 a film's may be") != std::string::npos);
}


TEST_CASE("A film of damaged bytes is refused or stops, and never crashes")
{
	const Scratch scratch;
	const std::vector<std::byte> good = scratch.Bytes(kFilm);
	std::mt19937 random{20261221};
	std::uniform_int_distribution<std::size_t> place{0, good.size() - 1};
	std::uniform_int_distribution<int> value{0, 255};
	int refused = 0;
	for (int variant = 0; variant < 64; ++variant)
	{
		std::vector<std::byte> bytes = good;
		for (int change = 0; change < 8; ++change)
			bytes[place(random)] = static_cast<std::byte>(value(random));
		const std::string name = "damaged-" + std::to_string(variant) + ".webm";
		scratch.Write(name, bytes);
		try
		{
			FilmOptions options;
			options.loop = variant % 2 == 0;
			Film film{scratch.Files(), name, options};
			for (int frame = 0; frame < 20; ++frame)
			{
				film.Update(0.1);
				std::this_thread::sleep_for(std::chrono::milliseconds{1});
			}
			if (film.State() == FilmState::Failed)
				CHECK(film.Failure().starts_with("Film " + name + ": "));
			film.Seek(0.5);
			film.Update(0.1);
		}
		catch (const std::runtime_error &error)
		{
			CHECK(std::string{error.what()}.starts_with("Film " + name + ": "));
			++refused;
		}
	}
	MESSAGE(refused, " of 64 refused as they opened");
}


TEST_CASE("Films show a film's pictures on its screen, its sound from its entity, until stopped")
{
	const Scratch scratch;
	Audio::AudioSystem audio{scratch.Files(), {.output = Audio::Output::None}};
	Video::Films films{scratch.Files(), &audio, true};
	entt::registry registry;
	const entt::entity screenEntity = registry.create();
	registry.emplace<Scene::WorldTransformComponent>(screenEntity);
	const Scene::ScreenHandle screen{3, 1};
	const Scene::ScreenHandle other{4, 1};

	const Video::FilmHandle film = films.Play(
	    kFilm, screen, screenEntity,
	    {.loop = true, .from = 0.0, .bus = Audio::Bus::Effects, .volume = 1.0f, .falloff = {}});
	REQUIRE(films.Find(film) != nullptr);
	CHECK(audio.IsPlaying(audio.Music()) == false);
	CHECK(audio.Playing() == 1);

	std::vector<Render::ScreenSource> sources{{screen, 320, 240}, {other, 320, 240}};
	films.Update(registry, kPictureSeconds / 2, std::vector{screen});
	films.Show(sources);
	REQUIRE(sources[0].picture != nullptr);
	CHECK(sources[0].picture->width == 160);
	CHECK(sources[1].picture == nullptr);
	const std::uint64_t first = sources[0].revision;

	sources = {{screen, 320, 240}, {other, 320, 240}};
	films.Update(registry, kPictureSeconds, std::vector{screen});
	films.Show(sources);
	CHECK(sources[0].revision > first);

	CHECK_THROWS_WITH_AS(
	    films.Play("nowhere.webm", other, screenEntity), doctest::Contains("there is no such file"),
	    std::runtime_error);

	films.Stop(film);
	CHECK(films.Find(film) == nullptr);
	audio.Update();
	CHECK(audio.Playing() == 0);
	sources = {{screen, 320, 240}};
	films.Show(sources);
	CHECK(sources[0].picture == nullptr);

	// A film that fails is logged once, with why.
	const Test::LogCapture log{"video", Core::Severity::Warning};
	const std::vector<std::byte> bytes = scratch.Bytes(kSilent);
	scratch.Write("cut.webm", std::span{bytes}.first(bytes.size() / 2));
	const Video::FilmHandle cut = films.Play("cut.webm", screen, entt::null);
	for (int frame = 0; frame < 90; ++frame)
		films.Update(registry, kPictureSeconds, std::vector{screen});
	const Video::Film *pCut = films.Find(cut);
	REQUIRE(pCut != nullptr);
	if (pCut->State() == FilmState::Failed)
		CHECK(log.Messages() == std::vector{pCut->Failure()});
}
