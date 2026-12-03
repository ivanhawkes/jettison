#include <jettison/animation/ControlRig.h>

#include <dna/BinaryStreamReader.h>
#include <riglogic/RigLogic.h>

#include <algorithm>
#include <array>
#include <format>
#include <stdexcept>
#include <utility>

#include <jettison/core/Assert.h>
#include <jettison/resource/ResourceManager.h>

namespace Jettison::Animation
{
namespace
{
// A joint's attributes in a DNA's joint groups: its translation, its rotation as Euler angles and its
// scale, three each.
constexpr std::size_t kDnaJointAttributes = 9;

// A joint's values in RigLogic's neutral values and outputs, its rotations asked as quaternions (x, y,
// z, w): translation, rotation and scale.
constexpr std::size_t kTranslationAt = 0;

constexpr std::size_t kRotationAt = 3;

constexpr std::size_t kScaleAt = 7;

constexpr std::size_t kJointValues = 10;

// A quaternion input's controls, x, y, z and then w.
constexpr std::size_t kQuaternionControls = 4;

constexpr std::size_t kQuaternionW = 3;

// What RigLogic follows of an enumeration's value, by its last.
constexpr auto kLastSolverType = static_cast<std::size_t>(dna::RBFSolverType::Interpolative);

constexpr auto kLastFunctionType = static_cast<std::size_t>(dna::RBFFunctionType::Quintic);

constexpr auto kLastDistanceMethod = static_cast<std::size_t>(dna::RBFDistanceMethod::TwistAngle);

constexpr auto kLastNormalizeMethod =
    static_cast<std::size_t>(dna::RBFNormalizeMethod::AlwaysNormalize);

constexpr auto kLastAutomaticRadius = static_cast<std::size_t>(dna::AutomaticRadius::Off);

constexpr auto kLastTwistAxis = static_cast<std::size_t>(dna::TwistAxis::Z);

constexpr auto kLastRotationSequence = static_cast<std::size_t>(dna::RotationSequence::zyx);

constexpr auto kLastTranslationRepresentation =
    static_cast<std::size_t>(dna::TranslationRepresentation::Vector);

constexpr auto kLastRotationRepresentation =
    static_cast<std::size_t>(dna::RotationRepresentation::Quaternion);

constexpr auto kLastScaleRepresentation = static_cast<std::size_t>(dna::ScaleRepresentation::Vector);


std::string Text(dna::StringView text)
{
	return {text.c_str(), text.size()};
}


template <typename T> bool Within(dna::ConstArrayView<T> indices, std::size_t count)
{
	return std::ranges::all_of(indices, [&](T index) { return std::size_t{index} < count; });
}


template <typename Enum> bool Known(Enum value, std::size_t last)
{
	return static_cast<std::size_t>(value) <= last;
}


// Throws naming path for what the DNA library read that RigLogic would follow out of its arrays,
// assert on, or take for a value it does not know (RigLogic's builders, OpenRigLogic 5.8, read
// 2026-12-03).
void CheckRig(const dna::BinaryStreamReader &reader, const std::string &path)
{
	const auto refuse = [&](std::string_view what)
	{
		return std::runtime_error(
		    std::format("{}: it is not a rig RigLogic can evaluate: {}", path, what));
	};
	// The library's own counts, so the loops over them count in the same type.
	const std::uint16_t levels = reader.getLODCount();
	const std::size_t raw = reader.getRawControlCount();
	const std::uint16_t joints = reader.getJointCount();
	const std::size_t poseControls = reader.getRBFPoseControlCount();
	const std::size_t inputs = raw + reader.getPSDCount() + poseControls;
	if (levels == 0)
		throw refuse("it has no level of detail");
	if (reader.getMLControlCount() != 0 || reader.getNeuralNetworkCount() != 0)
		throw refuse("it has machine-learned behaviour, which the engine does not load");
	if (!Known(reader.getRotationSequence(), kLastRotationSequence))
		throw refuse("its rotation order is not one RigLogic knows");
	if (reader.getNeutralJointTranslationXs().size() != joints ||
	    reader.getNeutralJointTranslationYs().size() != joints ||
	    reader.getNeutralJointTranslationZs().size() != joints ||
	    reader.getNeutralJointRotationXs().size() != joints ||
	    reader.getNeutralJointRotationYs().size() != joints ||
	    reader.getNeutralJointRotationZs().size() != joints)
		throw refuse("its neutral pose is not one a joint");
	for (std::uint16_t joint = 0; joint < joints; ++joint)
		if (!Known(reader.getJointTranslationRepresentation(joint), kLastTranslationRepresentation) ||
		    !Known(reader.getJointRotationRepresentation(joint), kLastRotationRepresentation) ||
		    !Known(reader.getJointScaleRepresentation(joint), kLastScaleRepresentation))
			throw refuse(std::format("joint {}'s representation is not one RigLogic knows", joint));

	// A mapping's rows apply in order, a level's count of them from the first. RigLogic evaluates no
	// shapes or maps where their levels are none (its BlendShapesFactory and AnimatedMapsFactory), as
	// in a body's DNA.
	const auto checkLevels = [&](dna::ConstArrayView<std::uint16_t> lods, std::size_t rows,
	                             std::string_view what, bool noneAllowed)
	{
		if (noneAllowed && lods.size() == 0)
			return;
		if (lods.size() != levels ||
		    !std::ranges::all_of(lods, [&](std::uint16_t row) { return row <= rows; }))
			throw refuse(std::format("its {}' levels are not one a level, each within its rows", what));
	};

	const auto guiFrom = reader.getGUIToRawInputIndices();
	const std::size_t guiRows = guiFrom.size();
	if (!Within(guiFrom, reader.getGUIControlCount()) ||
	    !Within(reader.getGUIToRawOutputIndices(), raw) ||
	    reader.getGUIToRawOutputIndices().size() != guiRows ||
	    reader.getGUIToRawFromValues().size() != guiRows ||
	    reader.getGUIToRawToValues().size() != guiRows ||
	    reader.getGUIToRawSlopeValues().size() != guiRows ||
	    reader.getGUIToRawCutValues().size() != guiRows)
		throw refuse("its GUI controls' mapping to raw controls");

	const auto psdRows = reader.getPSDRowIndices();
	if (reader.getPSDColumnIndices().size() != psdRows.size() ||
	    reader.getPSDValues().size() != psdRows.size() ||
	    !std::ranges::all_of(
	        psdRows,
	        [&](std::uint16_t row) { return row >= raw && row < raw + reader.getPSDCount(); }) ||
	    !Within(reader.getPSDColumnIndices(), inputs))
		throw refuse("its corrective (PSD) controls' mapping");

	for (std::uint16_t group = 0; group < reader.getJointGroupCount(); ++group)
	{
		const auto in = reader.getJointGroupInputIndices(group);
		const auto out = reader.getJointGroupOutputIndices(group);
		if (!Within(in, inputs) || !Within(out, joints * kDnaJointAttributes) ||
		    reader.getJointGroupValues(group).size() != in.size() * out.size() ||
		    !Within(reader.getJointGroupJointIndices(group), joints))
			throw refuse(std::format("joint group {}'s indices or values", group));
		checkLevels(
		    reader.getJointGroupLODs(group), out.size(), std::format("joint group {}", group), false);
	}

	const auto shapesIn = reader.getBlendShapeChannelInputIndices();
	if (!Within(shapesIn, inputs) ||
	    !Within(reader.getBlendShapeChannelOutputIndices(), reader.getBlendShapeChannelCount()) ||
	    reader.getBlendShapeChannelOutputIndices().size() != shapesIn.size())
		throw refuse("its blend shape channels' mapping");
	checkLevels(reader.getBlendShapeChannelLODs(), shapesIn.size(), "blend shape channels", true);

	const auto mapsIn = reader.getAnimatedMapInputIndices();
	if (!Within(mapsIn, inputs) ||
	    !Within(reader.getAnimatedMapOutputIndices(), reader.getAnimatedMapCount()) ||
	    reader.getAnimatedMapOutputIndices().size() != mapsIn.size() ||
	    reader.getAnimatedMapFromValues().size() != mapsIn.size() ||
	    reader.getAnimatedMapToValues().size() != mapsIn.size() ||
	    reader.getAnimatedMapSlopeValues().size() != mapsIn.size() ||
	    reader.getAnimatedMapCutValues().size() != mapsIn.size())
		throw refuse("its animated maps' mapping");
	checkLevels(reader.getAnimatedMapLODs(), mapsIn.size(), "animated maps", true);

	const std::uint16_t poses = reader.getRBFPoseCount();
	const std::uint16_t solvers = reader.getRBFSolverCount();
	for (std::uint16_t level = 0; level < levels && solvers > 0; ++level)
		if (!Within(reader.getRBFSolverIndicesForLOD(level), solvers))
			throw refuse(std::format("level {}'s RBF solvers", level));
	for (std::uint16_t solver = 0; solver < solvers; ++solver)
	{
		const auto controls = reader.getRBFSolverRawControlIndices(solver);
		const auto solverPoses = reader.getRBFSolverPoseIndices(solver);
		if (!Within(solverPoses, poses) ||
		    reader.getRBFSolverRawControlValues(solver).size() !=
		        controls.size() * solverPoses.size() ||
		    !Known(reader.getRBFSolverType(solver), kLastSolverType) ||
		    !Known(reader.getRBFSolverFunctionType(solver), kLastFunctionType) ||
		    !Known(reader.getRBFSolverDistanceMethod(solver), kLastDistanceMethod) ||
		    !Known(reader.getRBFSolverNormalizeMethod(solver), kLastNormalizeMethod) ||
		    !Known(reader.getRBFSolverAutomaticRadius(solver), kLastAutomaticRadius) ||
		    !Known(reader.getRBFSolverTwistAxis(solver), kLastTwistAxis))
			throw refuse(std::format("RBF solver {}'s inputs, poses or settings", solver));
	}
	for (std::uint16_t pose = 0; pose < poses; ++pose)
	{
		const auto out = reader.getRBFPoseOutputControlIndices(pose);
		if (!Within(out, inputs) || reader.getRBFPoseOutputControlWeights(pose).size() != out.size() ||
		    !Within(reader.getRBFPoseInputControlIndices(pose), inputs))
			throw refuse(std::format("RBF pose {}'s controls", pose));
	}

	// The quaternion inputs' counts and indices are the shared check's, run first.
	if (const auto problem = QuaternionInputsProblem(reader))
		throw refuse(*problem);
	const auto checkTwist = [&](dna::ConstArrayView<std::uint16_t> out, std::size_t weights,
	                            dna::TwistAxis axis, std::string_view what)
	{
		if (!Within(out, joints) || weights != out.size() || !Known(axis, kLastTwistAxis))
			throw refuse(what);
	};
	for (std::uint16_t twist = 0; twist < reader.getTwistCount(); ++twist)
		checkTwist(
		    reader.getTwistOutputJointIndices(twist), reader.getTwistBlendWeights(twist).size(),
		    reader.getTwistSetupTwistAxis(twist), std::format("twist {}'s inputs or joints", twist));
	for (std::uint16_t swing = 0; swing < reader.getSwingCount(); ++swing)
		checkTwist(
		    reader.getSwingOutputJointIndices(swing), reader.getSwingBlendWeights(swing).size(),
		    reader.getSwingSetupTwistAxis(swing), std::format("swing {}'s inputs or joints", swing));
}


std::vector<std::string> Names(std::size_t count, auto name)
{
	std::vector<std::string> names;
	names.reserve(count);
	for (std::size_t index = 0; index < count; ++index)
		names.push_back(Text(name(static_cast<std::uint16_t>(index))));
	return names;
}


glm::vec3 Vector(const float *pValues)
{
	return {pValues[0], pValues[1], pValues[2]};
}


glm::quat Quaternion(const float *pValues)
{
	return {pValues[kQuaternionW], pValues[0], pValues[1], pValues[2]};
}


// ControlRig::QuaternionInputs, from the DNA, its names and RigLogic's neutral joint values. Throws
// naming path and the control for an input whose controls do not name a joint of the rig, which would
// otherwise hold at the identity whatever the pose.
std::vector<QuaternionInput> QuaternionInputsOf(
    const dna::Reader &reader, const std::vector<std::string> &controlNames,
    const std::vector<std::string> &joints, rl4::ConstArrayView<float> neutral, const std::string &path)
{
	std::vector<std::array<std::size_t, kQuaternionControls>> read;
	const auto add = [&](dna::ConstArrayView<std::uint16_t> controls)
	{
		for (std::size_t at = 0; at + kQuaternionControls <= controls.size(); at += kQuaternionControls)
		{
			const std::array<std::size_t, kQuaternionControls> input{
			    controls[at], controls[at + 1], controls[at + 2], controls[at + 3]};
			if (std::ranges::find(read, input) == read.end())
				read.push_back(input);
		}
	};
	for (std::uint16_t solver = 0; solver < reader.getRBFSolverCount(); ++solver)
		add(reader.getRBFSolverRawControlIndices(solver));
	for (std::uint16_t twist = 0; twist < reader.getTwistCount(); ++twist)
		add(reader.getTwistInputControlIndices(twist));
	for (std::uint16_t swing = 0; swing < reader.getSwingCount(); ++swing)
		add(reader.getSwingInputControlIndices(swing));

	constexpr std::array<std::string_view, kQuaternionControls> kComponents{".qx", ".qy", ".qz", ".qw"};
	std::vector<QuaternionInput> inputs;
	for (const auto &controls : read)
	{
		const std::string_view first = controlNames[controls[0]];
		const std::string_view joint = first.substr(0, first.rfind('.'));
		std::string_view unnamed;
		for (std::size_t component = 0; component < kQuaternionControls && unnamed.empty(); ++component)
		{
			const std::string_view name = controlNames[controls[component]];
			if (!name.starts_with(joint) || name.substr(joint.size()) != kComponents[component])
				unnamed = name;
		}
		const auto found = std::ranges::find(joints, joint);
		if (unnamed.empty() && found == joints.end())
			unnamed = first;
		if (!unnamed.empty())
			throw std::runtime_error(
			    std::format(
			        "{}: it is not a rig RigLogic can evaluate: the quaternion input {} does not name "
			        "a "
			        "joint of the rig as <joint>.qx to <joint>.qw",
			        path, unnamed));
		const auto index = static_cast<std::size_t>(found - joints.begin());
		inputs.push_back(
		    {controls, index, Quaternion(neutral.data() + index * kJointValues + kRotationAt)});
	}
	return inputs;
}
} // namespace


std::optional<std::string> QuaternionInputsProblem(const dna::Reader &reader)
{
	const std::size_t raw = reader.getRawControlCount();
	for (std::uint16_t solver = 0; solver < reader.getRBFSolverCount(); ++solver)
	{
		const auto controls = reader.getRBFSolverRawControlIndices(solver);
		if (controls.size() == 0 || controls.size() % kQuaternionControls != 0 ||
		    !Within(controls, raw))
			return std::format("RBF solver {}'s inputs are not quaternions of raw controls", solver);
	}
	for (std::uint16_t twist = 0; twist < reader.getTwistCount(); ++twist)
	{
		const auto in = reader.getTwistInputControlIndices(twist);
		if (in.size() != kQuaternionControls || !Within(in, raw))
			return std::format("twist {}'s inputs are not a quaternion of raw controls", twist);
	}
	for (std::uint16_t swing = 0; swing < reader.getSwingCount(); ++swing)
	{
		const auto in = reader.getSwingInputControlIndices(swing);
		if (in.size() != kQuaternionControls || !Within(in, raw))
			return std::format("swing {}'s inputs are not a quaternion of raw controls", swing);
	}
	return std::nullopt;
}


std::vector<std::size_t> QuaternionWControls(const dna::Reader &reader)
{
	std::vector<std::size_t> controlWs;
	for (std::uint16_t solver = 0; solver < reader.getRBFSolverCount(); ++solver)
	{
		const auto controls = reader.getRBFSolverRawControlIndices(solver);
		for (std::size_t at = kQuaternionW; at < controls.size(); at += kQuaternionControls)
			controlWs.push_back(controls[at]);
	}
	for (std::uint16_t twist = 0; twist < reader.getTwistCount(); ++twist)
		controlWs.push_back(reader.getTwistInputControlIndices(twist)[kQuaternionW]);
	for (std::uint16_t swing = 0; swing < reader.getSwingCount(); ++swing)
		controlWs.push_back(reader.getSwingInputControlIndices(swing)[kQuaternionW]);
	return controlWs;
}


struct ControlRig::Impl
{
	pma::ScopedPtr<rl4::RigLogic> pRigLogic;
	std::vector<std::string> controls;
	std::vector<std::string> joints;
	std::vector<std::string> shapes;
	std::vector<std::string> maps;

	// Each level's driven joints, in joint order.
	std::vector<std::vector<std::size_t>> drivenJoints;

	// The raw controls that are a quaternion input's w, which start at 1.
	std::vector<std::size_t> quaternionWs;

	std::vector<QuaternionInput> quaternionInputs;
};


std::shared_ptr<const ControlRig> ControlRig::Read(
    std::span<const std::byte> bytes, const std::string &path)
{
	auto pStream = pma::makeScoped<trio::MemoryStream>(bytes.size());
	pStream->write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
	pStream->seek(0);

	// The behaviour and what it needs, without geometry, which the cook writes none of; a joint's
	// representations are joint behaviour metadata's.
	dna::Configuration config;
	config.layer = dna::DataLayer::RBFBehavior | dna::DataLayer::TwistSwingBehavior |
	               dna::DataLayer::JointBehaviorMetadata | dna::DataLayer::MachineLearnedBehavior;
	config.unknownLayerPolicy = dna::UnknownLayerPolicy::Ignore;
	auto pReader = pma::makeScoped<dna::BinaryStreamReader>(pStream.get(), config);
	pReader->read();
	if (!dna::Status::isOk())
		throw std::runtime_error(
		    std::format("{}: it is not a DNA the library reads: {}", path, dna::Status::get().message));
	CheckRig(*pReader, path);

	// Scalar and in floats, so a state's results do not hang on the CPU; its rotations as quaternions,
	// which compose with the neutral's without an Euler order.
	rl4::Configuration rigConfig;
	rigConfig.calculationType = rl4::CalculationType::Scalar;
	rigConfig.floatingPointType = rl4::FloatingPointType::Float;
	rigConfig.loadMachineLearnedBehavior = false;
	rigConfig.rotationType = rl4::RotationType::Quaternions;

	auto pImpl = std::make_unique<Impl>();
	pImpl->pRigLogic = pma::makeScoped<rl4::RigLogic>(pReader.get(), rigConfig);
	if (!pImpl->pRigLogic || !dna::Status::isOk())
		throw std::runtime_error(
		    std::format("{}: RigLogic did not take it: {}", path, dna::Status::get().message));
	const dna::BinaryStreamReader &reader = *pReader;
	pImpl->controls = Names(
	    reader.getRawControlCount(), [&](std::uint16_t at) { return reader.getRawControlName(at); });
	pImpl->joints =
	    Names(reader.getJointCount(), [&](std::uint16_t at) { return reader.getJointName(at); });
	pImpl->shapes = Names(
	    reader.getBlendShapeChannelCount(),
	    [&](std::uint16_t at) { return reader.getBlendShapeChannelName(at); });
	pImpl->maps = Names(
	    reader.getAnimatedMapCount(), [&](std::uint16_t at) { return reader.getAnimatedMapName(at); });

	const rl4::RigLogic &rigLogic = *pImpl->pRigLogic;
	if (rigLogic.getNeutralJointValues().size() != pImpl->joints.size() * kJointValues)
		throw std::runtime_error(
		    std::format("{}: RigLogic's neutral pose is not ten values a joint", path));
	for (std::uint16_t level = 0; level < rigLogic.getLODCount(); ++level)
	{
		std::vector<std::size_t> driven;
		for (const std::uint16_t attribute : rigLogic.getJointVariableAttributeIndices(level))
			driven.push_back(attribute / kJointValues);
		std::ranges::sort(driven);
		const auto [first, last] = std::ranges::unique(driven);
		driven.erase(first, last);
		if (!driven.empty() && driven.back() >= pImpl->joints.size())
			throw std::runtime_error(std::format("{}: RigLogic drives a joint past the DNA's", path));
		pImpl->drivenJoints.push_back(std::move(driven));
	}

	pImpl->quaternionWs = QuaternionWControls(reader);
	pImpl->quaternionInputs = QuaternionInputsOf(
	    reader, pImpl->controls, pImpl->joints, rigLogic.getNeutralJointValues(), path);
	return std::shared_ptr<const ControlRig>{new ControlRig{std::move(pImpl)}};
}


ControlRig::ControlRig(std::unique_ptr<Impl> pImpl) : m_pImpl{std::move(pImpl)}
{
}


ControlRig::~ControlRig() = default;


const std::vector<std::string> &ControlRig::Controls() const
{
	return m_pImpl->controls;
}


const std::vector<std::string> &ControlRig::Joints() const
{
	return m_pImpl->joints;
}


const std::vector<std::string> &ControlRig::Shapes() const
{
	return m_pImpl->shapes;
}


const std::vector<std::string> &ControlRig::Maps() const
{
	return m_pImpl->maps;
}


std::uint16_t ControlRig::LevelCount() const
{
	return m_pImpl->pRigLogic->getLODCount();
}


const std::vector<QuaternionInput> &ControlRig::QuaternionInputs() const
{
	return m_pImpl->quaternionInputs;
}


std::optional<std::size_t> ControlRig::FindControl(std::string_view name) const
{
	const auto found = std::ranges::find(m_pImpl->controls, name);
	if (found == m_pImpl->controls.end())
		return std::nullopt;
	return static_cast<std::size_t>(found - m_pImpl->controls.begin());
}


struct ControlRigState::Impl
{
	std::shared_ptr<const ControlRig> pRig;
	pma::ScopedPtr<rl4::RigInstance> pInstance;
	std::vector<DrivenJoint> joints;

	// The weights of shapes or maps RigLogic does not evaluate, as many as the rig has.
	std::vector<float> zeros;
};


ControlRigState::ControlRigState(std::shared_ptr<const ControlRig> pRig)
    : m_pImpl{std::make_unique<Impl>()}
{
	JETTISON_VERIFY(pRig != nullptr);
	m_pImpl->pRig = std::move(pRig);
	const ControlRig::Impl &rig = *m_pImpl->pRig->m_pImpl;
	m_pImpl->pInstance = pma::makeScoped<rl4::RigInstance>(rig.pRigLogic.get());
	m_pImpl->zeros.assign(std::max(rig.shapes.size(), rig.maps.size()), 0.0f);
	ResetControls();
	SetLevel(0);
}


ControlRigState::ControlRigState(ControlRigState &&) noexcept = default;


ControlRigState &ControlRigState::operator=(ControlRigState &&) noexcept = default;


ControlRigState::~ControlRigState() = default;


const ControlRig &ControlRigState::Rig() const
{
	return *m_pImpl->pRig;
}


void ControlRigState::SetControl(std::size_t control, float value)
{
	JETTISON_ASSERT(control < m_pImpl->pRig->Controls().size());
	m_pImpl->pInstance->setRawControl(static_cast<std::uint16_t>(control), value);
}


float ControlRigState::Control(std::size_t control) const
{
	JETTISON_ASSERT(control < m_pImpl->pRig->Controls().size());
	return m_pImpl->pInstance->getRawControl(static_cast<std::uint16_t>(control));
}


void ControlRigState::ResetControls()
{
	const ControlRig::Impl &rig = *m_pImpl->pRig->m_pImpl;
	for (std::size_t control = 0; control < rig.controls.size(); ++control)
		m_pImpl->pInstance->setRawControl(static_cast<std::uint16_t>(control), 0.0f);
	for (const std::size_t control : rig.quaternionWs)
		m_pImpl->pInstance->setRawControl(static_cast<std::uint16_t>(control), 1.0f);
}


void ControlRigState::SetLevel(std::uint16_t level)
{
	const ControlRig::Impl &rig = *m_pImpl->pRig->m_pImpl;
	level = std::min<std::uint16_t>(level, static_cast<std::uint16_t>(rig.drivenJoints.size() - 1));
	m_pImpl->pInstance->setLOD(level);

	// At their neutral until evaluated, as RigLogic's outputs are zero deltas until then.
	const rl4::ConstArrayView<float> neutral = rig.pRigLogic->getNeutralJointValues();
	m_pImpl->joints.clear();
	for (const std::size_t joint : rig.drivenJoints[level])
	{
		const float *pNeutral = neutral.data() + joint * kJointValues;
		m_pImpl->joints.push_back(
		    {joint, Vector(pNeutral + kTranslationAt), Quaternion(pNeutral + kRotationAt),
		     Vector(pNeutral + kScaleAt)});
	}
}


std::uint16_t ControlRigState::Level() const
{
	return m_pImpl->pInstance->getLOD();
}


void ControlRigState::Evaluate()
{
	const rl4::RigLogic &rigLogic = *m_pImpl->pRig->m_pImpl->pRigLogic;
	rigLogic.calculate(m_pImpl->pInstance.get());
	const rl4::ConstArrayView<float> neutral = rigLogic.getNeutralJointValues();
	const rl4::ConstArrayView<float> delta = m_pImpl->pInstance->getJointOutputs();
	for (DrivenJoint &joint : m_pImpl->joints)
	{
		const float *pNeutral = neutral.data() + joint.joint * kJointValues;
		const float *pDelta = delta.data() + joint.joint * kJointValues;
		joint.translation = Vector(pNeutral + kTranslationAt) + Vector(pDelta + kTranslationAt);
		joint.scale = Vector(pNeutral + kScaleAt) + Vector(pDelta + kScaleAt);
		joint.rotation =
		    glm::normalize(Quaternion(pNeutral + kRotationAt) * Quaternion(pDelta + kRotationAt));
	}
}


std::span<const DrivenJoint> ControlRigState::Joints() const
{
	return m_pImpl->joints;
}


std::span<const float> ControlRigState::ShapeWeights() const
{
	const rl4::ConstArrayView<float> weights = m_pImpl->pInstance->getBlendShapeOutputs();
	const std::size_t shapes = m_pImpl->pRig->Shapes().size();
	if (weights.size() != shapes)
		return {m_pImpl->zeros.data(), shapes};
	return {weights.data(), weights.size()};
}


std::span<const float> ControlRigState::MapWeights() const
{
	const rl4::ConstArrayView<float> weights = m_pImpl->pInstance->getAnimatedMapOutputs();
	const std::size_t maps = m_pImpl->pRig->Maps().size();
	if (weights.size() != maps)
		return {m_pImpl->zeros.data(), maps};
	return {weights.data(), weights.size()};
}


void RegisterControlRigLoader(Resource::ResourceManager &resources)
{
	resources.RegisterLoader(
	    Resource::Loader<ControlRigFile>{
	        [](std::span<const std::byte> bytes, std::string_view path)
	        { return std::make_unique<ControlRigFile>(ControlRig::Read(bytes, std::string{path})); },
	        {},
	        {}});
}
} // namespace Jettison::Animation
