#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace dna
{
class Reader;
}

namespace Jettison::Resource
{
class ResourceManager;
}

namespace Jettison::Animation
{
// A MetaHuman's rigs beside its model, <name>.head.rig and <name>.body.rig for <name>.glb, as the cook
// writes them (Cook::MetaHumanRig) and the scene loads them with the model, by its name
// (docs/characters.md, "RigLogic in the engine").
inline constexpr std::string_view kHeadRigExtension = ".head.rig";

inline constexpr std::string_view kBodyRigExtension = ".body.rig";

// A joint a control rig drives at its state's level, by its place in ControlRig::Joints, as its local
// transform: its neutral pose with the rig's delta over it, the translation and scale added and the
// rotation the neutral's turned by the delta's (neutral * delta).
struct DrivenJoint
{
	std::size_t joint{};
	glm::vec3 translation{0.0f};
	glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 scale{1.0f};
};

// A quaternion a control rig's solvers, twists or swings read: its raw controls, x, y, z and w, and the
// joint whose rotation from its neutral it is, by its place in ControlRig::Joints, with that neutral
// rotation, in glTF's axes as the cook writes it.
struct QuaternionInput
{
	std::array<std::size_t, 4> controls{};
	std::size_t joint{};
	glm::quat neutral{1.0f, 0.0f, 0.0f, 0.0f};
};

// A MetaHuman's rig as Epic's RigLogic evaluates it (docs/characters.md, "RigLogic in the engine"):
// the behaviour of one of its DNA files, as the cook writes it beside the model it makes of them
// (Cook::MetaHumanRig), in glTF's axes and metres, turning its controls into joints, blend shape
// weights and animated maps' (wrinkle maps') weights. Read once and shared by the characters it
// drives, each with a ControlRigState of its own; nothing in it changes after Read, so states
// evaluate on any threads at once.
class ControlRig
{
  public:
	// The rig in a DNA's bytes. Throws std::runtime_error naming path for bytes the DNA library does
	// not read, and for what RigLogic would follow out of its arrays or assert on: an index past what
	// the DNA has (a control, a joint's attribute, a shape, a map, a solver, a pose), arrays of one
	// mapping that differ in length, a joint group's values not its inputs times its outputs, a level's
	// row count past its rows or levels other than the DNA's in number, a quaternion input not of four
	// controls or whose controls do not name a joint of the DNA's as <joint>.qx to <joint>.qw (naming
	// the control), an enumeration value RigLogic does not know, a DNA of no level, and machine-learned
	// behaviour, which the engine does not load.
	static std::shared_ptr<const ControlRig> Read(
	    std::span<const std::byte> bytes, const std::string &path);

	ControlRig(const ControlRig &) = delete;

	ControlRig &operator=(const ControlRig &) = delete;

	~ControlRig();

	// The DNA's raw controls (CTRL_expressions.jawOpen; neck_01.qx for a solver's input), its joints,
	// its blend shape channels and its animated maps, each in the DNA's order.
	const std::vector<std::string> &Controls() const;

	const std::vector<std::string> &Joints() const;

	const std::vector<std::string> &Shapes() const;

	const std::vector<std::string> &Maps() const;

	// Its levels of detail, at least one; level 0 the finest.
	std::uint16_t LevelCount() const;

	std::optional<std::size_t> FindControl(std::string_view name) const;

	// Each quaternion its solvers, twists and swings read, once, in the order they are first read, its
	// controls naming a joint of the DNA's as MetaHuman's do, <joint>.qx to <joint>.qw in that order
	// (neck_01.qx), as Read refuses a rig whose do not.
	const std::vector<QuaternionInput> &QuaternionInputs() const;

  private:
	friend class ControlRigState;

	struct Impl;

	explicit ControlRig(std::unique_ptr<Impl> pImpl);

	std::unique_ptr<Impl> m_pImpl;
};

// What is wrong with a DNA's quaternion inputs, or nothing: a solver's raw controls not whole
// quaternions, a twist's or swing's not four, any past the raw controls. ControlRig::Read refuses a
// rig for it, and QuaternionWControls, which indexes them, is called only after it finds none (the
// cook's, before it reads a model's DNA).
std::optional<std::string> QuaternionInputsProblem(const dna::Reader &reader);

// A DNA's raw controls, by index, that are a quaternion input's w, which ControlRigState starts at 1
// where the rest start at 0: those of its solvers' poses' inputs, twists and swings. Read the DNA to
// RBFBehavior and TwistSwingBehavior at least; the cook gives a clip's absent controls these.
std::vector<std::size_t> QuaternionWControls(const dna::Reader &reader);

// One character's controls on a control rig, at a level, and what they last evaluated to. Every
// control starts at 0, but for a quaternion a solver or a twist reads (a joint's rotation from its
// neutral, MetaHuman's RBF poses' "default" being the identity), whose w starts at 1. Not for two
// threads at once.
class ControlRigState
{
  public:
	explicit ControlRigState(std::shared_ptr<const ControlRig> pRig);

	ControlRigState(const ControlRigState &) = delete;

	ControlRigState &operator=(const ControlRigState &) = delete;

	ControlRigState(ControlRigState &&) noexcept;

	ControlRigState &operator=(ControlRigState &&) noexcept;

	~ControlRigState();

	const ControlRig &Rig() const;

	// Not past ControlRig::Controls.
	void SetControl(std::size_t control, float value);

	float Control(std::size_t control) const;

	// Every control back to where it starts, a quaternion's w at 1 and the rest at 0.
	void ResetControls();

	// Clamped to the rig's coarsest level.
	void SetLevel(std::uint16_t level);

	std::uint16_t Level() const;

	// Evaluates the controls at the level into the joints, shape weights and map weights below, which
	// are the same to the bit for the same controls and level whatever other states evaluate, and
	// when. Allocates nothing.
	void Evaluate();

	// The joints the rig drives at the level, in joint order; at their neutral before the first
	// Evaluate.
	std::span<const DrivenJoint> Joints() const;

	// By ControlRig::Shapes and ControlRig::Maps, 0 for one not evaluated at the level; a map's weight
	// is from 0 to 1.
	std::span<const float> ShapeWeights() const;

	std::span<const float> MapWeights() const;

  private:
	struct Impl;

	std::unique_ptr<Impl> m_pImpl;
};

// A rig file as the resource manager holds it: the rig, shared with the states made from it, so a
// reload leaves them on the rig they were made for until they are made again.
struct ControlRigFile
{
	std::shared_ptr<const ControlRig> pRig;
};

// Registers the loader of ControlRigFile, read by ControlRig::Read on the I/O worker, with the resource
// manager. Once per manager.
void RegisterControlRigLoader(Resource::ResourceManager &resources);
} // namespace Jettison::Animation
