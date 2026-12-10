#include <doctest/doctest.h>

#include <string>

#include <jettison/ai/Types.h>
#include <jettison/dock/Docks.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/sim/Reason.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/ui/StringTable.h>
#include <jettison/vfs/FileSystem.h>

using namespace Jettison;


// The engine ships its reasons' words for every game (docs/ui.md, "The language"), which a game words
// through its string table.
TEST_CASE("Reasons: every reason of the engine's has its words in English and in German")
{
	Sim::RegisterTypes();
	Ai::RegisterTypes();
	Physics::RegisterTypes();
	Dock::RegisterTypes();
	Vfs::FileSystem assets;
	assets.AddMount({"engine", JETTISON_ASSET_SOURCE_DIR, false});
	Ui::StringTable strings;
	for (const std::string language : {"en", "de"})
	{
		strings.Load(assets, language);
		for (const entt::meta_type reasons :
		     {entt::resolve<Dock::Reason>(), entt::resolve<Ai::Reason>(),
		      entt::resolve<Physics::Reason>()})
			for (const std::string &key : Sim::ReasonKeys(reasons))
			{
				INFO(language, " ", key);
				CHECK((strings.Find(key) || strings.Find(key + ".other")));
			}
		CHECK(strings.Problems() == 0);
	}
}
