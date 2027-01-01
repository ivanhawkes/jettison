#include <jettison/scene/SceneSystems.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <jettison/animation/ClipFile.h>
#include <jettison/animation/Components.h>
#include <jettison/animation/Garments.h>
#include <jettison/animation/Playback.h>
#include <jettison/core/Log.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Decals.h>
#include <jettison/scene/Fields.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/Terrain.h>

namespace Jettison::Scene
{
using Animation::AnimationPlayerComponent;
using Animation::RotationAnimationComponent;
using Animation::SkeletonComponent;

namespace
{
constexpr Core::Category kScene{"scene"};

// Rigged entities a worker poses at a time: one, as a pose is a walk over its rig's nodes, microseconds
// beside a chunk's handing out, and a MetaHuman's rigs cost 0.3 ms more (docs/characters.md, "RigLogic
// in the engine"), so eight of them spread over eight threads, not two.
constexpr std::size_t kRigsAChunk = 1;

// How far from where a wearer stands their garments may be, in metres of their own: a field that
// reaches no nearer blows on none.
constexpr double kWornAbout = 3.0;

// How far up a wearer is looked for in a room, in metres of their own: their feet are on its edge.
constexpr double kWornUp = 1.0;

// How tall a wearer is taken to be, in metres of their own, and the share of the view's height they
// stand to from which their clothes are stepped; and that under which they no longer are.
constexpr double kWornTall = 2.0;
constexpr double kWornClose = 0.1;
constexpr double kWornFar = 0.08;

// How long clothes take to come from how the skin has them to how they hang, and back, in seconds.
constexpr float kWornChange = 0.5f;


// A room's box, by the entity it goes with.
struct RoomBox
{
	entt::entity entity{entt::null};
	glm::dmat4 toBox{1.0};
	double size{0.0};
};


// The smallest room a place is in, or null.
const RoomBox *RoomAbout(std::span<const RoomBox> rooms, const glm::dvec4 &place)
{
	const RoomBox *pFound = nullptr;
	for (const RoomBox &room : rooms)
		if ((pFound == nullptr || room.size < pFound->size) &&
		    glm::all(glm::lessThanEqual(glm::abs(glm::dvec3{room.toBox * place}), glm::dvec3{1.0})))
			pFound = &room;
	return pFound;
}


// Where an entity is in a frame's walk of the transforms, by its index: not reached yet, being
// composed (reached again, a parent cycle), or composed, its world transform written. A vector, not a
// map, as every entity with a transform is walked each frame.
enum class Walk : std::uint8_t
{
	NotReached,
	Composing,
	Composed,
};


// An entity's turn as last composed from its authored angles. Most entities' angles do not change
// from frame to frame, and composing a turn takes three sines and three cosines. Its translation column
// is the identity's, so with the translation put in it is the matrix the turns applied to the
// translation make, to the bit.
struct TurnCache
{
	glm::vec3 rotation{0.0f};
	glm::dmat4 turn{1.0};
	bool made{false};
};


Walk &WalkOf(std::vector<Walk> &walk, entt::entity entity)
{
	const auto index = static_cast<std::size_t>(entt::to_entity(entity));
	if (index >= walk.size())
		walk.resize(index + 1, Walk::NotReached);
	return walk[index];
}


// The turn of a transform's authored angles.
glm::dmat4 TurnOf(const glm::vec3 &rotation)
{
	glm::dmat4 turn{1.0};
	turn = glm::rotate(turn, double{rotation.x}, {1.0, 0.0, 0.0});
	turn = glm::rotate(turn, double{rotation.y}, {0.0, 1.0, 0.0});
	return glm::rotate(turn, double{rotation.z}, {0.0, 0.0, 1.0});
}


// The storage an entity's own transform is read from.
struct TransformStorage
{
	const entt::registry::storage_for_type<TransformComponent> *pTransforms;
	const entt::registry::storage_for_type<PlacementComponent> *pPlacements;
	const entt::registry::storage_for_type<NodePoseComponent> *pPoses;
	const entt::registry::storage_for_type<RotationAnimationComponent> *pAnimations;
	const entt::registry::storage_for_type<SimProxyComponent> *pProxies;
};


// An entity's transform within its parent's, or the frame's, from what it has this frame: a game's
// placement, a clip's pose, a rotation animation's phase, or as authored. It reads the storage and
// writes only its own turn, so entities' are made on several threads at once.
glm::dmat4 LocalTransform(entt::entity entity, const TransformStorage &storage, TurnCache &cache)
{
	// In double precision throughout, so a child's offset from a parent a hundred million
	// kilometres out keeps its millimetres.
	const auto &transform = storage.pTransforms->get(entity);
	glm::dmat4 local{1.0};
	if (const auto *placement =
	        storage.pPlacements->contains(entity) ? &storage.pPlacements->get(entity) : nullptr)
	{
		local = glm::translate(local, placement->position) * glm::mat4_cast(placement->orientation);
		return glm::scale(local, glm::dvec3{transform.scale});
	}

	// A clip's pose replaces the authored transform path by path, and the rotation animation's
	// phase joins the rotation here: neither is accumulated in TransformComponent, so the authored
	// transform stays authored, and a scene saved from a running engine writes the pose its author
	// set, not the frame an animation happened to be on.
	// A simulation entity's proxy stands where the sync phase last showed its entity, in place of
	// the authored translation and rotation.
	const auto *pose = storage.pPoses->contains(entity) ? &storage.pPoses->get(entity) : nullptr;
	const auto *animation =
	    storage.pAnimations->contains(entity) ? &storage.pAnimations->get(entity) : nullptr;
	const auto *proxy = storage.pProxies->contains(entity) ? &storage.pProxies->get(entity) : nullptr;
	const bool shown = proxy != nullptr && proxy->shown;
	local = glm::translate(
	    local, pose != nullptr && pose->translated ? pose->translation
	           : shown                             ? proxy->position
	                                               : transform.translation);
	if (pose != nullptr && pose->rotated)
		local *= glm::dmat4{glm::mat4_cast(pose->rotation)};
	else if (shown)
		local *= glm::mat4_cast(proxy->orientation);
	else
	{
		const glm::vec3 &rotation = transform.rotation;
		if (!cache.made || cache.rotation != rotation)
			cache = {rotation, TurnOf(rotation), true};
		const glm::dvec4 translation = local[3];
		local = cache.turn;
		local[3] = translation;
	}

	// One turn about the axis, in the entity's own frame: three angles moved together would turn a
	// tilted axis off itself.
	if (animation != nullptr)
		local = glm::rotate(local, double{animation->angle}, glm::dvec3{animation->rotationAxis});
	return glm::scale(
	    local, glm::dvec3{pose != nullptr && pose->scaled ? pose->scale : transform.scale});
}


// The entity's world transform: its own (locals, by entity index) under its parent's, composed
// first, and written to its WorldTransformComponent.
glm::dmat4 ComputeWorldTransform(
    entt::entity entity, entt::registry &registry, std::vector<Walk> &walk,
    const std::vector<glm::dmat4> &locals)
{
	Walk &state = WalkOf(walk, entity);
	if (state == Walk::Composed)
		return registry.get<WorldTransformComponent>(entity).matrix;
	if (state == Walk::Composing)
		throw std::runtime_error("Scene hierarchy contains a parent cycle");
	state = Walk::Composing;
	glm::dmat4 world = locals[static_cast<std::size_t>(entt::to_entity(entity))];
	if (const auto *parent = registry.try_get<ParentComponent>(entity))
	{
		if (!registry.valid(parent->entity) || !registry.all_of<TransformComponent>(parent->entity))
			throw std::runtime_error("Scene hierarchy contains an invalid parent");
		world = ComputeWorldTransform(parent->entity, registry, walk, locals) * world;
	}

	// Found again: composing the parent may have grown the vector. The component was made before.
	WalkOf(walk, entity) = Walk::Composed;
	registry.get<WorldTransformComponent>(entity).matrix = world;
	return world;
}


std::string_view NameOf(const entt::registry &registry, entt::entity entity)
{
	const auto *id = registry.try_get<SceneEntityId>(entity);
	return id != nullptr ? std::string_view{id->value} : std::string_view{"(unnamed)"};
}


// Reports a clip the rig lacks, none for an empty one. Looked up once for each revision and each clip
// the player is set to, since a file that names a missing one is content the scene loaded without a
// word: the rig arrives later, on the I/O worker.
void CheckClip(
    const entt::registry &registry, entt::entity entity, const Animation::Rig &rig,
    const MeshComponent &mesh, std::string_view clip)
{
	if (!clip.empty() && !rig.HasAnimation(clip))
		Core::Log(
		    Core::Severity::Error, kScene,
		    "Entity '{}' plays clip '{}', which {} does not have: posed at rest",
		    NameOf(registry, entity), clip, mesh.model);
}


// What keeps the player's clip from playing on what it is bound to, or nothing: the file lacks the
// clip, a binding is to a node the file does not name or to an entity with no transform, or a node
// the clip moves is bound to nothing.
std::string ProblemWith(
    const entt::registry &registry, const ClipPlayerComponent &player, const Animation::ClipFile &file)
{
	const Animation::Clip *clip = Animation::FindClip(file.clips, player.clip);
	if (clip == nullptr)
		return std::format("which {} does not have", player.file);
	for (const ClipBinding &binding : player.nodes)
	{
		if (Animation::NodeIndex(file, binding.node) == file.nodes.size())
			return std::format("binding node '{}', which {} does not name", binding.node, player.file);
		if (!registry.valid(binding.entity) || !registry.all_of<TransformComponent>(binding.entity))
			return std::format("binding node '{}' to an entity with no transform", binding.node);
	}
	for (const Animation::Track &track : clip->tracks)
	{
		const std::string &node = file.nodes[track.nodeIndex];
		if (std::ranges::none_of(
		        player.nodes, [&](const ClipBinding &binding) { return binding.node == node; }))
			return std::format("whose node '{}' is bound to nothing", node);
	}
	return {};
}


// The pose's path the track moves, set to its value.
void Pose(NodePoseComponent &pose, const Animation::Track &track, const glm::vec4 &value)
{
	switch (track.path)
	{
		case Animation::TrackPath::Translation:
			pose.translation = glm::dvec3{glm::vec3{value}};
			pose.translated = true;
			break;
		case Animation::TrackPath::Rotation:
			pose.rotation = glm::normalize(glm::quat{value.w, value.x, value.y, value.z});
			pose.rotated = true;
			break;
		case Animation::TrackPath::Scale:
			pose.scale = glm::vec3{value};
			pose.scaled = true;
			break;

		// A clip file's reader makes none: it moves scene nodes, which have no shapes.
		case Animation::TrackPath::Weight: break;
	}
}


// The layer an entity is in: its own, or else its parent's, up to the environment at a root.
Layer LayerOf(
    entt::entity entity, const entt::registry &registry, std::unordered_map<entt::entity, Layer> &found)
{
	if (const auto known = found.find(entity); known != found.end())
		return known->second;
	Layer layer = Layer::Environment;
	if (const auto *own = registry.try_get<LayerComponent>(entity))
		layer = own->layer;
	else if (const auto *parent = registry.try_get<ParentComponent>(entity))
		// The world transforms are composed first, and refuse a cycle or a parent that is gone.
		layer = LayerOf(parent->entity, registry, found);
	found.emplace(entity, layer);
	return layer;
}


// Every entity of a hidden layer tagged HiddenComponent, and every other one not.
void ApplyLayerVisibility(entt::registry &registry)
{
	registry.clear<HiddenComponent>();
	const auto *visibility = registry.ctx().find<LayerVisibility>();
	if (visibility == nullptr || visibility->visible == LayerVisibility{}.visible)
		return;
	std::unordered_map<entt::entity, Layer> found;
	for (const entt::entity entity : registry.view<TransformComponent>())
		if (!visibility->IsVisible(LayerOf(entity, registry, found)))
			registry.emplace<HiddenComponent>(entity);
}

// How long a game has to set the values a control file asks for before it is said not to: time for a
// character made in one frame to be given its first in another.
constexpr float kValuesGrace = 1.0f;


// An authored transform as a matrix.
glm::dmat4 MatrixOf(const TransformComponent &transform)
{
	glm::dmat4 matrix = TurnOf(transform.rotation);
	matrix[3] = glm::dvec4{transform.translation, 1.0};
	return glm::scale(matrix, glm::dvec3{transform.scale});
}


// What a model has that only an entity of its own gives: rooms and doors to be heard in, a skin its
// control rigs may move, or more nodes than a still thing may have.
bool NeedsEntity(const Animation::Rig &rig)
{
	return !rig.rooms.empty() || !rig.doors.empty() || rig.HasSkin() ||
	       rig.meshes.size() > kMostStillNodes;
}


// A still thing that is a part of a group as the entity it would have been, as a frame's update leaves
// one: placed, posed and hidden as its holder is.
entt::entity MakePart(
    entt::registry &registry, entt::entity holder, const StillPartsComponent &parts,
    const StillModel &still, const StillNames &names, std::size_t thing)
{
	const TransformComponent &transform = names.transforms[thing];
	const entt::entity entity = registry.create();
	registry.emplace<SceneEntityId>(entity, std::string{names.Id(thing)});
	registry.emplace<BuiltComponent>(entity);
	registry.emplace<GroupPartComponent>(entity, parts.placement);
	registry.emplace<ParentComponent>(entity, holder);
	registry.emplace<TransformComponent>(entity, transform);
	registry.emplace<MeshComponent>(entity).model = still.model;
	registry.emplace<RigComponent>(entity, parts.pResources->Load<Animation::Rig>(still.model));
	if (still.pose.restRevision != 0)
		registry.emplace<SkeletonComponent>(entity, still.pose);
	if (const auto *world = registry.try_get<WorldTransformComponent>(holder))
	{
		const glm::dmat4 matrix = world->matrix * MatrixOf(transform);
		registry.emplace<WorldTransformComponent>(entity, matrix);
	}
	if (registry.all_of<HiddenComponent>(holder))
		registry.emplace<HiddenComponent>(entity);
	return entity;
}


// Each still model posed at rest once its rig is in, and again as that is reloaded. A group's parts
// whose model turns out to need entities are made them.
void PoseStillModels(entt::registry &registry, const Resource::ResourceManager &resources)
{
	for (const auto [entity, things] : registry.view<StillThingsComponent>().each())
		for (std::size_t index = 0; index < things.models.size(); ++index)
		{
			StillModel &still = things.models[index];
			const Animation::Rig *rig = resources.TryGet(still.rig);
			const std::uint32_t revision = rig != nullptr ? resources.RevisionOf(still.rig) : 0;
			if (rig == nullptr || still.pose.restRevision == revision)
				continue;
			if (NeedsEntity(*rig) && registry.all_of<StillPartsComponent>(entity))
			{
				TakeOutModel(registry, entity, index--);
				continue;
			}
			Animation::PoseRig(*rig, nullptr, nullptr, nullptr, nullptr, 0.0f, still.pose);
			still.pose.restRevision = revision;
			if (still.pose.meshes.size() <= kMostStillNodes)
				continue;
			Core::Log(
			    Core::Severity::Error, kScene,
			    "'{}' holds {} as still things, whose {} mesh nodes are more than the {} one may have: "
			    "not drawn",
			    NameOf(registry, entity), still.model, still.pose.meshes.size(), kMostStillNodes);
			still.pose.meshes.clear();
		}
}
} // namespace


StillPlace StillPlaceOf(const TransformComponent &transform)
{
	return StillPlace{glm::transpose(glm::dmat4x3{MatrixOf(transform)})};
}


void TakeOutModel(entt::registry &registry, entt::entity holder, std::size_t model)
{
	auto &things = registry.get<StillThingsComponent>(holder);
	auto &parts = registry.get<StillPartsComponent>(holder);
	const StillModel &still = things.models[model];
	for (std::size_t thing = 0; thing < still.places->size(); ++thing)
		if ((*still.places)[thing] != kTakenOut)
			MakePart(registry, holder, parts, still, parts.models[model], thing);
	parts.pResources->Release(still.rig);
	things.models.erase(things.models.begin() + static_cast<std::ptrdiff_t>(model));
	parts.models.erase(parts.models.begin() + static_cast<std::ptrdiff_t>(model));
}


entt::entity FindById(entt::registry &registry, std::string_view id)
{
	for (const auto [entity, name] : registry.view<const SceneEntityId>().each())
		if (name.value == id)
			return entity;
	for (const auto [holder, things, parts] :
	     registry.view<StillThingsComponent, const StillPartsComponent>().each())
	{
		// Every part's id is under its placement's, so most names are not looked for among them.
		if (!id.starts_with(registry.get<const SceneEntityId>(parts.placement).value))
			continue;
		for (std::size_t model = 0; model < parts.models.size(); ++model)
			for (std::size_t thing = 0; thing < parts.models[model].ends.size(); ++thing)
			{
				StillModel &still = things.models[model];
				if (parts.models[model].Id(thing) != id || (*still.places)[thing] == kTakenOut)
					continue;

				// shortcut: each thing named copies its model's array, which the renderer then takes
				// anew; a list of those out, once a game breaks a model's thousands one by one.
				auto places = std::make_shared<std::vector<StillPlace>>(*still.places);
				(*places)[thing] = kTakenOut;
				still.places = std::move(places);
				return MakePart(registry, holder, parts, still, parts.models[model], thing);
			}
	}
	return entt::null;
}


void SceneUpdateSystem::CheckControl(
    Animation::AnimationControlComponent &control, const RigComponent &rig, const MeshComponent &mesh,
    const Animation::ValuesComponent *pValues) const
{
	const bool clips = control.checkedRig != rig.revision;
	const bool values = !control.unset && control.seconds >= kValuesGrace;
	if (!control.started || (!clips && !values))
		return;
	const Animation::ControlFile *file =
	    m_pResources->TryGet(m_controlFiles.find(control.file)->second.Handle());
	const Animation::Rig *model = m_pResources->TryGet(rig.rig);
	if (file == nullptr || model == nullptr)
		return;
	const auto say = [&](std::string fault)
	{
		if (m_controlFaults.insert(std::format("{} {}", control.revision, fault)).second)
			Core::Log(Core::Severity::Warning, kScene, "{}", fault);
	};
	if (clips)
	{
		control.checkedRig = rig.revision;
		const auto lacks = [&](const std::string &clip, const std::string &where)
		{
			const bool lacking = !clip.empty() && !model->HasAnimation(clip);
			if (lacking)
				say(std::format(
				    "Control file '{}', {} plays clip '{}', which {} does not have", control.file,
				    where, clip, mesh.model));
			return lacking;
		};
		for (std::size_t rule = 0; rule < file->rules.size(); ++rule)
			lacks(file->rules[rule].clip, std::format("rule {}", rule + 1));
		for (const Animation::ControlMachine &machine : file->machines)
			for (const Animation::ControlState &state : machine.states)
			{
				const std::string where =
				    std::format("machine '{}', state '{}'", machine.name, state.name);
				if (lacks(state.clip, where) || state.clip.empty())
					continue;
				const Animation::Clip &clip = *Animation::FindClip(model->clips, state.clip);
				for (const Animation::ControlWay &way : state.ways)
					if (!way.at.empty() && way.at != Animation::kClipEnd && !way.outer &&
					    std::ranges::find(clip.events, way.at, &Animation::ClipEvent::name) ==
					        clip.events.end())
						say(std::format(
						    "Control file '{}', {} waits for event '{}', which its clip '{}' in {} "
						    "does "
						    "not have",
						    control.file, where, way.at, state.clip, mesh.model));
			}
	}
	if (values)
	{
		control.unset.emplace();
		for (const std::string &value : file->values)
			if (pValues == nullptr || !pValues->values.contains(value))
			{
				control.unset->push_back(value);
				say(std::format(
				    "Control file '{}' asks for value '{}', which the game has not set on {}: it is 0",
				    control.file, value, mesh.model));
			}
	}
}


std::vector<std::string> DescribeControl(const entt::registry &registry, entt::entity entity)
{
	std::vector<std::string> lines;
	const auto *pControl = registry.try_get<Animation::AnimationControlComponent>(entity);
	if (pControl == nullptr)
		return lines;
	for (const Animation::ControlLayer &layer : pControl->layers)
	{
		const AnimationPlayerComponent &player = layer.layer.player;
		std::string line = std::format("{}: ", layer.name);
		if (!layer.state.empty())
			line += std::format("{} {}", layer.machine, layer.state);
		else if (layer.rule != Animation::kNoRule)
			line += std::format("rule {}", layer.rule + 1);
		else
			line += "no rule";
		line += std::format(" for {:.2f} s", layer.seconds);
		if (!player.blendSpace.empty())
			line += std::format(", playing {}", player.blendSpace);
		else if (!player.clipName.empty())
			line += std::format(", playing {} at {:.2f} s", player.clipName, player.time);
		lines.push_back(std::move(line));
		for (const Animation::ControlChange &change : layer.changes)
			lines.push_back(
			    std::format(
			        "  {} to {} after {:.2f} s{}{}", change.from, change.to, change.seconds,
			        change.why.empty() ? "" : ": ", change.why));
	}
	std::string tags = "tags:";
	if (const auto *pTags = registry.try_get<Cues::TagsComponent>(entity))
		for (const auto &[tag, holds] : pTags->tags)
			tags += " " + tag;
	lines.push_back(std::move(tags));
	std::string values = "values:";
	const auto *pLocomotion = registry.try_get<Animation::LocomotionComponent>(entity);
	values += std::format(
	    " speed {:.2f}", pLocomotion != nullptr ? glm::length(pLocomotion->velocity) : 0.0f);
	const auto *pValues = registry.try_get<Animation::ValuesComponent>(entity);
	if (pValues != nullptr)
		for (const auto &[name, value] : pValues->values)
			values += std::format(", {} {:.2f}", name, value);
	lines.push_back(std::move(values));
	if (pControl->unset)
		for (const std::string &name : *pControl->unset)
			if (pValues == nullptr || !pValues->values.contains(name))
				lines.push_back(std::format("NOT SET by the game: {}", name));
	return lines;
}


void SceneUpdateSystem::Update(
    entt::registry &registry, float deltaTime, std::vector<ClipEventFired> *pEvents) const
{
	const float frameTime = std::clamp(deltaTime, 0.0f, 0.1f);
	for (const entt::entity entity : registry.view<TransformComponent, RotationAnimationComponent>())
		Animation::AdvanceRotation(registry.get<RotationAnimationComponent>(entity), frameTime);
	FadeLaidDecals(registry, frameTime);

	// Whether any model posed wears a garment, which the workers find as they pass each.
	std::atomic<bool> dressed{false};

	// Each rig posed on the workers, which only read the resources and write their own entity's
	// components, through storage found here, as finding a storage can add it. An entity whose rig is
	// of a new revision or whose player has a new clip, which is checked then and a missing one
	// reported, or whose skeleton is still to be added, which is not safe beside readers, is posed
	// after, here, in the rigs' order.
	if (m_pResources != nullptr)
	{
		auto &rigs = registry.storage<RigComponent>();
		const auto &meshes = registry.storage<MeshComponent>();
		auto &skeletons = registry.storage<SkeletonComponent>();
		auto &players = registry.storage<AnimationPlayerComponent>();
		auto &layers = registry.storage<Animation::AnimationLayersComponent>();
		const auto &shapeWeights = registry.storage<Animation::ShapeWeightsComponent>();
		auto &controls = registry.storage<Animation::AnimationControlComponent>();
		const auto &tags = registry.storage<Cues::TagsComponent>();
		const auto &speech = registry.storage<Animation::SpeechComponent>();
		const auto &locomotion = registry.storage<Animation::LocomotionComponent>();
		const auto &values = registry.storage<Animation::ValuesComponent>();
		auto &targets = registry.storage<Animation::PoseTargetsComponent>();

		// Each control file and blend space loaded here, as the workers only read the maps.
		for (const auto &control : controls)
			if (!m_controlFiles.contains(control.file))
				m_controlFiles.emplace(
				    control.file, Resource::Held<Animation::ControlFile>{*m_pResources, control.file});
		const auto want = [&](const std::string &path)
		{
			if (!path.empty() && !m_blendSpaces.contains(path))
				m_blendSpaces.emplace(path, Resource::Held<Animation::BlendSpace>{*m_pResources, path});
		};
		for (const auto &player : players)
			want(player.blendSpace);
		for (const auto &stack : layers)
			for (const auto &layer : stack.layers)
				want(layer.player.blendSpace);
		for (const auto &[path, handle] : m_controlFiles)
			if (const Animation::ControlFile *file = m_pResources->TryGet(handle.Handle()))
			{
				for (const Animation::ControlRule &rule : file->rules)
					want(rule.blend);
				for (const Animation::ControlMachine &machine : file->machines)
					for (const Animation::ControlState &state : machine.states)
						want(state.blend);
			}
		const std::function<const Animation::BlendSpace *(std::string_view)> findBlend =
		    [this](std::string_view path) -> const Animation::BlendSpace *
		{
			const auto found = m_blendSpaces.find(path);
			return found != m_blendSpaces.end() ? m_pResources->TryGet(found->second.Handle())
			                                    : nullptr;
		};
		const auto rigged = registry.view<RigComponent>();
		m_rigged.assign(rigged.begin(), rigged.end());
		m_rigsLeft.resize(m_rigged.size());

		// Each rigged model's control rigs loaded as it is first seen and looked for again when its rig
		// has a new revision, and an entity's bound to its rig here once they and the rig are all in,
		// as adding a component is not safe beside the workers; bound again for a new revision of any
		// of them, keeping the level drawn, and let go when the model has none beside it now.
		auto &controlRigs = registry.storage<Animation::ControlRigComponent>();
		const auto bindControlRigs = [&](entt::entity entity)
		{
			const std::string &model = meshes.get(entity).model;
			const Animation::Rig *rig = m_pResources->TryGet(rigs.get(entity).rig);
			const std::uint32_t revision = m_pResources->RevisionOf(rigs.get(entity).rig);
			// The sidecars beside the model now, by path.
			const auto sidecars = [&]
			{
				std::vector<std::string> paths;
				const std::string stem = model.substr(0, model.rfind('.'));
				for (const std::string_view extension :
				     {Animation::kBodyRigExtension, Animation::kHeadRigExtension})
					if (std::string path = stem + std::string{extension}; m_pResources->Exists(path))
						paths.push_back(std::move(path));
				return paths;
			};
			auto found = m_controlRigs.find(model);
			const std::uint64_t checks = m_pResources->ChangeChecks();
			std::vector<std::string> paths;
			bool look = found == m_controlRigs.end() || found->second.revision != revision;
			if (look)
				paths = sidecars();
			else if (found->second.checks != checks)
			{
				// A sidecar added or removed on its own changes no handle's file or the model's rig,
				// so it is looked for at each poll.
				paths = sidecars();
				look = paths != found->second.paths;
			}
			if (look)
			{
				if (found == m_controlRigs.end())
					found = m_controlRigs.emplace(model, ControlRigFiles{}).first;

				// The new handles are loaded before the old are let go, so a rig both have is not
				// dropped.
				std::vector<Resource::Held<Animation::ControlRigFile>> files;
				files.reserve(paths.size());
				for (const std::string &path : paths)
					files.emplace_back(*m_pResources, path);
				found->second.revision = revision;
				found->second.paths = std::move(paths);
				found->second.files = std::move(files);
			}
			if (found != m_controlRigs.end())
				found->second.checks = checks;
			const auto &files = found->second.files;
			if (files.empty())
			{
				registry.remove<Animation::ControlRigComponent>(entity);
				return;
			}
			Animation::ControlRigComponent *pBound =
			    controlRigs.contains(entity) ? &controlRigs.get(entity) : nullptr;
			if (rig == nullptr || !std::ranges::all_of(
			                          files, [&](const auto &held)
			                          { return m_pResources->TryGet(held.Handle()) != nullptr; }))
			{
				// A rig of a sidecar the model has no longer stops posing at once, not when its
				// replacement loads, which may be never; the binding keeps the level drawn.
				if (pBound != nullptr)
					std::erase_if(
					    pBound->rigs,
					    [&](const Animation::BoundControlRig &held)
					    {
						    return std::ranges::find(found->second.paths, held.file) ==
						           found->second.paths.end();
					    });
				return;
			}
			bool current = pBound != nullptr && pBound->model == model &&
			               pBound->revision == revision && pBound->rigs.size() == files.size();
			// Which file each was bound from is the rig it holds: two sidecars at the same revision
			// are not the same rig, and one swapped for another in a poll keeps the count.
			for (std::size_t index = 0; current && index < files.size(); ++index)
				current =
				    pBound->rigs[index].revision == m_pResources->RevisionOf(files[index].Handle()) &&
				    &pBound->rigs[index].state.Rig() ==
				        m_pResources->TryGet(files[index].Handle())->pRig.get();
			if (current)
				return;
			Animation::ControlRigComponent bound;
			bound.level = pBound != nullptr ? pBound->level : std::uint16_t{0};
			bound.model = model;
			bound.revision = revision;
			for (std::size_t index = 0; index < files.size(); ++index)
			{
				bound.rigs.push_back(
				    Animation::BindControlRig(
				        *rig, m_pResources->TryGet(files[index].Handle())->pRig,
				        m_pResources->RevisionOf(files[index].Handle())));
				bound.rigs.back().file = found->second.paths[index];
			}
			registry.emplace_or_replace<Animation::ControlRigComponent>(entity, std::move(bound));
		};
		for (const entt::entity entity : m_rigged)
			if (meshes.contains(entity))
				bindControlRigs(entity);
		const auto pose = [&](entt::entity entity, bool alone)
		{
			if (!meshes.contains(entity))
				return true;
			RigComponent &rigComponent = rigs.get(entity);
			const Animation::Rig *rig = m_pResources->TryGet(rigComponent.rig);
			if (rig == nullptr)
				return true;
			if (!rig->garments.empty())
				dressed.store(true, std::memory_order_relaxed);
			const std::uint32_t revision = m_pResources->RevisionOf(rigComponent.rig);
			AnimationPlayerComponent *pPlayer =
			    players.contains(entity) ? &players.get(entity) : nullptr;

			// The clip the player plays, none under a blend space.
			const std::string_view clip = pPlayer != nullptr && pPlayer->blendSpace.empty()
			                                  ? std::string_view{pPlayer->clipName}
			                                  : std::string_view{};
			const bool checked = revision == rigComponent.revision && clip == rigComponent.checkedClip;
			if (!alone && (!checked || !skeletons.contains(entity)))
				return false;
			if (!checked)
			{
				CheckClip(registry, entity, *rig, meshes.get(entity), clip);
				rigComponent.revision = revision;
				rigComponent.checkedClip = clip;
			}
			auto &skeleton =
			    alone ? registry.get_or_emplace<SkeletonComponent>(entity) : skeletons.get(entity);
			Animation::AnimationLayersComponent *pLayers =
			    layers.contains(entity) ? &layers.get(entity) : nullptr;
			const Animation::ShapeWeightsComponent *pShapes =
			    shapeWeights.contains(entity) ? &shapeWeights.get(entity) : nullptr;
			// A binding made against an earlier revision of the model's rig indexes that rig's joints
			// and shapes, not this one's, so it poses nothing until it is bound again, while the new
			// sidecars load; it keeps the level drawn.
			Animation::ControlRigComponent *pControlRigs =
			    controlRigs.contains(entity) && controlRigs.get(entity).revision == revision
			        ? &controlRigs.get(entity)
			        : nullptr;

			const glm::vec3 velocity =
			    locomotion.contains(entity) ? locomotion.get(entity).velocity : glm::vec3{0.0f};

			// A control whose file is not in yet, or did not load, plays nothing.
			Animation::AnimationControlComponent *pControl = nullptr;
			std::optional<Animation::TargetInputs> reach;
			if (controls.contains(entity))
			{
				Animation::AnimationControlComponent &control = controls.get(entity);
				const auto &handle = m_controlFiles.find(control.file)->second;
				if (const Animation::ControlFile *file = m_pResources->TryGet(handle.Handle()))
				{
					// A line the model has no clip for plays its voice alone, which is no mistake.
					const Animation::SpeechComponent *pSpeech =
					    speech.contains(entity) && rig->HasAnimation(speech.get(entity).clip)
					        ? &speech.get(entity)
					        : nullptr;
					Animation::RunControl(
					    *file, m_pResources->RevisionOf(handle.Handle()),
					    tags.contains(entity) ? &tags.get(entity) : nullptr, control, frameTime,
					    pSpeech, {values.contains(entity) ? &values.get(entity) : nullptr, velocity});
					pControl = &control;
					if (targets.contains(entity))
						reach.emplace(*file, targets.get(entity));
				}
			}
			const bool still = (pPlayer == nullptr || Animation::AtRest(*pPlayer)) &&
			                   pControl == nullptr && pLayers == nullptr && pShapes == nullptr &&
			                   pControlRigs == nullptr;
			if (still && skeleton.restRevision == revision)
				return true;
			const Animation::BlendInputs blends{findBlend, velocity};
			Animation::PoseRig(
			    *rig, pPlayer, pControl, pLayers, pShapes, frameTime, skeleton, &blends, pControlRigs,
			    reach ? &*reach : nullptr);
			skeleton.restRevision = still ? revision : 0;
			return true;
		};
		const auto poseRigs = [&](std::size_t begin, std::size_t end)
		{
			for (std::size_t index = begin; index < end; ++index)
				m_rigsLeft[index] = pose(m_rigged[index], false) ? 0 : 1;
		};
		if (m_pWorkers != nullptr)
			m_pWorkers->ParallelFor(m_rigged.size(), kRigsAChunk, poseRigs);
		else
			poseRigs(0, m_rigged.size());
		for (std::size_t index = 0; index < m_rigged.size(); ++index)
			if (m_rigsLeft[index] != 0)
				pose(m_rigged[index], true);

		// Each rig's events handed on and its tag events' holds taken here, after the workers, as
		// adding a component is not safe beside them; the control reads the tags next frame.
		for (const entt::entity entity : m_rigged)
		{
			if (!skeletons.contains(entity))
				continue;
			std::vector<std::string> &events = skeletons.get(entity).events;
			for (const std::string &name : events)
			{
				if (pEvents != nullptr)
					pEvents->push_back({entity, name});
				const std::string_view event = name;
				if (event.starts_with(Animation::kHoldTagEvent))
					Cues::HoldTag(registry, entity, event.substr(Animation::kHoldTagEvent.size()));
				else if (event.starts_with(Animation::kReleaseTagEvent))
					Cues::ReleaseTag(
					    registry, entity, event.substr(Animation::kReleaseTagEvent.size()));
			}
			events.clear();
		}
		for (const auto [entity, control, rig, mesh] :
		     registry
		         .view<Animation::AnimationControlComponent, const RigComponent, const MeshComponent>()
		         .each())
			CheckControl(control, rig, mesh, registry.try_get<Animation::ValuesComponent>(entity));
		PoseStillModels(registry, *m_pResources);
	}

	// Every pose made again from the clips playing this frame, so a node no clip is bound to any
	// more is back as authored.
	registry.clear<NodePoseComponent>();
	if (m_pResources != nullptr)
	{
		std::vector<std::size_t> crossed;
		for (const auto [entity, player] : registry.view<ClipPlayerComponent>().each())
		{
			auto found = m_clipFiles.find(player.file);
			if (found == m_clipFiles.end())
				found = m_clipFiles
				            .emplace(
				                player.file,
				                Resource::Held<Animation::ClipFile>{*m_pResources, player.file})
				            .first;
			const Animation::ClipFile *file = m_pResources->TryGet(found->second.Handle());
			if (file == nullptr)
				continue;

			// Checked each frame, as its file, its clip, its bindings and the entities bound can each
			// change under it, at about the cost of posing it; what is wrong reported as it changes.
			if (std::string problem = ProblemWith(registry, player, *file); problem != player.problem)
			{
				if (!problem.empty())
					Core::Log(
					    Core::Severity::Error, kScene,
					    "Entity '{}' plays clip '{}', {}: left as authored", NameOf(registry, entity),
					    player.clip, problem);
				player.problem = std::move(problem);
			}
			if (!player.problem.empty())
				continue;
			const Animation::Clip &clip = *Animation::FindClip(file->clips, player.clip);
			crossed.clear();
			player.time = Animation::AdvanceClip(
			    clip, player.time, player.playing ? frameTime * player.speed : 0.0f, player.looping,
			    crossed);
			if (pEvents != nullptr)
				for (const std::size_t index : crossed)
					pEvents->push_back({entity, clip.events[index].name});
			for (const Animation::Track &track : clip.tracks)
			{
				const glm::vec4 value = Animation::Sample(track, player.time);
				for (const ClipBinding &binding : player.nodes)
					if (binding.node == file->nodes[track.nodeIndex] && registry.valid(binding.entity))
						Pose(registry.get_or_emplace<NodePoseComponent>(binding.entity), track, value);
			}
		}
	}

	// Each entity's own transform on the workers, into its slot by entity index, and a root's world
	// transform with it: its turn cache and its world transform are made first, here, as adding a
	// component is not safe beside readers, and the storage they read is found here, as finding one
	// can add it. Then each other entity is put under its parent's, here, in the view's order.
	auto &transforms = registry.storage<TransformComponent>();
	auto &turns = registry.storage<TurnCache>();
	auto &worlds = registry.storage<WorldTransformComponent>();
	const auto &parents = registry.storage<ParentComponent>();
	const TransformStorage storage{
	    &transforms, &registry.storage<PlacementComponent>(), &registry.storage<NodePoseComponent>(),
	    &registry.storage<RotationAnimationComponent>(), &registry.storage<SimProxyComponent>()};
	const auto transformed = registry.view<TransformComponent>();
	m_entities.assign(transformed.begin(), transformed.end());
	std::size_t slots = 0;
	for (const entt::entity entity : m_entities)
	{
		slots = std::max(slots, static_cast<std::size_t>(entt::to_entity(entity)) + 1);
		if (!turns.contains(entity))
			registry.emplace<TurnCache>(entity);
		if (!worlds.contains(entity))
			registry.emplace<WorldTransformComponent>(entity);
	}
	m_locals.resize(slots);
	std::vector<Walk> walk(slots, Walk::NotReached);
	const auto compose = [&](std::size_t begin, std::size_t end)
	{
		for (std::size_t index = begin; index < end; ++index)
		{
			const entt::entity entity = m_entities[index];
			const auto slot = static_cast<std::size_t>(entt::to_entity(entity));
			m_locals[slot] = LocalTransform(entity, storage, turns.get(entity));
			if (parents.contains(entity))
				continue;
			worlds.get(entity).matrix = m_locals[slot];
			walk[slot] = Walk::Composed;
		}
	};

	// A model mesh with no rig is looked for here, where the workers pass every entity drawn, and
	// reported after.
	const auto &drawnMeshes = registry.storage<MeshComponent>();
	const auto &drawnRigs = registry.storage<RigComponent>();
	std::atomic<bool> unrigged{false};
	const auto look = [&](std::size_t begin, std::size_t end)
	{
		compose(begin, end);
		for (std::size_t index = begin; index < end; ++index)
			if (const entt::entity entity = m_entities[index]; drawnMeshes.contains(entity) &&
			                                                   !drawnRigs.contains(entity) &&
			                                                   !drawnMeshes.get(entity).model.empty())
				unrigged.store(true, std::memory_order_relaxed);
	};
	constexpr std::size_t kEntitiesAChunk = 512;
	if (m_pWorkers != nullptr)
		m_pWorkers->ParallelFor(m_entities.size(), kEntitiesAChunk, look);
	else
		look(0, m_entities.size());
	if (m_pResources != nullptr && unrigged.load(std::memory_order_relaxed))
		for (const auto [entity, mesh] :
		     registry.view<MeshComponent>(entt::exclude<RigComponent, SkeletonComponent>).each())
			if (!mesh.model.empty() && m_unrigged.insert(mesh.model).second)
				Core::Log(
				    Core::Severity::Warning, kScene,
				    "Entity '{}' draws {} but has no RigComponent, so it is not drawn: a game that "
				    "builds a model's entity loads its rig too",
				    NameOf(registry, entity), mesh.model);
	for (const entt::entity entity : m_entities)
		if (walk[static_cast<std::size_t>(entt::to_entity(entity))] != Walk::Composed)
			ComputeWorldTransform(entity, registry, walk, m_locals);
	m_dressed = dressed.load(std::memory_order_relaxed);
	ApplyLayerVisibility(registry);
}


void SceneUpdateSystem::UpdateGarments(
    entt::registry &registry, float deltaTime, double seconds, const GarmentView *pView) const
{
	if (!m_dressed)
	{
		m_roomsWere.clear();
		return;
	}
	const float frameTime = std::max(deltaTime, 0.0f);

	// The components first and then where they are, as adding one may move the others.
	struct Wearer
	{
		entt::entity entity{entt::null};
		const Animation::Rig *pRig{nullptr};
		bool stepped{true};
	};
	std::vector<Wearer> wearers;
	std::vector<std::size_t> small;
	const auto rigged = registry.view<RigComponent>();
	for (const entt::entity entity : rigged)
	{
		const Animation::Rig *rig = m_pResources->TryGet(registry.get<RigComponent>(entity).rig);
		if (rig == nullptr || rig->garments.empty() ||
		    !registry.all_of<SkeletonComponent, WorldTransformComponent>(entity))
			continue;
		const bool first = !registry.all_of<Animation::GarmentsComponent>(entity);
		auto &worn = registry.get_or_emplace<Animation::GarmentsComponent>(entity);
		if (pView != nullptr)
		{
			const glm::dmat4 &world = registry.get<WorldTransformComponent>(entity).matrix;
			const double tall = kWornTall * glm::length(glm::dvec3{world[1]});
			const double across =
			    2.0 * pView->tangent * glm::distance(pView->from, glm::dvec3{world[3]});
			const bool close =
			    pView->moving && tall > across * (first || worn.share <= 0.0f ? kWornClose : kWornFar);
			const float change = first || pView->cut ? 1.0f : frameTime / kWornChange;
			worn.share = std::clamp(worn.share + (close ? change : -change), 0.0f, 1.0f);
			if (worn.share <= 0.0f)
				small.push_back(wearers.size());
		}
		wearers.push_back({entity, rig, worn.share > 0.0f});
		for (const Animation::RigGarment &garment : rig->garments)
			if (const std::string &name = garment.shape.mark.cloth; !m_cloths.contains(name))
				m_cloths.emplace(
				    name, Resource::Held<Animation::Cloth>{*m_pResources, Animation::ClothPath(name)});
	}
	if (!small.empty() && pView->moving && frameTime > 0.0f)
		wearers[small[m_smallTurn++ % small.size()]].stepped = true;
	std::vector<RoomBox> rooms;
	const auto addRoom = [&](entt::entity entity, const glm::dmat4 &box)
	{ rooms.push_back({entity, glm::inverse(box), std::abs(glm::determinant(glm::dmat3{box}))}); };
	for (const auto [entity, room, world] :
	     registry.view<RoomComponent, WorldTransformComponent>().each())
		addRoom(entity, world.matrix);
	for (const entt::entity entity : rigged)
		if (const auto *pWorld = registry.try_get<WorldTransformComponent>(entity))
			if (const Animation::Rig *pRig =
			        m_pResources->TryGet(registry.get<RigComponent>(entity).rig))
				for (const Animation::RigBox &room : pRig->rooms)
					addRoom(entity, pWorld->matrix * glm::dmat4{room.transform});
	auto &skeletons = registry.storage<SkeletonComponent>();
	auto &garments = registry.storage<Animation::GarmentsComponent>();
	const auto &worlds = registry.storage<WorldTransformComponent>();
	std::vector<FieldInput> fields;
	for (const auto [entity, field, world] :
	     registry.view<ForceFieldComponent, WorldTransformComponent>(entt::exclude<HiddenComponent>)
	         .each())
		if (field.active && field.kind != ForceFieldKind::Pull)
			fields.push_back(FieldAt(field, world.matrix, seconds));
	const auto step = [&](std::size_t begin, std::size_t end)
	{
		std::vector<const Animation::Cloth *> cloths;
		std::vector<GpuField> blowing;
		for (std::size_t index = begin; index < end; ++index)
		{
			const auto &[entity, pRig, stepped] = wearers[index];
			const glm::dmat4 &world = worlds.get(entity).matrix;
			Animation::GarmentsComponent &worn = garments.get(entity);
			if (const RoomBox *pRoom = RoomAbout(rooms, world * glm::dvec4{0.0, kWornUp, 0.0, 1.0}))
				if (const auto was = m_roomsWere.find(pRoom->entity); was != m_roomsWere.end())
					if (const glm::dmat4 &now = worlds.get(pRoom->entity).matrix; now != was->second)
						for (glm::dmat4 *pStood : {&worn.world, &worn.stood})
							*pStood = now * glm::inverse(was->second) * *pStood;
			if (!stepped)
			{
				Animation::SkinGarments(*pRig, world, frameTime, skeletons.get(entity), worn);
				continue;
			}
			cloths.clear();
			for (const Animation::RigGarment &garment : pRig->garments)
				cloths.push_back(
				    m_pResources->TryGet(m_cloths.find(garment.shape.mark.cloth)->second.Handle()));
			const glm::dvec3 stands{world[3]};
			const double about = kWornAbout * glm::length(glm::dvec3{world[1]});
			blowing.clear();
			for (const FieldInput &field : fields)
				if (glm::distance(stands, glm::dvec3{field.placed[3]}) < field.field.shape.y + about)
					blowing.push_back(FieldFrom(field, glm::translate(glm::dmat4{1.0}, stands)));
			Animation::SceneAir air;
			if (!blowing.empty())
				air = [&](const glm::dvec3 &place)
				{
					glm::vec3 all{0.0f};
					for (const GpuField &field : blowing)
						all += AirAt(field, glm::vec3{place - stands});
					return all;
				};
			Animation::StepGarments(*pRig, cloths, world, frameTime, skeletons.get(entity), worn, air);
		}
	};
	if (m_pWorkers != nullptr)
		m_pWorkers->ParallelFor(wearers.size(), kRigsAChunk, step);
	else
		step(0, wearers.size());
	m_roomsWere.clear();
	for (const RoomBox &room : rooms)
		m_roomsWere.emplace(room.entity, worlds.get(room.entity).matrix);
}


void UpdateOrbitCameras(entt::registry &registry, double deltaTime)
{
	for (const auto [entity, orbit] : registry.view<OrbitCameraComponent>().each())
	{
		if (!orbit.placed)
		{
			OrbitCamera::Settings settings;
			settings.minDistance = orbit.minDistance;
			orbit.rig = OrbitCamera{settings};
			orbit.rig.Place(orbit.yaw, orbit.pitch, orbit.distance);
			orbit.placed = true;
		}
		if (const auto *world = registry.valid(orbit.target)
		                            ? registry.try_get<WorldTransformComponent>(orbit.target)
		                            : nullptr)
			orbit.rig.SetTarget(glm::dvec3{world->matrix[3]});
		const CameraPose rigPose = orbit.rig.Update(deltaTime);
		const CameraPose pose = orbit.transition.Update(rigPose, deltaTime);
		registry.emplace_or_replace<CameraPoseComponent>(
		    entity, pose.position, pose.orientation, 0.0f, orbit.target);
	}
}


void UpdatePilotCameras(entt::registry &registry, double deltaTime)
{
	for (const auto [entity, pilot] : registry.view<PilotCameraComponent>().each())
	{
		const auto *world = registry.valid(pilot.target)
		                        ? registry.try_get<WorldTransformComponent>(pilot.target)
		                        : nullptr;
		if (!world)
			continue;

		const CameraPose target = PoseOf(world->matrix);
		pilot.chase.SetTarget(target);
		pilot.cockpit.SetTarget(target);
		pilot.mounted.SetTarget(target);
		const CameraPose chase = pilot.chase.Update(deltaTime);
		const CameraPose cockpit = pilot.cockpit.Update(deltaTime);
		const CameraPose mounted = pilot.mounted.Update(deltaTime);
		const CameraPose &seen = pilot.view == PilotView::Chase     ? chase
		                         : pilot.view == PilotView::Cockpit ? cockpit
		                                                            : mounted;
		const CameraPose pose = pilot.transition.Update(seen, deltaTime);
		registry.emplace_or_replace<CameraPoseComponent>(
		    entity, pose.position, pose.orientation, 0.0f, pilot.target);
	}
}
} // namespace Jettison::Scene

namespace Jettison::Scene
{
namespace
{
// Just before a time, for what is of the time itself to be after it.
constexpr double kBeforeStart = -1.0e-9;


// The player moved on by the seconds, turning at its ends as the loop has it, and each event passed on
// the way there added. An event is heard as the time moves on from it, and those at the end as the end
// is reached, as a clip's are (Animation::AdvanceClip): in double precision, the duration's own, so the
// end is reached.
void Advance(
    SequencePlayerComponent &player, const Sequence &sequence, SequenceLoop loop, double seconds,
    entt::entity camera, std::span<const entt::entity> entities,
    std::vector<SequenceEventFired> *pEvents)
{
	// Once through a frame at the most, however short the sequence.
	double left = std::min(seconds, sequence.duration);
	do
	{
		const double from = player.time;
		if (player.backward)
		{
			player.time = std::max(from - left, 0.0);
			if (player.time > 0.0)
				return;
			left -= from;
			player.backward = false;
			continue;
		}
		player.time = std::min(from + left, sequence.duration);
		left -= player.time - from;
		if (pEvents != nullptr && player.time != from)
			for (auto event = std::ranges::lower_bound(sequence.events, from, {}, &SequenceEvent::time);
			     event != sequence.events.end() &&
			     (event->time < player.time || player.time == sequence.duration);
			     ++event)
				pEvents->push_back(
				    {camera, event->name, event->role == kNoRole ? entt::null : entities[event->role]});
		if (player.time < sequence.duration || loop == SequenceLoop::Once)
			return;
		if (loop == SequenceLoop::Round)
		{
			player.time = 0.0;
			player.entry = SequenceEntry::LastShot;
		}
		else
		{
			player.backward = true;
			player.entry = SequenceEntry::None;
		}
	} while (left > 0.0);
}


// The moments a track's light arced in as a player went on from one time to where it is, with how long
// ago: through its end and round, where it has been; none on its way back.
std::vector<LightArc> ArcsSince(
    const SequenceLight &light, std::size_t index, double before, double now, double duration,
    bool round)
{
	std::vector<LightArc> arcs;
	const auto add = [&](double after, double until, double late)
	{
		for (const Math::FlickerArc &arc : LightArcsBetween(light, index, after, until))
			arcs.push_back({until - arc.time + late, arc.strike});
	};
	if (now < before && round)
	{
		add(before, duration, now);
		before = kBeforeStart;
	}
	add(before, now, 0.0);
	return arcs;
}


// The time into its sequence a player is at, at a presentation time beside the frame's: to a
// microsecond, so a moment that falls on a key is on the same side of it in every frame.
double TimeAt(const SequencePlayerComponent &player, double now, double time)
{
	constexpr double kGrain = 1.0e6;
	const double from = player.backward ? now - time : time - now;
	return std::round((player.time + from) * kGrain) / kGrain;
}


// Where a player will have the camera over the seconds to come, as the roles are now: through its ends
// as the loop has it, and on the game's camera once it is over. Only those further from the one before,
// and the first from where the camera is, than ground is loaded beyond where it is drawn: about any
// other it is loaded for that one.
std::vector<glm::dvec3> PlacesAhead(
    const SequencePlayerComponent &player, const Sequence &sequence, SequenceLoop loop,
    std::span<const glm::dmat4> roles, const CameraSetting &game, const SequencePlay &play,
    glm::dvec3 last)
{
	std::vector<glm::dvec3> places;
	const auto add = [&](const glm::dvec3 &place)
	{
		if (glm::distance(place, last) > kClusterLoadDistance - kClusterDrawDistance)
			places.push_back(last = place);
	};
	for (double after = kSequenceAheadStep; after <= kSequenceAhead; after += kSequenceAheadStep)
	{
		// On its way back it is as far on as if it had turned at its end already.
		double time =
		    player.backward ? (2.0 * sequence.duration) - player.time + after : player.time + after;
		const double over = (player.backward ? 3.0 : 1.0) * sequence.duration;
		if (loop == SequenceLoop::Once && time >= over)
		{
			add(game.pose.position);
			break;
		}
		if (loop == SequenceLoop::Round)
			time = std::fmod(time, sequence.duration);
		else
		{
			time = std::fmod(time, 2.0 * sequence.duration);
			time = std::min(time, (2.0 * sequence.duration) - time);
		}
		add(SampleSequence(sequence, time, roles, game.pose, game.verticalFovDegrees, play)
		        .pose.position);
	}
	return places;
}


// What a sequence has a light at a time into it, or where flashing is held down, at the presentation
// time given, on its way between what it has it at the moments the frame's other lights turn at,
// which are kept in turns for what it lights to be eased as one.
SequenceLightLevel ShownLevel(
    const SequenceLight &light, std::size_t index, const SequencePlayerComponent &player,
    const std::optional<double> &calmAt, std::optional<std::array<SequenceLightLevel, 2>> &turns)
{
	if (!calmAt)
		return LightLevelAt(light, index, player.time);
	const auto levelAt = [&](double time)
	{ return LightLevelAt(light, index, TimeAt(player, *calmAt, time)); };
	turns.emplace();
	std::size_t turn = 0;
	SequenceLightLevel level{
	    Math::Calmed(
	        *calmAt, [&](double time) { return ((*turns)[turn++] = levelAt(time)).brightness; }),
	    {}};
	if (!light.color.empty())
		level.color = Math::Calmed(*calmAt, [&](double time) { return *levelAt(time).color; });
	return level;
}
} // namespace


void SequenceSystem::Update(
    entt::registry &registry, double deltaTime, std::vector<SequenceEventFired> *pEvents, double aspect,
    const std::optional<double> &calmAt)
{
	// As the scene's update does, a long frame plays as a tenth of a second rather than jumping.
	const double frameTime = std::clamp(deltaTime, 0.0, 0.1);
	const auto held = std::exchange(m_held, {});
	const std::vector<Lit> lit = std::exchange(m_lit, {});
	std::vector<entt::entity> ended;
	for (const auto [camera, player] : registry.view<SequencePlayerComponent>().each())
	{
		auto found = m_sequences.find(player.file);
		if (found == m_sequences.end())
			found = m_sequences.emplace(player.file, Resource::Held<Sequence>{m_resources, player.file})
			            .first;
		const Resource::Status status = m_resources.StatusOf(found->second.Handle());
		if (status == Resource::Status::Failed)
		{
			Core::Log(
			    Core::Severity::Warning, kScene, "Sequence '{}' is not played: {}", player.file,
			    m_resources.ErrorOf(found->second.Handle()));
			ended.push_back(camera);
			continue;
		}
		if (status != Resource::Status::Ready)
			continue;
		const Sequence &sequence = *m_resources.TryGet(found->second.Handle());

		// The glTFs' cameras its shots take, all of which are waited for before it starts.
		std::vector<const Animation::Rig *> cameras;
		std::string refused;
		bool waits = false;
		for (const SequenceShot &shot : sequence.shots)
		{
			const Animation::Rig *&pRig = cameras.emplace_back(nullptr);
			if (shot.camera.empty())
				continue;
			auto loaded = m_cameras.find(shot.camera);
			if (loaded == m_cameras.end())
				loaded =
				    m_cameras
				        .emplace(shot.camera, Resource::Held<Animation::Rig>{m_resources, shot.camera})
				        .first;
			if (m_resources.StatusOf(loaded->second.Handle()) == Resource::Status::Failed)
				refused = m_resources.ErrorOf(loaded->second.Handle());
			else if (m_resources.StatusOf(loaded->second.Handle()) != Resource::Status::Ready)
				waits = true;
			else
			{
				pRig = m_resources.TryGet(loaded->second.Handle());
				if (pRig->cameras.size() != 1 || pRig->clips.size() > 1)
					refused = std::format(
					    "'{}' has {} cameras and {} clips, where a shot takes one camera and at most "
					    "one clip",
					    shot.camera, pRig->cameras.size(), pRig->clips.size());
			}
		}
		if (!refused.empty())
		{
			Core::Log(
			    Core::Severity::Warning, kScene, "Sequence '{}' is not played: {}", player.file,
			    refused);
			ended.push_back(camera);
			continue;
		}
		if (waits)
			continue;

		// Where each role is this frame, after the world transforms.
		std::vector<glm::dmat4> frames;
		std::vector<entt::entity> entities;
		frames.reserve(sequence.roles.size());
		entities.reserve(sequence.roles.size());
		std::string_view unbound;
		bool absent = false;
		for (const std::string &role : sequence.roles)
		{
			// A role the game does not bind is the scene's entity of that id, if it has one.
			const auto bound = player.roles.find(role);
			entt::entity entity =
			    bound != player.roles.end() ? bound->second : FindById(registry, role);
			const auto *world =
			    registry.valid(entity) ? registry.try_get<WorldTransformComponent>(entity) : nullptr;
			if (world == nullptr)
			{
				unbound = role;
				absent = bound == player.roles.end() && entity == entt::null;
				break;
			}
			frames.push_back(world->matrix);
			entities.push_back(entity);
		}
		if (!unbound.empty())
		{
			// Before its first frame, a role bound to nothing yet is waited for.
			if (!absent && !player.started)
				continue;
			Core::Log(
			    Core::Severity::Warning, kScene, "Sequence '{}' {}: its role '{}' is {}", player.file,
			    player.started ? "stops" : "is not played", unbound,
			    absent ? "not bound" : "bound to no entity of the scene with a transform");
			ended.push_back(camera);
			continue;
		}

		const CameraSetting game = CameraOf(registry, camera);

		// Its first frame shows where it starts, set or not; its time runs from the next.
		const SequenceLoop loop = player.loop.value_or(sequence.loop);
		player.time = std::clamp(player.time, 0.0, sequence.duration);
		const double before = player.started ? player.time : player.time + kBeforeStart;
		if (player.started)
			Advance(player, sequence, loop, frameTime, camera, entities, pEvents);
		player.started = true;
		AdvanceLags(sequence, frames, deltaTime, player.lags);

		const bool ends = loop == SequenceLoop::Once && !player.backward;
		const SequencePlay play{aspect, player.entry, ends, player.lags, cameras};
		const SequenceView view =
		    SampleSequence(sequence, player.time, frames, game.pose, game.verticalFovDegrees, play);
		player.ahead.clear();
		if (!registry.view<const TerrainComponent>().empty())
			player.ahead = PlacesAhead(player, sequence, loop, frames, game, play, view.pose.position);
		player.pose = view.pose;
		player.verticalFovDegrees = view.verticalFovDegrees;
		player.fadeColor = sequence.fadeColor;
		player.fade = calmAt ? Math::Calmed(
		                           *calmAt, [&](double time)
		                           { return FadeAt(sequence, TimeAt(player, *calmAt, time)); })
		                     : view.fade;
		player.letterbox = view.letterbox;
		player.weight = view.weight;
		player.gradeLut = sequence.gradeLut;
		player.gradeStrength = sequence.gradeStrength;
		player.focus = view.focus;
		player.fNumber = view.fNumber;
		player.depthOfField = view.depthOfField;
		player.shutter = view.shutter;
		player.flares = view.flares;

		// A sequence that goes round without a blend comes back to its first shot, or its only one.
		const std::size_t shown = std::exchange(player.shot, view.shot);
		player.cut = (view.shot != shown || (player.time < before && !player.backward)) &&
		             !(sequence.shots[view.shot].blend > 0.0);
		player.cinematicHair = view.cinematicHair;
		player.exposure = view.exposure;
		player.exposureHeld = view.exposureHeld;
		player.eyeAdapts = view.eyeAdapts;
		for (const SequenceTag &tag : sequence.tags)
			if (player.time >= tag.start && player.time < tag.end)
			{
				Cues::HoldTag(registry, entities[tag.role], tag.tag);
				m_held.emplace_back(entities[tag.role], tag.tag);
			}
		for (const SequenceLight &light : sequence.lights)
			for (std::size_t index = 0; index < light.roles.size(); ++index)
			{
				const entt::entity entity = entities[light.roles[index]];
				std::optional<std::array<SequenceLightLevel, 2>> turns;
				const SequenceLightLevel level = ShownLevel(light, index, player, calmAt, turns);
				registry.emplace_or_replace<LightLevelComponent>(
				    entity, level.brightness, level.color,
				    ArcsSince(
				        light, index, before, player.time, sequence.duration,
				        loop == SequenceLoop::Round),
				    turns);
				m_lit.push_back({entity, light.hold ? std::optional{HeldLevel(light)} : std::nullopt});
			}
		if (ends && player.time >= sequence.duration)
			ended.push_back(camera);
	}
	for (const auto &[entity, tag] : held)
		Cues::ReleaseTag(registry, entity, tag);

	// What no player lights any more. One whose level has gone is another scene's or a game's by now.
	for (const Lit &light : lit)
	{
		if (std::ranges::find(m_lit, light.entity, &Lit::entity) != m_lit.end() ||
		    !registry.valid(light.entity) || !registry.all_of<LightLevelComponent>(light.entity))
			continue;
		if (light.held)
			registry.replace<LightLevelComponent>(
			    light.entity, LightLevelComponent{light.held->brightness, light.held->color, {}});
		else
			registry.remove<LightLevelComponent>(light.entity);
	}
	for (const entt::entity camera : ended)
		registry.remove<SequencePlayerComponent>(camera);
}
} // namespace Jettison::Scene
