#include "vulkan/StillRenderer.h"

#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <random>
#include <span>
#include <vector>

#include <jettison/animation/RigLoader.h>
#include <jettison/math/Intersect.h>
#include <jettison/render/MeshletCull.h>
#include <jettison/render/RayTracing.h>
#include <jettison/render/Temporal.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/SceneSystems.h>
#include <jettison/vfs/FileSystem.h>

#include "DeviceFixture.h"
#include "Stage.h"
#include "vulkan/MaterialCache.h"
#include "vulkan/Model.h"
#include "vulkan/PipelineCache.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
constexpr std::uint32_t kPartPlaces = 700;

// What no instance is, where the pass wrote nothing.
constexpr float kUnwritten = -7.0f;

// A model with nothing on the device, as the pass goes by it: its bounds, and its meshlets' count.
std::unique_ptr<Model> Shape(const ModelBounds &bounds, std::uint32_t meshlets)
{
	auto pModel = std::make_unique<Model>();
	pModel->m_bounds = bounds;
	pModel->m_lods.push_back({});
	pModel->m_lods.front().primitiveCount = 1;
	pModel->m_primitives.emplace_back().indexCount = 6;
	pModel->m_meshletRanges.push_back({0, meshlets});
	return pModel;
}


// The places of so many things over a square about the origin, turned and scaled each its own way, some
// of them sheared by an uneven scale, and one of no size.
std::shared_ptr<const std::vector<Scene::StillPlace>> Places(
    std::size_t count, float side, unsigned seed)
{
	std::mt19937 engine{seed};
	const auto next = [&](float low, float high)
	{ return low + ((high - low) * static_cast<float>(engine() % 10'001) / 10'000.0f); };
	std::vector<Scene::StillPlace> places;
	for (std::size_t thing = 0; thing < count; ++thing)
	{
		Scene::TransformComponent transform;
		transform.translation = {next(-side, side), next(-4.0f, 4.0f), next(-side, side)};
		transform.rotation = {next(-0.2f, 0.2f), next(-3.0f, 3.0f), next(-0.2f, 0.2f)};
		transform.scale = thing == 5       ? glm::vec3{0.0f}
		                  : thing % 7 == 0 ? glm::vec3{next(0.5f, 2.0f), next(0.5f, 2.0f), 1.0f}
		                                   : glm::vec3{next(0.5f, 2.0f)};
		places.push_back(Scene::StillPlaceOf(transform));
	}
	return std::make_shared<const std::vector<Scene::StillPlace>>(std::move(places));
}


// How far apart two transforms are, at the most of their entries, by the size of each.
float Apart(const glm::mat4 &left, const glm::mat4 &right)
{
	float most = 0.0f;
	for (int column = 0; column < 4; ++column)
		for (int row = 0; row < 4; ++row)
			most = std::max(
			    most, std::abs(left[column][row] - right[column][row]) /
			              std::max(1.0f, std::abs(right[column][row])));
	return most;
}
} // namespace

TEST_CASE("Still things: the GPU keeps those the CPU's tests do, the nearest first")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	DeviceContext &context = *device.context;
	Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_ENGINE_ASSET_DIR, false});
	PipelineCache pipelines{device.context, assets};

	// A rock drawn by its meshlets, some of it past one dispatch's rows, and a tree of two parts and
	// pictures.
	ModelSet rock;
	rock.meshes.push_back(Shape({{0.1f, 0.4f, 0.0f}, 0.7f}, 40));
	ModelSet tree;
	tree.meshes.push_back(Shape({{0.0f, 5.0f, 0.2f}, 7.0f}, 90));
	const std::unique_ptr<Model> pTrunk = Shape({}, 12);
	const std::unique_ptr<Model> pBranch = Shape({}, 300);
	pBranch->m_places.resize(kPartPlaces);
	tree.meshes.front()->m_parts = {pTrunk.get(), pBranch.get()};
	tree.meshes.front()->m_grain = 0.15f;
	const std::unique_ptr<Model> pSquare = Shape({}, 0);
	const MaterialBinding pictures;

	// Two holders, one of them turned, scaled and far from the origin, each with things of both.
	Animation::SkeletonComponent pose;
	pose.meshes.resize(1);
	pose.meshes.front().transform = glm::scale(
	    glm::rotate(glm::translate(glm::mat4{1.0f}, {0.2f, -0.3f, 0.1f}), 0.4f, {0.0f, 1.0f, 0.0f}),
	    glm::vec3{1.25f});
	std::array<glm::dmat4, 2> worlds{glm::dmat4{1.0}, glm::dmat4{1.0}};
	worlds[1] = glm::scale(
	    glm::rotate(
	        glm::translate(glm::dmat4{1.0}, {20'000.0, 30.0, -90'000.0}), 0.7,
	        glm::normalize(glm::dvec3{0.1, 1.0, 0.0})),
	    glm::dvec3{1.1});
	const std::array<Scene::StillModel, 4> models{{
	    {.model = "rock", .rig = {}, .places = Places(1'000, 150.0f, 1), .pose = pose},
	    {.model = "tree", .rig = {}, .places = Places(3'000, 150.0f, 2), .pose = pose},
	    {.model = "tree", .rig = {}, .places = Places(130, 60.0f, 3), .pose = pose},
	    {.model = "rock", .rig = {}, .places = Places(17, 60.0f, 4), .pose = pose},
	}};
	std::vector<DrawCollection::Drawn> things;
	for (std::size_t index = 0; index < models.size(); ++index)
	{
		DrawCollection::Drawn item;
		item.entity = static_cast<entt::entity>(1 + (index / 2));
		item.set = models[index].model == "rock" ? &rock : &tree;
		item.skeleton = &models[index].pose;
		item.world = &worlds[index / 2];
		item.still = {&models[index], index == 1 ? 1'000u : index == 3 ? 130u : 0u};
		item.byGpu = true;
		things.push_back(item);
	}
	things[2].dither = {0.0f, 0.75f};

	StillRenderer stills{device.context, pipelines, 1};
	CameraView camera;
	camera.verticalFov = glm::radians(50.0f);
	camera.orientation = glm::angleAxis(0.6, glm::dvec3{0.0, 1.0, 0.0});
	constexpr double kAspect = 16.0 / 9.0;
	constexpr float kStray = 0.3f;
	constexpr std::uint32_t kFirstInstance = 37;
	constexpr std::uint32_t kFirstObject = 11;
	std::uint64_t frame = 0;

	// A frame from a place, and the holders where they are now: what it wrote, against what the CPU
	// makes of each thing. Before is where the camera was the frame before.
	const auto check = [&](const glm::dvec3 &from, const glm::dvec3 &before,
	                       const std::array<glm::dmat4, 2> &lastWorlds, bool history,
	                       float ahead = 0.0f)
	{
		camera.position = from;
		stills.BeginFrame(++frame, 0);
		for (const DrawCollection::Drawn &item : things)
			REQUIRE(stills.Takes(item));
		stills.Collect(things, from, 1.0, kShownWhole, 0.5f);
		stills.Dress(
		    [&](const Model &model)
		    {
			    StillRenderer::Look look{.drawable = true, .fades = true};
			    if (&model == tree.meshes.front().get())
			    {
				    look.parts = true;
				    look.pPictures = &pictures;
				    look.pPictureSquare = pSquare.get();
			    }
			    return look;
		    });

		// A hill that hides some of them, and one the camera is inside, which hides none.
		const std::vector<HorizonOccluder> hills{
		    {{glm::dvec3{-40.0, -10.0, -60.0}, 30.0}}, {{glm::dvec3{0.0, 0.0, 5.0}, 80.0}}};
		StillRenderer::View view{
		    .frustum = ViewFrustum(camera, kAspect),
		    .occluders = hills,
		    .lods = MakeLodSelection(camera, 480.0, 1.0),
		    .ahead = ahead,
		    .detailPixels = 4.0f,
		    .strays = true,
		    .strayOf = [](const Model &) { return kStray; }};
		std::vector<DrawBatch> batches;

		// Into a shadow map all go or, without the room, none.
		StillRenderer::View casting = view;
		casting.which = 1;
		const std::uint32_t casters = stills.Plan(casting, 0, batches);
		CHECK(batches.size() == 2);
		batches.clear();
		CHECK(stills.Plan(casting, 0, batches, casters - 1) == casters);
		CHECK(batches.empty());
		const std::uint32_t taken = stills.Plan(view, kFirstInstance, batches);
		REQUIRE(taken == (2 * 3'130) + 1'017);
		REQUIRE(batches.size() == 4);

		const std::vector<GpuInstance> none(kFirstInstance + taken, GpuInstance{.fadeIn = kUnwritten});
		const auto buffer = [&](VkDeviceSize bytes, const char *name)
		{
			return context.CreateBuffer(
			    bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
			    MemoryUse::Readback, name, 16);
		};
		const VkDeviceSize motionBytes = none.size() * sizeof(GpuInstanceMotion);
		const Buffer instances = buffer(none.size() * sizeof(GpuInstance), "still-test-instances");
		const Buffer motions = buffer(motionBytes, "still-test-motions");
		const Buffer lifts = buffer(stills.Things() * sizeof(float), "still-test-lifts");
		const Buffer drawn = context.CreateBuffer(
		    stills.Draws().size + 4096 * StillRenderer::kDrawBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
		    MemoryUse::Readback, "still-test-draws");
		context.WriteBuffer(instances, none.data(), none.size() * sizeof(GpuInstance));
		stills.Write(
		    view, {.instances = context.GetBufferAddress(instances),
		           .motions = context.GetBufferAddress(motions),
		           .lifts = context.GetBufferAddress(lifts),
		           .firstObject = kFirstObject,
		           .history = history});
		pipelines.Wait();
		Owned<VkCommandBuffer> commands = context.BeginSingleTimeCommands();
		stills.Record(commands);
		VkMemoryBarrier barrier{};
		barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
		barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
		barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
		vkCmdPipelineBarrier(
		    commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1,
		    &barrier, 0, nullptr, 0, nullptr);
		const VkBufferCopy copy{0, 0, std::min(stills.Draws().size, drawn.size)};
		vkCmdCopyBuffer(commands, stills.Draws().handle, drawn.handle, 1, &copy);
		context.EndSingleTimeCommands(std::move(commands));
		std::vector<GpuInstance> got(none.size());
		std::vector<GpuInstanceMotion> moved(none.size());
		std::vector<float> lifted(stills.Things());
		std::vector<std::uint32_t> words(copy.size / sizeof(std::uint32_t));
		context.ReadBuffer(instances, got.data(), got.size() * sizeof(GpuInstance));
		context.ReadBuffer(motions, moved.data(), motionBytes);
		context.ReadBuffer(lifts, lifted.data(), lifted.size() * sizeof(float));
		context.ReadBuffer(drawn, words.data(), copy.size);

		// The rocks first, as the first model met, then the trees: each of the things the CPU's tests
		// keep has its instances once and nothing else has, and the slots go by the object IDs.
		std::uint32_t place = kFirstInstance;
		std::size_t differ = 0;
		std::array<std::uint32_t, 3> leftOut{};
		const auto slotOf = [&](std::uint32_t first, const glm::mat4 &stands)
		{
			std::uint32_t at = first;
			while (at < got.size() && got[at].fadeIn != kUnwritten && got[at].model != stands)
				++at;
			const bool found = at < got.size() && got[at].fadeIn != kUnwritten;
			differ += found ? 0 : 1;
			return found ? at : first;
		};
		const auto checkOne = [&](std::uint32_t at, const glm::dmat4 &relative, const glm::mat4 &last,
		                          glm::vec2 dither, float stray, bool inView)
		{
			const GpuInstance &one = got.at(at);
			const float scale = static_cast<float>(MaxScale(relative));
			const bool same = std::abs(one.meshlet.x - scale) < 1.0e-5f * scale &&
			                  one.meshlet.y == (inView ? MeshletCones(relative) : kMeshletsAhead) &&
			                  std::abs(one.meshlet.w - stray) < 1.0e-4f &&
			                  std::abs(one.fadeFrom - dither.x) < 1.0e-3f &&
			                  std::abs(one.fadeIn - dither.y) < 1.0e-3f && one.cutFade == 1.0f &&
			                  moved.at(at).frames == (history ? kWholeHistory : 0.0f) &&
			                  moved.at(at).lastModel == (history ? last : one.model);
			differ += same ? 0 : 1;
			return one.skin.w;
		};
		std::array<std::uint32_t, 3> kept{};
		std::uint32_t firstObject = kFirstObject;
		for (const bool trees : {false, true})
		{
			const std::uint32_t firstParts = place;
			const std::uint32_t firstWhole = trees ? place + 3'130 : place;
			std::uint32_t parts = 0;
			std::uint32_t whole = 0;
			std::vector<std::pair<std::uint32_t, double>> objects;
			for (std::size_t index = 0; index < models.size(); ++index)
			{
				const Model &model = *things[index].set->Mesh(0);
				if ((things[index].set == &tree) != trees)
					continue;
				for (const Scene::StillPlace &at : *models[index].places)
				{
					const glm::dmat4 mesh = glm::dmat4{glm::transpose(glm::dmat3x4{at})} *
					                        glm::dmat4{pose.meshes.front().transform};
					glm::dmat4 relative = worlds[index / 2] * mesh;
					relative[3] -= glm::dvec4{from, 0.0};

					// Where the CPU's own draws of it are, to the bit, and near where a double has it.
					const glm::mat4 &node = pose.meshes.front().transform;
					const glm::mat4 stands =
					    StillTransform(RowsFrom(from, worlds[index / 2]), at, node);
					const glm::mat4 last =
					    StillTransform(RowsFrom(before, lastWorlds[index / 2]), at, node);
					differ += Apart(stands, glm::mat4{relative}) < 1.0e-5f ? 0 : 1;
					if (!(MaxScale(relative) > 0.0))
						continue;
					const Math::DSphere bounds = TransformBounds(model.m_bounds, relative);
					const bool inView = Math::Intersects(view.frustum, bounds);
					const double margin = double{ahead} * glm::length(bounds.centre);
					if (!Math::Intersects(
					        view.frustum, Math::DSphere{bounds.centre, bounds.radius + margin}))
					{
						++leftOut[0];
						continue;
					}
					if (std::ranges::any_of(
					        hills, [&](const HorizonOccluder &hill) { return Occludes(hill, bounds); }))
					{
						++leftOut[1];
						continue;
					}
					if (TooSmallToSee(
					        double{model.m_bounds.radius} * MiddleScale(relative), bounds, view.lods,
					        double{view.detailPixels}))
					{
						++leftOut[2];
						continue;
					}
					const double scale = MaxScale(relative);
					const float share =
					    trees ? TreePartsShare(double{model.m_grain} * scale, bounds, view.lods) : 0.0f;
					const float reach = things[index].dither.y;
					const auto grain = static_cast<float>(double{model.m_grain} * scale);
					const float stray = trees ? grain : static_cast<float>(double{kStray} * scale);
					std::uint32_t id = 0;
					if (share > 0.0f)
					{
						id = checkOne(
						    slotOf(firstParts, stands), relative, last,
						    glm::vec2{1.0f - share, 1.0f} * reach, grain, inView);
						++parts;
					}
					if (share < 1.0f)
					{
						const std::uint32_t own = checkOne(
						    slotOf(firstWhole, stands), relative, last, {0.0f, (1.0f - share) * reach},
						    stray, inView);
						differ += id == 0 || id == own ? 0 : 1;
						id = own;
						++whole;
					}
					objects.emplace_back(id, glm::length(bounds.centre));
					differ += id > kFirstObject && id <= kFirstObject + lifted.size() &&
					                  std::abs(lifted[id - kFirstObject - 1] - stray) < 1.0e-4f
					              ? 0
					              : 1;
				}
			}
			for (const auto &[first, count] :
			     {std::pair{firstWhole, whole},
			      trees ? std::pair{firstParts, parts} : std::pair{firstWhole, whole}})
			{
				CHECK(got.at(first + count).fadeIn == kUnwritten);
				for (std::uint32_t at = first + 1; at < first + count; ++at)
					differ += got.at(at).skin.w > got.at(at - 1).skin.w ? 0 : 1;
			}

			// The IDs one after another, and none before one nearer by more than a shell's tenth of a
			// doubling, past the first eight metres.
			REQUIRE(objects.size() > 100);
			std::ranges::sort(objects);
			double furthest = 8.0;
			for (const auto &[id, away] : objects)
			{
				differ += id == ++firstObject && std::max(away, 8.0) * 1.0719 > furthest ? 0 : 1;
				furthest = std::max(furthest, away);
			}
			kept[trees ? 1 : 0] = whole;
			kept[2] = parts;
			place = firstWhole + (trees ? 3'130 : 1'017);
		}
		CHECK(differ == 0);

		// Each batch's draws have the rows of what is kept, and no more than were laid out for it.
		std::size_t word = 0;
		for (const DrawBatch &batch : batches)
		{
			const bool rocks = batch.key.model == rock.meshes.front().get();
			CHECK(batch.instanceCount == 0);
			if (!batch.key.meshlets)
			{
				CHECK(batch.key.material == &pictures);
				CHECK(words.at(word) == 6);
				CHECK(words.at(word + 1) == kept[1]);
				CHECK(words.at(word + 4) == batch.firstInstance);
				word += 5;
				continue;
			}
			const std::uint32_t count = rocks ? kept[0] : kept[2];
			CHECK(stills.Most(batch) >= count);
			const auto rowsEach = std::max<std::uint32_t>(
			    static_cast<std::uint32_t>(batch.key.model->m_places.size()), 1);
			std::uint32_t rows = 0;
			for (const MeshletDispatch &dispatch : MeshletDispatches(
			         batch.key.model->m_meshletRanges.front().meshletCount,
			         stills.Most(batch) * rowsEach, kMeshletTaskGroup))
			{
				CHECK(words.at(word + 1) <= dispatch.rows);
				CHECK((words.at(word) == dispatch.groups || words.at(word + 1) == 0));
				CHECK(
				    (words.at(word + 1) == dispatch.rows ||
				     rows + words.at(word + 1) == count * rowsEach));
				rows += words.at(word + 1);
				word += 5;
			}
			CHECK(rows == count * rowsEach);
		}

		// What was left out is read once the slot comes round.
		stills.BeginFrame(++frame, 0);
		CHECK(stills.LeftOut() == leftOut);
		for (std::uint32_t reason : leftOut)
			CHECK(reason > 0);
		CHECK(kept[0] > 0);
		CHECK(kept[1] > 0);
		return kept[2];
	};

	// Standing among the first holder's things; again with a history, the camera gone on and the
	// holders moved; and by the second's, far off, where what a float has left is millimetres.
	const std::array<glm::dmat4, 2> first = worlds;
	const std::uint32_t near = check({3.0, 1.7, 60.0}, {}, first, false);
	CHECK(near > 100);
	worlds[0] = glm::translate(worlds[0], {0.3, 0.1, 0.0});
	worlds[1] = glm::rotate(worlds[1], 0.01, {0.0, 1.0, 0.0});
	const std::uint32_t inView = check({3.5, 1.7, 59.0}, {3.0, 1.7, 60.0}, first, true);

	// And from there again, with those just out of the view, as a recording asks for their pages.
	CHECK(check({3.5, 1.7, 59.0}, {3.5, 1.7, 59.0}, worlds, true, 0.1f) > inView);

	// The camera alone gone on.
	check({5.0, 1.7, 55.0}, {3.5, 1.7, 59.0}, worlds, true);
}


TEST_CASE(
    "Still things: a run's texels are as many as its nearest thing's, though few groups are gone over")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_ENGINE_ASSET_DIR, false});
	PipelineCache pipelines{device.context, assets};
	ModelSet rock;
	rock.meshes.push_back(Shape({{0.1f, 0.4f, 0.0f}, 0.7f}, 40));
	Animation::SkeletonComponent pose;
	pose.meshes.resize(1);
	const glm::dmat4 world = glm::rotate(glm::dmat4{1.0}, 0.3, glm::dvec3{0.0, 1.0, 0.0});
	const Scene::StillModel model{
	    .model = "rock", .rig = {}, .places = Places(5'000, 200.0f, 8), .pose = pose};
	DrawCollection::Drawn item;
	item.set = &rock;
	item.skeleton = &model.pose;
	item.world = &world;
	item.still = {&model, 0};
	item.byGpu = true;
	StillRenderer stills{device.context, pipelines, 1};
	// Its layout goes with it, and must not while a worker makes a pipeline of it.
	pipelines.Wait();
	for (int turn = 0; turn < 12; ++turn)
	{
		CameraView camera;
		camera.position = {10.0 * turn, 2.0, 220.0 - (30.0 * turn)};
		camera.orientation = glm::angleAxis(0.5 * turn, glm::dvec3{0.0, 1.0, 0.0});
		stills.BeginFrame(static_cast<std::uint64_t>(turn), 0);
		REQUIRE(stills.Takes(item));
		stills.Collect({&item, 1}, camera.position, 0.0, kShownWhole, 0.0f);
		const TexelView view = MakeTexelView(camera, 1920.0, 1080.0);
		double most = 0.0;
		for (const Scene::StillPlace &place : *model.places)
		{
			glm::dmat4 relative = world * glm::dmat4{glm::transpose(glm::dmat3x4{place})};
			relative[3] -= glm::dvec4{camera.position, 0.0};
			most = std::max(
			    most, TexelPixelsOf(
			              view, TransformBounds(rock.meshes.front()->m_bounds, relative),
			              MaxScale(glm::dmat4{glm::mat4{relative}})));
		}
		CHECK(stills.TexelPixels(*stills.Runs().front(), view) == most);
		CHECK(stills.TexelPixels(*stills.Runs().front(), view, most / 2.0) == most);
		CHECK(stills.TexelPixels(*stills.Runs().front(), view, most * 2.0) == most * 2.0);
	}
}


TEST_CASE("Still things: they shade alike whichever way they are chosen, by rays and by the cascades")
{
	// Crates before a white wall, the sun beside the camera, so that the wall has a shadow of each.
	enum class Way : std::uint8_t
	{
		Cpu,
		Gpu,
		None,
	};
	const auto shot = [](bool rays, Way way) -> TextureData
	{
		RendererOptions options = StageOptions();
		options.paths = {.rayShadows = rays, .rayOcclusion = rays, .rayReflections = false};
		Stage stage{options, Stage::kLoaded};
		if (!stage.pRenderer || stage.pRenderer->Paths().rayShadows.enabled != rays)
			return {};
		stage.Put(
		    "base/materials/white.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
		                                          "  - {name: baseColor, value: [1, 1, 1, 1]}\n");
		stage.files.AddMount({"content", JETTISON_COOKED_CONTENT_DIR, false});
		Animation::RegisterRigLoader(stage.resources);
		stage.pRenderer->SetStillsByGpu(way == Way::Gpu);
		stage.pRenderer->SetFadeInSeconds(0.0f);
		entt::registry &registry = stage.scene.Registry();
		registry.get<Scene::MeshComponent>(stage.box).material = "materials/white.material.yaml";
		registry.get<Scene::WorldTransformComponent>(stage.box).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, {0.0, 0.0, -5.0}), glm::dvec3{20.0, 20.0, 1.0});
		const entt::entity sun = registry.create();
		registry.emplace<Scene::SunComponent>(sun);
		registry.emplace<Scene::WorldTransformComponent>(sun).matrix =
		    glm::translate(glm::dmat4{1.0}, glm::dvec3{-0.4, 0.2, 1.0} * 1.0e11);
		constexpr const char *kModel = "models/crate.glb";
		Scene::StillModel model{
		    .model = kModel,
		    .rig = stage.resources.Load<Animation::Rig>(kModel),
		    .places = Places(130, 2.0f, 5),
		    .pose = {}};
		const entt::entity holder = registry.create();
		registry.emplace<Scene::TransformComponent>(
		    holder, Scene::TransformComponent{.scale = glm::vec3{0.2f}});
		if (way != Way::None)
			registry.emplace<Scene::StillThingsComponent>(holder).models.push_back(std::move(model));
		const Scene::SceneUpdateSystem update{&stage.resources};
		for (int frame = 0; frame < Stage::kSettled; ++frame)
		{
			update.Update(registry, 0.0f);
			stage.Frames(1);
		}
		return stage.Shot();
	};
	for (const bool rays : {false, true})
	{
		const TextureData chosen = shot(rays, Way::Gpu);
		if (chosen.bytes.empty())
		{
			MESSAGE("no device for it, not run, by rays: " << rays);
			continue;
		}
		CHECK(Difference(chosen, shot(rays, Way::Cpu)) == 0);
		CHECK(Difference(chosen, shot(rays, Way::None)) > 50);
	}
}
