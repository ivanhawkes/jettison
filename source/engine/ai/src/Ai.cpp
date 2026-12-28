#include <jettison/ai/BehaviourTree.h>
#include <jettison/ai/Helm.h>
#include <jettison/ai/Navigation.h>
#include <jettison/ai/Steering.h>
#include <jettison/ai/Types.h>
#include <jettison/ai/UtilityAi.h>
#include <jettison/ai/Walking.h>

#include <jettison/physics/Components.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Binary.h>


namespace Jettison::Ai
{
const Serialise::Migrations<Serialise::BinaryRecord> &Destination::Migrations()
{
	static const Serialise::Migrations<Serialise::BinaryRecord> migrations{"Ai.Destination", {2}};
	return migrations;
}


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		Physics::RegisterTypes();
		RegisterEnum<Reason>("Ai.Reason")
		    .Value<Reason::NoSuchEntity>("no_such_entity")
		    .Value<Reason::DestinationGone>("destination_gone")
		    .Value<Reason::DestinationOtherFrame>("destination_other_frame")
		    .Value<Reason::DestinationOtherLocalFrame>("destination_other_local_frame")
		    .Value<Reason::NotController>("not_controller")
		    .Value<Reason::NoPilot>("no_pilot")
		    .Value<Reason::HelmHeld>("helm_held")
		    .Value<Reason::NotAtHelm>("not_at_helm")
		    .Value<Reason::NoSuchTree>("no_such_tree")
		    .Value<Reason::NoSuchMesh>("no_such_mesh")
		    .Value<Reason::NotOnMesh>("not_on_mesh")
		    .Value<Reason::OffMesh>("off_mesh")
		    .Value<Reason::NoWay>("no_way")
		    .Value<Reason::InTheWay>("in_the_way");
		constexpr Attribute kDefined = Attribute::Saved;
		RegisterEnum<Curve>("Ai.Curve")
		    .Value<Curve::Linear>("Linear")
		    .Value<Curve::Power>("Power")
		    .Value<Curve::Logistic>("Logistic")
		    .Value<Curve::Step>("Step");
		RegisterType<ResponseCurve>("Ai.ResponseCurve")
		    .Field<&ResponseCurve::kind>("kind", kDefined)
		    .Field<&ResponseCurve::slope>("slope", kDefined)
		    .Field<&ResponseCurve::exponent>("exponent", kDefined)
		    .Field<&ResponseCurve::shift>("shift", kDefined)
		    .Field<&ResponseCurve::offset>("offset", kDefined)
		    .Field<&ResponseCurve::invert>("invert", kDefined);
		RegisterType<Consideration>("Ai.Consideration")
		    .Field<&Consideration::input>("input", kDefined)
		    .Field<&Consideration::low>("low", kDefined)
		    .Field<&Consideration::high>("high", kDefined)
		    .Field<&Consideration::curve>("curve", kDefined);
		RegisterType<UtilityAction>("Ai.UtilityAction")
		    .Field<&UtilityAction::name>("name", kDefined)
		    .Field<&UtilityAction::weight>("weight", kDefined)
		    .Field<&UtilityAction::considerations>("considerations", kDefined);
		RegisterType<DecisionDefinition>("Ai.DecisionDefinition")
		    .Field<&DecisionDefinition::actions>("actions", kDefined);

		RegisterEnum<Status>("Ai.Status")
		    .Value<Status::Running>("Running")
		    .Value<Status::Success>("Success")
		    .Value<Status::Failure>("Failure");
		RegisterEnum<NodeKind>("Ai.NodeKind")
		    .Value<NodeKind::Sequence>("Sequence")
		    .Value<NodeKind::Selector>("Selector")
		    .Value<NodeKind::ReactiveSequence>("ReactiveSequence")
		    .Value<NodeKind::ReactiveSelector>("ReactiveSelector")
		    .Value<NodeKind::Parallel>("Parallel")
		    .Value<NodeKind::Invert>("Invert")
		    .Value<NodeKind::Succeed>("Succeed")
		    .Value<NodeKind::Repeat>("Repeat")
		    .Value<NodeKind::Loop>("Loop")
		    .Value<NodeKind::Wait>("Wait")
		    .Value<NodeKind::Task>("Task")
		    .Value<NodeKind::Subtree>("Subtree");
		RegisterType<BehaviourNode>("Ai.BehaviourNode")
		    .Field<&BehaviourNode::kind>("kind", kDefined)
		    .Field<&BehaviourNode::task>("task", kDefined)
		    .Field<&BehaviourNode::arguments>("arguments", kDefined)
		    .Field<&BehaviourNode::count>("count", kDefined)
		    .Field<&BehaviourNode::seconds>("seconds", kDefined)
		    .Field<&BehaviourNode::tree>("tree", kDefined)
		    .Field<&BehaviourNode::children>("children", kDefined);
		RegisterType<BehaviourDefinition>("Ai.BehaviourDefinition")
		    .Field<&BehaviourDefinition::root>("root", kDefined)
		    .Field<&BehaviourDefinition::interval>("interval", kDefined);
		RegisterType<NodeState>("Ai.NodeState")
		    .Field<&NodeState::memory>("memory", Attribute::Saved)
		    .Field<&NodeState::running>("running", Attribute::Saved);
		RegisterType<Behaviour>("Ai.Behaviour")
		    .Field<&Behaviour::tree>("tree", Attribute::Saved)
		    .Field<&Behaviour::nodes>("nodes", Attribute::Saved)
		    .Field<&Behaviour::last>("last", Attribute::Saved)
		    .Field<&Behaviour::fingerprint>("fingerprint", Attribute::Saved);
		RegisterType<Blackboard>("Ai.Blackboard")
		    .Field<&Blackboard::integers>("integers", Attribute::Saved)
		    .Field<&Blackboard::entities>("entities", Attribute::Saved);
		RegisterType<AssignBehaviour>("Ai.AssignBehaviour")
		    .Field<&AssignBehaviour::sender>("sender", Attribute::Saved)
		    .Field<&AssignBehaviour::entity>("entity", Attribute::Saved)
		    .Field<&AssignBehaviour::tree>("tree", Attribute::Saved);
		RegisterType<BehaviourAssigned>("Ai.BehaviourAssigned")
		    .Field<&BehaviourAssigned::sender>("sender", Attribute::Saved)
		    .Field<&BehaviourAssigned::entity>("entity", Attribute::Saved)
		    .Field<&BehaviourAssigned::tree>("tree", Attribute::Saved);
		RegisterType<BehaviourRefused>("Ai.BehaviourRefused")
		    .Field<&BehaviourRefused::sender>("sender", Attribute::Saved)
		    .Field<&BehaviourRefused::entity>("entity", Attribute::Saved)
		    .Field<&BehaviourRefused::reason>("reason", Attribute::Saved);
		RegisterType<TakeHelm>("Ai.TakeHelm")
		    .Field<&TakeHelm::sender>("sender", Attribute::Saved)
		    .Field<&TakeHelm::vehicle>("vehicle", Attribute::Saved);
		RegisterType<LeaveHelm>("Ai.LeaveHelm")
		    .Field<&LeaveHelm::sender>("sender", Attribute::Saved)
		    .Field<&LeaveHelm::vehicle>("vehicle", Attribute::Saved);
		RegisterType<HelmTaken>("Ai.HelmTaken")
		    .Field<&HelmTaken::controller>("controller", Attribute::Saved)
		    .Field<&HelmTaken::vehicle>("vehicle", Attribute::Saved);
		RegisterType<HelmLeft>("Ai.HelmLeft")
		    .Field<&HelmLeft::controller>("controller", Attribute::Saved)
		    .Field<&HelmLeft::vehicle>("vehicle", Attribute::Saved);
		RegisterType<HelmRefused>("Ai.HelmRefused")
		    .Field<&HelmRefused::sender>("sender", Attribute::Saved)
		    .Field<&HelmRefused::vehicle>("vehicle", Attribute::Saved)
		    .Field<&HelmRefused::reason>("reason", Attribute::Saved);

		RegisterType<Steered>("Ai.Steered")
		    .Field<&Steered::lookahead>("lookahead", Attribute::Saved)
		    .Field<&Steered::clearance>("clearance", Attribute::Saved)
		    .Field<&Steered::separation>("separation", Attribute::Saved);
		RegisterType<Destination>("Ai.Destination")
		    .Field<&Destination::entity>("entity", Attribute::Saved)
		    .Field<&Destination::offset>("offset", Attribute::Saved)
		    .Field<&Destination::waypoints>("waypoints", Attribute::Saved)
		    .Field<&Destination::waypointsOnEntity>("waypointsOnEntity", Attribute::Saved)
		    .Field<&Destination::speed>("speed", Attribute::Saved)
		    .Field<&Destination::passRadius>("passRadius", Attribute::Saved)
		    .Field<&Destination::arrivalRadius>("arrivalRadius", Attribute::Saved)
		    .Field<&Destination::arrivalSpeed>("arrivalSpeed", Attribute::Saved)
		    .Field<&Destination::byShape>("byShape", Attribute::Saved)
		    .Field<&Destination::corridor>("corridor", Attribute::Saved)
		    .Field<&Destination::face>("face", Attribute::Saved)
		    .Field<&Destination::facing>("facing", Attribute::Saved)
		    .Field<&Destination::next>("next", Attribute::Saved)
		    .Field<&Destination::arrived>("arrived", Attribute::Saved)
		    .Field<&Destination::commanded>("commanded", Attribute::Saved);
		RegisterType<SetDestination>("Ai.SetDestination")
		    .Field<&SetDestination::sender>("sender", Attribute::Saved)
		    .Field<&SetDestination::vehicle>("vehicle", Attribute::Saved)
		    .Field<&SetDestination::destination>("destination", Attribute::Saved);
		RegisterType<ClearDestination>("Ai.ClearDestination")
		    .Field<&ClearDestination::sender>("sender", Attribute::Saved)
		    .Field<&ClearDestination::vehicle>("vehicle", Attribute::Saved);
		RegisterType<Arrived>("Ai.Arrived")
		    .Field<&Arrived::vehicle>("vehicle", Attribute::Saved)
		    .Field<&Arrived::entity>("entity", Attribute::Saved);
		RegisterType<DestinationLost>("Ai.DestinationLost")
		    .Field<&DestinationLost::vehicle>("vehicle", Attribute::Saved)
		    .Field<&DestinationLost::reason>("reason", Attribute::Saved);
		RegisterType<DestinationRefused>("Ai.DestinationRefused")
		    .Field<&DestinationRefused::sender>("sender", Attribute::Saved)
		    .Field<&DestinationRefused::vehicle>("vehicle", Attribute::Saved)
		    .Field<&DestinationRefused::reason>("reason", Attribute::Saved);

		RegisterType<WalkerDefinition>("Ai.WalkerDefinition")
		    .Field<&WalkerDefinition::height>("height", kDefined)
		    .Field<&WalkerDefinition::radius>("radius", kDefined)
		    .Field<&WalkerDefinition::step>("step", kDefined)
		    .Field<&WalkerDefinition::slope>("slope", kDefined)
		    .Field<&WalkerDefinition::costs>("costs", kDefined);
		RegisterType<NavigationSolid>("Ai.NavigationSolid")
		    .Field<&NavigationSolid::collision>("collision", kDefined)
		    .Field<&NavigationSolid::shape>("shape", kDefined);
		RegisterType<NavigationLink>("Ai.NavigationLink")
		    .Field<&NavigationLink::from>("from", kDefined)
		    .Field<&NavigationLink::to>("to", kDefined)
		    .Field<&NavigationLink::kind>("kind", kDefined)
		    .Field<&NavigationLink::cost>("cost", kDefined)
		    .Field<&NavigationLink::both>("both", kDefined);
		RegisterType<NavigationDefinition>("Ai.NavigationDefinition")
		    .Field<&NavigationDefinition::walkers>("walkers", kDefined)
		    .Field<&NavigationDefinition::terrain>("terrain", kDefined)
		    .Field<&NavigationDefinition::solids>("solids", kDefined)
		    .Field<&NavigationDefinition::links>("links", kDefined);
		RegisterType<NavigationTile>("Ai.NavigationTile")
		    .Field<&NavigationTile::row>("row", kDefined)
		    .Field<&NavigationTile::column>("column", kDefined)
		    .Field<&NavigationTile::base>("base", kDefined)
		    .Field<&NavigationTile::vertices>("vertices", kDefined)
		    .Field<&NavigationTile::sides>("sides", kDefined)
		    .Field<&NavigationTile::surfaces>("surfaces", kDefined)
		    .Field<&NavigationTile::corners>("corners", kDefined)
		    .Field<&NavigationTile::triangleCounts>("triangleCounts", kDefined)
		    .Field<&NavigationTile::triangles>("triangles", kDefined)
		    .Field<&NavigationTile::points>("points", kDefined);
		RegisterType<NavigationPiece>("Ai.NavigationPiece")
		    .Field<&NavigationPiece::cell>("cell", kDefined)
		    .Field<&NavigationPiece::heightCell>("heightCell", kDefined)
		    .Field<&NavigationPiece::tileCells>("tileCells", kDefined)
		    .Field<&NavigationPiece::surfaces>("surfaces", kDefined)
		    .Field<&NavigationPiece::tiles>("tiles", kDefined);

		RegisterEnum<WalkState>("Ai.WalkState")
		    .Value<WalkState::Going>("Going")
		    .Value<WalkState::Arrived>("Arrived")
		    .Value<WalkState::Blocked>("Blocked")
		    .Value<WalkState::AtLink>("AtLink");
		RegisterEnum<WalkEnd>("Ai.WalkEnd")
		    .Value<WalkEnd::Turn>("Turn")
		    .Value<WalkEnd::Destination>("Destination")
		    .Value<WalkEnd::Short>("Short")
		    .Value<WalkEnd::Link>("Link")
		    .Value<WalkEnd::Aside>("Aside");
		RegisterType<Walker>("Ai.Walker")
		    .Field<&Walker::mesh>("mesh", Attribute::Saved)
		    .Field<&Walker::on>("on", Attribute::Saved)
		    .Field<&Walker::speed>("speed", Attribute::Saved)
		    .Field<&Walker::arrival>("arrival", Attribute::Saved);
		RegisterType<WalkTo>("Ai.WalkTo")
		    .Field<&WalkTo::destination>("destination", Attribute::Saved)
		    .Field<&WalkTo::corner>("corner", Attribute::Saved)
		    .Field<&WalkTo::after>("after", Attribute::Saved)
		    .Field<&WalkTo::corners>("corners", Attribute::Saved)
		    .Field<&WalkTo::end>("end", Attribute::Saved)
		    .Field<&WalkTo::state>("state", Attribute::Saved)
		    .Field<&WalkTo::link>("link", Attribute::Saved)
		    .Field<&WalkTo::back>("back", Attribute::Saved)
		    .Field<&WalkTo::asideFor>("asideFor", Attribute::Saved)
		    .Field<&WalkTo::due>("due", Attribute::Saved)
		    .Field<&WalkTo::mark>("mark", Attribute::Saved)
		    .Field<&WalkTo::marked>("marked", Attribute::Saved);
		RegisterType<Blocks>("Ai.Blocks");
		RegisterType<SetWalk>("Ai.SetWalk")
		    .Field<&SetWalk::sender>("sender", Attribute::Saved)
		    .Field<&SetWalk::walker>("walker", Attribute::Saved)
		    .Field<&SetWalk::destination>("destination", Attribute::Saved);
		RegisterType<ClearWalk>("Ai.ClearWalk")
		    .Field<&ClearWalk::sender>("sender", Attribute::Saved)
		    .Field<&ClearWalk::walker>("walker", Attribute::Saved);
		RegisterType<WalkArrived>("Ai.WalkArrived")
		    .Field<&WalkArrived::walker>("walker", Attribute::Saved);
		RegisterType<WalkBlocked>("Ai.WalkBlocked")
		    .Field<&WalkBlocked::walker>("walker", Attribute::Saved)
		    .Field<&WalkBlocked::reason>("reason", Attribute::Saved);
		RegisterType<WalkerAtLink>("Ai.WalkerAtLink")
		    .Field<&WalkerAtLink::walker>("walker", Attribute::Saved)
		    .Field<&WalkerAtLink::kind>("kind", Attribute::Saved)
		    .Field<&WalkerAtLink::to>("to", Attribute::Saved);
		RegisterType<WalkRefused>("Ai.WalkRefused")
		    .Field<&WalkRefused::sender>("sender", Attribute::Saved)
		    .Field<&WalkRefused::walker>("walker", Attribute::Saved)
		    .Field<&WalkRefused::reason>("reason", Attribute::Saved);
		return true;
	}();
	(void)registered;
}
} // namespace Jettison::Ai
