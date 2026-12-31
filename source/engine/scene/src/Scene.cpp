#include <jettison/scene/Scene.h>

#include "FlickerFile.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <numeric>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <jettison/animation/Components.h>
#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/cues/Tags.h>
#include <jettison/geometry/Material.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/math/Vector.h>
#include <jettison/profile/FrameEvents.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/SceneSystems.h>
#include <jettison/serialise/Archive.h>
#include <jettison/vfs/FileSystem.h>


namespace Jettison::Scene
{
namespace
{
using Animation::AnimationPlayerComponent;
using Animation::RotationAnimationComponent;
using Reflect::Attribute;

constexpr Core::Category kScene{"scene"};

// The kinds of the events round a load (Profile::ScopedEvent).
constexpr std::string_view kSceneEvents{"scenes"};
constexpr std::string_view kGroupEvents{"groups"};

// What a group's files may ask of a scene, since they are a mod's to write: how many groups one is in,
// the parts one scene or one addition is given in all, the bytes of a group's file with its patches,
// and the letters of a part's whole id. Each is far past a street of rooms, and a scene at all of them
// still loads. The bytes are what so many parts take, at some 200 each for a model put in its place.
constexpr std::size_t kMaxGroupDepth = 8;
constexpr std::size_t kMaxGroupParts = 65536;
constexpr std::uintmax_t kMaxGroupBytes = 16 * 1024 * 1024;
constexpr std::size_t kMaxPartId = 256;

// A group's text from here up, some 300 parts, is read on every core where the frame waits for it; and
// the shares a thread has of it, more than one so that none waits long for the last.
constexpr std::size_t kSharedGroupBytes = 64 * 1024;
constexpr std::size_t kSharesAThread = 4;

// Where the law of what air takes from a sound still says something, and far past what anyone breathes.
constexpr float kMostCelsius = 100.0f;
constexpr float kMostKilopascals = 1000.0f;

// The game's stencil bits, five.
constexpr std::uint32_t kMostGameBits = 31;

// What the file says, field for field, where the scene's components hold it differently: a part an
// entity may not have is an optional, so the archive leaves it out when it is absent and reads it as
// present when the file names it. A component whose fields are the file's is registered as itself.

struct OrbitRecord
{
	std::string target;
	double distance{OrbitCameraComponent{}.distance};
	double yaw{OrbitCameraComponent{}.yaw};
	double pitch{OrbitCameraComponent{}.pitch};
	double minDistance{OrbitCameraComponent{}.minDistance};
};

struct CameraRecord
{
	glm::dvec3 position{CameraComponent{}.position};
	glm::vec3 rotation{CameraComponent{}.rotation};
	float fov{CameraComponent{}.verticalFovDegrees};
	float nearPlane{CameraComponent{}.nearPlane};
	bool active{CameraComponent{}.active};
	float flares{CameraComponent{}.flares};
	std::optional<OrbitRecord> orbit;
};

// Every light needs its range, since nothing past it is lit and no default would be right for both a
// cabin lamp and a floodlight; only a spot has cone angles.
struct LightRecord
{
	LightType type{LightType::Point};
	std::optional<glm::vec3> color;

	// A flame's material, whose colour the light takes in place of one of its own.
	std::string flame;
	float lumens{LightComponent{}.lumens};
	std::optional<float> range;
	std::optional<float> innerConeAngle;
	std::optional<float> outerConeAngle;
	bool active{LightComponent{}.active};
	bool castsShadows{LightComponent{}.castsShadows};
	float haze{LightComponent{}.haze};
	float size{LightComponent{}.size};
	std::optional<LightShape> shape;
	std::optional<float> length;
	std::optional<float> width;
	std::string profile;
	std::string pattern;
	std::optional<LightAnimation> animation;
	std::string sound;
};

// The game's stencil bits as a number the archive reads, rather than a byte.
struct MaskRecord
{
	bool cockpit{MaskComponent{}.cockpit};
	bool unprocessed{MaskComponent{}.unprocessed};
	std::uint32_t game{MaskComponent{}.game};
};

struct BandRecord
{
	glm::vec3 normal{SkyComponent{}.bandNormal};
	float width{SkyComponent{}.bandWidth};
	glm::vec3 color{SkyComponent{}.bandColor};
};

struct NebulaRecord
{
	glm::vec3 color{SkyComponent{}.nebulaColor};
	float scale{SkyComponent{}.nebulaScale};
};

struct SkyRecord
{
	std::uint32_t seed{SkyComponent{}.seed};
	float stars{SkyComponent{}.stars};
	float starLux{SkyComponent{}.starLux};
	BandRecord band;
	NebulaRecord nebula;
};

// A model or a shape; a shape's colour, and a ring's inner radius.
struct MeshRecord
{
	std::optional<std::string> model;
	std::optional<Shape> shape;
	std::optional<glm::vec3> color;
	std::optional<float> innerRadius;
	std::optional<std::string> material;
	std::optional<glm::vec4> emissiveScale;
	std::optional<std::string> glowsWith;
};

struct TransformAnimationRecord
{
	glm::vec3 axis{RotationAnimationComponent{}.rotationAxis};
	float speed{RotationAnimationComponent{}.rotationSpeed};
};

// No time: the player's time is the phase the clip is at, which the frame loop owns, and a file that
// names it is refused as runtime state. Written, it started a saved-and-reloaded scene out of step
// with the scene that was authored, and in a long session it wrote a phase that grew with the clock.
struct AnimationRecord
{
	std::string clip;
	float speed{AnimationPlayerComponent{}.playbackSpeed};
	bool loop{AnimationPlayerComponent{}.looping};
	bool playing{AnimationPlayerComponent{}.playing};
};

// A clip file's clip on the scene's entities, each of the clip's nodes bound to an entity by its id.
// No time, as for a rig's clip.
struct ClipNodeRecord
{
	std::string node;
	std::string entity;
};

struct ClipRecord
{
	std::string file;
	std::string name;
	std::vector<ClipNodeRecord> nodes;
	float speed{ClipPlayerComponent{}.speed};
	bool loop{ClipPlayerComponent{}.looping};
	bool playing{ClipPlayerComponent{}.playing};
};

// An emitter's fields, the frame it names by id, and not the pulses a game counts at run time.
struct ParticlesRecord
{
	float rate{ParticleEmitterComponent{}.rate};
	std::uint32_t burst{ParticleEmitterComponent{}.burst};
	std::string burstOn;
	float lifetime{ParticleEmitterComponent{}.lifetime};
	float lifetimeJitter{ParticleEmitterComponent{}.lifetimeJitter};
	float speed{ParticleEmitterComponent{}.speed};
	float speedJitter{ParticleEmitterComponent{}.speedJitter};
	float spread{ParticleEmitterComponent{}.spread};
	float radius{ParticleEmitterComponent{}.radius};
	float drag{ParticleEmitterComponent{}.drag};
	glm::vec3 pull{ParticleEmitterComponent{}.pull};
	float wind{ParticleEmitterComponent{}.wind};
	float windLean{ParticleEmitterComponent{}.windLean};
	ParticleLanding landing{ParticleEmitterComponent{}.landing};
	std::optional<std::string> leavesIn;
	ParticleLeaving leavesAt{ParticleEmitterComponent{}.leavesAt};
	glm::vec2 size{ParticleEmitterComponent{}.size};
	float stretch{ParticleEmitterComponent{}.stretch};
	glm::vec4 color{ParticleEmitterComponent{}.color};
	glm::vec4 colorEnd{ParticleEmitterComponent{}.colorEnd};
	float opacity{ParticleEmitterComponent{}.opacity};
	std::vector<ParticlePoint> overLife;
	std::optional<ParticleRibbon> ribbon;
	std::optional<ParticleDebris> debris;
	std::string material;
	glm::vec3 albedo{ParticleEmitterComponent{}.albedo};
	float soft{ParticleEmitterComponent{}.soft};
	std::uint32_t capacity{ParticleEmitterComponent{}.capacity};
	std::uint32_t seed{ParticleEmitterComponent{}.seed};
	bool active{ParticleEmitterComponent{}.active};
	bool warm{ParticleEmitterComponent{}.warm};
	std::optional<std::string> frame;
	std::optional<std::string> glowsWith;
};

// Every entity has a transform, written whether or not the file gave one.
struct EntityRecord
{
	std::string id;
	std::optional<std::string> parent;
	std::optional<Layer> layer;
	TransformComponent transform;
	std::optional<CameraRecord> camera;
	std::optional<SunComponent> sun;
	std::optional<SkyRecord> sky;
	std::optional<HazeComponent> haze;
	std::optional<FogComponent> fog;
	std::optional<ColourGradeComponent> grade;
	std::optional<ExposureComponent> exposure;
	std::optional<BodyComponent> body;
	std::optional<AtmosphereComponent> atmosphere;
	std::optional<RingsComponent> rings;
	std::optional<LightRecord> light;
	std::optional<RoomComponent> room;
	std::optional<ProbeVolumeComponent> probes;
	std::optional<DoorComponent> door;
	std::optional<DecalComponent> decal;
	std::optional<AirComponent> air;
	std::optional<std::string> soundRanks;
	std::optional<std::string> structure;
	std::optional<MeshRecord> mesh;
	std::optional<OutlineComponent> outline;
	std::optional<MaskRecord> mask;
	std::optional<ParticlesRecord> particles;
	std::optional<ForceFieldComponent> forceField;
	std::optional<TransformAnimationRecord> transformAnimation;
	std::optional<AnimationRecord> animation;
	std::optional<ClipRecord> clip;

	// The control file that chooses its model's clips by its tags (Animation::ControlFile).
	std::optional<std::string> control;

	// The group placed here, and what this placement changes in it (GroupComponent).
	std::optional<std::string> group;
	std::optional<std::vector<Serialise::YamlTree>> changes;

	// Not the file's: the placement whose group this is a part of, none for one a scene says itself,
	// and whether a game placed it.
	std::string placement;
	bool built{false};
};

struct SceneDocument
{
	std::vector<EntityRecord> entities;
};


// The reflection tables are global, and every scene shares them: registered once, by the first
// scene to read or write a file.
void RegisterTypes()
{
	static const bool registered = []
	{
		using Reflect::kFinite;
		using Reflect::kNotNegative;
		using Reflect::kPositive;
		using Reflect::kShare;
		using Reflect::Limits;
		using Reflect::RegisterEnum;
		using Reflect::RegisterType;
		constexpr Attribute kSaved = Attribute::Saved;
		constexpr Attribute kFile = Attribute::Saved | Attribute::File;
		constexpr Limits kExposureLimits{.least = kLeastExposureValue, .most = kMostExposureValue};
		constexpr Limits kInHazeLimits{.least = 0.0, .most = kMostInHaze};

		// The culling assumes a cone no wider than a hemisphere.
		constexpr Limits kConeLimits{.least = 0.0, .most = std::numbers::pi_v<float> / 2};
		RegisterEnum<Shape>("Scene.Shape")
		    .Value<Shape::Sphere>(ShapeName(Shape::Sphere))
		    .Value<Shape::Box>(ShapeName(Shape::Box))
		    .Value<Shape::IcoSphere>(ShapeName(Shape::IcoSphere))
		    .Value<Shape::CubeSphere>(ShapeName(Shape::CubeSphere))
		    .Value<Shape::Ring>(ShapeName(Shape::Ring))
		    .Value<Shape::Cylinder>(ShapeName(Shape::Cylinder));
		RegisterEnum<Layer>("Scene.Layer")
		    .Value<Layer::Environment>("environment")
		    .Value<Layer::Traffic>("traffic")
		    .Value<Layer::Effects>("effects");
		RegisterEnum<LightType>("Scene.LightType")
		    .Value<LightType::Point>("point")
		    .Value<LightType::Spot>("spot");
		RegisterEnum<LightShape>("Scene.LightShape")
		    .Value<LightShape::Ball>("ball")
		    .Value<LightShape::Tube>("tube")
		    .Value<LightShape::Panel>("panel");
		Geometry::RegisterWave();
		RegisterEnum<OutlineStyle>("Scene.OutlineStyle")
		    .Value<OutlineStyle::Selected>("selected")
		    .Value<OutlineStyle::Targeted>("targeted");
		RegisterEnum<ParticleLanding>("Scene.ParticleLanding")
		    .Value<ParticleLanding::Pass>("pass")
		    .Value<ParticleLanding::Die>("die")
		    .Value<ParticleLanding::Bounce>("bounce")
		    .Value<ParticleLanding::Slide>("slide")
		    .Value<ParticleLanding::Stick>("stick");
		RegisterEnum<ParticleLeaving>("Scene.ParticleLeaving")
		    .Value<ParticleLeaving::Landing>("landing")
		    .Value<ParticleLeaving::Death>("death");
		RegisterEnum<ForceFieldKind>("Scene.ForceFieldKind")
		    .Value<ForceFieldKind::Wind>("wind")
		    .Value<ForceFieldKind::Pull>("pull")
		    .Value<ForceFieldKind::Whirl>("whirl")
		    .Value<ForceFieldKind::Turbulence>("turbulence");
		RegisterType<TransformComponent>("Scene.Transform")
		    .Field<&TransformComponent::translation>("translation", kSaved)
		    .Field<&TransformComponent::rotation>("rotation", kSaved)
		    .Field<&TransformComponent::scale>("scale", kSaved);
		RegisterType<OrbitRecord>("Scene.Orbit")
		    .Field<&OrbitRecord::target>("target", kSaved)
		    .Field<&OrbitRecord::distance>("distance", kSaved)
		    .Field<&OrbitRecord::yaw>("yaw", kSaved)
		    .Field<&OrbitRecord::pitch>("pitch", kSaved)
		    .Field<&OrbitRecord::minDistance>("minDistance", kSaved, kPositive);
		RegisterType<CameraRecord>("Scene.Camera")
		    .Field<&CameraRecord::position>("position", kSaved)
		    .Field<&CameraRecord::rotation>("rotation", kSaved)
		    .Field<&CameraRecord::fov>(
		        "fov", kSaved,
		        Limits{.least = 0.0, .most = 180.0, .leastIsOut = true, .mostIsOut = true})
		    .Field<&CameraRecord::nearPlane>("near", kSaved, kPositive)
		    .Field<&CameraRecord::active>("active", kSaved)
		    .Field<&CameraRecord::flares>("flares", kSaved, kShare)
		    .Field<&CameraRecord::orbit>("orbit", kSaved);
		RegisterType<SunComponent>("Scene.Sun")
		    .Field<&SunComponent::color>("color", kSaved)
		    .Field<&SunComponent::lux>("lux", kSaved, kNotNegative)
		    .Field<&SunComponent::haze>("haze", kSaved, kInHazeLimits);
		RegisterType<ExposureComponent>("Scene.Exposure")
		    .Field<&ExposureComponent::value>("value", kSaved, kExposureLimits)
		    .Field<&ExposureComponent::least>("least", kSaved, kExposureLimits)
		    .Field<&ExposureComponent::most>("most", kSaved, kExposureLimits);
		RegisterType<ColourGradeComponent>("Scene.ColourGrade")
		    .Field<&ColourGradeComponent::lut>("lut", kFile)
		    .Field<&ColourGradeComponent::strength>("strength", kSaved, kShare)
		    .Field<&ColourGradeComponent::blend>("blend", kSaved, kNotNegative);
		RegisterType<BandRecord>("Scene.Band")
		    .Field<&BandRecord::normal>("normal", kSaved)
		    .Field<&BandRecord::width>("width", kSaved, kPositive)
		    .Field<&BandRecord::color>("color", kSaved, kNotNegative);
		RegisterType<NebulaRecord>("Scene.Nebula")
		    .Field<&NebulaRecord::color>("color", kSaved, kNotNegative)
		    .Field<&NebulaRecord::scale>("scale", kSaved, kPositive);
		RegisterType<SkyRecord>("Scene.Sky")
		    .Field<&SkyRecord::seed>("seed", kSaved)
		    .Field<&SkyRecord::stars>("stars", kSaved, kNotNegative)
		    .Field<&SkyRecord::starLux>("starLux", kSaved, kNotNegative)
		    .Field<&SkyRecord::band>("band", kSaved)
		    .Field<&SkyRecord::nebula>("nebula", kSaved);
		RegisterType<BodyComponent>("Scene.Body").Field<&BodyComponent::name>("body", kSaved);
		RegisterType<HazeComponent>("Scene.Haze")
		    .Field<&HazeComponent::color>("color", kSaved, kNotNegative)
		    .Field<&HazeComponent::density>("density", kSaved, kNotNegative)
		    .Field<&HazeComponent::height>("height", kSaved, kNotNegative)
		    .Field<&HazeComponent::albedo>("albedo", kSaved, kShare)
		    .Field<&HazeComponent::boxed>("boxed", kSaved);
		RegisterEnum<FogShape>("Scene.FogShape")
		    .Value<FogShape::Box>("box")
		    .Value<FogShape::Ball>("ball");
		RegisterType<FogComponent>("Scene.Fog")
		    .Field<&FogComponent::shape>("shape", kSaved)
		    .Field<&FogComponent::color>("color", kSaved, kNotNegative)
		    .Field<&FogComponent::density>("density", kSaved, kNotNegative)
		    .Field<&FogComponent::albedo>("albedo", kSaved, kShare)
		    .Field<&FogComponent::edge>("edge", kSaved, kShare)
		    .Field<&FogComponent::edgeOpposite>("edgeOpposite", kSaved, kShare)
		    .Field<&FogComponent::noise>("noise", kSaved, kShare)
		    .Field<&FogComponent::noiseSize>("noiseSize", kSaved, kPositive)
		    .Field<&FogComponent::drift>("drift", kSaved, kFinite)
		    .Field<&FogComponent::animation>("animation", kSaved);
		RegisterType<AtmosphereComponent>("Scene.Atmosphere")
		    .Field<&AtmosphereComponent::height>("height", kSaved, kPositive)
		    .Field<&AtmosphereComponent::rayleigh>("rayleigh", kSaved, kNotNegative)
		    .Field<&AtmosphereComponent::rayleighHeight>("rayleighHeight", kSaved, kPositive)
		    .Field<&AtmosphereComponent::mie>("mie", kSaved, kNotNegative)
		    .Field<&AtmosphereComponent::mieExtinction>("mieExtinction", kSaved, kNotNegative)
		    .Field<&AtmosphereComponent::mieHeight>("mieHeight", kSaved, kPositive)
		    .Field<&AtmosphereComponent::mieAnisotropy>(
		        "mieAnisotropy", kSaved,
		        Limits{.least = -1.0, .most = 1.0, .leastIsOut = true, .mostIsOut = true});
		RegisterType<RingsComponent>("Scene.Rings")
		    .Field<&RingsComponent::innerRadius>("innerRadius", kSaved, kPositive)
		    .Field<&RingsComponent::outerRadius>("outerRadius", kSaved)
		    .Field<&RingsComponent::color>("color", kSaved, kNotNegative)
		    .Field<&RingsComponent::opacity>("opacity", kSaved, kShare)
		    .Field<&RingsComponent::seed>("seed", kSaved);
		RegisterType<LightRecord>("Scene.Light")
		    .Field<&LightRecord::type>("type", kSaved)
		    .Field<&LightRecord::color>("color", kSaved)
		    .Field<&LightRecord::flame>("flame", kFile)
		    .Field<&LightRecord::lumens>("lumens", kSaved, kNotNegative)
		    .Field<&LightRecord::range>("range", kSaved, kPositive)
		    .Field<&LightRecord::innerConeAngle>("innerConeAngle", kSaved, kConeLimits)
		    .Field<&LightRecord::outerConeAngle>("outerConeAngle", kSaved, kConeLimits)
		    .Field<&LightRecord::active>("active", kSaved)
		    .Field<&LightRecord::castsShadows>("castsShadows", kSaved)
		    .Field<&LightRecord::haze>("haze", kSaved, kInHazeLimits)
		    .Field<&LightRecord::size>("size", kSaved, kNotNegative)
		    .Field<&LightRecord::shape>("shape", kSaved)
		    .Field<&LightRecord::length>("length", kSaved, kPositive)
		    .Field<&LightRecord::width>("width", kSaved, kPositive)
		    .Field<&LightRecord::profile>("profile", kFile)
		    .Field<&LightRecord::pattern>("pattern", kFile)
		    .Field<&LightRecord::animation>("animation", kSaved)
		    .Field<&LightRecord::sound>("sound", kSaved);
		RegisterType<RoomComponent>("Scene.Room")
		    .Field<&RoomComponent::sound>("sound", kSaved)
		    .Field<&RoomComponent::edge>("edge", kSaved, kNotNegative)
		    .Field<&RoomComponent::mouths>("mouths", kSaved);
		RegisterType<ProbeVolumeComponent>("Scene.ProbeVolume")
		    .Field<&ProbeVolumeComponent::spacing>("spacing", kSaved, kPositive)
		    .Field<&ProbeVolumeComponent::margin>("margin", kSaved, kNotNegative);
		RegisterType<AirComponent>("Scene.Air")
		    .Field<&AirComponent::celsius>(
		        "celsius", kSaved, Limits{.least = -kMostCelsius, .most = kMostCelsius})
		    .Field<&AirComponent::humidity>("humidity", kSaved, kShare)
		    .Field<&AirComponent::kilopascals>(
		        "kilopascals", kSaved,
		        Limits{.least = 0.0, .most = kMostKilopascals, .leastIsOut = true});
		RegisterType<DoorComponent>("Scene.Door").Field<&DoorComponent::open>("open", kSaved, kShare);
		RegisterType<DecalComponent>("Scene.Decal")
		    .Field<&DecalComponent::material>("material", kFile)
		    .Field<&DecalComponent::order>("order", kSaved)
		    .Field<&DecalComponent::repeats>("repeats", kSaved, kPositive);
		RegisterFlicker();
		RegisterType<LightAnimation>("Scene.LightAnimation")
		    .Field<&LightAnimation::wave>("wave", kSaved)
		    .Field<&LightAnimation::period>("period", kSaved, kPositive)
		    .Field<&LightAnimation::phase>("phase", kSaved, kFinite)
		    .Field<&LightAnimation::from>("from", kSaved, kNotNegative)
		    .Field<&LightAnimation::to>("to", kSaved, kNotNegative)
		    .Field<&LightAnimation::flicker>("flicker", kSaved);
		RegisterType<OutlineComponent>("Scene.Outline")
		    .Field<&OutlineComponent::style>("style", kSaved)
		    .Field<&OutlineComponent::color>("color", kSaved, kNotNegative)
		    .Field<&OutlineComponent::width>(
		        "width", kSaved, Limits{.least = 1.0, .most = kMaxOutlineWidth});
		RegisterType<MaskRecord>("Scene.Mask")
		    .Field<&MaskRecord::cockpit>("cockpit", kSaved)
		    .Field<&MaskRecord::unprocessed>("unprocessed", kSaved)
		    .Field<&MaskRecord::game>("game", kSaved, Limits{.least = 0.0, .most = kMostGameBits});
		RegisterType<MeshRecord>("Scene.Mesh")
		    .Field<&MeshRecord::model>("model", kFile)
		    .Field<&MeshRecord::shape>("shape", kSaved)
		    .Field<&MeshRecord::color>("color", kSaved)
		    .Field<&MeshRecord::innerRadius>(
		        "innerRadius", kSaved, Limits{.least = 0.0, .most = 1.0, .mostIsOut = true})
		    .Field<&MeshRecord::material>("material", kFile)
		    .Field<&MeshRecord::emissiveScale>("emissiveScale", kSaved, kNotNegative)
		    .Field<&MeshRecord::glowsWith>("glowsWith", kSaved);
		RegisterType<ParticlePoint>("Scene.ParticlePoint")
		    .Field<&ParticlePoint::at>("at", kSaved, kShare)
		    .Field<&ParticlePoint::size>("size", kSaved, kNotNegative)
		    .Field<&ParticlePoint::color>("color", kSaved, kNotNegative)
		    .Field<&ParticlePoint::opacity>("opacity", kSaved, kShare);
		RegisterType<ParticleRibbon>("Scene.ParticleRibbon")
		    .Field<&ParticleRibbon::repeat>("repeat", kSaved, kPositive);
		RegisterType<ParticleDebris>("Scene.ParticleDebris")
		    .Field<&ParticleDebris::model>("model", kFile)
		    .Field<&ParticleDebris::tumble>("tumble", kSaved, kNotNegative)
		    .Field<&ParticleDebris::sizeJitter>("sizeJitter", kSaved, kShare);
		RegisterType<ForceFieldComponent>("Scene.ForceField")
		    .Field<&ForceFieldComponent::kind>("kind", kSaved)
		    .Field<&ForceFieldComponent::reach>("reach", kSaved, kPositive)
		    .Field<&ForceFieldComponent::strength>("strength", kSaved, kFinite)
		    .Field<&ForceFieldComponent::size>("size", kSaved, kPositive)
		    .Field<&ForceFieldComponent::active>("active", kSaved);
		RegisterType<ParticlesRecord>("Scene.Particles")
		    .Field<&ParticlesRecord::rate>("rate", kSaved, kNotNegative)
		    .Field<&ParticlesRecord::burst>("burst", kSaved)
		    .Field<&ParticlesRecord::burstOn>("burstOn", kSaved)
		    .Field<&ParticlesRecord::lifetime>("lifetime", kSaved, kPositive)
		    .Field<&ParticlesRecord::lifetimeJitter>("lifetimeJitter", kSaved, kShare)
		    .Field<&ParticlesRecord::speed>("speed", kSaved, kNotNegative)
		    .Field<&ParticlesRecord::speedJitter>("speedJitter", kSaved, kShare)
		    .Field<&ParticlesRecord::spread>(
		        "spread", kSaved, Limits{.least = 0.0, .most = std::numbers::pi_v<float>})
		    .Field<&ParticlesRecord::radius>("radius", kSaved, kNotNegative)
		    .Field<&ParticlesRecord::drag>("drag", kSaved, kNotNegative)
		    .Field<&ParticlesRecord::pull>("pull", kSaved, kFinite)
		    .Field<&ParticlesRecord::wind>("wind", kSaved, kShare)
		    .Field<&ParticlesRecord::windLean>("windLean", kSaved, kNotNegative)
		    .Field<&ParticlesRecord::landing>("landing", kSaved)
		    .Field<&ParticlesRecord::leavesIn>("leavesIn", kSaved)
		    .Field<&ParticlesRecord::leavesAt>("leavesAt", kSaved)
		    .Field<&ParticlesRecord::size>("size", kSaved, kNotNegative)
		    .Field<&ParticlesRecord::stretch>("stretch", kSaved, kNotNegative)
		    .Field<&ParticlesRecord::color>("color", kSaved, kNotNegative)
		    .Field<&ParticlesRecord::colorEnd>("colorEnd", kSaved, kNotNegative)
		    .Field<&ParticlesRecord::opacity>("opacity", kSaved, kShare)
		    .Field<&ParticlesRecord::overLife>("overLife", kSaved)
		    .Field<&ParticlesRecord::ribbon>("ribbon", kSaved)
		    .Field<&ParticlesRecord::debris>("debris", kSaved)
		    .Field<&ParticlesRecord::material>("material", kFile)
		    .Field<&ParticlesRecord::albedo>("albedo", kSaved, kNotNegative)
		    .Field<&ParticlesRecord::soft>("soft", kSaved, kNotNegative)
		    .Field<&ParticlesRecord::capacity>(
		        "capacity", kSaved, Limits{.least = 1.0, .most = kMaxEmitterParticles})
		    .Field<&ParticlesRecord::seed>("seed", kSaved)
		    .Field<&ParticlesRecord::active>("active", kSaved)
		    .Field<&ParticlesRecord::warm>("warm", kSaved)
		    .Field<&ParticlesRecord::frame>("frame", kSaved)
		    .Field<&ParticlesRecord::glowsWith>("glowsWith", kSaved);
		RegisterType<TransformAnimationRecord>("Scene.TransformAnimation")
		    .Field<&TransformAnimationRecord::axis>("axis", kSaved)
		    .Field<&TransformAnimationRecord::speed>("speed", kSaved);
		RegisterType<AnimationRecord>("Scene.Animation")
		    .Field<&AnimationRecord::clip>("clip", kSaved)
		    .Field<&AnimationRecord::speed>("speed", kSaved)
		    .Field<&AnimationRecord::loop>("loop", kSaved)
		    .Field<&AnimationRecord::playing>("playing", kSaved);
		RegisterType<ClipNodeRecord>("Scene.ClipNode")
		    .Field<&ClipNodeRecord::node>("node", kSaved)
		    .Field<&ClipNodeRecord::entity>("entity", kSaved);
		RegisterType<ClipRecord>("Scene.Clip")
		    .Field<&ClipRecord::file>("file", kFile)
		    .Field<&ClipRecord::name>("name", kSaved)
		    .Field<&ClipRecord::nodes>("nodes", kSaved)
		    .Field<&ClipRecord::speed>("speed", kSaved, kFinite)
		    .Field<&ClipRecord::loop>("loop", kSaved)
		    .Field<&ClipRecord::playing>("playing", kSaved);
		RegisterType<EntityRecord>("Scene.Entity")
		    .Field<&EntityRecord::id>("id", kSaved)
		    .Field<&EntityRecord::parent>("parent", kSaved)
		    .Field<&EntityRecord::layer>("layer", kSaved)
		    .Field<&EntityRecord::transform>("transform", kSaved)
		    .Field<&EntityRecord::camera>("camera", kSaved)
		    .Field<&EntityRecord::sun>("sun", kSaved)
		    .Field<&EntityRecord::sky>("sky", kSaved)
		    .Field<&EntityRecord::haze>("haze", kSaved)
		    .Field<&EntityRecord::fog>("fog", kSaved)
		    .Field<&EntityRecord::grade>("grade", kSaved)
		    .Field<&EntityRecord::exposure>("exposure", kSaved)
		    .Field<&EntityRecord::body>("body", kSaved)
		    .Field<&EntityRecord::atmosphere>("atmosphere", kSaved)
		    .Field<&EntityRecord::rings>("rings", kSaved)
		    .Field<&EntityRecord::light>("light", kSaved)
		    .Field<&EntityRecord::room>("room", kSaved)
		    .Field<&EntityRecord::probes>("probes", kSaved)
		    .Field<&EntityRecord::door>("door", kSaved)
		    .Field<&EntityRecord::decal>("decal", kSaved)
		    .Field<&EntityRecord::air>("air", kSaved)
		    .Field<&EntityRecord::soundRanks>("soundRanks", kSaved)
		    .Field<&EntityRecord::structure>("structure", kSaved)
		    .Field<&EntityRecord::mesh>("mesh", kSaved)
		    .Field<&EntityRecord::outline>("outline", kSaved)
		    .Field<&EntityRecord::mask>("mask", kSaved)
		    .Field<&EntityRecord::particles>("particles", kSaved)
		    .Field<&EntityRecord::forceField>("forceField", kSaved)
		    .Field<&EntityRecord::transformAnimation>("transformAnimation", kSaved)
		    .Field<&EntityRecord::animation>("animation", kSaved)
		    .Field<&EntityRecord::clip>("clip", kSaved)
		    .Field<&EntityRecord::control>("control", kFile)
		    .Field<&EntityRecord::group>("group", kFile)
		    .Field<&EntityRecord::changes>("changes", kSaved);
		RegisterType<SceneDocument>("Scene").Field<&SceneDocument::entities>("entities", kSaved);
		return true;
	}();
	(void)registered;
}


[[noreturn]] void Refuse(const std::string &message)
{
	throw Serialise::FormatError{message};
}


// A check of a whole document, in place of a load (Scene::Check): where each fault is told, and the
// text it is in, for its file and its line.
struct Checking
{
	const Serialise::Check &check;
	std::span<const Serialise::YamlLayer> layers;

	// "entities[2].mesh" for a part with a field that did not read, and "entities[2]" for an entity
	// that did not at all.
	std::set<std::string> unread{};

	// The check to read the document with, which notes those; for as long as this.
	Serialise::Check Reading()
	{
		Serialise::Check reading = check;
		reading.unread = [this](std::string_view path)
		{
			// Past the document's own name, and up to the part's fields.
			const std::size_t entity = path.find('.') + 1;
			const std::size_t part = path.find('.', entity);
			const std::size_t field = part == std::string_view::npos ? part : path.find('.', part + 1);
			unread.emplace(path.substr(entity, field - entity));
		};
		return reading;
	}


	// Whether every one of an entity's parts read whole, so that a rule about them speaks of what is
	// there.
	bool Read(std::size_t entity, std::initializer_list<std::string_view> parts) const
	{
		return std::ranges::none_of(
		    parts, [&](std::string_view part)
		    { return unread.contains(std::format("entities[{}].{}", entity, part)); });
	}
};


// The line that gives an entity its id, "- id: lamp" or "{id: lamp, ...", from 1; 0 for none.
std::size_t LineOf(std::string_view text, std::string_view id)
{
	constexpr std::string_view kKey{"id:"};
	for (std::size_t at = text.find(kKey); at != std::string_view::npos; at = text.find(kKey, at + 1))
	{
		if (at > 0 && std::string_view{" \n{-,"}.find(text[at - 1]) == std::string_view::npos)
			continue;
		std::string_view rest = text.substr(at + kKey.size());
		rest = rest.substr(std::min(rest.find_first_not_of(" '\""), rest.size()));
		if (rest.starts_with(id) &&
		    (rest.size() == id.size() ||
		     std::string_view{" \r\n,}'\""}.find(rest[id.size()]) != std::string_view::npos))
			return static_cast<std::size_t>(std::ranges::count(text.substr(0, at), '\n')) + 1;
	}
	return 0;
}


// Holds a document, or its entity of that id, to one rule, and says whether it kept it. What it breaks
// is thrown, or told in a check.
template <typename Rule> bool Holds(const Checking *pChecking, std::string_view id, Rule rule)
{
	if (pChecking == nullptr)
	{
		rule();
		return true;
	}
	try
	{
		rule();
		return true;
	}
	catch (const Serialise::FormatError &fault)
	{
		// The last layer that has the entity is the one that had the last word on it.
		std::string place = std::format("{}: {}", pChecking->layers.front().name, fault.what());
		for (const Serialise::YamlLayer &layer : pChecking->layers)
			if (const std::size_t line = id.empty() ? 0 : LineOf(layer.text, id); line != 0)
				place = std::format("{}: {} (line {})", layer.name, fault.what(), line);
		pChecking->check.fault(Serialise::FormatError{place});
		return false;
	}
}


void CheckVirtualPath(const std::string &path, const char *what, const std::string &id)
{
	if (!Vfs::FileSystem::IsValidPath(path))
		Refuse(
		    std::format(
		        "Entity '{}' has {} '{}', which is not a virtual path (models/name.glb, relative and "
		        "forward-slashed)",
		        id, what, path));
}


// A light's or a fog's, by which it is named.
void CheckAnimation(
    const std::optional<LightAnimation> &animated, const std::string &what, const std::string &id)
{
	if (!animated)
		return;
	if (animated->flicker && !IsFlicker(*animated->flicker))
		Refuse(what + " '" + id + "' flickers from no time, or strikes other than 0 to 100 times");
}


// The most a spot with a pattern opens, in radians from its axis: the picture is flat across the cone,
// and one of a wider cone is stretched to nothing at its edge.
constexpr float kMostPatternAngle = 1.4f;


void CheckLightShape(const LightRecord &light, const std::string &id)
{
	const bool flat = light.shape == LightShape::Panel;
	const bool isLong = flat || light.shape == LightShape::Tube;
	if ((light.length && !isLong) || (light.width && !flat) || (flat && light.size != 0.0f))
		Refuse(
		    "Light '" + id +
		    "' has a side its shape has not: a tube has a length and a size, a panel a length and a "
		    "width, "
		    "and any other a size");
	if (isLong && light.type != LightType::Point)
		Refuse("Light '" + id + "' is a spot, which is no tube or panel");
	if (!light.profile.empty())
	{
		CheckVirtualPath(light.profile, "a light's profile", id);
		if (isLong || light.type != LightType::Point)
			Refuse(
			    "Light '" + id +
			    "' has a profile, which only a point light with no shape or a ball's has");
	}
	if (!light.pattern.empty())
	{
		CheckVirtualPath(light.pattern, "a light's pattern", id);
		if (light.type != LightType::Spot)
			Refuse("Light '" + id + "' has a pattern, which only a spot throws");
		if (light.outerConeAngle.value_or(LightComponent{}.outerConeAngle) > kMostPatternAngle)
			Refuse(
			    std::format(
			        "Spot '{}' throws a pattern, so its outerConeAngle is {} at most", id,
			        kMostPatternAngle));
	}
}


void CheckLight(const LightRecord &light, const std::string &id)
{
	if (!light.range)
		Refuse("Light '" + id + "' needs a range: a local light lights nothing past it");
	if (!light.sound.empty() && !Cues::IsName(light.sound))
		Refuse("Light '" + id + "' has a sound that is no name (light.tube): '" + light.sound + "'");
	if (!light.flame.empty())
	{
		CheckVirtualPath(light.flame, "a flame", id);
		if (light.color)
			Refuse("Light '" + id + "' has a color and a flame, whose color it takes");
	}
	const bool hasCone = light.innerConeAngle || light.outerConeAngle;
	CheckAnimation(light.animation, "Light", id);
	CheckLightShape(light, id);
	if (light.type != LightType::Spot)
	{
		if (hasCone)
			Refuse("Light '" + id + "' has cone angles, which only a spot has");
		return;
	}
	const float inner = light.innerConeAngle.value_or(LightComponent{}.innerConeAngle);
	const float outer = light.outerConeAngle.value_or(LightComponent{}.outerConeAngle);

	// KHR_lights_punctual's rule, and the cone test's.
	if (!(inner < outer))
		Refuse("Spot '" + id + "' needs innerConeAngle < outerConeAngle, in radians from its axis");
}


bool HasSize(const glm::vec3 &scale)
{
	return Math::IsFinite(scale) && !glm::any(glm::lessThanEqual(scale, glm::vec3{0.0f}));
}


void CheckRoom(const RoomComponent &room, const glm::vec3 &scale, const std::string &id)
{
	if (!Cues::IsName(room.sound))
		Refuse("Room '" + id + "' names no sound (hangar): '" + room.sound + "'");
	if (!HasSize(scale))
		Refuse("Room '" + id + "' has no size: its box is its transform's scale, each side above 0");
	for (const std::string &mouth : room.mouths)
		if (mouth.size() != 2 || (mouth[0] != '+' && mouth[0] != '-') || mouth[1] < 'x' ||
		    mouth[1] > 'z')
			Refuse(
			    "Room '" + id + "' has a mouth that is no side of its box (+x, -x to -z): '" + mouth +
			    "'");
}


void CheckProbes(const glm::vec3 &scale, const std::string &id)
{
	if (!HasSize(scale))
		Refuse(
		    "Probes '" + id +
		    "' have no size: their box is their transform's scale, each side above 0");
}


void CheckDecal(const DecalComponent &decal, const glm::vec3 &scale, const std::string &id)
{
	CheckVirtualPath(decal.material, "a decal's material", id);
	if (!HasSize(scale))
		Refuse("Decal '" + id + "' has no size: its box is its transform's scale, each side above 0");
}


void CheckDoor(const glm::vec3 &scale, const std::string &id)
{
	if (!HasSize(scale))
		Refuse("Door '" + id + "' has no size: its box is its transform's scale, each side above 0");
}


void CheckExposure(const ExposureComponent &exposure, const std::string &id)
{
	if (exposure.least > exposure.most)
		Refuse("An exposure adapts from a least value to a most: " + id);
	if (exposure.least < exposure.most &&
	    (exposure.value < exposure.least || exposure.value > exposure.most))
		Refuse("An exposure that adapts starts between its least value and its most: " + id);
}


void CheckSky(const SkyRecord &sky, const std::string &id)
{
	if (glm::length(sky.band.normal) == 0.0f)
		Refuse("Sky band normal cannot be zero: " + id);
}


void CheckFog(const FogComponent &fog, const glm::vec3 &scale, const std::string &id)
{
	if (fog.shape == FogShape::Ball && (fog.edge || fog.edgeOpposite))
		Refuse("A ball of fog has no edge to give, for it thins all the way out: " + id);
	if (!HasSize(scale))
		Refuse("Fog '" + id + "' has no size: it is as large as its transform's scale, each above 0");
	CheckAnimation(fog.animation, "Fog", id);
}


void CheckAtmosphere(const AtmosphereComponent &atmosphere, const std::string &id)
{
	if (!(atmosphere.mieExtinction >= atmosphere.mie))
		Refuse("Atmosphere mieExtinction cannot be less than its mie: " + id);
}


void CheckRings(const RingsComponent &rings, const std::string &id)
{
	if (!(rings.outerRadius > rings.innerRadius))
		Refuse("Rings innerRadius must be less than outerRadius: " + id);
}


void CheckMesh(const MeshRecord &mesh, const std::string &id)
{
	if (mesh.model.has_value() == mesh.shape.has_value())
		Refuse("Entity mesh needs a model or a shape, not both: " + id);
	if (mesh.model)
	{
		CheckVirtualPath(*mesh.model, "a model", id);
		if (mesh.color)
			Refuse("Entity mesh color is for a shape; a model draws its own: " + id);
	}
	if (mesh.innerRadius && mesh.shape != Shape::Ring)
		Refuse("Entity mesh innerRadius is for a ring: " + id);
	if (mesh.material)
		CheckVirtualPath(*mesh.material, "a material", id);
}


void CheckParticles(const ParticlesRecord &particles, const std::string &id)
{
	if (!particles.burstOn.empty() && !Cues::IsName(particles.burstOn))
		Refuse("Particles burst on what is no cue's name: " + id);
	if (!particles.material.empty())
		CheckVirtualPath(particles.material, "particles' material", id);
	if (particles.overLife.size() == 1 || particles.overLife.size() > kMostParticlePoints)
		Refuse(
		    std::format(
		        "Particles go through 2 to {} points over their life: {}", kMostParticlePoints, id));
	if (std::ranges::adjacent_find(
	        particles.overLife, std::ranges::greater_equal{}, &ParticlePoint::at) !=
	    particles.overLife.end())
		Refuse("Particles' points over their life are each after the last: " + id);
	if (particles.debris)
	{
		CheckVirtualPath(particles.debris->model, "debris's model", id);
		if (particles.ribbon || !particles.material.empty() || particles.stretch != 0.0f ||
		    particles.soft != 0.0f || particles.albedo != glm::vec3{0.0f})
			Refuse(
			    "Debris is drawn as its model is, so it has no ribbon, material, stretch, soft or "
			    "albedo: " +
			    id);
	}
	if (particles.ribbon)
	{
		if (particles.rate <= 0.0f || particles.burst != 0 || !particles.burstOn.empty())
			Refuse(
			    "A ribbon is sent at a rate and has no burst, whose particles are in one place: " + id);
		if (particles.lifetimeJitter != 0.0f || particles.stretch != 0.0f)
			Refuse(
			    "A ribbon has neither a lifetimeJitter, which would leave holes in it, nor a "
			    "stretch: " +
			    id);
		if (static_cast<double>(particles.capacity) <
		    std::ceil(double{particles.rate} * double{particles.lifetime}))
			Refuse(
			    "A ribbon's capacity does not hold a lifetime at its rate, so its end would be cut "
			    "off: " +
			    id);
	}
}


// That what each emitter leaves particles in is an emitter, one that sends none itself, leaves none and
// is left into by no other: each of its slots is one of the leaver's.
void CheckLeaving(
    const SceneDocument &document, const std::unordered_map<std::string, std::size_t> &ids)
{
	std::unordered_set<std::string_view> left;
	for (const EntityRecord &entity : document.entities)
	{
		if (!entity.particles || !entity.particles->leavesIn)
			continue;
		const std::string &name = *entity.particles->leavesIn;
		const auto found = ids.find(name);
		if (found == ids.end() || !document.entities[found->second].particles)
			Refuse("'" + entity.id + "' leaves particles in '" + name + "', which is no emitter");
		const ParticlesRecord &into = *document.entities[found->second].particles;
		if (into.leavesIn || into.rate != 0.0f || into.burst != 0)
			Refuse(
			    "'" + entity.id + "' leaves particles in '" + name +
			    "', which must have a rate of 0, no burst and nothing it leaves them in itself");
		if (!left.insert(name).second)
			Refuse("Only one emitter can leave particles in '" + name + "'");
	}
}


// Each entity's parents followed up to a root, so a hierarchy closed into a loop (by a patch, or a
// game's parent set at run time) is refused before it replaces a scene, naming the entities in it.
// A parent that names no entity is refused before this.
void CheckHierarchy(
    const SceneDocument &document, const std::unordered_map<std::string, std::size_t> &ids)
{
	enum class Visit : std::uint8_t
	{
		NotSeen,
		OnChain,
		Rooted,
	};
	std::vector<Visit> visits(document.entities.size(), Visit::NotSeen);
	std::vector<std::size_t> chain;
	for (std::size_t start = 0; start < document.entities.size(); ++start)
	{
		chain.clear();
		std::optional<std::size_t> at = start;
		while (at && visits[*at] == Visit::NotSeen)
		{
			visits[*at] = Visit::OnChain;
			chain.push_back(*at);
			const std::optional<std::string> &parent = document.entities[*at].parent;
			at = parent ? std::optional{ids.at(*parent)} : std::nullopt;
		}
		if (at && visits[*at] == Visit::OnChain)
		{
			std::string loop;
			for (auto link = std::ranges::find(chain, *at); link != chain.end(); ++link)
				loop += document.entities[*link].id + " -> ";
			Refuse("Scene hierarchy has a parent cycle: " + loop + document.entities[*at].id);
		}
		for (const std::size_t index : chain)
			visits[index] = Visit::Rooted;
	}
}


// Every rule a scene file is held to that its types do not already say, in one place: the loader
// runs it on what it read and the writer on what it is about to write, so neither accepts what the
// other refuses.
//
// In a check, each fault is told and the rest looked at: a group's parts by the group, not here again.
void Validate(const SceneDocument &document, const Checking *pChecking = nullptr)
{
	// One that did not read is not in the document, so the rest are not where their faults say.
	if (pChecking != nullptr && std::ranges::any_of(
	                                pChecking->unread, [](const std::string &part)
	                                { return part.find('.') == std::string::npos; }))
		return;
	bool whole = true;
	std::unordered_map<std::string, std::size_t> ids;
	for (std::size_t index = 0; index < document.entities.size(); ++index)
	{
		const std::string &id = document.entities[index].id;
		whole &= Holds(
		    pChecking, id,
		    [&]
		    {
			    if (id.empty() || !ids.emplace(id, index).second)
				    Refuse("Scene entity ids must be non-empty and unique: " + id);
		    });
	}
	const auto exists = [&ids](const std::string &other, const std::string &self)
	{ return other != self && ids.contains(other); };

	std::size_t activeCameras = 0;
	std::size_t suns = 0;
	std::size_t airs = 0;
	std::size_t soundRanks = 0;
	std::size_t skies = 0;
	std::size_t hazes = 0;
	std::size_t grades = 0;
	std::size_t exposures = 0;
	for (std::size_t index = 0; index < document.entities.size(); ++index)
	{
		const EntityRecord &entity = document.entities[index];
		if (pChecking != nullptr && !entity.placement.empty())
			continue;
		const std::string &id = entity.id;
		const auto hold = [&](std::initializer_list<std::string_view> parts, const auto &rule)
		{
			whole &=
			    (pChecking == nullptr || pChecking->Read(index, parts)) && Holds(pChecking, id, rule);
		};
		hold(
		    {"parent"},
		    [&]
		    {
			    if (entity.parent && !exists(*entity.parent, id))
				    Refuse("Invalid parent '" + *entity.parent + "' in scene");
		    });
		hold(
		    {"camera"},
		    [&]
		    {
			    if (const auto &camera = entity.camera)
			    {
				    if (camera->active && ++activeCameras > 1)
					    Refuse("A scene can have only one active camera");
				    if (const auto &orbit = camera->orbit)
				    {
					    if (!exists(orbit->target, id))
						    Refuse("Invalid camera orbit target '" + orbit->target + "' in scene");
					    if (!(orbit->distance >= orbit->minDistance))
						    Refuse("A camera's orbit distance is at least its minDistance: " + id);
				    }
			    }
		    });
		hold(
		    {"light"},
		    [&]
		    {
			    if (entity.light)
				    CheckLight(*entity.light, id);
		    });
		hold(
		    {"room", "transform"},
		    [&]
		    {
			    if (entity.room)
				    CheckRoom(*entity.room, entity.transform.scale, id);
		    });
		hold(
		    {"probes", "transform"},
		    [&]
		    {
			    if (entity.probes)
				    CheckProbes(entity.transform.scale, id);
		    });
		hold(
		    {"air"},
		    [&]
		    {
			    if (entity.air && ++airs > 1)
				    Refuse("A scene can have only one air");
		    });
		hold(
		    {"soundRanks"},
		    [&]
		    {
			    if (entity.soundRanks)
			    {
				    if (!Cues::IsName(*entity.soundRanks))
					    Refuse(
					        "'" + id + "' names no set of sound ranks: '" + *entity.soundRanks + "'");
				    if (++soundRanks > 1)
					    Refuse("A scene can name only one set of sound ranks");
			    }
		    });
		hold(
		    {"structure"},
		    [&]
		    {
			    if (entity.structure && !Cues::IsName(*entity.structure))
				    Refuse("'" + id + "' is a structure of no sound: '" + *entity.structure + "'");
		    });
		hold(
		    {"door", "transform"},
		    [&]
		    {
			    if (entity.door)
				    CheckDoor(entity.transform.scale, id);
		    });
		hold(
		    {"decal", "transform"},
		    [&]
		    {
			    if (entity.decal)
				    CheckDecal(*entity.decal, entity.transform.scale, id);
		    });
		hold(
		    {"sun"},
		    [&]
		    {
			    if (entity.sun && ++suns > 1)
				    Refuse("A scene can have only one sun");
		    });
		hold(
		    {"sky"},
		    [&]
		    {
			    if (entity.sky)
			    {
				    CheckSky(*entity.sky, id);
				    if (++skies > 1)
					    Refuse("A scene can have only one sky");
			    }
		    });
		hold(
		    {"haze"},
		    [&]
		    {
			    if (entity.haze && ++hazes > 1)
				    Refuse("A scene can have only one haze");
		    });
		hold(
		    {"fog", "transform"},
		    [&]
		    {
			    if (entity.fog)
				    CheckFog(*entity.fog, entity.transform.scale, id);
		    });
		hold(
		    {"exposure"},
		    [&]
		    {
			    if (entity.exposure)
			    {
				    CheckExposure(*entity.exposure, id);
				    if (++exposures > 1)
					    Refuse("A scene can have only one exposure");
			    }
		    });
		hold(
		    {"grade"},
		    [&]
		    {
			    if (entity.grade)
			    {
				    if (entity.grade->lut.empty())
					    Refuse("A colour grade names its table: " + id);
				    if (++grades > 1)
					    Refuse("A scene can have only one colour grade");
			    }
		    });
		hold(
		    {"atmosphere", "mesh"},
		    [&]
		    {
			    if (entity.atmosphere)
			    {
				    CheckAtmosphere(*entity.atmosphere, id);
				    if (!entity.mesh || !entity.mesh->shape)
					    Refuse(
					        "An atmosphere is over a shape's surface, and needs a mesh of one: " + id);
			    }
		    });
		hold(
		    {"rings", "mesh"},
		    [&]
		    {
			    if (entity.rings)
			    {
				    CheckRings(*entity.rings, id);
				    if (!entity.mesh || !entity.mesh->shape)
					    Refuse("Rings are about a shape's centre, and need a mesh of one: " + id);
			    }
		    });
		hold(
		    {"body"},
		    [&]
		    {
			    if (entity.body)
			    {
				    if (entity.body->name.empty())
					    Refuse("Entity body needs a name: " + id);
			    }
		    });
		hold(
		    {"mesh"},
		    [&]
		    {
			    if (entity.mesh)
			    {
				    CheckMesh(*entity.mesh, id);
				    if (entity.mesh->glowsWith && !ids.contains(*entity.mesh->glowsWith))
					    Refuse(
					        "Entity '" + id + "' glows with '" + *entity.mesh->glowsWith +
					        "', which is not an entity of the scene");
			    }
		    });
		hold(
		    {"particles"},
		    [&]
		    {
			    if (const auto &particles = entity.particles)
			    {
				    CheckParticles(*particles, id);
				    if (particles->frame && !exists(*particles->frame, id))
					    Refuse("Invalid particles frame '" + *particles->frame + "' in scene");
				    if (particles->glowsWith && !ids.contains(*particles->glowsWith))
					    Refuse(
					        "Entity '" + id + "' glows with '" + *particles->glowsWith +
					        "', which is not an entity of the scene");
			    }
		    });

		// A mesh is not part of what a rotation animation runs on: the update system walks the
		// transform, so an entity with nothing to draw can still spin. The clip player is the one
		// that needs a model, for a rig to sample.
		hold(
		    {"transformAnimation"},
		    [&]
		    {
			    if (entity.transformAnimation && glm::length(entity.transformAnimation->axis) == 0.0f)
				    Refuse("Animation rotation axis cannot be zero: " + id);
		    });
		hold(
		    {"animation", "mesh"},
		    [&]
		    {
			    if (entity.animation)
			    {
				    if (!entity.mesh || !entity.mesh->model)
					    Refuse("Entity animation needs a model to play its clip on: " + id);
				    if (entity.animation->clip.empty())
					    Refuse("Animation clip name cannot be empty: " + id);
			    }
		    });
		hold(
		    {"control", "mesh"},
		    [&]
		    {
			    if (entity.control)
			    {
				    CheckVirtualPath(*entity.control, "a control file", id);
				    if (!entity.mesh || !entity.mesh->model)
					    Refuse("Entity control needs a model to play its clips on: " + id);
			    }
		    });
		hold(
		    {"clip"},
		    [&]
		    {
			    if (const auto &clip = entity.clip)
			    {
				    CheckVirtualPath(clip->file, "a clip file", id);
				    if (clip->name.empty())
					    Refuse("Entity '" + id + "' plays a clip of no name");

				    // A node bound to the player's own entity is a rig of one.
				    for (const ClipNodeRecord &node : clip->nodes)
					    if (node.node.empty() || !ids.contains(node.entity))
						    Refuse(
						        std::format(
						            "Entity '{}' binds clip node '{}' to '{}', which is not an entity "
						            "of the "
						            "scene",
						            id, node.node, node.entity));
			    }
		    });
	}

	// Between entities, which a document at fault may not have.
	if (!whole)
		return;
	Holds(pChecking, {}, [&] { CheckLeaving(document, ids); });
	Holds(pChecking, {}, [&] { CheckHierarchy(document, ids); });
}


// The colour a lamp takes from the flame's material it names, the mounts' patches and all.
glm::vec3 FlameColorOf(const Vfs::FileSystem &mounts, const std::string &path)
{
	const std::optional<Vfs::PatchedFile> found = mounts.ReadPatched(path);
	if (!found)
		throw std::runtime_error(std::format("Flame '{}' is in no mount", path));
	Geometry::RegisterMaterialTypes();
	return Geometry::FlameColor(
	    Serialise::YamlArchive::ReadLayered<Geometry::MaterialDefinition>(
	        Serialise::LayersOf(*found), Serialise::FormatVersion{Geometry::kMaterialFormatVersion}),
	    path);
}


LightComponent ToComponent(const LightRecord &record)
{
	LightComponent light;
	light.type = record.type;
	light.color = record.color.value_or(light.color);
	light.flame = record.flame;
	light.lumens = record.lumens;
	light.range = *record.range;
	light.innerConeAngle = record.innerConeAngle.value_or(light.innerConeAngle);
	light.outerConeAngle = record.outerConeAngle.value_or(light.outerConeAngle);
	light.active = record.active;
	light.castsShadows = record.castsShadows;
	light.haze = record.haze;
	light.size = record.size;
	light.shape = record.shape;
	if (light.size == 0.0f && light.shape == LightShape::Tube)
		light.size = kTubeSize;
	if (light.size == 0.0f && light.shape == LightShape::Ball)
		light.size = kBallSize;
	light.length = record.length.value_or(light.length);
	light.width = record.width.value_or(light.width);
	light.profile = record.profile;
	light.pattern = record.pattern;
	light.animation = record.animation;
	light.sound = record.sound;
	return light;
}


LightRecord ToRecord(const LightComponent &light)
{
	LightRecord record;
	record.type = light.type;
	if (light.flame.empty())
		record.color = light.color;
	record.flame = light.flame;
	record.lumens = light.lumens;
	record.range = light.range;
	if (light.type == LightType::Spot)
	{
		record.innerConeAngle = light.innerConeAngle;
		record.outerConeAngle = light.outerConeAngle;
	}
	record.active = light.active;
	record.castsShadows = light.castsShadows;
	record.haze = light.haze;
	record.size = light.size;
	record.shape = light.shape;
	if (light.shape == LightShape::Tube || light.shape == LightShape::Panel)
		record.length = light.length;
	if (light.shape == LightShape::Panel)
		record.width = light.width;
	record.profile = light.profile;
	record.pattern = light.pattern;
	record.animation = light.animation;
	record.sound = light.sound;
	return record;
}


SkyComponent ToComponent(const SkyRecord &record)
{
	return {record.seed,       record.stars,      record.starLux,      record.band.normal,
	        record.band.width, record.band.color, record.nebula.color, record.nebula.scale};
}


SkyRecord ToRecord(const SkyComponent &sky)
{
	return {
	    sky.seed,
	    sky.stars,
	    sky.starLux,
	    {sky.bandNormal, sky.bandWidth, sky.bandColor},
	    {sky.nebulaColor, sky.nebulaScale}};
}


MeshComponent ToComponent(const MeshRecord &record)
{
	MeshComponent mesh;
	mesh.model = record.model.value_or("");
	mesh.shape = record.shape;
	mesh.color = record.color.value_or(mesh.color);
	mesh.innerRadius = record.innerRadius.value_or(mesh.innerRadius);
	mesh.material = record.material.value_or("");
	mesh.emissiveScale = record.emissiveScale.value_or(mesh.emissiveScale);
	return mesh;
}


MeshRecord ToRecord(const MeshComponent &mesh)
{
	MeshRecord record;
	if (mesh.shape)
	{
		record.shape = mesh.shape;
		record.color = mesh.color;
		if (*mesh.shape == Shape::Ring)
			record.innerRadius = mesh.innerRadius;
	}
	else
		record.model = mesh.model;
	if (!mesh.material.empty())
		record.material = mesh.material;
	if (mesh.emissiveScale != MeshComponent{}.emissiveScale)
		record.emissiveScale = mesh.emissiveScale;
	return record;
}


ParticleEmitterComponent ToComponent(const ParticlesRecord &record)
{
	ParticleEmitterComponent emitter;
	emitter.rate = record.rate;
	emitter.burst = record.burst;
	emitter.burstOn = record.burstOn;
	emitter.lifetime = record.lifetime;
	emitter.lifetimeJitter = record.lifetimeJitter;
	emitter.speed = record.speed;
	emitter.speedJitter = record.speedJitter;
	emitter.spread = record.spread;
	emitter.radius = record.radius;
	emitter.drag = record.drag;
	emitter.pull = record.pull;
	emitter.wind = record.wind;
	emitter.windLean = record.windLean;
	emitter.landing = record.landing;
	emitter.leavesInId = record.leavesIn.value_or("");
	emitter.leavesAt = record.leavesAt;
	emitter.size = record.size;
	emitter.stretch = record.stretch;
	emitter.color = record.color;
	emitter.colorEnd = record.colorEnd;
	emitter.opacity = record.opacity;
	emitter.overLife = record.overLife;
	emitter.ribbon = record.ribbon;
	emitter.debris = record.debris;
	emitter.material = record.material;
	emitter.albedo = record.albedo;
	emitter.soft = record.soft;
	emitter.capacity = record.capacity;
	emitter.seed = record.seed;
	emitter.active = record.active;
	emitter.warm = record.warm;
	emitter.frameId = record.frame.value_or("");
	emitter.glowsWithId = record.glowsWith.value_or("");
	return emitter;
}


ParticlesRecord ToRecord(const ParticleEmitterComponent &emitter)
{
	ParticlesRecord record;
	record.rate = emitter.rate;
	record.burst = emitter.burst;
	record.burstOn = emitter.burstOn;
	record.lifetime = emitter.lifetime;
	record.lifetimeJitter = emitter.lifetimeJitter;
	record.speed = emitter.speed;
	record.speedJitter = emitter.speedJitter;
	record.spread = emitter.spread;
	record.radius = emitter.radius;
	record.drag = emitter.drag;
	record.pull = emitter.pull;
	record.wind = emitter.wind;
	record.windLean = emitter.windLean;
	record.landing = emitter.landing;
	if (!emitter.leavesInId.empty())
		record.leavesIn = emitter.leavesInId;
	record.leavesAt = emitter.leavesAt;
	record.size = emitter.size;
	record.stretch = emitter.stretch;
	record.color = emitter.color;
	record.colorEnd = emitter.colorEnd;
	record.opacity = emitter.opacity;
	record.overLife = emitter.overLife;
	record.ribbon = emitter.ribbon;
	record.debris = emitter.debris;
	record.material = emitter.material;
	record.albedo = emitter.albedo;
	record.soft = emitter.soft;
	record.capacity = emitter.capacity;
	record.seed = emitter.seed;
	record.active = emitter.active;
	record.warm = emitter.warm;
	if (!emitter.frameId.empty())
		record.frame = emitter.frameId;
	if (!emitter.glowsWithId.empty())
		record.glowsWith = emitter.glowsWithId;
	return record;
}


// A group's file and its patches as they were last read, none for a file only looked for, and what they
// were in each mount when last looked at. The bytes are shared with the reader's groups.
struct GroupFile
{
	std::vector<std::optional<Vfs::FileInfo>> stamps;
	std::shared_ptr<const Vfs::PatchedFile> file;
};
using GroupFiles = std::map<std::string, GroupFile, std::less<>>;


std::vector<std::optional<Vfs::FileInfo>> StampsOf(
    const Vfs::FileSystem &mounts, const std::string &path)
{
	std::vector<std::optional<Vfs::FileInfo>> stamps;
	for (const std::string &each : {path, Vfs::FileSystem::PatchPath(path)})
		for (std::size_t mount = 0; mount < mounts.Mounts().size(); ++mount)
		{
			// One that cannot be looked up counts as none, and the read says why.
			try
			{
				stamps.push_back(mounts.FindInMount(mount, each));
			}
			catch (const std::runtime_error &)
			{
				stamps.emplace_back();
			}
		}
	return stamps;
}


// The separator is a placement's, so that no authored id is ever a part's.
void CheckOwnIds(std::span<const EntityRecord> entities)
{
	for (const EntityRecord &entity : entities)
		if (entity.placement.empty() && entity.id.find(kGroupSeparator) != std::string::npos)
			Refuse(
			    std::format(
			        "'{}' has a '{}' in its id, which only a group's part has: a placement changes its "
			        "parts by its 'changes'",
			        entity.id, kGroupSeparator));
}


// What a scene has one of, which a group placed twice would bring twice.
void CheckHasNoneOfTheScenes(const EntityRecord &entity)
{
	const char *what = entity.sun                               ? "a sun"
	                   : entity.sky                             ? "a sky"
	                   : entity.haze                            ? "a haze"
	                   : entity.grade                           ? "a colour grade"
	                   : entity.exposure                        ? "an exposure"
	                   : entity.air                             ? "the air"
	                   : entity.soundRanks                      ? "the sound ranks"
	                   : entity.camera && entity.camera->active ? "the active camera"
	                                                            : nullptr;
	if (what != nullptr)
		Refuse(std::format("'{}' has {}, which is the scene's and never a group's", entity.id, what));
}


[[noreturn]] void RefuseDepth()
{
	Refuse(std::format("groups are in groups more than {} deep", kMaxGroupDepth));
}


// Visits every id a record names but its own and its parent's.
template <typename Record, typename Visit> void ForEachNamed(Record &record, Visit visit)
{
	if (record.camera && record.camera->orbit)
		visit(record.camera->orbit->target);
	if (record.particles && record.particles->frame)
		visit(*record.particles->frame);
	if (record.particles && record.particles->glowsWith)
		visit(*record.particles->glowsWith);
	if (record.particles && record.particles->leavesIn)
		visit(*record.particles->leavesIn);
	if (record.mesh && record.mesh->glowsWith)
		visit(*record.mesh->glowsWith);
	if (record.clip)
		for (auto &node : record.clip->nodes)
			visit(node.entity);
}


// A part of a group as the placement's: its id and every id it names under the placement's, and the
// group's root under the placement.
void PutUnder(EntityRecord &part, const EntityRecord &placement)
{
	const auto rename = [&](std::string &id)
	{ id = std::format("{}{}{}", placement.id, kGroupSeparator, id); };
	rename(part.id);
	if (part.id.size() > kMaxPartId)
		Refuse(
		    std::format(
		        "a part's id is over {} letters: {}...", kMaxPartId,
		        std::string_view{part.id}.substr(0, kMaxPartId)));
	if (std::ranges::count(part.id, kGroupSeparator) > static_cast<std::ptrdiff_t>(kMaxGroupDepth))
		RefuseDepth();
	if (part.parent)
		rename(*part.parent);
	else
		part.parent = placement.id;
	ForEachNamed(part, rename);
	part.placement = placement.id;
	part.built = placement.built;
}


// Cuts a group's text into documents of so many bytes or a little more, each with the version and some
// of the entities, in order; or into none, where it is not laid out as a list of entities at the end of
// it. Where an entity begins is told by its line alone: in YAML nothing within one is indented as
// little as it. What that does not hold for, or an alias of another share's anchor, is refused by the
// reader.
std::vector<std::string> SharesOf(std::string_view text, std::size_t bytes)
{
	constexpr std::string_view kList{"\nentities:\n"};
	constexpr std::string_view kItem{"- "};
	const std::size_t list = text.find(kList);
	if (list == std::string_view::npos || text.find("\n---") != std::string_view::npos ||
	    text.find("\n...") != std::string_view::npos)
		return {};
	const std::string_view head = text.substr(0, list + kList.size());
	std::string_view rest = text.substr(head.size());
	const std::size_t indent = rest.find_first_not_of(' ');
	if (indent == std::string_view::npos || !rest.substr(indent).starts_with(kItem))
		return {};
	const std::string begins = std::format("\n{:{}}{}", "", indent, kItem);
	std::vector<std::string> shares;
	while (!rest.empty())
	{
		const std::size_t next = rest.find(begins, std::min(bytes, rest.size()));
		const std::size_t end = next == std::string_view::npos ? rest.size() : next + 1;
		shares.push_back(std::format("{}{}", head, rest.substr(0, end)));
		rest.remove_prefix(end);
	}
	return shares;
}


// A group's document, on every core for a large one of one layer.
SceneDocument ReadGroupDocument(
    std::span<const Serialise::YamlLayer> layers, bool shared, const Serialise::Check *pCheck)
{
	const auto read = [pCheck](std::span<const Serialise::YamlLayer> given)
	{
		return Serialise::YamlArchive::ReadLayered<SceneDocument>(
		    given, Serialise::FormatVersion{Scene::kFormatVersion}, pCheck);
	};
	if (!shared || layers.size() != 1 || layers.front().text.size() < kSharedGroupBytes)
		return read(layers);
	Jobs::WorkerPool workers;
	const std::vector<std::string> shares = SharesOf(
	    layers.front().text, layers.front().text.size() / ((workers.Threads() + 1) * kSharesAThread));
	if (shares.empty())
		return read(layers);
	std::vector<SceneDocument> parts;
	try
	{
		parts = workers.ComputeInOrder(
		    shares.size(), 1,
		    [&](std::size_t share)
		    {
			    const Serialise::YamlLayer layer{layers.front().name, shares[share]};
			    return read({&layer, 1});
		    });
	}
	catch (const std::runtime_error &)
	{
		// Read whole, which names the line of what is wrong, or finds that nothing is.
		return read(layers);
	}
	SceneDocument document;
	document.entities.reserve(
	    std::accumulate(
	        parts.begin(), parts.end(), std::size_t{0},
	        [](std::size_t sum, const SceneDocument &part) { return sum + part.entities.size(); }));
	for (SceneDocument &part : parts)
		std::ranges::move(part.entities, std::back_inserter(document.entities));
	return document;
}


// Gives the placements of one scene, or one addition, their parts, reading each group's file once: from
// files where it was read before, or else from the mounts.
class GroupPlacer
{
  public:
	// Shared, a large file is read on every core, for a caller the frame waits for. Given a check, what
	// is wrong with a group is told to it.
	GroupPlacer(
	    const Vfs::FileSystem *pMounts, GroupFiles &files, bool shared = true,
	    const Serialise::Check *pCheck = nullptr)
	    : m_pMounts{pMounts}, m_files{files}, m_shared{shared}, m_pCheck{pCheck}
	{
	}


	// Puts each placement's parts after the entities given, which are those of the document checked.
	void Place(std::vector<EntityRecord> &entities, const Checking *pChecking = nullptr)
	{
		std::size_t nested = 0;
		std::size_t &made = m_open.empty() ? m_made : nested;
		const std::size_t own = entities.size();
		for (std::size_t index = 0; index < own; ++index)
		{
			if (!entities[index].group && !entities[index].changes)
				continue;

			// A copy, as the parts put after it move it.
			const EntityRecord placement = entities[index];
			Holds(
			    pChecking, placement.id,
			    [&]
			    {
				    if (!placement.group)
					    Refuse("Entity '" + placement.id + "' has changes and no group to change");
				    std::vector<EntityRecord> parts = PartsOf(placement);
				    made += parts.size();
				    if (made > kMaxGroupParts)
					    Refuse(
					        std::format("the groups placed have more than {} parts", kMaxGroupParts));
				    for (EntityRecord &part : parts)
				    {
					    PutUnder(part, placement);
					    entities.push_back(std::move(part));
				    }
			    });
		}
	}

  private:
	const Vfs::PatchedFile &FileOf(const std::string &path)
	{
		if (const auto known = m_files.find(path); known != m_files.end() && known->second.file)
			return *known->second.file;

		// Before it is among the files looked at again, as a path no file could have is refused here.
		std::vector<std::optional<Vfs::FileInfo>> stamps = StampsOf(*m_pMounts, path);
		GroupFile &file = m_files[path];
		file.stamps = std::move(stamps);
		std::uintmax_t bytes = 0;
		for (const std::optional<Vfs::FileInfo> &stamp : file.stamps)
			bytes += stamp ? stamp->size : 0;
		if (bytes > kMaxGroupBytes)
			Refuse(
			    std::format(
			        "its files are {} bytes, over the {} a group may have", bytes, kMaxGroupBytes));
		std::optional<Vfs::PatchedFile> read = m_pMounts->ReadPatched(path);
		if (!read)
			Refuse("no mount has it");
		file.file = std::make_shared<const Vfs::PatchedFile>(*std::move(read));
		return *file.file;
	}


	// The parts of a placement's group, its groups' included, by their ids in it: checked as a scene
	// is, alone, so nothing in a group names an entity outside it.
	std::vector<EntityRecord> PartsOf(const EntityRecord &placement)
	{
		const std::string &path = *placement.group;
		CheckVirtualPath(path, "a group", placement.id);
		if (m_pMounts == nullptr)
			Refuse(
			    std::format(
			        "Entity '{}' places group '{}', which is read through a resource manager this "
			        "scene "
			        "was not given",
			        placement.id, path));

		// As its file has it, once: most placements change nothing.
		if (const auto known = m_parts.find(path); known != m_parts.end() && !placement.changes)
			return known->second;
		const std::size_t depth = m_open.size();
		try
		{
			if (std::ranges::find(m_open, path) != m_open.end())
				Refuse(std::format("it is in itself: {} -> {}", Core::Join(m_open, " -> "), path));
			if (m_open.size() == kMaxGroupDepth)
				RefuseDepth();
			m_open.push_back(path);
			std::vector<Serialise::YamlLayer> layers = Serialise::LayersOf(FileOf(path));
			const std::string change = std::format("the changes of '{}'", placement.id);
			if (placement.changes)
				for (const Serialise::YamlTree &tree : *placement.changes)
					layers.push_back({change, {}, tree.pNode.get()});
			std::optional<Checking> checking;
			std::optional<Serialise::Check> reading;
			if (m_pCheck != nullptr)
				reading = checking.emplace(*m_pCheck, layers).Reading();
			SceneDocument group = ReadGroupDocument(layers, m_shared, reading ? &*reading : nullptr);
			CheckOwnIds(group.entities);
			std::ranges::for_each(group.entities, CheckHasNoneOfTheScenes);
			const auto roots = std::ranges::count_if(
			    group.entities, [](const EntityRecord &entity) { return !entity.parent; });
			if (roots != 1)
				Refuse(std::format("it has {} entities with no parent, where a group has one", roots));
			Place(group.entities, checking ? &*checking : nullptr);
			Validate(group, checking ? &*checking : nullptr);
			m_open.pop_back();
			if (!placement.changes)
				m_parts.emplace(path, group.entities);
			return std::move(group.entities);
		}
		catch (const std::exception &error)
		{
			// A check goes on to the next placement.
			m_open.resize(depth);
			throw Serialise::FormatError{
			    std::format("Group '{}' placed as '{}': {}", path, placement.id, error.what())};
		}
	}

	const Vfs::FileSystem *m_pMounts;
	GroupFiles &m_files;
	bool m_shared;
	const Serialise::Check *m_pCheck;

	// The groups being placed, the outermost first.
	std::vector<std::string> m_open;
	std::map<std::string, std::vector<EntityRecord>, std::less<>> m_parts;
	std::size_t m_made{0};
};


// A document as it was read, given its groups' parts and checked whole.
void Complete(
    SceneDocument &document, const Vfs::FileSystem *pMounts, GroupFiles &files, bool shared = true,
    const Checking *pChecking = nullptr)
{
	Holds(pChecking, {}, [&] { CheckOwnIds(document.entities); });
	GroupPlacer{pMounts, files, shared, pChecking != nullptr ? &pChecking->check : nullptr}.Place(
	    document.entities, pChecking);
	Validate(document, pChecking);
}


// A group a game places, as the document of its placement and its parts.
SceneDocument ReadGroup(
    std::string_view id, std::string_view path, const TransformComponent &transform,
    const Vfs::FileSystem *pMounts, GroupFiles &files, bool shared)
{
	EntityRecord placement;
	placement.id = id;
	placement.transform = transform;
	placement.group = path;
	placement.built = true;
	SceneDocument document;
	document.entities.push_back(std::move(placement));
	Complete(document, pMounts, files, shared);
	return document;
}


// Still things of a group's, to be put on the part or the placement they are under.
struct StillHolder
{
	std::string id;
	std::vector<StillModel> models;
	std::vector<StillNames> names;
};


// Whether a record says no more than which model stands where, under what. What it is besides, or whose
// place mirrors it, is an entity.
bool IsPlain(const EntityRecord &record)
{
	const auto &mesh = record.mesh;
	const glm::vec3 &scale = record.transform.scale;
	return record.parent && mesh && !mesh->model.value_or("").empty() && !mesh->shape && !mesh->color &&
	       !mesh->innerRadius && !mesh->material && !mesh->emissiveScale && !mesh->glowsWith &&
	       scale.x * scale.y * scale.z > 0.0f && !record.layer && !record.camera && !record.sun &&
	       !record.sky && !record.haze && !record.fog && !record.grade && !record.exposure &&
	       !record.body && !record.atmosphere && !record.rings && !record.light && !record.room &&
	       !record.probes && !record.door && !record.decal && !record.air && !record.soundRanks &&
	       !record.structure && !record.outline && !record.mask && !record.particles &&
	       !record.forceField && !record.transformAnimation && !record.animation && !record.clip &&
	       !record.control && !record.group && !record.changes;
}


// Takes from a group's records the parts that need no entity while nothing names them: those that are
// plain, with nothing under them and named by no other.
std::vector<StillHolder> TakeStill(SceneDocument &document)
{
	static_assert(kMaxGroupParts <= kMostStillThings);
	std::vector<EntityRecord> &records = document.entities;
	std::unordered_set<std::string> named;
	for (const EntityRecord &record : records)
	{
		if (record.parent)
			named.insert(*record.parent);
		ForEachNamed(record, [&](const std::string &id) { named.insert(id); });
	}
	std::vector<StillHolder> holders;
	std::vector<std::vector<std::vector<StillPlace>>> places;
	std::unordered_map<std::string, std::size_t> holderOf;
	std::map<std::pair<std::size_t, std::string>, std::size_t> modelOf;
	std::erase_if(
	    records,
	    [&](const EntityRecord &record)
	    {
		    if (!IsPlain(record) || named.contains(record.id))
			    return false;
		    const std::size_t at = holderOf.try_emplace(*record.parent, holders.size()).first->second;
		    if (at == holders.size())
		    {
			    holders.emplace_back().id = *record.parent;
			    places.emplace_back();
		    }
		    StillHolder &holder = holders[at];
		    const std::string &model = *record.mesh->model;
		    const std::size_t of = modelOf.try_emplace({at, model}, holder.models.size()).first->second;
		    if (of == holder.models.size())
		    {
			    holder.models.emplace_back().model = model;
			    holder.names.emplace_back();
			    places[at].emplace_back();
		    }
		    StillNames &names = holder.names[of];
		    names.ids += record.id;
		    names.ends.push_back(static_cast<std::uint32_t>(names.ids.size()));
		    names.transforms.push_back(record.transform);
		    places[at][of].push_back(StillPlaceOf(record.transform));
		    return true;
	    });
	for (std::size_t at = 0; at < holders.size(); ++at)
		for (std::size_t of = 0; of < places[at].size(); ++of)
			holders[at].models[of].places =
			    std::make_shared<const std::vector<StillPlace>>(std::move(places[at][of]));
	return holders;
}


// What Make puts on an entity by what its record says.
using Authored = entt::type_list<
    SceneEntityId, TransformComponent, ParentComponent, GroupComponent, LayerComponent, CameraComponent,
    OrbitCameraComponent, LightComponent, RoomComponent, ProbeVolumeComponent, DoorComponent,
    DecalComponent, AirComponent, SoundRanksComponent, StructureComponent, OutlineComponent,
    MaskComponent, SunComponent, SkyComponent, HazeComponent, FogComponent, ColourGradeComponent,
    ExposureComponent, BodyComponent, AtmosphereComponent, RingsComponent, RigComponent, MeshComponent,
    ParticleEmitterComponent, ForceFieldComponent, RotationAnimationComponent, AnimationPlayerComponent,
    Animation::AnimationControlComponent, ClipPlayerComponent>;


template <typename Component, typename... Arguments>
decltype(auto) Give(entt::registry &registry, entt::entity entity, Arguments &&...arguments)
{
	static_assert(
	    entt::type_list_contains_v<Authored, Component>,
	    "Authored names it too, or a part changed as the scene runs would keep it (StripAuthored)");
	return registry.emplace<Component>(entity, std::forward<Arguments>(arguments)...);
}


// Takes from an entity what a scene file says of it, for its record to be made on it again, and the
// pose of the model it had.
template <typename... Components>
void StripAuthored(
    entt::registry &registry, entt::entity entity, entt::type_list<Components...> /*authored*/)
{
	registry.remove<Components..., Animation::SkeletonComponent, Animation::ControlRigComponent>(
	    entity);
}


// A record as its file would have it, to tell whether two say the same.
std::string TextOf(const EntityRecord &record)
{
	return Serialise::YamlArchive::Write(record, Serialise::FormatVersion{Scene::kFormatVersion});
}
} // namespace


void RegisterSceneTypes()
{
	RegisterTypes();
}


entt::entity ActiveCamera(const entt::registry &registry)
{
	for (const auto [entity, camera] : registry.view<const CameraComponent>().each())
		if (camera.active)
			return entity;
	return entt::null;
}


entt::entity HalfCamera(const entt::registry &registry)
{
	const auto cameras = registry.view<const HalfCameraComponent, const CameraComponent>();
	return cameras.begin() == cameras.end() ? entt::null : entt::entity{*cameras.begin()};
}


CameraSetting CameraOf(const entt::registry &registry, entt::entity camera)
{
	const bool valid = registry.valid(camera);
	const auto *pAuthored = valid ? registry.try_get<CameraComponent>(camera) : nullptr;
	const CameraComponent own = pAuthored != nullptr ? *pAuthored : CameraComponent{};
	const auto *pPose = valid ? registry.try_get<CameraPoseComponent>(camera) : nullptr;
	if (pPose == nullptr)
		return {
		    {own.position, OrientationFromAngles(own.rotation.x, own.rotation.y, own.rotation.z)},
		    own.verticalFovDegrees};
	return {
	    {pPose->position, pPose->orientation},
	    pPose->verticalFovDegrees > 0.0f ? pPose->verticalFovDegrees : own.verticalFovDegrees};
}


struct Scene::File
{
	SceneDocument document;
	GroupFiles groups;

	// The parts that need no entity, which the document is without.
	std::vector<StillHolder> still;

	// Every entity the document names, by its id: those Make makes, null until then, and any it is
	// given.
	std::unordered_map<std::string, entt::entity> entities;

	// The colours of the flames its lamps name, by their materials, for Make to read no other.
	std::unordered_map<std::string, glm::vec3> flames;

	// How far Make is: the records whose entities are there, those whose components are, and the
	// holders that have their still things.
	std::size_t created{0};
	std::size_t made{0};
	std::size_t held{0};

	// The entities it created, and the rigs of those it makes again, let go once the new ones are
	// loaded, so a model both draw stays in.
	std::vector<entt::entity> added;
	std::vector<Resource::ResourceHandle<Animation::Rig>> oldRigs;

	// What a record that names no parent is under, null for the scene itself.
	entt::entity under{entt::null};
};


struct Scene::Groups
{
	GroupFiles files;

	// Reads the groups asked for by BeginGroup, and frees what is left of them once they are made. Made
	// for the first of them, and gone before what it reads for.
	std::unique_ptr<Jobs::IoWorker> pReader;
};


// A group asked for. The reader writes its file, or why there is none, and the main thread looks at
// neither until the reader's completion, which it runs itself, has said that it is read.
struct Scene::ComingGroup : std::enable_shared_from_this<ComingGroup>
{
	std::string id;
	std::string path;
	entt::entity parent{entt::null};
	std::shared_ptr<File> file;
	std::exception_ptr refused;
	bool read{false};
};


Scene::Scene(Resource::ResourceManager *pResources)
    : m_pResources{pResources}, m_pGroups{std::make_unique<Groups>()}, m_generation{NextGeneration()}
{
}


Scene::~Scene()
{
	Clear();
}


void Scene::Load(const std::filesystem::path &path)
{
	const Profile::ScopedEvent event{kSceneEvents, path.native()};
	std::optional<std::string> text;
	try
	{
		text = Core::ReadTextFile(path);
		LoadText(*text);
	}
	catch (const std::exception &error)
	{
		// LoadText has emptied it for text that does not load.
		if (!text)
			Clear();
		throw std::runtime_error(std::format("Scene '{}': {}", path.string(), error.what()));
	}
}


void Scene::LoadText(std::string_view text)
{
	File file;
	try
	{
		RegisterTypes();
		file.document =
		    Serialise::YamlArchive::Read<SceneDocument>(text, Serialise::FormatVersion{kFormatVersion});
		Complete(file.document, GroupMounts(), file.groups);
	}
	catch (...)
	{
		Clear();
		throw;
	}
	Load(file);
}


void Scene::Check(
    std::span<const Serialise::YamlLayer> layers, const Vfs::FileSystem &files,
    const std::function<void(const std::string &fault)> &told)
{
	RegisterTypes();
	const Serialise::Check check{
	    [&told](const Serialise::FormatError &fault) { told(fault.what()); },

	    // A path no file could have is told by the scene's own rule.
	    [&files](const std::string &path)
	    { return !Vfs::FileSystem::IsValidPath(path) || files.Exists(path); }};
	Checking checking{check, layers};
	const Serialise::Check reading = checking.Reading();
	try
	{
		auto document = Serialise::YamlArchive::ReadLayered<SceneDocument>(
		    layers, Serialise::FormatVersion{kFormatVersion}, &reading);
		GroupFiles groups;
		Complete(document, &files, groups, false, &checking);
	}
	catch (const std::runtime_error &fault)
	{
		told(fault.what());
	}
}


bool Scene::Load(const Vfs::FileSystem &files, std::string_view virtualPath)
{
	const Profile::ScopedEvent event{kSceneEvents, virtualPath};
	std::optional<File> file;
	try
	{
		if (const std::optional<Vfs::PatchedFile> found = files.ReadPatched(virtualPath))
		{
			RegisterTypes();
			file.emplace();
			file->document = Serialise::YamlArchive::ReadLayered<SceneDocument>(
			    Serialise::LayersOf(*found), Serialise::FormatVersion{kFormatVersion});
			Complete(file->document, &files, file->groups);
		}
	}
	catch (const std::exception &error)
	{
		Clear();
		throw std::runtime_error(std::format("Scene '{}': {}", virtualPath, error.what()));
	}
	if (!file)
		return false;
	Load(*file);
	return true;
}


const Vfs::FileSystem *Scene::GroupMounts() const
{
	return m_pResources != nullptr ? &m_pResources->Files() : nullptr;
}


void Scene::Load(File &file)
{
	Clear();
	Make(file);
	m_pGroups->files = std::move(file.groups);
}


void Scene::Make(File &file)
{
	std::size_t all = std::numeric_limits<std::size_t>::max();
	Make(file, all);
}


bool Scene::Make(File &file, std::size_t &steps)
{
	const std::vector<EntityRecord> &records = file.document.entities;
	auto &entities = file.entities;
	try
	{
		// Every entity first, with no more than a place, as any record may name any other.
		for (; file.created < records.size() && steps > 0; ++file.created, --steps)
		{
			const EntityRecord &record = records[file.created];
			entt::entity &entity = entities.try_emplace(record.id, entt::null).first->second;
			if (entity == entt::null)
				file.added.push_back(entity = m_registry.create());
			else
			{
				if (const auto *pRig = m_registry.try_get<RigComponent>(entity))
					file.oldRigs.push_back(pRig->rig);
				StripAuthored(m_registry, entity, Authored{});
			}
			Give<TransformComponent>(m_registry, entity, record.transform);
		}

		// Validate has checked that every parent and target exists.
		for (; file.made < records.size() && steps > 0; ++file.made, --steps)
		{
			const EntityRecord &record = records[file.made];
			const entt::entity entity = entities.at(record.id);
			if (record.built)
				m_registry.emplace_or_replace<BuiltComponent>(entity);
			if (record.parent)
				Give<ParentComponent>(m_registry, entity, entities.at(*record.parent));
			else if (file.under != entt::null)
				Give<ParentComponent>(m_registry, entity, file.under);
			if (record.group && record.placement.empty())
				Give<GroupComponent>(
				    m_registry, entity, *record.group,
				    record.changes.value_or(std::vector<Serialise::YamlTree>{}));
			Give<SceneEntityId>(m_registry, entity, record.id);
			if (record.layer)
				Give<LayerComponent>(m_registry, entity, *record.layer);
			if (const auto &camera = record.camera)
			{
				Give<CameraComponent>(
				    m_registry, entity, camera->position, camera->rotation, camera->fov,
				    camera->nearPlane, camera->active, camera->flares);
				if (const auto &orbit = camera->orbit)
				{
					OrbitCameraComponent component;
					component.targetId = orbit->target;
					component.distance = orbit->distance;
					component.yaw = orbit->yaw;
					component.pitch = orbit->pitch;
					component.minDistance = orbit->minDistance;
					Give<OrbitCameraComponent>(m_registry, entity, std::move(component));
				}
			}
			if (record.light)
			{
				LightComponent light = ToComponent(*record.light);
				if (!light.flame.empty())
				{
					if (m_pResources == nullptr)
						throw std::runtime_error(
						    "Entity '" + record.id +
						    "' takes a flame's colour, whose material is read through a resource "
						    "manager "
						    "this scene was not given");
					const auto read = file.flames.find(light.flame);
					light.color = read != file.flames.end()
					                  ? read->second
					                  : FlameColorOf(m_pResources->Files(), light.flame);
				}
				Give<LightComponent>(m_registry, entity, std::move(light));
			}
			if (record.room)
				Give<RoomComponent>(m_registry, entity, *record.room);
			if (record.probes)
				Give<ProbeVolumeComponent>(m_registry, entity, *record.probes);
			if (record.door)
				Give<DoorComponent>(m_registry, entity, *record.door);
			if (record.decal)
				Give<DecalComponent>(m_registry, entity, *record.decal);
			if (record.air)
				Give<AirComponent>(m_registry, entity, *record.air);
			if (record.soundRanks)
				Give<SoundRanksComponent>(m_registry, entity, *record.soundRanks);
			if (record.structure)
				Give<StructureComponent>(m_registry, entity, *record.structure);
			if (record.outline)
				Give<OutlineComponent>(m_registry, entity, *record.outline);
			if (const auto &mask = record.mask)
				Give<MaskComponent>(
				    m_registry, entity, mask->cockpit, mask->unprocessed,
				    static_cast<std::uint8_t>(mask->game));
			if (record.sun)
				Give<SunComponent>(m_registry, entity, *record.sun);
			if (record.sky)
				Give<SkyComponent>(m_registry, entity, ToComponent(*record.sky));
			if (record.haze)
				Give<HazeComponent>(m_registry, entity, *record.haze);
			if (record.fog)
				Give<FogComponent>(m_registry, entity, *record.fog);
			if (record.grade)
				Give<ColourGradeComponent>(m_registry, entity, *record.grade);
			if (record.exposure)
				Give<ExposureComponent>(m_registry, entity, *record.exposure);
			if (record.body)
				Give<BodyComponent>(m_registry, entity, *record.body);
			if (record.atmosphere)
				Give<AtmosphereComponent>(m_registry, entity, *record.atmosphere);
			if (record.rings)
				Give<RingsComponent>(m_registry, entity, *record.rings);
			if (record.mesh)
			{
				MeshComponent mesh = ToComponent(*record.mesh);
				if (!mesh.model.empty())
				{
					if (m_pResources == nullptr)
						throw std::runtime_error(
						    "Entity '" + record.id +
						    "' draws a model, whose rig loads through a resource manager this scene "
						    "was not given");
					Give<RigComponent>(
					    m_registry, entity, m_pResources->Load<Animation::Rig>(mesh.model));
				}
				Give<MeshComponent>(m_registry, entity, std::move(mesh));
			}
			if (record.particles)
				Give<ParticleEmitterComponent>(m_registry, entity, ToComponent(*record.particles));
			if (record.forceField)
				Give<ForceFieldComponent>(m_registry, entity, *record.forceField);
			if (const auto &animation = record.transformAnimation)
			{
				RotationAnimationComponent rotation;
				rotation.rotationAxis = animation->axis;
				rotation.rotationSpeed = animation->speed;
				Give<RotationAnimationComponent>(m_registry, entity, rotation);
			}
			if (const auto &animation = record.animation)
			{
				AnimationPlayerComponent player;
				player.clipName = animation->clip;
				player.playbackSpeed = animation->speed;
				player.looping = animation->loop;
				player.playing = animation->playing;
				Give<AnimationPlayerComponent>(m_registry, entity, std::move(player));
			}
			if (record.control)
				Give<Animation::AnimationControlComponent>(m_registry, entity).file = *record.control;
			if (const auto &clip = record.clip)
			{
				ClipPlayerComponent player;
				player.file = clip->file;
				player.clip = clip->name;
				player.speed = clip->speed;
				player.looping = clip->loop;
				player.playing = clip->playing;
				for (const ClipNodeRecord &node : clip->nodes)
					player.nodes.push_back({node.node, entities.at(node.entity)});
				Give<ClipPlayerComponent>(m_registry, entity, std::move(player));
			}
			if (!record.placement.empty())
				m_registry.emplace_or_replace<GroupPartComponent>(
				    entity, entities.at(record.placement));
			if (record.mesh && record.mesh->glowsWith)
				m_registry.get<MeshComponent>(entity).glowsWith = entities.at(*record.mesh->glowsWith);
			if (auto *orbit = m_registry.try_get<OrbitCameraComponent>(entity))
				orbit->target = entities.at(orbit->targetId);
			if (auto *emitter = m_registry.try_get<ParticleEmitterComponent>(entity))
			{
				if (!emitter->frameId.empty())
					emitter->frame = entities.at(emitter->frameId);
				if (!emitter->glowsWithId.empty())
					emitter->glowsWith = entities.at(emitter->glowsWithId);
				if (!emitter->leavesInId.empty())
					emitter->leavesIn = entities.at(emitter->leavesInId);
			}
		}
		for (; file.held < file.still.size() && steps > 0; ++file.held, --steps)
		{
			StillHolder &holder = file.still[file.held];
			const entt::entity entity = entities.at(holder.id);
			auto &models = m_registry.emplace<StillThingsComponent>(entity).models;
			for (StillModel &still : holder.models)
			{
				still.rig = m_pResources->Load<Animation::Rig>(still.model);
				models.push_back(std::move(still));
			}
			m_registry.emplace<StillPartsComponent>(
			    entity, m_pResources, entities.at(records.front().id), std::move(holder.names));
		}
	}
	catch (...)
	{
		Unmake(file);
		throw;
	}
	if (file.made < records.size() || file.held < file.still.size())
		return false;
	for (const auto &rig : file.oldRigs)
		m_pResources->Release(rig);
	return true;
}


void Scene::Unmake(File &file)
{
	// What was destroyed with its parent is gone already.
	for (const entt::entity entity : file.added)
		if (m_registry.valid(entity))
			Destroy(entity);
	file.added.clear();
}


void Scene::CheckParent(std::string_view id, entt::entity parent) const
{
	if (!m_registry.valid(parent) || !m_registry.all_of<TransformComponent>(parent))
		throw std::invalid_argument(
		    std::format("Group '{}' is added under an entity not in the scene", id));
}


void Scene::CheckIsNew(std::string_view id, std::string_view path)
{
	if (id.empty() || FindById(m_registry, id) != entt::null)
		Refuse(
		    std::format(
		        "Group '{}' is added as '{}', an id that is empty or the scene's already", path, id));
}


entt::entity Scene::AddGroup(
    std::string_view id, std::string_view path, const TransformComponent &transform,
    entt::entity parent, bool parted)
{
	const Profile::ScopedEvent event{kGroupEvents, path};
	if (parent != entt::null)
		CheckParent(id, parent);
	RegisterTypes();
	CheckIsNew(id, path);
	File file;
	file.document = ReadGroup(id, path, transform, GroupMounts(), m_pGroups->files, true);
	if (parted)
		file.still = TakeStill(file.document);
	file.under = parent;
	Make(file);
	return file.entities.at(std::string{id});
}


std::shared_ptr<Scene::ComingGroup> Scene::BeginGroup(
    std::string_view id, std::string_view path, entt::entity parent)
{
	// Before the reader needs them, as nothing is registered while it reads
	// (Reflect::RegistrationClosed).
	RegisterTypes();
	auto group = std::make_shared<ComingGroup>();
	group->id = id;
	group->path = path;
	group->parent = parent;
	Read(group);
	return group;
}


void Scene::Read(const std::shared_ptr<ComingGroup> &group)
{
	if (!m_pGroups->pReader)
		m_pGroups->pReader = std::make_unique<Jobs::IoWorker>();
	group->read = false;
	const std::weak_ptr<ComingGroup> asked = group;
	m_pGroups->pReader->Enqueue(
	    [asked, pMounts = GroupMounts(), files = m_pGroups->files]() mutable
	    {
		    const std::shared_ptr<ComingGroup> coming = asked.lock();
		    if (!coming)
			    return;
		    const Profile::ScopedEvent event{kGroupEvents, coming->path};
		    try
		    {
			    coming->file = std::make_shared<File>();
			    File &file = *coming->file;
			    file.document = ReadGroup(coming->id, coming->path, {}, pMounts, files, false);
			    file.still = TakeStill(file.document);
			    file.under = coming->parent;
			    const std::vector<EntityRecord> &records = file.document.entities;
			    file.added.reserve(records.size());
			    file.entities.reserve(records.size());
			    for (const EntityRecord &record : records)
			    {
				    file.entities.emplace(record.id, entt::null);
				    if (record.group)
					    file.groups.insert(files.extract(*record.group));
			    }

			    // Said of it once it is whole, as what has it is changed as its file is.
			    file.document.entities.front().group.reset();
		    }
		    catch (...)
		    {
			    coming->refused = std::current_exception();
		    }
	    },
	    [asked]
	    {
		    if (const std::shared_ptr<ComingGroup> coming = asked.lock())
			    coming->read = true;
	    });
}


bool Scene::ContinueGroup(ComingGroup &group, std::size_t &steps)
{
	m_pGroups->pReader->Drain();
	if (!group.read)
		return false;
	const Profile::ScopedEvent event{kGroupEvents, group.path};
	if (group.refused)
		std::rethrow_exception(group.refused);
	File &file = *group.file;
	if (!m_registry.valid(group.parent))
		Unmake(file);
	CheckParent(group.id, group.parent);
	if (file.created == 0)
		CheckIsNew(group.id, group.path);
	if (!Make(file, steps))
		return false;

	// All that is placed of a file is of one reading of it (ReloadChangedGroups): where another was
	// taken since this was asked for, it is read again, from that.
	GroupFiles &files = m_pGroups->files;
	const bool same = std::ranges::all_of(
	    file.groups,
	    [&](const auto &read)
	    {
		    const auto known = files.find(read.first);
		    return known == files.end() || !known->second.file ||
		           known->second.stamps == read.second.stamps;
	    });
	if (!same)
	{
		Unmake(file);
		Read(group.shared_from_this());
		return false;
	}
	for (auto &[path, read] : file.groups)
		files.insert_or_assign(path, std::move(read));
	m_registry.emplace<GroupComponent>(file.entities.at(group.id), group.path);
	FreeFile(group);
	return true;
}


void Scene::DropGroup(std::shared_ptr<ComingGroup> group)
{
	// One not read yet is the reader's, which finds it gone.
	if (!group->read || !group->file)
		return;
	Unmake(*group->file);
	FreeFile(*group);
}


// A large group's records take milliseconds to free.
void Scene::FreeFile(ComingGroup &group)
{
	m_pGroups->pReader->Enqueue([gone = std::exchange(group.file, nullptr)] {}, {});
}


std::size_t Scene::ReloadChangedGroups()
{
	GroupFiles &files = m_pGroups->files;
	const Vfs::FileSystem *pMounts = GroupMounts();
	if (pMounts == nullptr || files.empty())
		return 0;

	// A pack rebuilt on the disk is opened again first, as the resource manager does before it looks.
	pMounts->Refresh();
	std::vector<std::string> looked;
	for (auto &[path, group] : files)
		if (std::vector<std::optional<Vfs::FileInfo>> stamps = StampsOf(*pMounts, path);
		    stamps != group.stamps)
		{
			group.stamps = std::move(stamps);
			looked.push_back(path);
		}
	if (looked.empty())
		return 0;
	const Profile::ScopedEvent event{kGroupEvents, looked.front()};

	// Every placement's parts as the files were and as they are, the scene checked whole with the new
	// ones before anything of it is changed: something else may name a part no longer there.
	GroupFiles fresh;
	std::size_t changed = 0;
	try
	{
		File file;
		std::vector<std::string> gone;
		for (const auto [entity, id] : m_registry.view<const SceneEntityId>().each())
			file.entities.emplace(id.value, entity);

		// The parts with no entity, and the placements changed.
		const auto stills = m_registry.view<const StillThingsComponent, const StillPartsComponent>();
		std::unordered_set<std::string_view> still;
		for (const auto [holder, things, parts] : stills.each())
			for (std::size_t model = 0; model < parts.models.size(); ++model)
				for (std::size_t thing = 0; thing < parts.models[model].ends.size(); ++thing)
					if ((*things.models[model].places)[thing] != kTakenOut)
						still.insert(parts.models[model].Id(thing));
		std::unordered_set<entt::entity> parted;
		SceneDocument whole = Records().document;
		std::erase_if(
		    whole.entities, [](const EntityRecord &entity) { return !entity.placement.empty(); });
		GroupPlacer before{pMounts, files};
		GroupPlacer after{pMounts, fresh};
		for (const auto [entity, id, group] :
		     m_registry.view<const SceneEntityId, const GroupComponent>().each())
		{
			EntityRecord placement;
			placement.id = id.value;
			placement.group = group.file;
			if (!group.changes.empty())
				placement.changes = group.changes;
			placement.built = m_registry.all_of<BuiltComponent>(entity);
			std::vector<EntityRecord> old{placement};
			before.Place(old);
			std::vector<EntityRecord> now{placement};
			after.Place(now);

			std::unordered_map<std::string, std::string> texts;
			for (const EntityRecord &part : old | std::views::drop(1))
				texts.emplace(part.id, TextOf(part));
			const std::size_t remade = file.document.entities.size();
			for (EntityRecord &part : now | std::views::drop(1))
			{
				if (!placement.built)
					whole.entities.push_back(part);
				const auto text = texts.find(part.id);

				// One a game destroyed is made again too, as another part may name it.
				const bool same = text != texts.end() &&
				                  (file.entities.contains(part.id) || still.contains(part.id)) &&
				                  text->second == TextOf(part);
				if (text != texts.end())
					texts.erase(text);
				if (!same)
					file.document.entities.push_back(std::move(part));
			}
			if (!texts.empty() || file.document.entities.size() != remade)
			{
				++changed;
				parted.insert(entity);
			}
			for (const auto &[part, text] : texts)
				gone.push_back(part);
		}
		Validate(whole);

		// Read before anything is changed, as one that does not read refuses the whole.
		for (const EntityRecord &part : file.document.entities)
			if (part.light && !part.light->flame.empty())
				file.flames.try_emplace(part.light->flame, FlameColorOf(*pMounts, part.light->flame));

		// shortcut: all of a changed placement's parts are entities until its group is read again; part
		// it anew once a large level is tuned as it runs.
		for (const auto [holder, things, parts] : stills.each())
			if (parted.contains(parts.placement))
				while (!things.models.empty())
					TakeOutModel(m_registry, holder, 0);
		for (const auto [entity, id] : m_registry.view<const SceneEntityId>().each())
			file.entities.try_emplace(id.value, entity);
		Make(file);
		for (const std::string &part : gone)
			if (const auto found = file.entities.find(part);
			    found != file.entities.end() && m_registry.valid(found->second))
				DestroyTree(found->second);
	}
	catch (const std::exception &error)
	{
		// Looked at again once one of them changes, those only the refused files name included.
		for (auto &[path, group] : fresh)
			files[path].stamps = std::move(group.stamps);
		Core::Log(
		    Core::Severity::Warning, kScene, "{}; the scene's groups are left as they were",
		    error.what());
		return 0;
	}
	files = std::move(fresh);
	for (const std::string &path : looked)
		Core::Log(Core::Severity::Debug, Core::kResourceLog, "'{}' reloaded", path);
	return changed;
}


Scene::File Scene::Records() const
{
	RegisterTypes();
	std::vector<entt::entity> entities;

	// What a game built is its own, made again when the file is loaded.
	const auto view =
	    m_registry.view<const SceneEntityId, const TransformComponent>(entt::exclude<BuiltComponent>);
	entities.assign(view.begin(), view.end());
	std::ranges::sort(
	    entities, {}, [this](entt::entity entity) -> const std::string &
	    { return m_registry.get<SceneEntityId>(entity).value; });

	SceneDocument document;
	for (const entt::entity entity : entities)
	{
		EntityRecord record;
		record.id = m_registry.get<SceneEntityId>(entity).value;
		if (const auto *parent = m_registry.try_get<ParentComponent>(entity))
			record.parent = m_registry.get<SceneEntityId>(parent->entity).value;
		if (const auto *layer = m_registry.try_get<LayerComponent>(entity))
			record.layer = layer->layer;
		record.transform = m_registry.get<TransformComponent>(entity);
		if (const auto *camera = m_registry.try_get<CameraComponent>(entity))
		{
			CameraRecord &out = record.camera.emplace();
			out.position = camera->position;
			out.rotation = camera->rotation;
			out.fov = camera->verticalFovDegrees;
			out.nearPlane = camera->nearPlane;
			out.active = camera->active;
			out.flares = camera->flares;
			if (const auto *orbit = m_registry.try_get<OrbitCameraComponent>(entity))
				out.orbit = OrbitRecord{
				    orbit->targetId, orbit->distance, orbit->yaw, orbit->pitch, orbit->minDistance};
		}
		if (const auto *sun = m_registry.try_get<SunComponent>(entity))
			record.sun = *sun;
		if (const auto *sky = m_registry.try_get<SkyComponent>(entity))
			record.sky = ToRecord(*sky);
		if (const auto *haze = m_registry.try_get<HazeComponent>(entity))
			record.haze = *haze;
		if (const auto *fog = m_registry.try_get<FogComponent>(entity))
			record.fog = *fog;
		if (const auto *grade = m_registry.try_get<ColourGradeComponent>(entity))
			record.grade = *grade;
		if (const auto *exposure = m_registry.try_get<ExposureComponent>(entity))
			record.exposure = *exposure;
		if (const auto *body = m_registry.try_get<BodyComponent>(entity))
			record.body = *body;
		if (const auto *atmosphere = m_registry.try_get<AtmosphereComponent>(entity))
			record.atmosphere = *atmosphere;
		if (const auto *rings = m_registry.try_get<RingsComponent>(entity))
			record.rings = *rings;
		if (const auto *light = m_registry.try_get<LightComponent>(entity))
			record.light = ToRecord(*light);
		if (const auto *room = m_registry.try_get<RoomComponent>(entity))
			record.room = *room;
		if (const auto *probes = m_registry.try_get<ProbeVolumeComponent>(entity))
			record.probes = *probes;
		if (const auto *door = m_registry.try_get<DoorComponent>(entity))
			record.door = *door;
		if (const auto *decal = m_registry.try_get<DecalComponent>(entity))
			record.decal = *decal;
		if (const auto *air = m_registry.try_get<AirComponent>(entity))
			record.air = *air;
		if (const auto *ranks = m_registry.try_get<SoundRanksComponent>(entity))
			record.soundRanks = ranks->set;
		if (const auto *structure = m_registry.try_get<StructureComponent>(entity))
			record.structure = structure->sound;
		if (const auto *mesh = m_registry.try_get<MeshComponent>(entity))
		{
			record.mesh = ToRecord(*mesh);

			// A light a game built is not the file's, as for a clip's bindings.
			if (const auto *light = m_registry.valid(mesh->glowsWith)
			                            ? m_registry.try_get<SceneEntityId>(mesh->glowsWith)
			                            : nullptr;
			    light != nullptr && !m_registry.all_of<BuiltComponent>(mesh->glowsWith))
				record.mesh->glowsWith = light->value;
		}
		if (const auto *outline = m_registry.try_get<OutlineComponent>(entity))
			record.outline = *outline;
		if (const auto *mask = m_registry.try_get<MaskComponent>(entity))
			record.mask = MaskRecord{mask->cockpit, mask->unprocessed, mask->game};
		if (const auto *emitter = m_registry.try_get<ParticleEmitterComponent>(entity))
			record.particles = ToRecord(*emitter);
		if (const auto *field = m_registry.try_get<ForceFieldComponent>(entity))
			record.forceField = *field;
		if (const auto *rotation = m_registry.try_get<RotationAnimationComponent>(entity))
			record.transformAnimation =
			    TransformAnimationRecord{rotation->rotationAxis, rotation->rotationSpeed};
		if (const auto *player = m_registry.try_get<AnimationPlayerComponent>(entity))
			record.animation = AnimationRecord{
			    player->clipName, player->playbackSpeed, player->looping, player->playing};
		if (const auto *control = m_registry.try_get<Animation::AnimationControlComponent>(entity))
			record.control = control->file;
		if (const auto *player = m_registry.try_get<ClipPlayerComponent>(entity))
		{
			ClipRecord &clip = record.clip.emplace();
			clip.file = player->file;
			clip.name = player->clip;
			clip.speed = player->speed;
			clip.loop = player->looping;
			clip.playing = player->playing;

			// A binding to an entity the file does not hold, one a game built, is the builder's,
			// made again as the file is loaded.
			for (const ClipBinding &binding : player->nodes)
				if (const auto *bound = m_registry.valid(binding.entity)
				                            ? m_registry.try_get<SceneEntityId>(binding.entity)
				                            : nullptr;
				    bound != nullptr && !m_registry.all_of<BuiltComponent>(binding.entity))
					clip.nodes.push_back({binding.node, bound->value});
		}
		if (const auto *group = m_registry.try_get<GroupComponent>(entity))
		{
			record.group = group->file;
			if (!group->changes.empty())
				record.changes = group->changes;
		}
		if (const auto *part = m_registry.try_get<GroupPartComponent>(entity))
			record.placement = m_registry.get<SceneEntityId>(part->placement).value;
		document.entities.push_back(std::move(record));
	}
	File file;
	file.document = std::move(document);
	return file;
}


std::string Scene::SaveText() const
{
	SceneDocument document = Records().document;
	CheckOwnIds(document.entities);
	Validate(document);
	std::erase_if(
	    document.entities, [](const EntityRecord &entity) { return !entity.placement.empty(); });
	return Serialise::YamlArchive::Write(document, Serialise::FormatVersion{kFormatVersion});
}


void Scene::Save(const std::filesystem::path &path) const
{
	const std::string text = SaveText();
	Core::WriteFileDurably(std::filesystem::absolute(path).lexically_normal(), text);
}


void Scene::Destroy(entt::entity entity)
{
	if (const auto *rig = m_registry.try_get<RigComponent>(entity); rig != nullptr && m_pResources)
		m_pResources->Release(rig->rig);
	if (const auto *things = m_registry.try_get<StillThingsComponent>(entity);
	    things != nullptr && m_pResources)
		for (const StillModel &still : things->models)
			m_pResources->Release(still.rig);
	m_registry.destroy(entity);
}


void Scene::DestroyTree(entt::entity root)
{
	DestroyUnder({&root, 1});
	Destroy(root);
}


void Scene::DestroyUnder(std::span<const entt::entity> parents)
{
	std::unordered_multimap<entt::entity, entt::entity> children;
	for (const auto [entity, parent] : m_registry.view<const ParentComponent>().each())
		children.emplace(parent.entity, entity);
	std::vector<entt::entity> tree{parents.begin(), parents.end()};
	for (std::size_t index = 0; index < tree.size(); ++index)
	{
		const auto [first, last] = children.equal_range(tree[index]);
		for (const auto &[parent, child] : std::ranges::subrange{first, last})
			if (std::ranges::find(parents, child) == parents.end())
				tree.push_back(child);
	}
	for (const entt::entity entity : std::span{tree}.subspan(parents.size()))
		Destroy(entity);
}


void Scene::SetLayerVisible(Layer layer, bool visible)
{
	auto &visibility = m_registry.ctx().contains<LayerVisibility>()
	                       ? m_registry.ctx().get<LayerVisibility>()
	                       : m_registry.ctx().emplace<LayerVisibility>();
	const auto bit = static_cast<std::uint8_t>(1u << static_cast<unsigned>(layer));
	visibility.visible =
	    static_cast<std::uint8_t>(visible ? visibility.visible | bit : visibility.visible & ~bit);
}


bool Scene::IsLayerVisible(Layer layer) const
{
	const auto *visibility = m_registry.ctx().find<LayerVisibility>();
	return visibility == nullptr || visibility->IsVisible(layer);
}


std::uint64_t Scene::NextGeneration()
{
	static std::atomic<std::uint64_t> next{0};
	return next.fetch_add(1, std::memory_order_relaxed);
}


void Scene::Clear()
{
	m_generation = NextGeneration();
	if (m_pResources != nullptr)
	{
		for (const auto [entity, rig] : m_registry.view<const RigComponent>().each())
			m_pResources->Release(rig.rig);
		for (const auto [entity, things] : m_registry.view<const StillThingsComponent>().each())
			for (const StillModel &still : things.models)
				m_pResources->Release(still.rig);
	}
	m_registry.clear();
	m_pGroups->files.clear();
}
} // namespace Jettison::Scene
