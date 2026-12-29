#include <jettison/app/RenderApplication.h>

#include <memory>

#include "LabGame.h"
#include "LabWorld.h"

// The sound lab (docs/sample-game.md, "The sound lab"): rooms to walk through and tune while listening.


int main(int argc, char **argv)
{
	Jettison::SoundLab::LabGame game{
	    {.rooms = JETTISON_SOUND_LAB_ROOMS,
	     .surfaces = {JETTISON_SOUND_LAB_SURFACES, JETTISON_SOUND_LAB_SHARED_SURFACES},
	     .structures = JETTISON_SOUND_LAB_STRUCTURES,
	     .helmets = JETTISON_SOUND_LAB_HELMETS}};
	return Jettison::App::RunRenderApplication(
	    argc, argv, "Sound lab", JETTISON_ASSET_SUBDIRECTORY,
	    std::make_unique<Jettison::SoundLab::LabWorld>(), &game, JETTISON_CONTENT_SUBDIRECTORY);
}
