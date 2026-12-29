#pragma once

#include <entt/entt.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include <jettison/scene/Components.h>

namespace Jettison::Resource
{
class ResourceManager;
}

namespace Jettison::Serialise
{
struct YamlLayer;
}

namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Scene
{
// Registers what a scene file holds, as reading or writing one does. Safe to call again.
void RegisterSceneTypes();

// The first camera, in the registry's storage order, that is active; null for none.
entt::entity ActiveCamera(const entt::registry &registry);

// The camera of the window's second half (HalfCameraComponent); null for a window that is whole.
entt::entity HalfCamera(const entt::registry &registry);

// A camera's pose and its field of view.
struct CameraSetting
{
	CameraPose pose;
	float verticalFovDegrees{kDefaultVerticalFovDegrees};
};

// A camera as its rigs left it this frame (CameraPoseComponent), or where it was authored with none:
// what a sequence blends from and back to. A default camera's for an entity that is none.
CameraSetting CameraOf(const entt::registry &registry, entt::entity camera);

// A presentation scene (docs/architecture.md, "Simulation and presentation"): an EnTT registry of
// the components in scene/Components.h, loaded from and saved to a scene file. It names no device.
// What it draws is by name, a model's virtual path or a procedural shape, and the renderer loads or
// makes it; the rig a model's clip player samples is loaded here, through the resource manager.
//
// The file is YAML through the reflection archives (serialise/Archive.h), at kFormatVersion: a field
// it does not know is refused, naming its path and line, as is a version other than this one. The
// loader and the writer share one check of what a file may say (Validate, in Scene.cpp), so the
// writer cannot produce a file the loader refuses. Every path in it (a model, a material, a
// clip) is a virtual path, found through the asset mounts, so a mod can shadow any of them.
//
// An entity that names a group is made with the group's parts under it (docs/scene.md, "Groups"), read
// through the asset mounts too, and is saved without them.
class Scene
{
  public:
	static constexpr std::uint32_t kFormatVersion = 3;

	// The resource manager loads each model mesh's rig, and outlives the scene. A scene without one
	// refuses a file with a model mesh, which the tests that need no assets rely on. Groups are read
	// through its file system, but for those of a scene loaded from the mounts given to Load.
	explicit Scene(Resource::ResourceManager *pResources = nullptr);

	~Scene();

	Scene(const Scene &) = delete;

	Scene &operator=(const Scene &) = delete;

	// Replaces the scene with the file's. A file that fails leaves the scene empty, and the exception
	// names it.
	void Load(const std::filesystem::path &path);

	void LoadText(std::string_view text);

	// Replaces the scene with the scene at the virtual path as the mounts layer it, and returns whether
	// a mount had one: with none the scene is left as it was. A mod's whole file replaces the base's,
	// and a `.patch.yaml` beside it changes what it names, as a definition's does
	// (Vfs::FileSystem::ReadPatched, YamlArchive::ReadLayered). A file that fails, or a patch with no
	// whole file under it, leaves the scene empty, as LoadText does, and the exception names the path.
	bool Load(const Vfs::FileSystem &files, std::string_view virtualPath);

	// Tells everything wrong with a scene's text, read as Load reads it and with no resource manager,
	// model or entity made: what its fields and Validate refuse, the groups it places, and each file it
	// names that no mount has. A fault names its file, and its line or that of its entity; one of two
	// scenes, or two placements, that have it is told for each.
	static void Check(
	    std::span<const Serialise::YamlLayer> layers, const Vfs::FileSystem &files,
	    const std::function<void(const std::string &fault)> &told);

	// Writes the file whole or not at all (Core::WriteFileDurably): a write that fails throws, naming
	// the path, and leaves any file there as it was.
	void Save(const std::filesystem::path &path) const;

	std::string SaveText() const;

	// Empties the scene, releasing its entities' rigs, its still models' among them.
	void Clear();

	// Destroys one entity, releasing its rig if it has one, and its still models'. What is parented to
	// it is left with a parent that no longer exists, which the scene update refuses, so the caller
	// destroys a whole tree.
	void Destroy(entt::entity entity);

	// Destroys an entity and everything under it, whoever made it, as Destroy does each. Nothing else
	// changes, the generation included: a sound of the tree's stops at the audio's next update.
	void DestroyTree(entt::entity root);

	// Destroys everything under the entities so, and not them: in one walk of the scene's parents,
	// where a tree at a time would walk them all for each.
	void DestroyUnder(std::span<const entt::entity> parents);

	// Places the group at the virtual path in the scene as it runs, as an entity of that id with the
	// group's parts under it, and returns it: the game's own (BuiltComponent), so it is never saved,
	// and DestroyTree takes it away. Nothing else changes, the generation included. Adds nothing where
	// it throws: std::runtime_error for a group that a scene file could not place either, an id the
	// scene has already or a scene with no resource manager, and std::invalid_argument for a parent
	// that is not in the scene.
	//
	// Parted, the parts that stand still have no entity until they are named (docs/scene.md, "Parts
	// that stand still"): for a group under a stand-in (StandInComponent), where one named is drawn
	// whole.
	entt::entity AddGroup(
	    std::string_view id, std::string_view path, const TransformComponent &transform = {},
	    entt::entity parent = entt::null, bool parted = false);

	// A group on its way into the scene (BeginGroup).
	struct ComingGroup;

	// Asks for a group to be placed as AddGroup places one parted, at its parent's own place, with all
	// but the making of its entities done on a thread of the scene's own, the groups asked for in turn.
	// Nothing of it is in the scene until ContinueGroup makes it.
	std::shared_ptr<ComingGroup> BeginGroup(
	    std::string_view id, std::string_view path, entt::entity parent);

	// Makes what it can of a group that has been read, in its file's order, and returns whether it is
	// whole; one that is whole is not continued. A part takes two steps, taken from those given, so the
	// caller bounds what a frame spends on it. Until it is whole its entities are the scene's alone, to
	// be neither changed nor destroyed. Throws as AddGroup does, with nothing of the group left.
	bool ContinueGroup(ComingGroup &group, std::size_t &steps);

	// Lets go of a group, and of what was made of it if it is not whole.
	void DropGroup(std::shared_ptr<ComingGroup> group);

	// Looks whether a file of the groups placed has changed, or a mount's patch of one, and changes
	// every placement to match: a part whose record is as it was is left alone, a changed one keeps its
	// entity and what a game put on it, one a game destroyed is made again, and one no longer in the
	// file goes with everything under it. A change the scene could not load is logged and leaves every
	// placement as it was. Returns the placements changed. For development: the shell calls it as the
	// resources are hot reloaded.
	std::size_t ReloadChangedGroups();

	// Whether a layer is drawn and lights the scene; every layer is, to begin with. Held in the
	// registry's context (LayerVisibility), so it outlasts a load, and the scene update applies it.
	void SetLayerVisible(Layer layer, bool visible);

	bool IsLayerVisible(Layer layer) const;

	// Which contents the scene holds, new each time they are replaced and unique among every scene of
	// the process, so the renderer knows to rebake the environment, release what the new contents no
	// longer draw and forget their draws' fades and levels, whichever scene it is given.
	std::uint64_t Generation() const
	{
		return m_generation;
	}

	entt::registry &Registry()
	{
		return m_registry;
	}

	const entt::registry &Registry() const
	{
		return m_registry;
	}

  private:
	// A scene file read and checked, not yet made into entities: read whole before the scene is
	// replaced, so a file that is refused does not leave the scene half made.
	struct File;

	// The files the groups placed were read from.
	struct Groups;

	// The next generation of any scene's contents.
	static std::uint64_t NextGeneration();

	// Replaces the scene with a file already read and checked; it fails only where making the
	// entities does (a model, whose rig this scene has no resource manager to load), and then
	// leaves the scene empty.
	void Load(File &file);

	// Makes the file's entities, in its order; one the scene has already is made again in place, what a
	// file does not say of it left as it is.
	void Make(File &file);

	// Makes as many of them as there are steps for, two a record, and returns whether all are made.
	bool Make(File &file, std::size_t &steps);

	// Destroys what Make has made of a file so far.
	void Unmake(File &file);

	// Refuses to add a group under a parent that is not in the scene.
	void CheckParent(std::string_view id, entt::entity parent) const;

	// Refuses to add a group as an entity whose id the scene has already.
	void CheckIsNew(std::string_view id, std::string_view path);

	// Has the group read on the scene's reader.
	void Read(const std::shared_ptr<ComingGroup> &group);

	// Has the reader free what it read of a group.
	void FreeFile(ComingGroup &group);

	// Every authored component of the scene's entities, in the order of their ids, and not what a game
	// built. A group's parts are among them, each naming its placement.
	File Records() const;

	// The file system groups are read through, null without a resource manager.
	const Vfs::FileSystem *GroupMounts() const;

	Resource::ResourceManager *m_pResources;
	entt::registry m_registry;
	std::unique_ptr<Groups> m_pGroups;
	std::uint64_t m_generation;
};
} // namespace Jettison::Scene
