#include <jettison/physics/Components.h>

#include <jettison/physics/Character.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/Joint.h>
#include <jettison/physics/Keepers.h>
#include <jettison/physics/Layer.h>
#include <jettison/physics/Parts.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Shape.h>
#include <jettison/physics/Wheels.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Binary.h>
#include <jettison/sim/Snapshot.h>

#include <string>
#include <string_view>
#include <utility>

namespace Jettison::Physics
{
const Serialise::Migrations<Serialise::BinaryRecord> &Body::Migrations()
{
	static const Serialise::Migrations<Serialise::BinaryRecord> migrations{"Physics.Body", {2}};
	return migrations;
}


void RegisterTypes()
{
	// The tables are global, and a process may hold more than one world.
	static const bool registered = []
	{
		using namespace Reflect;
		Sim::RegisterTypes();
		RegisterEnum<BodyKind>("Physics.BodyKind")
		    .Value<BodyKind::Static>("Static")
		    .Value<BodyKind::Kinematic>("Kinematic")
		    .Value<BodyKind::Dynamic>("Dynamic")
		    .Value<BodyKind::Character>("Character");
		RegisterType<Body>("Physics.Body")
		    .Field<&Body::kind>("kind", Attribute::Saved)
		    .Field<&Body::shape>("shape", Attribute::Saved)
		    .Field<&Body::mass>("mass", Attribute::Saved)
		    .Field<&Body::friction>("friction", Attribute::Saved)
		    .Field<&Body::restitution>("restitution", Attribute::Saved)
		    .Field<&Body::linearDamping>("linearDamping", Attribute::Saved)
		    .Field<&Body::angularDamping>("angularDamping", Attribute::Saved)
		    .Field<&Body::continuous>("continuous", Attribute::Saved)
		    .Field<&Body::sensor>("sensor", Attribute::Saved)
		    .Field<&Body::layer>("layer", Attribute::Saved)
		    .Field<&Body::group>("group", Attribute::Saved);
		RegisterType<Velocity>("Physics.Velocity")
		    .Field<&Velocity::linear>("linear", Attribute::Saved)
		    .Field<&Velocity::angular>("angular", Attribute::Saved);
		RegisterType<OnRails>("Physics.OnRails")
		    .Field<&OnRails::body>("body", Attribute::Saved)
		    .Field<&OnRails::offset>("offset", Attribute::Saved)
		    .Field<&OnRails::turn>("turn", Attribute::Saved);
		RegisterType<LocalFrame>("Physics.LocalFrame")
		    .Field<&LocalFrame::body>("body", Attribute::Saved);
		RegisterType<RunTimeFrame>("Physics.RunTimeFrame")
		    .Field<&RunTimeFrame::frame>("frame", Attribute::Saved)
		    .Field<&RunTimeFrame::revision>("revision", Attribute::Saved);

		RegisterType<Piece>("Physics.Piece").Field<&Piece::held>("held", Attribute::Saved);
		RegisterType<Keeper>("Physics.Keeper")
		    .Field<&Keeper::near>("near", Attribute::Saved)
		    .Field<&Keeper::far>("far", Attribute::Saved);
		RegisterType<Stopped>("Physics.Stopped")
		    .Field<&Stopped::velocity>("velocity", Attribute::Saved)
		    .Field<&Stopped::asleep>("asleep", Attribute::Saved)
		    .Field<&Stopped::with>("with", Attribute::Saved)
		    .Field<&Stopped::going>("going", Attribute::Saved);
		RegisterType<Handling>("Physics.Handling")
		    .Field<&Handling::forward>("forward", Attribute::Saved)
		    .Field<&Handling::reverse>("reverse", Attribute::Saved)
		    .Field<&Handling::lateral>("lateral", Attribute::Saved)
		    .Field<&Handling::vertical>("vertical", Attribute::Saved)
		    .Field<&Handling::angularAcceleration>("angularAcceleration", Attribute::Saved)
		    .Field<&Handling::maxSpeed>("maxSpeed", Attribute::Saved)
		    .Field<&Handling::maxAngularRate>("maxAngularRate", Attribute::Saved);
		RegisterType<FlightControls>("Physics.FlightControls")
		    .Field<&FlightControls::linear>("linear", Attribute::Saved)
		    .Field<&FlightControls::angular>("angular", Attribute::Saved)
		    .Field<&FlightControls::assist>("assist", Attribute::Saved)
		    .Field<&FlightControls::reference>("reference", Attribute::Saved);
		RegisterType<SetFlightControls>("Physics.SetFlightControls")
		    .Field<&SetFlightControls::sender>("sender", Attribute::Saved)
		    .Field<&SetFlightControls::vehicle>("vehicle", Attribute::Saved)
		    .Field<&SetFlightControls::controls>("controls", Attribute::Saved);
		RegisterEnum<Reason>("Physics.Reason")
		    .Value<Reason::NotAtHelm>("not_at_helm")
		    .Value<Reason::NotController>("not_controller")
		    .Value<Reason::NotAVelocity>("not_a_velocity")
		    .Value<Reason::NoSuchPart>("no_such_part")
		    .Value<Reason::NotAPosition>("not_a_position")
		    .Value<Reason::NoMotor>("no_motor")
		    .Value<Reason::NotAnAim>("not_an_aim");
		RegisterType<FlightControlsRefused>("Physics.FlightControlsRefused")
		    .Field<&FlightControlsRefused::sender>("sender", Attribute::Saved)
		    .Field<&FlightControlsRefused::vehicle>("vehicle", Attribute::Saved)
		    .Field<&FlightControlsRefused::reason>("reason", Attribute::Saved);

		RegisterType<Character>("Physics.Character")
		    .Field<&Character::maxSlope>("maxSlope", Attribute::Saved)
		    .Field<&Character::stepHeight>("stepHeight", Attribute::Saved)
		    .Field<&Character::maxStrength>("maxStrength", Attribute::Saved)
		    .Field<&Character::gridColumns>("gridColumns", Attribute::Saved)
		    .Field<&Character::gridRows>("gridRows", Attribute::Saved)
		    .Field<&Character::gridSpacing>("gridSpacing", Attribute::Saved);
		RegisterType<CharacterControls>("Physics.CharacterControls")
		    .Field<&CharacterControls::velocity>("velocity", Attribute::Saved);
		RegisterType<SetCharacterControls>("Physics.SetCharacterControls")
		    .Field<&SetCharacterControls::sender>("sender", Attribute::Saved)
		    .Field<&SetCharacterControls::character>("character", Attribute::Saved)
		    .Field<&SetCharacterControls::controls>("controls", Attribute::Saved);
		RegisterType<CharacterControlsRefused>("Physics.CharacterControlsRefused")
		    .Field<&CharacterControlsRefused::sender>("sender", Attribute::Saved)
		    .Field<&CharacterControlsRefused::character>("character", Attribute::Saved)
		    .Field<&CharacterControlsRefused::reason>("reason", Attribute::Saved);
		RegisterEnum<GroundState>("Physics.GroundState")
		    .Value<GroundState::OnGround>("OnGround")
		    .Value<GroundState::OnSteepGround>("OnSteepGround")
		    .Value<GroundState::NotSupported>("NotSupported")
		    .Value<GroundState::InAir>("InAir");
		RegisterType<CharacterState>("Physics.CharacterState")
		    .Field<&CharacterState::ground>("ground", Attribute::Saved)
		    .Field<&CharacterState::groundEntity>("groundEntity", Attribute::Saved)
		    .Field<&CharacterState::groundNormal>("groundNormal", Attribute::Saved)
		    .Field<&CharacterState::groundVelocity>("groundVelocity", Attribute::Saved)
		    .Field<&CharacterState::locomotion>("locomotion", Attribute::Saved);

		RegisterEnum<JointKind>("Physics.JointKind")
		    .Value<JointKind::Fixed>("Fixed")
		    .Value<JointKind::Hinge>("Hinge")
		    .Value<JointKind::Slider>("Slider")
		    .Value<JointKind::Distance>("Distance");
		RegisterType<JointEnd>("Physics.JointEnd")
		    .Field<&JointEnd::body>("body", Attribute::Saved)
		    .Field<&JointEnd::at>("at", Attribute::Saved)
		    .Field<&JointEnd::turn>("turn", Attribute::Saved);
		RegisterType<JointSpring>("Physics.JointSpring")
		    .Field<&JointSpring::frequency>("frequency", Attribute::Saved)
		    .Field<&JointSpring::damping>("damping", Attribute::Saved);
		RegisterType<JointLimits>("Physics.JointLimits")
		    .Field<&JointLimits::min>("min", Attribute::Saved)
		    .Field<&JointLimits::max>("max", Attribute::Saved)
		    .Field<&JointLimits::spring>("spring", Attribute::Saved);
		RegisterType<JointMotor>("Physics.JointMotor")
		    .Field<&JointMotor::maxLoad>("maxLoad", Attribute::Saved)
		    .Field<&JointMotor::spring>("spring", Attribute::Saved);
		RegisterType<Joint>("Physics.Joint")
		    .Field<&Joint::kind>("kind", Attribute::Saved)
		    .Field<&Joint::first>("first", Attribute::Saved)
		    .Field<&Joint::second>("second", Attribute::Saved)
		    .Field<&Joint::limits>("limits", Attribute::Saved)
		    .Field<&Joint::motor>("motor", Attribute::Saved)
		    .Field<&Joint::breakForce>("breakForce", Attribute::Saved)
		    .Field<&Joint::breakTorque>("breakTorque", Attribute::Saved)
		    .Field<&Joint::collide>("collide", Attribute::Saved);
		RegisterEnum<JointAim>("Physics.JointAim")
		    .Value<JointAim::Off>("Off")
		    .Value<JointAim::Velocity>("Velocity")
		    .Value<JointAim::Position>("Position");
		RegisterType<JointDrive>("Physics.JointDrive")
		    .Field<&JointDrive::aim>("aim", Attribute::Saved)
		    .Field<&JointDrive::target>("target", Attribute::Saved);
		RegisterType<DriveJoint>("Physics.DriveJoint")
		    .Field<&DriveJoint::sender>("sender", Attribute::Saved)
		    .Field<&DriveJoint::joint>("joint", Attribute::Saved)
		    .Field<&DriveJoint::drive>("drive", Attribute::Saved);
		RegisterType<DriveJointRefused>("Physics.DriveJointRefused")
		    .Field<&DriveJointRefused::sender>("sender", Attribute::Saved)
		    .Field<&DriveJointRefused::joint>("joint", Attribute::Saved)
		    .Field<&DriveJointRefused::reason>("reason", Attribute::Saved);
		RegisterEnum<JointBreak>("Physics.JointBreak")
		    .Value<JointBreak::Load>("Load")
		    .Value<JointBreak::EndGone>("EndGone")
		    .Value<JointBreak::Parted>("Parted");
		RegisterType<JointBroken>("Physics.JointBroken")
		    .Field<&JointBroken::joint>("joint", Attribute::Saved)
		    .Field<&JointBroken::first>("first", Attribute::Saved)
		    .Field<&JointBroken::second>("second", Attribute::Saved)
		    .Field<&JointBroken::reason>("reason", Attribute::Saved)
		    .Field<&JointBroken::force>("force", Attribute::Saved)
		    .Field<&JointBroken::torque>("torque", Attribute::Saved);

		RegisterEnum<ContactPhase>("Physics.ContactPhase")
		    .Value<ContactPhase::Began>("Began")
		    .Value<ContactPhase::Ended>("Ended");
		RegisterType<ContactEvent>("Physics.ContactEvent")
		    .Field<&ContactEvent::phase>("phase", Attribute::Saved)
		    .Field<&ContactEvent::first>("first", Attribute::Saved)
		    .Field<&ContactEvent::second>("second", Attribute::Saved)
		    .Field<&ContactEvent::sensor>("sensor", Attribute::Saved)
		    .Field<&ContactEvent::point>("point", Attribute::Saved)
		    .Field<&ContactEvent::normal>("normal", Attribute::Saved)
		    .Field<&ContactEvent::speed>("speed", Attribute::Saved);
		RegisterType<Pick>("Physics.Pick")
		    .Field<&Pick::sender>("sender", Attribute::Saved)
		    .Field<&Pick::request>("request", Attribute::Saved)
		    .Field<&Pick::frame>("frame", Attribute::Saved)
		    .Field<&Pick::origin>("origin", Attribute::Saved)
		    .Field<&Pick::direction>("direction", Attribute::Saved)
		    .Field<&Pick::maxDistance>("maxDistance", Attribute::Saved)
		    .Field<&Pick::time>("time", Attribute::Saved)
		    .Field<&Pick::ignore>("ignore", Attribute::Saved);
		RegisterType<Picked>("Physics.Picked")
		    .Field<&Picked::sender>("sender", Attribute::Saved)
		    .Field<&Picked::request>("request", Attribute::Saved)
		    .Field<&Picked::entity>("entity", Attribute::Saved)
		    .Field<&Picked::distance>("distance", Attribute::Saved)
		    .Field<&Picked::point>("point", Attribute::Saved)
		    .Field<&Picked::normal>("normal", Attribute::Saved);

		RegisterEnum<ShapeKind>("Physics.ShapeKind")
		    .Value<ShapeKind::Box>("Box")
		    .Value<ShapeKind::Sphere>("Sphere")
		    .Value<ShapeKind::Capsule>("Capsule")
		    .Value<ShapeKind::Cylinder>("Cylinder")
		    .Value<ShapeKind::ConvexHull>("ConvexHull")
		    .Value<ShapeKind::Mesh>("Mesh")
		    .Value<ShapeKind::Compound>("Compound")
		    .Value<ShapeKind::HeightField>("HeightField");
		constexpr Attribute kDefined = Attribute::Saved;
		RegisterType<HeightField>("Physics.HeightField")
		    .Field<&HeightField::samples>("samples", kDefined)
		    .Field<&HeightField::spacing>("spacing", kDefined)
		    .Field<&HeightField::lowest>("lowest", kDefined)
		    .Field<&HeightField::highest>("highest", kDefined)
		    .Field<&HeightField::heights>("heights", kDefined)
		    .Field<&HeightField::surfaces>("surfaces", kDefined)
		    .Field<&HeightField::squares>("squares", kDefined)
		    .Field<&HeightField::holes>("holes", kDefined);
		RegisterType<BuiltShape>("Physics.BuiltShape")
		    .Field<&BuiltShape::jolt>("jolt", kDefined)
		    .Field<&BuiltShape::bytes>("bytes", kDefined);
		RegisterType<ShapeDefinition>("Physics.Shape")
		    .Field<&ShapeDefinition::kind>("kind", kDefined)
		    .Field<&ShapeDefinition::offset>("offset", kDefined)
		    .Field<&ShapeDefinition::turn>("turn", kDefined)
		    .Field<&ShapeDefinition::halfExtents>("halfExtents", kDefined)
		    .Field<&ShapeDefinition::radius>("radius", kDefined)
		    .Field<&ShapeDefinition::halfHeight>("halfHeight", kDefined)
		    .Field<&ShapeDefinition::points>("points", kDefined)
		    .Field<&ShapeDefinition::vertices>("vertices", kDefined)
		    .Field<&ShapeDefinition::indices>("indices", kDefined)
		    .Field<&ShapeDefinition::parts>("parts", kDefined)
		    .Field<&ShapeDefinition::heightField>("heightField", kDefined)
		    .Field<&ShapeDefinition::surface>("surface", kDefined)
		    .Field<&ShapeDefinition::built>("built", kDefined);
		RegisterType<LayerDefinition>("Physics.Layer")
		    .Field<&LayerDefinition::meets>("meets", kDefined)
		    .Field<&LayerDefinition::steeredRound>("steeredRound", kDefined);

		RegisterType<PartDefinition>("Physics.PartDefinition")
		    .Field<&PartDefinition::name>("name", kDefined)
		    .Field<&PartDefinition::seconds>("seconds", kDefined)
		    .Field<&PartDefinition::shapes>("shapes", kDefined);
		RegisterType<PartsDefinition>("Physics.PartsDefinition")
		    .Field<&PartsDefinition::shape>("shape", kDefined)
		    .Field<&PartsDefinition::parts>("parts", kDefined);
		RegisterType<Part>("Physics.Part")
		    .Field<&Part::name>("name", Attribute::Saved)
		    .Field<&Part::position>("position", Attribute::Saved)
		    .Field<&Part::target>("target", Attribute::Saved);
		RegisterType<Parts>("Physics.Parts")
		    .Field<&Parts::definition>("definition", Attribute::Saved)
		    .Field<&Parts::parts>("parts", Attribute::Saved);
		RegisterType<DrivePart>("Physics.DrivePart")
		    .Field<&DrivePart::sender>("sender", Attribute::Saved)
		    .Field<&DrivePart::vehicle>("vehicle", Attribute::Saved)
		    .Field<&DrivePart::part>("part", Attribute::Saved)
		    .Field<&DrivePart::target>("target", Attribute::Saved);
		RegisterType<DrivePartRefused>("Physics.DrivePartRefused")
		    .Field<&DrivePartRefused::sender>("sender", Attribute::Saved)
		    .Field<&DrivePartRefused::vehicle>("vehicle", Attribute::Saved)
		    .Field<&DrivePartRefused::part>("part", Attribute::Saved)
		    .Field<&DrivePartRefused::reason>("reason", Attribute::Saved);
		RegisterType<PartStarted>("Physics.PartStarted")
		    .Field<&PartStarted::vehicle>("vehicle", Attribute::Saved)
		    .Field<&PartStarted::part>("part", Attribute::Saved)
		    .Field<&PartStarted::target>("target", Attribute::Saved);
		RegisterType<PartOut>("Physics.PartOut")
		    .Field<&PartOut::vehicle>("vehicle", Attribute::Saved)
		    .Field<&PartOut::part>("part", Attribute::Saved);
		RegisterType<PartStowed>("Physics.PartStowed")
		    .Field<&PartStowed::vehicle>("vehicle", Attribute::Saved)
		    .Field<&PartStowed::part>("part", Attribute::Saved);
		RegisterType<PartStopped>("Physics.PartStopped")
		    .Field<&PartStopped::vehicle>("vehicle", Attribute::Saved)
		    .Field<&PartStopped::part>("part", Attribute::Saved)
		    .Field<&PartStopped::position>("position", Attribute::Saved);

		RegisterType<SurfaceGrip>("Physics.SurfaceGrip")
		    .Field<&SurfaceGrip::surface>("surface", kDefined)
		    .Field<&SurfaceGrip::grip>("grip", kDefined);
		RegisterType<TyreDefinition>("Physics.TyreDefinition")
		    .Field<&TyreDefinition::along>("along", kDefined)
		    .Field<&TyreDefinition::across>("across", kDefined)
		    .Field<&TyreDefinition::surfaces>("surfaces", kDefined);
		RegisterType<WheelDefinition>("Physics.WheelDefinition")
		    .Field<&WheelDefinition::mount>("mount", kDefined)
		    .Field<&WheelDefinition::radius>("radius", kDefined)
		    .Field<&WheelDefinition::width>("width", kDefined)
		    .Field<&WheelDefinition::stands>("stands", kDefined)
		    .Field<&WheelDefinition::frequency>("frequency", kDefined)
		    .Field<&WheelDefinition::damping>("damping", kDefined)
		    .Field<&WheelDefinition::tyre>("tyre", kDefined)
		    .Field<&WheelDefinition::steer>("steer", kDefined)
		    .Field<&WheelDefinition::drive>("drive", kDefined)
		    .Field<&WheelDefinition::brake>("brake", kDefined)
		    .Field<&WheelDefinition::handbrake>("handbrake", kDefined);
		RegisterType<DriveForce>("Physics.DriveForce")
		    .Field<&DriveForce::speed>("speed", kDefined)
		    .Field<&DriveForce::force>("force", kDefined);
		RegisterType<SteeringDefinition>("Physics.SteeringDefinition")
		    .Field<&SteeringDefinition::lock>("lock", kDefined)
		    .Field<&SteeringDefinition::cornering>("cornering", kDefined)
		    .Field<&SteeringDefinition::lockSeconds>("lockSeconds", kDefined)
		    .Field<&SteeringDefinition::centreSeconds>("centreSeconds", kDefined);
		RegisterType<WheelsDefinition>("Physics.WheelsDefinition")
		    .Field<&WheelsDefinition::chassis>("chassis", kDefined)
		    .Field<&WheelsDefinition::carries>("carries", kDefined)
		    .Field<&WheelsDefinition::topSpeed>("topSpeed", kDefined)
		    .Field<&WheelsDefinition::drive>("drive", kDefined)
		    .Field<&WheelsDefinition::reverse>("reverse", kDefined)
		    .Field<&WheelsDefinition::brake>("brake", kDefined)
		    .Field<&WheelsDefinition::handbrake>("handbrake", kDefined)
		    .Field<&WheelsDefinition::steering>("steering", kDefined)
		    .Field<&WheelsDefinition::wheels>("wheels", kDefined);
		RegisterType<Wheels>("Physics.Wheels")
		    .Field<&Wheels::definition>("definition", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


std::string_view LocalFrameOf(const entt::registry &registry, entt::entity entity)
{
	const auto *frame = registry.try_get<LocalFrame>(entity);
	return frame ? std::string_view{frame->body} : std::string_view{};
}
} // namespace Jettison::Physics
