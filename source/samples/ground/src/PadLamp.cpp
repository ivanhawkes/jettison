#include <jettison/sample/PadLamp.h>

#include <string>

#include <jettison/app/Game.h>
#include <jettison/cues/CueQueue.h>
#include <jettison/physics/Parts.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/sim/Snapshot.h>

#include "Ground.h"

namespace Jettison::Sample
{
namespace
{
// How far over where it stands the lander has left its pad, and how near it is to down on it again, on
// its gear or its hull, in metres: apart, so a bounce is one landing.
constexpr double kLeftPad = 0.3;
constexpr double kOnPad = 0.05;

// The lamp as it lights, and how much of its light it loses a second, both in lumens.
constexpr glm::vec3 kLampColour{1.0f, 0.75f, 0.35f};
constexpr float kLampLumens = 150'000.0f;
constexpr float kLampFade = 100'000.0f;
} // namespace


void PadLamp::Listen(App::Shell &shell)
{
	shell.Cues().Listen(
	    std::string{kLandedCue},
	    [this, &shell](const Cues::Cue &cue)
	    {
		    entt::registry &scene = shell.Scene().Registry();
		    if (!scene.valid(m_lamp))
		    {
			    m_lamp = scene.create();
			    scene.emplace<Scene::BuiltComponent>(m_lamp);
		    }
		    scene.emplace_or_replace<Scene::TransformComponent>(m_lamp).translation = *cue.place;
		    Scene::LightComponent light;
		    light.color = kLampColour;
		    light.lumens = kLampLumens;
		    scene.emplace_or_replace<Scene::LightComponent>(m_lamp, light);
	    });
}


void PadLamp::Update(entt::registry &scene, App::Shell &shell, entt::entity lander, double deltaTime)
{
	if (scene.valid(m_lamp))
	{
		float &lumens = scene.get<Scene::LightComponent>(m_lamp).lumens;
		lumens -= kLampFade * static_cast<float>(deltaTime);
		if (!(lumens > 0.0f))
			scene.destroy(m_lamp);
	}
	const Sim::Transform *pLander = shell.Snapshot().Find(lander);
	const auto *pParts = shell.Snapshot().Get<Physics::Parts>(lander);
	const Physics::Part *pGear = pParts != nullptr ? Physics::FindPart(*pParts, kGear) : nullptr;
	if (pLander == nullptr || pGear == nullptr)
		return;
	const double height = pLander->position.y;
	const double down =
	    Physics::StateOf(*pGear) == Physics::PartState::Out ? kLanderStands : kLanderLies;
	if (height > kLanderStands + kLeftPad)
		m_airborne = true;
	else if (m_airborne && height < down + kOnPad)
	{
		m_airborne = false;
		shell.Cues().Send({.name = kLandedCue, .place = pLander->position});
	}
}
} // namespace Jettison::Sample
