#include <jettison/animation/ClothFile.h>

#include <cmath>
#include <format>

#include <jettison/reflect/Reflect.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/serialise/Archive.h>

namespace Jettison::Animation
{
namespace
{
constexpr float kGramsAKilogram = 1000.0f;
constexpr float kMillimetresAMetre = 1000.0f;

// How much each gives at a stiffness of 0, in metres a newton, and how many times less at 1: found on a
// coat of 4 cm squares that walks and runs, so that wool's numbers are near the middle.
constexpr float kLimpStretch = 1e-2f;
constexpr float kLimpShear = 1e-1f;
constexpr float kLimpBend = 100.0f;
constexpr float kStiffest = 1e-4f;

struct ClothRecord
{
	float weight{};
	float stretchStiffness{1.0f};
	float shearStiffness{0.4f};
	float bendStiffness{0.3f};
	float damping{0.6f};
	float air{0.5f};
	float friction{0.3f};
	float thickness{4.0f};
};


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<ClothRecord>("Animation.Cloth")
		    .Field<&ClothRecord::weight>("weight", Attribute::Saved)
		    .Field<&ClothRecord::stretchStiffness>("stretchStiffness", Attribute::Saved)
		    .Field<&ClothRecord::shearStiffness>("shearStiffness", Attribute::Saved)
		    .Field<&ClothRecord::bendStiffness>("bendStiffness", Attribute::Saved)
		    .Field<&ClothRecord::damping>("damping", Attribute::Saved)
		    .Field<&ClothRecord::air>("air", Attribute::Saved)
		    .Field<&ClothRecord::friction>("friction", Attribute::Saved)
		    .Field<&ClothRecord::thickness>("thickness", Attribute::Saved);
		return true;
	}();
	(void)registered;
}
} // namespace


std::string ClothPath(std::string_view name)
{
	return std::format("cloths/{}.cloth.yaml", name);
}


Cloth ReadCloth(std::string_view text, std::string_view name)
{
	RegisterTypes();
	const auto record = Serialise::YamlArchive::ReadNamed<ClothRecord>(
	    text, Serialise::FormatVersion{kClothFileVersion}, std::format("Cloth '{}'", name));
	const auto refuse = [&](std::string_view field, float value, std::string_view what)
	{
		throw Serialise::FormatError(
		    std::format("Cloth '{}': its {} is {}, and is {}", name, field, value, what));
	};
	const auto above = [&](std::string_view field, float value)
	{
		if (!(std::isfinite(value) && value > 0.0f))
			refuse(field, value, "above 0");
		return value;
	};
	const auto share = [&](std::string_view field, float value)
	{
		if (!(value >= 0.0f && value <= 1.0f))
			refuse(field, value, "from 0 to 1");
		return value;
	};
	const auto gives = [&](std::string_view field, float stiffness, float limp)
	{ return limp * std::pow(kStiffest, share(field, stiffness)); };
	return {
	    .weight = above("weight", record.weight) / kGramsAKilogram,
	    .stretch = gives("stretchStiffness", record.stretchStiffness, kLimpStretch),
	    .shear = gives("shearStiffness", record.shearStiffness, kLimpShear),
	    .bend = gives("bendStiffness", record.bendStiffness, kLimpBend),
	    .damping = share("damping", record.damping),
	    .air = share("air", record.air),
	    .friction = share("friction", record.friction),
	    .thickness = above("thickness", record.thickness) / kMillimetresAMetre};
}


void RegisterClothLoader(Resource::ResourceManager &resources)
{
	// Before any decode on the worker, which reads the reflection tables.
	RegisterTypes();
	resources.RegisterTextLoader<Cloth>(&ReadCloth);
}
} // namespace Jettison::Animation
