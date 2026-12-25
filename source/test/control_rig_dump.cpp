#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

#include <jettison/animation/ControlRig.h>
#include <jettison/core/File.h>

// Prints what the engine's RigLogic evaluates for a MetaHuman's face at given controls, for the check
// of it against Unreal's values (scripts/metahuman-rig-check.py; docs/characters.md, "J81d. Checked
// against Unreal"): a cooked rig read and evaluated at its finest level (Animation::ControlRig), its
// quaternion inputs at rest.
//
//   control_rig_dump <head.rig> < settings
//
// Each line of settings is one evaluation, its controls as <name>=<value> pairs, every other control
// where it starts. For each it prints "frame", then "joint <name> <translation> <rotation x y z w>
// <scale>" for every joint the rig drives, its local transform, and "map <name> <weight>" for every
// animated map.

int main(int argc, char **argv)
{
	using namespace Jettison;
	if (argc != 2)
	{
		std::fprintf(stderr, "usage: control_rig_dump <head.rig> < settings\n");
		return EXIT_FAILURE;
	}
	try
	{
		const auto pRig = Animation::ControlRig::Read(Core::ReadFile(argv[1]), argv[1]);
		Animation::ControlRigState state{pRig};
		for (std::string line; std::getline(std::cin, line);)
		{
			state.ResetControls();
			std::istringstream words{line};
			for (std::string word; words >> word;)
			{
				const std::size_t equals = word.find('=');
				// A name the rig lacks would leave the frame evaluated at rest.
				const auto control = pRig->FindControl(word.substr(0, equals));
				if (equals == std::string::npos || !control)
					throw std::runtime_error("the rig has no control " + word);
				state.SetControl(*control, std::stof(word.substr(equals + 1)));
			}
			state.Evaluate();
			std::printf("frame\n");
			for (const Animation::DrivenJoint &joint : state.Joints())
				std::printf(
				    "joint %s %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n",
				    pRig->Joints()[joint.joint].c_str(), joint.translation.x, joint.translation.y,
				    joint.translation.z, joint.rotation.x, joint.rotation.y, joint.rotation.z,
				    joint.rotation.w, joint.scale.x, joint.scale.y, joint.scale.z);
			for (std::size_t map = 0; map < state.MapWeights().size(); ++map)
				std::printf("map %s %.9g\n", pRig->Maps()[map].c_str(), state.MapWeights()[map]);
		}
		return EXIT_SUCCESS;
	}
	catch (const std::exception &error)
	{
		std::fprintf(stderr, "control_rig_dump: %s\n", error.what());
		return EXIT_FAILURE;
	}
}
