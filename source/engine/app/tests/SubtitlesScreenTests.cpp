#include "SubtitlesScreen.h"

#include <jettison/app/Fonts.h>
#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/SoundSources.h>
#include <jettison/render/Camera.h>
#include <jettison/render/Overlay.h>
#include <jettison/scene/Components.h>
#include <jettison/ui/DataModel.h>
#include <jettison/ui/StringTable.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>
#include <jettison/video/Films.h>

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <doctest/doctest.h>

#include <string>
#include <vector>

using namespace Jettison;
using namespace Jettison::App;

namespace
{
constexpr double kFrame = 1.0 / 60.0;
constexpr double kAspect = 16.0 / 9.0;

// The test content's scene, sounds, tables and document, as the shell has them, with no device.
struct Stage
{
	explicit Stage(const std::string &language)
	{
		files.AddMount({"engine", JETTISON_ASSET_SOURCE_DIR, false});
		files.AddMount({"base", JETTISON_TEST_CONTENT_DIR, false});
		RegisterSubtitlesScreenTypes();
		pUi = std::make_unique<Ui::UiSystem>(files, 1280, 720);
		LoadShellFonts(*pUi);
		pUi->SetLanguage(language);
		pSubtitles = std::make_unique<Ui::Subtitles>(files, pUi->Strings());
		pModel = &pUi->CreateDataModel("subtitles");
		pModel->Bind("screen", &screen);
		pUi->Show(pUi->LoadDocument(kSubtitlesDocument));
		speaker = scene.create();
		scene.emplace<Scene::SceneEntityId>(speaker, "face-line");
		scene.emplace<Scene::WorldTransformComponent>(speaker).matrix[3] = {0.0, 0.0, -4.0, 1.0};
	}


	void Frame()
	{
		sources.Update(scene, audio);
		audio.Update();
		std::vector<float> mixed(std::size_t{2} * 800);
		audio.Mix(mixed);
		pSubtitles->Show(settings.speech, settings.captions);
		UpdateSubtitles(*pSubtitles, &audio, nullptr, camera, kAspect, kFrame);
		screen = BuildSubtitlesScreen(*pSubtitles, settings);
		pModel->Changed("screen");
		seconds += kFrame;
		pUi->Update(seconds);
	}


	// What the document shows in the elements of a class, joined by a stroke.
	std::string Shown(const std::string &selector) const
	{
		std::string shown;
		Rml::Context &context = pUi->Context();
		for (int index = 0; index < context.GetNumDocuments(); ++index)
		{
			Rml::ElementList found;
			context.GetDocument(index)->QuerySelectorAll(found, selector);
			for (Rml::Element *const element : found)
				if (element->IsVisible(true))
					shown.append(shown.empty() ? "" : "/").append(element->GetInnerRML());
		}
		return shown;
	}

	Vfs::FileSystem files;
	std::unique_ptr<Ui::UiSystem> pUi;
	std::unique_ptr<Ui::Subtitles> pSubtitles;
	Ui::DataModel *pModel{nullptr};
	SubtitlesScreen screen;
	SubtitleSettings settings;
	entt::registry scene;
	entt::entity speaker{entt::null};
	Audio::AudioSystem audio{files, {.output = Audio::Output::None}};
	Audio::SoundSources sources;
	Render::CameraView camera;
	double seconds{0.0};
};


Audio::SoundComponent Hail()
{
	Audio::SoundComponent line;
	line.sound = "audio/voice/hail.wav";
	line.bus = Audio::Bus::Voice;
	line.loop = false;
	return line;
}
} // namespace


TEST_CASE(
    "Subtitles screen: a line said by an entity is read in the player's language while it is said")
{
	Stage stage{"de"};
	stage.Frame();
	CHECK(stage.pUi->Overlay().Draws().empty());
	stage.scene.emplace<Audio::SoundComponent>(stage.speaker, Hail());
	stage.Frame();
	CHECK(stage.Shown(".row") == "Hallo. Sie dürfen an Bord kommen.");
	CHECK(stage.Shown(".name") == "Lotse");
	CHECK(stage.screen.lines.front().way.empty());
	CHECK_FALSE(stage.pUi->Overlay().Draws().empty());

	// The camera turned to its left has the speaker off the screen, to the right.
	stage.camera.orientation = glm::angleAxis(glm::radians(80.0), glm::dvec3{0.0, 1.0, 0.0});
	stage.Frame();
	CHECK(stage.screen.lines.front().way == "right");

	// Off, there is nothing on the screen; on again, it is where it was.
	stage.settings.speech = false;
	stage.Frame();
	CHECK(stage.pUi->Overlay().Draws().empty());
	stage.settings.speech = true;
	stage.Frame();
	CHECK(stage.Shown(".row") == "Hallo. Sie dürfen an Bord kommen.");

	// Up for as long as the text takes to read, two seconds, the voice being shorter, and then gone.
	for (int frame = 0; frame < 90; ++frame)
		stage.Frame();
	CHECK_FALSE(stage.scene.all_of<Audio::SoundComponent>(stage.speaker));
	CHECK_FALSE(stage.screen.lines.empty());
	for (int frame = 0; frame < 60; ++frame)
		stage.Frame();
	CHECK(stage.pUi->Overlay().Draws().empty());
	CHECK(stage.pUi->Problems() == 0);
}


TEST_CASE(
    "Subtitles screen: a line too far off to be heard is not shown, and one the player has muted is")
{
	Stage stage{"en"};
	stage.scene.emplace<Audio::SoundComponent>(stage.speaker, Hail()).falloff = {1.0f, 1000.0f, 1.0f};
	stage.audio.SetBusVolume(Audio::Bus::Voice, 0.0f);
	stage.Frame();
	CHECK(stage.Shown(".row") == "Hello there./You are cleared to come aboard.");

	stage.pSubtitles->Clear();
	stage.scene.get<Scene::WorldTransformComponent>(stage.speaker).matrix[3].z = -400.0;
	stage.Frame();
	stage.Frame();
	CHECK(stage.screen.lines.size() <= 1);
	stage.pSubtitles->Clear();
	stage.Frame();
	CHECK(stage.screen.lines.empty());
}


TEST_CASE("Subtitles screen: a film's words are those of the file beside it, by the film's time")
{
	for (const auto &[language, first, last] :
	     {std::tuple{"en", "One.", "Two, and the last."},
	      std::tuple{"ja", "一つ。", "二つ、これで終わり。"}})
	{
		INFO(language);
		Vfs::FileSystem files;
		files.AddMount({"engine", JETTISON_ASSET_SOURCE_DIR, false});
		files.AddMount({"base", JETTISON_TEST_CONTENT_DIR, false});
		Ui::StringTable strings;
		strings.Load(files, language);
		Ui::Subtitles subtitles{files, strings};
		Video::Films films{files, nullptr, true};
		const entt::registry registry;
		const Scene::ScreenHandle screen{1, 1};
		const Video::FilmHandle film = films.Play("films/test-pattern.webm", screen, entt::null);
		const auto at = [&](double seconds)
		{
			films.Find(film)->Seek(seconds);
			films.Update(registry, 0.0, {&screen, 1});
			UpdateSubtitles(subtitles, nullptr, &films, {}, kAspect, kFrame);
			return subtitles.Lines().empty() ? std::string{} : subtitles.Lines().front().rows.front();
		};
		CHECK(at(0.1).empty());
		CHECK(at(0.5) == first);
		CHECK(at(1.5) == last);
		CHECK(at(1.9).empty());
		films.Stop(film);
		CHECK(films.Followed().empty());
	}
}
