#include <jettison/ui/Amount.h>
#include <jettison/ui/Published.h>
#include <jettison/ui/UiSystem.h>

#include <jettison/render/Overlay.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

using namespace Jettison;

namespace
{
constexpr double kStep = 1.0 / 60.0;

struct Bounds
{
	glm::vec2 least{std::numeric_limits<float>::max()};
	glm::vec2 most{std::numeric_limits<float>::lowest()};
};


// A game's document of one body, whose model has the player's health.
struct Page
{
	Test::Scratch scratch{"edge-tests"};
	Test::LogCapture log{{}, Core::Severity::Warning};
	Vfs::FileSystem files;
	Ui::Amount health{.now = 100.0, .most = 100.0};
	Ui::Published published;
	std::optional<Ui::UiSystem> ui;
	Ui::DocumentHandle document;
	double now{0.0};


	Page(std::string_view style, std::string_view body)
	{
		Ui::RegisterAmountTypes();
		scratch.Put(
		    "mod/ui/a.rml",
		    std::format(
		        "<rml><head><style>body {{ width: 640px; height: 480px; }} {}</style></head>"
		        "<body data-model=\"game\">{}</body></rml>",
		        style, body));
		files.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
		files.AddMount({"mod", scratch.Path("mod"), false});
		published.Bind("health", &health, "What is left of the player");
		ui.emplace(files, 640, 480);
		ui->Publish(published);
		document = ui->OpenPanel(ui->AddMod({"copper", 1, {0}}), "ui/a.rml");
		Frame();
	}


	void Frame()
	{
		now += kStep;
		ui->Update(now);
	}


	void Hurt(double left)
	{
		health.now = left;
		published.Changed("health");
		Frame();
	}


	// Where a draw's vertices are, before any transform.
	std::vector<glm::vec2> Points(const Render::OverlayDraw &draw) const
	{
		const Render::Overlay &overlay = ui->Overlay();
		std::vector<glm::vec2> points;
		for (std::uint32_t index = draw.firstIndex; index < draw.firstIndex + draw.indexCount; ++index)
			points.push_back(
			    overlay
			        .Vertices()[static_cast<std::size_t>(draw.vertexOffset) + overlay.Indices()[index]]
			        .position +
			    draw.translation);
		return points;
	}


	// Of every draw that is no clip mask's.
	std::vector<Bounds> Drawn() const
	{
		std::vector<Bounds> all;
		for (const Render::OverlayDraw &draw : ui->Overlay().Draws())
		{
			if (draw.mask != Render::OverlayMask::None && draw.mask != Render::OverlayMask::Clipped)
				continue;
			Bounds &bounds = all.emplace_back();
			for (const glm::vec2 &point : Points(draw))
				bounds = {glm::min(bounds.least, point), glm::max(bounds.most, point)};
		}
		return all;
	}
};


constexpr std::string_view kBar = "progress { display: block; position: absolute; left: 20px; top: "
                                  "30px; width: 100px; height: 100px; "
                                  "fill-image: /ui/white.png; transition: value 0.2s; }";
} // namespace


TEST_CASE("Edges: a round button's border is a ring, and what it holds is cut by the same circle")
{
	const Page page{
	    "#button { position: absolute; left: 40px; top: 50px; width: 52px; height: 52px; box-sizing: "
	    "border-box; border: 3px #fff8; border-radius: 26px; overflow: hidden; } "
	    "#in { width: 46px; height: 46px; background-color: #f00; }",
	    "<div id=\"button\"><div id=\"in\"/></div>"};
	const glm::vec2 middle{66.0f, 76.0f};
	bool ring = false;
	bool cut = false;
	for (const Render::OverlayDraw &draw : page.ui->Overlay().Draws())
	{
		const std::vector<glm::vec2> points = page.Points(draw);
		if (draw.mask == Render::OverlayMask::Clipped)
			continue;
		for (const glm::vec2 &point : points)
		{
			const float away = glm::distance(point, middle);
			const bool inner = away == doctest::Approx(23.0f).epsilon(0.001);
			if (draw.mask == Render::OverlayMask::Set)
				CHECK(inner);
			else
				CHECK((inner || away == doctest::Approx(26.0f).epsilon(0.001)));
		}

		// Of enough points that none of its sides shows: 64 round it, two triangles to each of a
		// ring's.
		cut |= draw.mask == Render::OverlayMask::Set && draw.indexCount > 90;
		ring |= draw.mask == Render::OverlayMask::None && draw.indexCount > 180;
	}
	CHECK(ring);
	CHECK(cut);
}


TEST_CASE("Edges: a button that glows is drawn over its shadow, which has nothing where the button is")
{
	Page page{
	    "#button { position: absolute; left: 40px; top: 50px; width: 52px; height: 52px; "
	    "background-color: #f00; border-radius: 26px; box-shadow: #ff0 0 0 10px 3px; }",
	    "<div id=\"button\"/>"};

	// The first frame made the shadow's picture.
	page.Frame();
	const std::vector<Render::OverlayDraw> &draws = page.ui->Overlay().Draws();
	const auto outside =
	    std::ranges::find(draws, Render::OverlayMask::SetInverse, &Render::OverlayDraw::mask);
	REQUIRE(outside != draws.end());
	REQUIRE(draws.end() - outside >= 3);
	CHECK(outside[1].mask == Render::OverlayMask::Clipped);
	CHECK(outside[1].texture != Render::kNoOverlayTexture);
	CHECK(outside[2].mask == Render::OverlayMask::None);
	CHECK(outside[2].texture == Render::kNoOverlayTexture);
}


TEST_CASE(
    "Edges: a fill ends partway through a pixel, whichever way it goes, and starts at a whole one")
{
	// From the left at 20, and from the top at 30, a hundred pixels each way.
	const auto of = [](std::string_view direction)
	{
		const Page page{kBar, std::format("<progress direction=\"{}\" value=\"0.508\"/>", direction)};
		const std::vector<Bounds> drawn = page.Drawn();
		REQUIRE(drawn.size() == 1);
		return drawn.front();
	};
	const auto near = [](float value) { return doctest::Approx(value).epsilon(0.0001); };
	const Bounds right = of("right");
	CHECK(right.least.x == 20.0f);
	CHECK(right.most.x == near(70.8f));
	const Bounds left = of("left");
	CHECK(left.least.x == near(69.2f));
	CHECK(left.most.x == 120.0f);
	const Bounds top = of("top");
	CHECK(top.least.y == near(79.2f));
	CHECK(top.most.y == 130.0f);
	const Bounds bottom = of("bottom");
	CHECK(bottom.least.y == 30.0f);
	CHECK(bottom.most.y == near(80.8f));
}


TEST_CASE(
    "Edges: a value glides by its transition, is the true one at once, and then draws nothing anew")
{
	Page page{kBar, "<progress id=\"bar\" data-attr-value=\"health.share\"/>"};
	CHECK(page.Drawn().front().most.x == 120.0f);
	page.Hurt(50.0);
	CHECK(page.ui->ElementAttribute(page.document, "bar", "value") == "0.5");
	float before = 120.0f;
	int between = 0;
	for (int frame = 0; frame < 20; ++frame)
	{
		page.Frame();
		const float end = page.Drawn().front().most.x;
		CHECK(end <= before);
		between += end < before && end > 70.0f ? 1 : 0;
		before = end;
	}
	CHECK(before == 70.0f);
	CHECK(between >= 8);
	const Render::OverlayDrawList still = page.ui->Overlay().DrawList();
	page.Frame();
	CHECK(page.ui->Overlay().DrawList() == still);

	// A second blow on the way is gone on from where the end is.
	page.Hurt(100.0);
	for (int frame = 0; frame < 5; ++frame)
		page.Frame();
	const float partway = page.Drawn().front().most.x;
	CHECK(partway > 75.0f);
	page.Hurt(0.0);
	page.Frame();
	CHECK(page.Drawn().front().most.x < partway + 6.0f);
	CHECK(page.Drawn().front().most.x > partway - 25.0f);
}


TEST_CASE("Edges: what data-style sets glides by its transition, and with none is set at once")
{
	constexpr std::string_view kStyle =
	    "div { position: absolute; left: 20px; top: 30px; height: 10px; background-color: #fff; }";
	constexpr std::string_view kBody = "<div data-style-width=\"200 * health.share + 'px'\"/>";
	{
		Page jumps{kStyle, kBody};
		CHECK(jumps.Drawn().front().most.x == 220.0f);
		jumps.Hurt(50.0);
		CHECK(jumps.Drawn().front().most.x == 120.0f);
	}
	Page glides{std::format("{} div {{ transition: width 0.2s; }}", kStyle), kBody};
	glides.Hurt(50.0);
	for (int frame = 0; frame < 5; ++frame)
		glides.Frame();
	CHECK(glides.Drawn().front().most.x < 200.0f);
	CHECK(glides.Drawn().front().most.x > 130.0f);
	for (int frame = 0; frame < 15; ++frame)
		glides.Frame();
	CHECK(glides.Drawn().front().most.x == 120.0f);
}
