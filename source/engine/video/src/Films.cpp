#include <jettison/video/Films.h>

#include <entt/entity/registry.hpp>

#include <algorithm>
#include <utility>

#include <jettison/core/Log.h>
#include <jettison/scene/Components.h>

namespace Jettison::Video
{
namespace
{
constexpr Core::Category kVideo{"video"};

// The frames a film's screen is out of view before it stops decoding pictures: half a second at 60
// a second, so a glance away and back does not wait for the next key picture.
constexpr std::uint32_t kUnseenFrames = 30;
} // namespace

struct Films::Playing
{
	std::unique_ptr<Film> pFilm;
	std::string path;
	std::optional<glm::dvec3> position;
	Scene::ScreenHandle screen;
	entt::entity soundFrom{entt::null};
	Audio::SourceHandle sound;
	std::uint32_t generation{1};
	std::uint32_t unseenFrames{0};
	bool reported{false};
};


Films::Films(const Vfs::FileSystem &files, Audio::AudioSystem *pAudio, bool fixedTime)
    : m_files{files}, m_pAudio{pAudio}, m_fixedTime{fixedTime}
{
	m_playing.emplace_back();
}


Films::~Films()
{
	Clear();
}


FilmHandle Films::Play(
    std::string_view virtualPath, Scene::ScreenHandle screen, entt::entity soundFrom,
    const FilmPlay &play)
{
	FilmOptions options;
	options.loop = play.loop;
	options.from = play.from;
	options.clock = m_pAudio != nullptr && !m_fixedTime ? FilmClock::Sound : FilmClock::Presentation;
	options.waitForPictures = m_fixedTime;
	auto pFilm = std::make_unique<Film>(m_files, virtualPath, options);

	Audio::SourceHandle sound;
	if (m_pAudio != nullptr && pFilm->HasSound())
	{
		sound =
		    m_pAudio->PlayStream(pFilm->Sound(), play.bus, glm::dvec3{0.0}, play.falloff, play.volume);
		if (sound.IsNull())
			pFilm->UsePresentationClock();
	}

	auto slot = std::find_if(
	    std::next(m_playing.begin()), m_playing.end(),
	    [](const Playing &playing) { return !playing.pFilm; });
	if (slot == m_playing.end())
		slot = m_playing.insert(m_playing.end(), Playing{});
	slot->pFilm = std::move(pFilm);
	slot->path = virtualPath;
	slot->position.reset();
	slot->screen = screen;
	slot->soundFrom = soundFrom;
	slot->sound = sound;
	slot->unseenFrames = 0;
	slot->reported = false;
	return {static_cast<std::uint32_t>(slot - m_playing.begin()), slot->generation};
}


void Films::Stop(FilmHandle film)
{
	if (Find(film) == nullptr)
		return;
	Playing &playing = m_playing[film.index];
	if (m_pAudio != nullptr)
		m_pAudio->Stop(playing.sound);
	playing.pFilm.reset();
	playing.generation = Core::NextGeneration(playing.generation);
}


Film *Films::Find(FilmHandle film)
{
	if (film.index == 0 || film.index >= m_playing.size())
		return nullptr;
	Playing &playing = m_playing[film.index];
	return playing.generation == film.generation ? playing.pFilm.get() : nullptr;
}


const Film *Films::Find(FilmHandle film) const
{
	return const_cast<Films *>(this)->Find(film);
}


void Films::Clear()
{
	for (std::uint32_t index = 1; index < m_playing.size(); ++index)
		Stop({index, m_playing[index].generation});
}


void Films::Update(
    const entt::registry &registry, double seconds, std::span<const Scene::ScreenHandle> seen)
{
	for (Playing &playing : m_playing)
	{
		if (!playing.pFilm)
			continue;
		Film &film = *playing.pFilm;
		const bool inView = std::ranges::find(seen, playing.screen) != seen.end();
		playing.unseenFrames = inView ? 0 : playing.unseenFrames + 1;
		film.SetSeen(playing.unseenFrames < kUnseenFrames);
		film.Update(seconds);
		if (registry.valid(playing.soundFrom))
			if (const auto *pWorld =
			        registry.try_get<Scene::WorldTransformComponent>(playing.soundFrom))
				playing.position = glm::dvec3(pWorld->matrix[3]);
		if (m_pAudio != nullptr && playing.position)
			m_pAudio->SetPosition(playing.sound, *playing.position);
		if (film.State() == FilmState::Failed && !std::exchange(playing.reported, true))
		{
			Core::Log(Core::Severity::Warning, kVideo, "{}", film.Failure());
			if (m_pAudio != nullptr)
				m_pAudio->Stop(playing.sound);
		}
	}
}


std::vector<FollowedFilm> Films::Followed() const
{
	std::vector<FollowedFilm> followed;
	for (std::uint32_t index = 1; index < m_playing.size(); ++index)
	{
		const Playing &playing = m_playing[index];
		if (!playing.pFilm || (playing.pFilm->State() != FilmState::Playing &&
		                       playing.pFilm->State() != FilmState::Paused))
			continue;
		const bool heard = m_pAudio != nullptr && !playing.sound.IsNull();
		if (heard ? m_pAudio->CanBeHeard(playing.sound) : playing.unseenFrames < kUnseenFrames)
			followed.push_back(
			    {{index, playing.generation}, playing.path, playing.pFilm->Time(), playing.position});
	}
	return followed;
}


void Films::Show(std::span<Render::ScreenSource> screens) const
{
	for (Render::ScreenSource &screen : screens)
	{
		const auto found = std::ranges::find_if(
		    m_playing,
		    [&](const Playing &playing) { return playing.pFilm && playing.screen == screen.screen; });
		if (found == m_playing.end() || found->pFilm->Picture() == nullptr)
			continue;
		screen.picture = found->pFilm->Picture();
		screen.revision += found->pFilm->PicturesShown();
	}
}
} // namespace Jettison::Video
