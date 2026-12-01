#include <jettison/animation/ControlFile.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <memory>
#include <span>

#include <jettison/reflect/Reflect.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/serialise/Archive.h>
#include <jettison/vfs/FileSystem.h>

namespace Jettison::Animation
{
namespace
{

struct LayerRecord
{
	std::string name;
	std::vector<std::string> joints;
	std::vector<std::string> shapes;
};

struct RuleRecord
{
	std::vector<std::string> all;
	std::vector<std::string> any;
	std::vector<std::string> none;
	std::string layer;
	std::string clip;
	std::string blend;
	float fade{kDefaultFadeTime};
	float weight{1.0f};
	float speed{1.0f};
	bool loop{true};
	std::map<std::string, float> shapes;
};

struct ControlFileRecord
{
	std::vector<LayerRecord> layers;
	std::vector<RuleRecord> rules;
};


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<LayerRecord>("Animation.ControlLayer")
		    .Field<&LayerRecord::name>("name", Attribute::Saved)
		    .Field<&LayerRecord::joints>("joints", Attribute::Saved)
		    .Field<&LayerRecord::shapes>("shapes", Attribute::Saved);
		RegisterType<RuleRecord>("Animation.ControlRule")
		    .Field<&RuleRecord::all>("all", Attribute::Saved)
		    .Field<&RuleRecord::any>("any", Attribute::Saved)
		    .Field<&RuleRecord::none>("none", Attribute::Saved)
		    .Field<&RuleRecord::layer>("layer", Attribute::Saved)
		    .Field<&RuleRecord::clip>("clip", Attribute::Saved)
		    .Field<&RuleRecord::blend>("blend", Attribute::Saved)
		    .Field<&RuleRecord::fade>("fade", Attribute::Saved)
		    .Field<&RuleRecord::weight>("weight", Attribute::Saved)
		    .Field<&RuleRecord::speed>("speed", Attribute::Saved)
		    .Field<&RuleRecord::loop>("loop", Attribute::Saved)
		    .Field<&RuleRecord::shapes>("shapes", Attribute::Saved);
		RegisterType<ControlFileRecord>("Animation.ControlFile", Attribute::Moddable)
		    .Field<&ControlFileRecord::layers>("layers", Attribute::Saved)
		    .Field<&ControlFileRecord::rules>("rules", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


[[noreturn]] void Refuse(std::string_view file, const std::string &what)
{
	throw Serialise::FormatError(std::format("Control file '{}': {}", file, what));
}


std::vector<Core::StringId> Tags(
    std::span<const std::string> tags, std::string_view file, const std::string &where)
{
	std::vector<Core::StringId> ids;
	ids.reserve(tags.size());
	for (const std::string &tag : tags)
	{
		if (!IsTag(tag))
			Refuse(
			    file,
			    std::format("{} names '{}', which is not a tag (dotted names: face.mood)", where, tag));
		ids.emplace_back(tag);
	}
	return ids;
}
} // namespace


bool IsTag(std::string_view text)
{
	return !text.empty() && !text.starts_with('.') && !text.ends_with('.') &&
	       text.find("..") == std::string_view::npos;
}


ControlFile ReadControlFile(std::string_view text, std::string_view name)
{
	RegisterTypes();
	ControlFileRecord record;
	try
	{
		record = Serialise::YamlArchive::Read<ControlFileRecord>(
		    text, Serialise::FormatVersion{kControlFileVersion});
	}
	catch (const Serialise::FormatVersionError &error)
	{
		Refuse(name, error.what());
	}
	catch (const Serialise::FormatError &error)
	{
		Refuse(name, error.what());
	}
	ControlFile file;
	for (LayerRecord &layer : record.layers)
	{
		if (layer.name.empty() ||
		    std::ranges::find(file.layers, layer.name, &ControlFileLayer::name) != file.layers.end())
			Refuse(name, "layer names must be non-empty and unique: '" + layer.name + "'");
		file.layers.push_back(
		    {std::move(layer.name), std::move(layer.joints), std::move(layer.shapes)});
	}
	for (std::size_t index = 0; index < record.rules.size(); ++index)
	{
		const RuleRecord &ruleRecord = record.rules[index];
		const std::string where = std::format("rule {}", index + 1);
		ControlRule rule;
		rule.all = Tags(ruleRecord.all, name, where);
		rule.any = Tags(ruleRecord.any, name, where);
		rule.none = Tags(ruleRecord.none, name, where);
		if (!ruleRecord.layer.empty())
		{
			const auto layer =
			    std::ranges::find(file.layers, ruleRecord.layer, &ControlFileLayer::name);
			if (layer == file.layers.end())
				Refuse(
				    name, std::format(
				              "{} plays on layer '{}', which the file does not name", where,
				              ruleRecord.layer));
			rule.layer = static_cast<std::size_t>(layer - file.layers.begin());
		}
		else if (!ruleRecord.clip.empty() || !ruleRecord.blend.empty())
			Refuse(
			    name, std::format(
			              "{} plays {} '{}' on no layer", where,
			              ruleRecord.clip.empty() ? "blend space" : "clip",
			              ruleRecord.clip.empty() ? ruleRecord.blend : ruleRecord.clip));
		else if (ruleRecord.shapes.empty())
			Refuse(name, where + " plays on no layer and sets no shape: it does nothing");
		if (!ruleRecord.clip.empty() && !ruleRecord.blend.empty())
			Refuse(name, where + " plays both a clip and a blend space");
		if (!ruleRecord.blend.empty() && !Vfs::FileSystem::IsValidPath(ruleRecord.blend))
			Refuse(
			    name,
			    std::format(
			        "{} plays blend space '{}', which is not a virtual path", where, ruleRecord.blend));
		if (!std::isfinite(ruleRecord.fade) || ruleRecord.fade < 0.0f)
			Refuse(name, where + " fades for a time that is negative or not finite");
		if (!std::isfinite(ruleRecord.speed) || ruleRecord.speed < 0.0f)
			Refuse(name, where + " plays at a speed that is negative or not finite");
		if (!std::isfinite(ruleRecord.weight) || ruleRecord.weight < 0.0f || ruleRecord.weight > 1.0f)
			Refuse(name, where + " weighs its layer other than from 0 to 1");
		rule.clip = ruleRecord.clip;
		rule.blend = ruleRecord.blend;
		rule.fade = ruleRecord.fade;
		rule.weight = ruleRecord.weight;
		rule.speed = ruleRecord.speed;
		rule.loop = ruleRecord.loop;
		for (const auto &[shape, weight] : ruleRecord.shapes)
		{
			if (shape.empty() || !std::isfinite(weight))
				Refuse(
				    name, std::format(
				              "{} sets shape '{}' to a weight that is not finite, or names none", where,
				              shape));
			auto found = std::ranges::find(file.shapes, shape);
			if (found == file.shapes.end())
				found = file.shapes.insert(found, shape);
			rule.shapes.emplace_back(static_cast<std::size_t>(found - file.shapes.begin()), weight);
		}
		std::ranges::sort(rule.shapes);
		file.rules.push_back(std::move(rule));
	}
	return file;
}


void RegisterControlFileLoader(Resource::ResourceManager &resources)
{
	// As a clip file's: the decode keeps the bytes, in the one layer's name of a file not yet parsed,
	// since the archive reads the reflection tables the main thread may be registering into.
	resources.RegisterLoader(
	    Resource::Loader<ControlFile>{
	        [](std::span<const std::byte> bytes, std::string_view)
	        {
		        auto file = std::make_unique<ControlFile>();
		        file->layers.push_back(
		            {std::string(reinterpret_cast<const char *>(bytes.data()), bytes.size()), {}, {}});
		        return file;
	        },
	        [](ControlFile &file, std::string_view path)
	        {
		        const std::string text = std::move(file.layers.front().name);
		        file = ReadControlFile(text, path);
	        },
	        {}});
}
} // namespace Jettison::Animation
