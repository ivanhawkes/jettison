#include "Landform.h"

#include <cmath>
#include <format>
#include <stdexcept>

#include <jettison/math/Vector.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>

namespace Jettison::Cook
{
namespace
{
constexpr Serialise::FormatVersion kLandformVersion{1};


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<LandformSource>("Cook.LandformSource")
		    .Field<&LandformSource::model>("model", Attribute::Saved)
		    .Field<&LandformSource::place>("place", Attribute::Saved)
		    .Field<&LandformSource::turn>("turn", Attribute::Saved)
		    .Field<&LandformSource::surface>("surface", Attribute::Saved);
		return true;
	}();
	(void)registered;
}
} // namespace


LandformSource ReadLandform(std::string_view text, const std::string &path)
{
	RegisterTypes();
	LandformSource landform;
	try
	{
		landform = Serialise::YamlArchive::Read<LandformSource>(text, kLandformVersion);
	}
	catch (const std::exception &error)
	{
		throw std::runtime_error(std::format("{}: it is not a landform: {}", path, error.what()));
	}
	landform.path = path;
	if (landform.model.empty() || !Math::IsFinite(landform.place) || !std::isfinite(landform.turn))
		throw std::runtime_error(
		    std::format("{}: a landform needs a model, and a place and a turn that are finite", path));
	return landform;
}
} // namespace Jettison::Cook
