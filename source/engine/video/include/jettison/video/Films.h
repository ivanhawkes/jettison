#pragma once

#include <entt/entity/entity.hpp>
#include <entt/entity/fwd.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/audio/AudioSystem.h>
#include <jettison/core/Handle.h>
#include <jettison/render/Screen.h>
#include <jettison/video/Film.h>

namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Video
{
// A film playing on a screen; a handle to one stopped names nothing.
using FilmHandle = Core::Handle<struct FilmTag>;

// How a film plays on a screen (Films::Play).
struct FilmPlay
{
	bool loop{false};

	// Where it starts, in seconds.
	double from{0.0};
	Audio::Bus bus{Audio::Bus::Effects};
	float volume{1.0f};
	Audio::Falloff falloff;
};

// A film the player follows (Films::Followed).
struct FollowedFilm
{
	FilmHandle film;
	std::string path;

	// Where in it the last Update left it, in seconds, and where it is heard from.
	double at{0.0};
	std::optional<glm::dvec3> position;
};

// The films on screens in the world (docs/video.md): each a Film shown on a screen a game made
// (Ui::UiSystem::CreateScreen), under what the screen's documents draw, its sound heard from an
// entity's place. The shell holds one, and a game plays its films through it (App::Shell::Films).
// Presentation only: nothing of it is saved, hashed or read by the simulation. Main thread only.
class Films
{
  public:
	// Without audio, as a run with no sound has, or in a fixed-step run (fixedTime), each film's clock
	// is the presentation's; with it, the sound's. A fixed-step run's films wait for each picture due,
	// so a capture shows the same picture at the same time every run. The file system and the audio
	// outlive it.
	Films(const Vfs::FileSystem &files, Audio::AudioSystem *pAudio, bool fixedTime);

	// Stops every film's sound.
	~Films();

	Films(const Films &) = delete;

	Films &operator=(const Films &) = delete;

	// A film on the screen, its sound from where the entity is (Scene::WorldTransformComponent), or
	// none when it has none. Throws std::runtime_error, naming the file and why, for one refused
	// (Film::Film).
	FilmHandle Play(
	    std::string_view virtualPath, Scene::ScreenHandle screen, entt::entity soundFrom,
	    const FilmPlay &play = {});

	// The film and its sound gone; its screen black again. Nothing for a handle that names nothing.
	void Stop(FilmHandle film);

	// To pause, resume, seek and read: null for a handle that names nothing.
	Film *Find(FilmHandle film);

	const Film *Find(FilmHandle film) const;

	// The films playing or paused that the player can hear (Audio::AudioSystem::CanBeHeard), or see for
	// one with no sound: those whose words are shown.
	std::vector<FollowedFilm> Followed() const;

	// Every film's sound stopped and the films gone, as a scene is torn down.
	void Clear();

	// Once a frame, before the frame's screens are shown: each film's clock moved on by seconds, its
	// sound placed where its entity is, and whether its screen was seen (seen, the renderer's last
	// frame's: Render::IRenderer::SeenScreens). One that failed is logged once, with why, and stays on
	// its last picture until stopped.
	void Update(
	    const entt::registry &registry, double seconds, std::span<const Scene::ScreenHandle> seen);

	// Each screen a film plays on given its picture, and its revision raised as the picture changes.
	void Show(std::span<Render::ScreenSource> screens) const;

  private:
	struct Playing;

	const Vfs::FileSystem &m_files;
	Audio::AudioSystem *m_pAudio{nullptr};
	bool m_fixedTime{false};

	// Slot 0 is never used, so a handle of index 0 names nothing.
	std::vector<Playing> m_playing;
};
} // namespace Jettison::Video
