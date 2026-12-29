#include <jettison/test/LogCapture.h>
#include <jettison/ui/UiSystem.h>

#include <jettison/core/File.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/render/Overlay.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/test/Checks.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <RmlUi/Core/ComputedValues.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Plugin.h>
#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <future>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Jettison;

namespace
{
enum class Standing
{
	Lawful,
	Grey,
	Black,
};

struct Good
{
	std::string name;
	std::int64_t ask{0};
	std::uint32_t stock{0};
};

struct Venue
{
	std::string station;
	Standing standing{Standing::Lawful};
	std::int64_t credits{0};
	std::vector<Good> goods;
};

struct Opaque
{
	int value{0};
};

struct HoldsOpaque
{
	Opaque opaque;
};


void RegisterTypes()
{
	static const bool registered = []
	{
		Reflect::RegisterEnum<Standing>("UiTests.Standing")
		    .Value<Standing::Lawful>("Lawful")
		    .Value<Standing::Grey>("Grey")
		    .Value<Standing::Black>("Black");
		Reflect::RegisterType<Good>("UiTests.Good")
		    .Field<&Good::name>("name")
		    .Field<&Good::ask>("ask")
		    .Field<&Good::stock>("stock");
		Reflect::RegisterType<Venue>("UiTests.Venue")
		    .Field<&Venue::station>("station")
		    .Field<&Venue::standing>("standing")
		    .Field<&Venue::credits>("credits")
		    .Field<&Venue::goods>("goods");
		Reflect::RegisterType<HoldsOpaque>("UiTests.HoldsOpaque").Field<&HoldsOpaque::opaque>("opaque");
		return true;
	}();
	(void)registered;
}

// The engine's fonts below a base and a mod mount of the case's own, removed when it goes.
class Scratch : public Test::Scratch
{
  public:
	Scratch() : Test::Scratch{"ui-tests"}
	{
		m_files.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
		for (const char *mount : {"base", "mod"})
		{
			std::filesystem::create_directories(Path(mount));
			m_files.AddMount({mount, Path(mount), false});
		}
	}


	const Vfs::FileSystem &Files() const
	{
		return m_files;
	}

  private:
	Vfs::FileSystem m_files;
};

// Counts the elements RmlUi makes while it is registered.
struct ElementCounter : Rml::Plugin
{
	int made{0};

	ElementCounter()
	{
		Rml::RegisterPlugin(this);
	}


	~ElementCounter() override
	{
		Rml::UnregisterPlugin(this);
	}


	int GetEventClasses() override
	{
		return EVT_ELEMENT;
	}


	void OnElementCreate(Rml::Element *) override
	{
		++made;
	}
};

constexpr const char *kMarketDocument = R"rml(<rml>
<head>
	<title>Market</title>
	<style>
		body { font-family: Droid Sans; font-size: 16px; width: 400px; height: 300px; }
		.row { display: block; height: 20px; }
	</style>
</head>
<body data-model="market">
	<p id="station">{{venue.station}}</p>
	<p id="standing">{{venue.standing}}</p>
	<p id="credits">{{venue.credits | thousands}}</p>
	<p id="count">{{venue.goods.size}} goods</p>
	<p id="none" data-if="venue.goods.size == 0">Nothing to trade</p>
	<div class="row" data-for="good, i : venue.goods">
		<span data-attr-id="'name-' + i">{{good.name}}</span>
		<span data-attr-id="'ask-' + i">{{good.ask}}</span>
		<button data-attr-id="'buy-' + i" data-event-click="buy(good.name, 10)">Buy</button>
	</div>
</body>
</rml>
)rml";


// The extent the overlay's vertices cover across, in pixels: of every draw, or of the draws of a
// texture that many texels wide; 0 for none.
float DrawnWidth(const Render::Overlay &overlay, std::optional<std::uint32_t> texels = std::nullopt)
{
	float left = std::numeric_limits<float>::max();
	float right = std::numeric_limits<float>::lowest();
	for (const Render::OverlayDraw &draw : overlay.Draws())
	{
		const Render::OverlayTexture *pTexture = overlay.FindTexture(draw.texture);
		if (texels && (pTexture == nullptr || pTexture->width != *texels))
			continue;
		for (std::uint32_t index = 0; index < draw.indexCount; ++index)
		{
			const auto &vertex = overlay.Vertices()
			                         [static_cast<std::size_t>(draw.vertexOffset) +
			                          overlay.Indices()[draw.firstIndex + index]];
			left = std::min(left, vertex.position.x + draw.translation.x);
			right = std::max(right, vertex.position.x + draw.translation.x);
		}
	}
	return right < left ? 0.0f : right - left;
}


// A binary PPM of one grey, which stb_image reads: an image file the suite writes itself.
std::string Ppm(int width, int height)
{
	return "P6\n" + std::to_string(width) + " " + std::to_string(height) + "\n255\n" +
	       std::string(static_cast<std::size_t>(width * height * 3), '\x80');
}

constexpr const char *kGalleryDocument =
    "<rml><head><style>img { display: block; } #wide { width: 64px; height: 32px; }"
    " #framed { display: block; width: 40px; height: 20px; decorator: image(frame.ppm); }"
    "</style></head><body><img id=\"wide\" src=\"wide.ppm\"/><img id=\"tall\" src=\"tall.ppm\"/>"
    "<div id=\"framed\"/></body></rml>";


// Big-endian words, as TrueType's tables are written.
class Words
{
  public:
	void U16(std::uint32_t value)
	{
		m_bytes.push_back(static_cast<char>((value >> 8) & 0xff));
		m_bytes.push_back(static_cast<char>(value & 0xff));
	}


	void U32(std::uint32_t value)
	{
		U16(value >> 16);
		U16(value & 0xffff);
	}


	void Pad()
	{
		while (m_bytes.size() % 4 != 0)
			m_bytes.push_back('\0');
	}


	std::string &Bytes()
	{
		return m_bytes;
	}

  private:
	std::string m_bytes;
};


// A TrueType font of the suite's own, written here so it is generated and carries no one's licence:
// the family "Fixture", whose one glyph, a square 800 units wide of a 1000-unit em, is mapped from 日
// (U+65E5), which none of the engine's fonts has. Unnamed, it has no name table, so no family.
std::string FixtureFont(bool named = true, std::uint32_t unitsPerEm = 1000)
{
	constexpr std::uint32_t kDay = 0x65e5;
	std::vector<std::pair<std::string, std::string>> tables;
	const auto table = [&tables](std::string tag, auto &&write)
	{
		Words words;
		write(words);
		tables.emplace_back(std::move(tag), std::move(words.Bytes()));
	};
	const auto negative = [](int value) { return static_cast<std::uint32_t>(value) & 0xffff; };

	table(
	    "cmap",
	    [&](Words &w)
	    {
		    w.U16(0), w.U16(1), w.U16(3), w.U16(1), w.U32(12); // one subtable, Windows Unicode
		    w.U16(4), w.U16(32), w.U16(0), w.U16(4), w.U16(4), w.U16(1), w.U16(0); // format 4, 2 runs
		    w.U16(kDay), w.U16(0xffff), w.U16(0);                                  // ends, pad
		    w.U16(kDay), w.U16(0xffff);                                            // starts
		    w.U16(negative(1 - static_cast<int>(kDay))), w.U16(1);                 // deltas: glyph 1
		    w.U16(0), w.U16(0);                                                    // range offsets
	    });
	table(
	    "glyf",
	    [&](Words &w)
	    {
		    w.U16(1), w.U16(100), w.U16(0), w.U16(900), w.U16(800); // one contour and its bounds
		    w.U16(3), w.U16(0);                                     // its last point, no instructions
		    w.U16(0x0101), w.U16(0x0101);                           // four points on the curve
		    w.U16(100), w.U16(0), w.U16(800), w.U16(0);             // x, as deltas
		    w.U16(0), w.U16(800), w.U16(0), w.U16(negative(-800));  // y
		    w.U16(0);                                               // to an even length
	    });
	table(
	    "head",
	    [&](Words &w)
	    {
		    w.U32(0x00010000), w.U32(0x00010000), w.U32(0), w.U32(0x5f0f3cf5);
		    w.U16(0x000b), w.U16(unitsPerEm);                 // flags, units per em
		    w.U32(0), w.U32(0), w.U32(0), w.U32(0);           // created, modified
		    w.U16(0), w.U16(0), w.U16(1000), w.U16(800);      // bounds
		    w.U16(0), w.U16(8), w.U16(2), w.U16(0), w.U16(0); // style, smallest size, hint, short loca
	    });
	table(
	    "hhea",
	    [&](Words &w)
	    {
		    w.U32(0x00010000), w.U16(800), w.U16(negative(-200)), w.U16(0), w.U16(1000);
		    w.U16(0), w.U16(0), w.U16(1000), w.U16(1), w.U16(0), w.U16(0);
		    w.U16(0), w.U16(0), w.U16(0), w.U16(0), w.U16(0), w.U16(2); // two metrics
	    });
	table("hmtx", [&](Words &w) { w.U16(500), w.U16(0), w.U16(1000), w.U16(100); });
	table("loca", [&](Words &w) { w.U16(0), w.U16(0), w.U16(18); }); // halved offsets
	table(
	    "maxp",
	    [&](Words &w)
	    {
		    w.U32(0x00010000), w.U16(2), w.U16(4), w.U16(1), w.U16(0), w.U16(0), w.U16(2);
		    for (int field = 0; field < 8; ++field)
			    w.U16(0);
	    });
	if (named)
		table(
		    "name",
		    [&](Words &w)
		    {
			    const std::string family = "Fixture";
			    const std::string style = "Regular";
			    const auto length = [](const std::string &text)
			    { return static_cast<std::uint32_t>(text.size() * 2); };
			    w.U16(0), w.U16(2), w.U16(30);
			    w.U16(3), w.U16(1), w.U16(0x409), w.U16(1), w.U16(length(family)), w.U16(0);
			    w.U16(3), w.U16(1), w.U16(0x409), w.U16(2), w.U16(length(style)), w.U16(length(family));
			    for (const char letter : family + style)
				    w.U16(static_cast<unsigned char>(letter));
		    });

	Words font;
	const auto count = static_cast<std::uint32_t>(tables.size());
	font.U32(0x00010000), font.U16(count), font.U16(128), font.U16(3), font.U16(count * 16 - 128);
	std::uint32_t offset = 12 + 16 * count;
	for (auto &[tag, bytes] : tables)
	{
		Words padded;
		padded.Bytes() = bytes;
		padded.Pad();
		bytes = padded.Bytes();
		std::uint32_t sum = 0;
		for (std::size_t at = 0; at < bytes.size(); at += 4)
			for (std::size_t byte = 0; byte < 4; ++byte)
				sum += static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + byte]))
				       << (24 - 8 * byte);
		font.Bytes() += tag;
		font.U32(sum), font.U32(offset), font.U32(static_cast<std::uint32_t>(bytes.size()));
		offset += static_cast<std::uint32_t>(bytes.size());
	}
	for (const auto &[tag, bytes] : tables)
		font.Bytes() += bytes;
	return font.Bytes();
}
} // namespace


TEST_CASE("Ui: a document shows what its data model is bound to, and reads it again once changed")
{
	RegisterTypes();
	Scratch scratch;
	scratch.Put("base/ui/market.rml", kMarketDocument);
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	ui.LoadFont("fonts/DroidSans.ttf");

	Venue venue{"Ostra Highport", Standing::Grey, 1250000, {{"Copper", 12, 400}, {"Tin", 41, 90}}};
	Ui::DataModel &model = ui.CreateDataModel("market");
	model.Bind("venue", &venue);
	std::vector<std::string> bought;
	model.BindEvent(
	    "buy",
	    [&bought](const Rml::VariantList &arguments)
	    {
		    REQUIRE(arguments.size() == 2);
		    bought.push_back(
		        arguments[0].Get<std::string>() + " x" +
		        std::to_string(arguments[1].Get<std::int64_t>()));
	    });

	const Ui::DocumentHandle document = ui.LoadDocument("ui/market.rml");
	CHECK(ui.OpenDocuments() == 1);
	CHECK_FALSE(ui.IsShown(document));
	ui.Show(document);
	ui.Update(0.0);
	CHECK(ui.IsShown(document));

	CHECK(ui.ElementText(document, "station") == "Ostra Highport");
	CHECK(ui.ElementText(document, "standing") == "Grey");
	CHECK(ui.ElementText(document, "credits") == "1,250,000");
	CHECK(ui.ElementText(document, "name-1") == "Tin");
	CHECK(ui.ElementText(document, "ask-1") == "41");
	CHECK(ui.ElementText(document, "count") == "2 goods");

	// A value moved: nothing reads it again until the model is told.
	venue.goods[1].ask = 44;
	venue.goods.push_back({"Gold", 130000, 2});
	model.Changed("venue");
	ui.Update(0.1);
	CHECK(ui.ElementText(document, "ask-1") == "44");
	CHECK(ui.ElementText(document, "name-2") == "Gold");
	CHECK(ui.ElementText(document, "count") == "3 goods");

	CHECK(ui.Click(document, "buy-2"));
	ui.Update(0.2);
	CHECK(bought == std::vector<std::string>{"Gold x10"});
	CHECK_FALSE(ui.Click(document, "no-such-element"));

	CHECK(ui.Problems() == 0);
}


// The rows a closed document's data-for would add are left behind in the model, by address, and an
// element made there later shows another row's values (the rmlui-closed-views patch).
TEST_CASE("Ui: a closed document's views are not run again")
{
	RegisterTypes();
	Scratch scratch;
	scratch.Put("base/ui/market.rml", kMarketDocument);
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	ui.LoadFont("fonts/DroidSans.ttf");
	Venue venue{"Ostra Highport", Standing::Grey, 0, {{"Copper", 12, 400}}};
	Ui::DataModel &model = ui.CreateDataModel("market");
	model.Bind("venue", &venue);
	model.BindEvent("buy", [](const Rml::VariantList &) {});
	const Ui::DocumentHandle document = ui.LoadDocument("ui/market.rml");
	ui.Show(document);
	ui.Update(0.0);

	ui.Close(document);
	venue.goods.push_back({"Tin", 41, 90});
	model.Changed("venue");
	const ElementCounter elements;
	ui.Update(0.1);
	CHECK(elements.made == 0);
	CHECK(ui.Problems() == 0);
}


TEST_CASE("Ui: a document draws into the overlay, and its glyphs are textures the overlay holds")
{
	RegisterTypes();
	Scratch scratch;
	scratch.Put("base/ui/market.rml", kMarketDocument);
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	ui.LoadFont("fonts/DroidSans.ttf");
	Venue venue{"Corva Refinery", Standing::Lawful, 0, {{"Copper", 12, 400}}};
	ui.CreateDataModel("market").Bind("venue", &venue);
	ui.CreateDataModel("market-unused");
	CHECK_THROWS_AS(ui.CreateDataModel("market"), std::logic_error);

	const Ui::DocumentHandle document = ui.LoadDocument("ui/market.rml");
	CHECK_FALSE(document.IsNull());
	ui.Update(0.0);

	// Hidden, it draws nothing.
	CHECK(ui.Overlay().Draws().empty());

	ui.Show(document);
	ui.Update(0.0);
	CHECK_FALSE(ui.Overlay().Draws().empty());
	CHECK_FALSE(ui.Overlay().Textures().empty());
	const bool textured = std::ranges::any_of(
	    ui.Overlay().Draws(), [&ui](const Render::OverlayDraw &draw)
	    { return ui.Overlay().FindTexture(draw.texture) != nullptr; });
	CHECK(textured);

	// Each frame's draws replace the last's.
	const std::size_t draws = ui.Overlay().Draws().size();
	ui.Update(0.1);
	CHECK(ui.Overlay().Draws().size() == draws);

	ui.Close(document);
	ui.Update(0.2);
	CHECK(ui.OpenDocuments() == 0);
	CHECK(ui.Overlay().Draws().empty());
	CHECK(ui.ElementText(document, "station").empty());

	// A handle to a closed document names nothing, whatever reuses its slot.
	const Ui::DocumentHandle again = ui.LoadDocument("ui/market.rml");
	CHECK_FALSE(again == document);
	CHECK_FALSE(again.IsNull());
	CHECK_FALSE(ui.IsShown(document));
}


TEST_CASE("Ui: a game's face under fonts/ draws what the engine's lack, and what none has is logged")
{
	Scratch scratch;
	scratch.Put("base/fonts/fixture.ttf", FixtureFont());
	scratch.Put("base/fonts/LICENSE.txt", "Not a face, so not read as one.");
	scratch.Put(
	    "base/ui/day.rml",
	    "<rml><head><style>body { font-family: Droid Sans; font-size: 20px; }</style></head>"
	    "<body><p id=\"day\">日日</p></body></rml>");
	std::size_t problems = 0;
	const auto drawnWidth = [&scratch, &problems](bool gameFonts)
	{
		// The engine's fallback face first, as the shell loads it, then the game's after it.
		Ui::UiSystem ui{scratch.Files(), 640, 480};
		ui.LoadFont("fonts/DroidSans.ttf", true);

		// The engine's own fonts, in the bottom mount, are not read again.
		if (gameFonts)
			CHECK(ui.LoadFallbackFonts("fonts", 1) == 1);

		// Read twice, so its character is met twice.
		ui.LoadDocument("ui/day.rml");
		const Ui::DocumentHandle document = ui.LoadDocument("ui/day.rml");
		ui.Show(document);
		ui.Update(0.0);
		problems = ui.Problems();
		return DrawnWidth(ui.Overlay());
	};

	// Two of the fixture's squares, 16 px each at 20 px and an advance of 20 px apart: 36 px across.
	const float drawn = drawnWidth(true);
	CHECK(problems == 0);
	CHECK(drawn == doctest::Approx(36.0f).epsilon(0.1));

	// Without it the two draw as Droid Sans's replacement, and the character is one problem, logged
	// once however often a document has it.
	CHECK(drawnWidth(false) != doctest::Approx(drawn));
	CHECK(problems == 1);
}


TEST_CASE("Ui: an em draws in its family's italic, and text in a face no font loaded is a problem")
{
	Scratch scratch;
	scratch.Put(
	    "base/ui/emphasis.rml", "<rml><head><link type=\"text/rcss\" href=\"base.rcss\"/></head>"
	                            "<body><p>Plain <em>kept</em> and <em>light</em></p></body></rml>");
	std::size_t problems = 0;
	std::size_t problemsLater = 0;
	const auto drawnWidth = [&scratch, &problems, &problemsLater](bool italic)
	{
		Ui::UiSystem ui{scratch.Files(), 640, 480};
		ui.LoadFont("fonts/Roboto-Medium.ttf");
		if (italic)
			ui.LoadFont("fonts/Roboto-Italic.ttf");
		const Ui::DocumentHandle document = ui.LoadDocument("ui/emphasis.rml");
		ui.Show(document);
		ui.Update(0.0);
		problems = ui.Problems();
		const float width = DrawnWidth(ui.Overlay());
		ui.Update(0.1);
		ui.Update(0.2);
		problemsLater = ui.Problems();
		return width;
	};

	// With the italic the emphasised words draw past the plain ones, and nothing is reported.
	const float drawn = drawnWidth(true);
	CHECK(problems == 0);

	// Without it RmlUi gives the ems no face, so they draw as nothing: only "Plain" and "and" are
	// left. RmlUi logs a warning for each text it lays out with no face, naming the element and the
	// face, which is counted a problem: one for each em, and none again for frames that lay nothing
	// out.
	const float plain = drawnWidth(false);
	MESSAGE("with the italic " << drawn << " px, without " << plain << " px");
	CHECK(plain > 0.0f);
	CHECK(drawn > plain + 40.0f);
	CHECK(problems == 2);
	CHECK(problemsLater == problems);
}


TEST_CASE("Ui: the theme set picks the base stylesheet's @media block of its name, Mocha with none")
{
	Scratch scratch;
	scratch.Put(
	    "base/ui/themed.rml", "<rml><head><link type=\"text/rcss\" href=\"base.rcss\"/></head>"
	                          "<body><p>Corva</p></body></rml>");
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	ui.LoadFont("fonts/Roboto-Medium.ttf");
	const Ui::DocumentHandle document = ui.LoadDocument("ui/themed.rml");
	ui.Show(document);
	double time = 0.0;
	const auto drawnIn = [&ui, &time](const std::array<std::uint8_t, 4> &colour)
	{
		ui.Update(time += 0.1);
		return std::ranges::any_of(
		    ui.Overlay().Vertices(),
		    [&colour](const Render::OverlayVertex &vertex) { return vertex.color == colour; });
	};

	// The text's role, Foreground: Mocha's #cdd6f4, Latte's #4c4f69.
	const std::array<std::uint8_t, 4> mocha{0xcd, 0xd6, 0xf4, 0xff};
	const std::array<std::uint8_t, 4> latte{0x4c, 0x4f, 0x69, 0xff};
	CHECK(drawnIn(mocha));
	ui.SetTheme("latte");
	CHECK(drawnIn(latte));
	CHECK_FALSE(drawnIn(mocha));

	// Mocha has no block of its own: its name, or none, is the plain rules.
	ui.SetTheme("mocha");
	CHECK(drawnIn(mocha));
	CHECK_FALSE(drawnIn(latte));
	ui.SetTheme("latte");
	ui.SetTheme("");
	CHECK(drawnIn(mocha));
	CHECK(ui.Problems() == 0);
}


TEST_CASE("Ui: each rule of the base stylesheet that carries a colour has its role's, in every theme")
{
	Scratch scratch;
	scratch.Put(
	    "base/ui/roles.rml",
	    "<rml><head><link type=\"text/rcss\" href=\"base.rcss\"/></head><body><div id=\"panel\" "
	    "class=\"panel\"/><p id=\"muted\" class=\"muted\"/><p id=\"faint\" class=\"faint\"/>"
	    "<p id=\"warning\" class=\"warning\"/><p id=\"danger\" class=\"danger\"/>"
	    "<table><thead><tr><td id=\"strong\"/></tr></thead><tbody><tr><td id=\"light\"/></tr></tbody>"
	    "</table><key id=\"key\"/><button id=\"rest\"/><button id=\"hover\"/><button id=\"active\"/>"
	    "<button id=\"disabled\" class=\"disabled\"/></body></rml>");
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	ui.Show(ui.LoadDocument("ui/roles.rml"));
	Rml::ElementDocument *document = ui.Context().GetDocument(0);
	REQUIRE(document != nullptr);
	const auto element = [document](const char *id) -> Rml::Element &
	{
		Rml::Element *found = document->GetElementById(id);
		REQUIRE(found != nullptr);
		return *found;
	};

	struct Roles
	{
		const char *theme;
		std::uint32_t background, surface, foreground, muted, faint, border, subtle, hover, primary,
		    onPrimary, warning, danger;
	};
	constexpr std::array kThemes{
	    Roles{
	        "mocha", 0x1e1e2e, 0x181825, 0xcdd6f4, 0xa6adc8, 0x6c7086, 0x313244, 0x45475a, 0x585b70,
	        0x89b4fa, 0x11111b, 0xf9e2af, 0xf38ba8},
	    Roles{
	        "latte", 0xeff1f5, 0xe6e9ef, 0x4c4f69, 0x6c6f85, 0x9ca0b0, 0xccd0da, 0xbcc0cc, 0xacb0be,
	        0x1e66f5, 0xeff1f5, 0xdf8e1d, 0xd20f39},
	    Roles{
	        "frappe", 0x303446, 0x292c3c, 0xc6d0f5, 0xa5adce, 0x737994, 0x414559, 0x51576d, 0x626880,
	        0x8caaee, 0x232634, 0xe5c890, 0xe78284},
	    Roles{
	        "macchiato", 0x24273a, 0x1e2030, 0xcad3f5, 0xa5adcb, 0x6e738d, 0x363a4f, 0x494d64, 0x5b6078,
	        0x8aadf4, 0x181926, 0xeed49f, 0xed8796},
	};
	double time = 0.0;
	for (const Roles &roles : kThemes)
	{
		CAPTURE(roles.theme);
		ui.SetTheme(roles.theme);
		element("hover").SetPseudoClass("hover", true);
		element("active").SetPseudoClass("active", true);
		ui.Update(time += 0.1);
		const auto hex = [](Rml::Colourb colour)
		{
			return std::uint32_t{colour.red} << 24U | std::uint32_t{colour.green} << 16U |
			       std::uint32_t{colour.blue} << 8U | colour.alpha;
		};
		const auto text = [&](const char *id) { return hex(element(id).GetComputedValues().color()); };
		const auto ground = [&](const char *id)
		{ return hex(element(id).GetComputedValues().background_color()); };
		const auto border = [&](const char *id)
		{ return hex(element(id).GetComputedValues().border_top_color()); };
		const auto role = [](std::uint32_t rgb, std::uint32_t alpha = 0xff)
		{ return rgb << 8U | alpha; };

		CHECK(hex(document->GetComputedValues().color()) == role(roles.foreground));
		CHECK(ground("panel") == role(roles.background, 0xf7));
		CHECK(border("panel") == role(roles.border));
		CHECK(text("muted") == role(roles.muted));
		CHECK(text("faint") == role(roles.faint));
		CHECK(text("warning") == role(roles.warning));
		CHECK(text("danger") == role(roles.danger));
		CHECK(border("strong") == role(roles.border));
		CHECK(border("light") == role(roles.border, 0x99));
		for (const char *control : {"key", "rest"})
		{
			CHECK(text(control) == role(roles.foreground));
			CHECK(ground(control) == role(roles.subtle));
			CHECK(border(control) == role(roles.border));
		}
		CHECK(ground("hover") == role(roles.hover));
		CHECK(text("active") == role(roles.onPrimary));
		CHECK(ground("active") == role(roles.primary));
		CHECK(text("disabled") == role(roles.faint));
		CHECK(ground("disabled") == role(roles.surface));
		CHECK(border("disabled") == role(roles.border));
	}
}


TEST_CASE("Ui: an element clipped by a rounded border, or rotated, clips its children by a mask")
{
	Scratch scratch;
	scratch.Put(
	    "base/ui/clip.rml",
	    "<rml><head><style>"
	    "div { display: block; }"
	    ".clip { overflow: hidden; width: 100px; height: 100px; }"
	    "#rounded { position: absolute; border-radius: 30px; }"
	    "#rotated { position: absolute; left: 200px; transform: rotate(20deg); }"
	    "#nested { margin: 50px 0px 0px 50px; border-radius: 30px; }"
	    ".fill { margin: -20px 0px 0px -20px; width: 160px; height: 160px; background-color: #e08020; }"
	    "</style></head><body>"
	    "<div id=\"rounded\" class=\"clip\"><div class=\"fill\"/></div>"
	    "<div id=\"rotated\" class=\"clip\">"
	    "<div id=\"nested\" class=\"clip\"><div class=\"fill\"/></div></div>"
	    "</body></rml>");
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	ui.Show(ui.LoadDocument("ui/clip.rml"));
	ui.Update(0.0);
	CHECK(ui.Problems() == 0);

	// The rounded element's mask, set over the whole frame, and its fill drawn under it and scissored
	// to it too. Then the rotated element's, set when its child is drawn, which has no background, and
	// for the fill the nested element's rounded mask intersected with the rotated square: no scissor,
	// since the rotated element's is projected elsewhere, and every draw moved by the rotation.
	using Render::OverlayMask;
	const std::vector<Render::OverlayDraw> &draws = ui.Overlay().Draws();
	const std::array<std::pair<OverlayMask, int>, 6> expected{{
	    {OverlayMask::Set, 1},
	    {OverlayMask::Clipped, 1},
	    {OverlayMask::Set, 1},
	    {OverlayMask::Set, 1},
	    {OverlayMask::Intersect, 1},
	    {OverlayMask::Clipped, 2},
	}};
	REQUIRE(draws.size() == expected.size());
	for (std::size_t index = 0; index < draws.size(); ++index)
	{
		CAPTURE(index);
		CHECK(draws[index].mask == expected[index].first);
		CHECK(draws[index].maskReference == expected[index].second);
		CHECK(draws[index].scissor.has_value() == (index == 1));
		CHECK(draws[index].transform.has_value() == (index >= 2));
	}
}


TEST_CASE("Ui: filters, a mask image and a blurred box shadow draw through layers, gradients by stops")
{
	Scratch scratch;
	scratch.Put(
	    "base/ui/effects.rml",
	    "<rml><head><style>"
	    "div { display: block; position: absolute; width: 100px; height: 100px; "
	    "background-color: #3060c0; }"
	    "#filtered { filter: blur(4px) grayscale(100%); }"
	    "#masked { left: 200px; mask-image: linear-gradient(90deg, #000f, #0000); }"
	    "#shadowed { left: 400px; box-shadow: #000c 8px 8px 12px 0px; }"
	    "#striped { top: 200px; "
	    "decorator: repeating-linear-gradient(90deg, #ff0000 0px, #0000ff 20px); }"
	    "</style></head><body>"
	    "<div id=\"filtered\"/><div id=\"masked\"/><div id=\"shadowed\"/><div id=\"striped\"/>"
	    "</body></rml>");
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	ui.Show(ui.LoadDocument("ui/effects.rml"));
	ui.Update(0.0);
	CHECK(ui.Problems() == 0);

	using Render::OverlayFilterKind;
	using Render::OverlayOperation;
	const Render::Overlay &overlay = ui.Overlay();
	CHECK(overlay.TopLayer() == 0);
	std::vector<const Render::OverlayDraw *> composites;
	std::size_t saves = 0;
	std::size_t masks = 0;
	for (const Render::OverlayDraw &draw : overlay.Draws())
	{
		if (draw.operation == OverlayOperation::Composite)
			composites.push_back(&draw);
		saves += draw.operation == OverlayOperation::SaveTexture ? 1 : 0;
		masks += draw.operation == OverlayOperation::SaveMask ? 1 : 0;
	}

	// The filtered element's layer through its two filters, the masked one's through its mask, and the
	// shadow's blur, in the layer RmlUi saves as the shadow's texture.
	REQUIRE(composites.size() == 3);
	REQUIRE(composites[0]->filterCount == 2);
	const auto &filters = overlay.Filters();
	CHECK(filters[composites[0]->firstFilter].kind == OverlayFilterKind::Blur);
	CHECK(filters[composites[0]->firstFilter].amount == doctest::Approx(4.0f));
	CHECK(filters[composites[0]->firstFilter + 1].kind == OverlayFilterKind::ColourMatrix);
	REQUIRE(composites[1]->filterCount == 1);
	CHECK(filters[composites[1]->firstFilter].kind == OverlayFilterKind::MaskImage);
	CHECK(masks == 1);
	CHECK(saves == 1);

	// The shadow's texture is drawn, and the stripes repeat their two stops, a fifth of the way apart.
	const auto saved =
	    std::ranges::find(
	        overlay.Draws(), OverlayOperation::SaveTexture, &Render::OverlayDraw::operation)
	        ->texture;
	CHECK(
	    std::ranges::any_of(
	        overlay.Draws(), [&](const auto &draw)
	        { return draw.operation == OverlayOperation::Draw && draw.texture == saved; }));
	const auto striped =
	    std::ranges::find(overlay.Gradients(), true, &Render::OverlayGradient::repeating);
	REQUIRE(striped != overlay.Gradients().end());
	CHECK(striped->shape == Render::OverlayGradientShape::Linear);
	REQUIRE(striped->stops.size() == 2);
	CHECK(striped->stops[1].position == doctest::Approx(0.2f));
}


TEST_CASE("Ui: a shader the UI does not draw is logged, and its element drawn without it")
{
	Scratch scratch;
	scratch.Put(
	    "base/ui/unknown.rml",
	    "<rml><head><style>"
	    "div { display: block; width: 100px; height: 100px; decorator: shader(\"creation\"); }"
	    "</style></head><body><div/></body></rml>");
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	ui.Show(ui.LoadDocument("ui/unknown.rml"));
	ui.Update(0.0);
	// Ours, naming it, and RmlUi's, that the decorator has nothing to draw.
	CHECK(ui.Problems() == 2);
	CHECK(ui.Overlay().Gradients().empty());
}


TEST_CASE("Ui: a mod's mount over the base restyles a screen by shadowing its stylesheet")
{
	Scratch scratch;
	scratch.Put(
	    "base/ui/panel.rml", "<rml><head><link type=\"text/rcss\" href=\"panel.rcss\"/></head>"
	                         "<body><div id=\"panel\"/></body></rml>");
	scratch.Put(
	    "base/ui/panel.rcss",
	    "#panel { display: block; width: 100px; height: 50px; background-color: #336699; }");
	const auto drawnWidth = [&scratch]
	{
		Ui::UiSystem ui{scratch.Files(), 640, 480};
		const Ui::DocumentHandle document = ui.LoadDocument("ui/panel.rml");
		ui.Show(document);
		ui.Update(0.0);
		CHECK(ui.Problems() == 0);
		return DrawnWidth(ui.Overlay());
	};
	CHECK(drawnWidth() == doctest::Approx(100.0f));

	// RmlUi keeps a stylesheet for the run once it has read it, so a mod is mounted before the UI is
	// made, as the shell mounts its mounts.
	scratch.Put(
	    "mod/ui/panel.rcss",
	    "#panel { display: block; width: 300px; height: 50px; background-color: #993366; }");
	CHECK(drawnWidth() == doctest::Approx(300.0f));
}


TEST_CASE("Ui: a mod's patch.rcss is appended to the stylesheet below it, and its rules win")
{
	Scratch scratch;
	scratch.Put(
	    "base/ui/panel.rml", "<rml><head><link type=\"text/rcss\" href=\"panel.rcss\"/></head>"
	                         "<body><div id=\"panel\"/></body></rml>");
	scratch.Put(
	    "base/ui/panel.rcss",
	    "#panel { display: block; width: 100px; height: 50px; background-color: #336699; }");

	// The patch comes after the base's rule, so its width wins.
	scratch.Put("mod/ui/panel.patch.rcss", "#panel { width: 200px; }");
	const auto drawnWidth = [&scratch]
	{
		Ui::UiSystem ui{scratch.Files(), 640, 480};
		const Ui::DocumentHandle document = ui.LoadDocument("ui/panel.rml");
		ui.Show(document);
		ui.Update(0.0);
		CHECK(ui.Problems() == 0);
		return DrawnWidth(ui.Overlay());
	};
	CHECK(drawnWidth() == doctest::Approx(200.0f));
}


TEST_CASE("Ui: a stylesheet changed on the disk restyles the document that links it, read again")
{
	Scratch scratch;
	scratch.Put(
	    "base/ui/panel.rml", "<rml><head><link type=\"text/rcss\" href=\"panel.rcss\"/></head>"
	                         "<body><div id=\"panel\"/></body></rml>");
	scratch.Put(
	    "base/ui/panel.rcss",
	    "#panel { display: block; width: 100px; height: 50px; background-color: #336699; }");
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	const Ui::DocumentHandle document = ui.LoadDocument("ui/panel.rml");
	ui.Show(document);
	ui.Update(0.0);
	CHECK(DrawnWidth(ui.Overlay()) == doctest::Approx(100.0f));
	CHECK(ui.ReloadChanged() == 0);

	// A different length, so the change shows in the file's size whatever the clock's resolution.
	scratch.Put(
	    "base/ui/panel.rcss",
	    "#panel { display: block; width: 50px; height: 50px; background-color: #336699; }");
	Core::SetLogLevel("resource", Core::Severity::Debug);
	const Test::LogCapture said{"resource", Core::Severity::Debug};
	CHECK(ui.ReloadChanged() == 1);
	CHECK(said.Messages() == std::vector<std::string>{"'ui/panel.rcss' reloaded"});
	Core::ResetLogLevel("resource");
	ui.Update(0.1);
	CHECK(DrawnWidth(ui.Overlay()) == doctest::Approx(50.0f));
	CHECK(ui.IsShown(document));
	CHECK(ui.ReloadChanged() == 0);

	// A patch a mod adds beside it is a change too.
	scratch.Put("mod/ui/panel.patch.rcss", "#panel { width: 200px; }");
	CHECK(ui.ReloadChanged() == 1);
	ui.Update(0.2);
	CHECK(DrawnWidth(ui.Overlay()) == doctest::Approx(200.0f));
	CHECK(ui.Problems() == 0);
}


TEST_CASE("Ui: a document read again without a stylesheet it had stays as it was until it is back")
{
	Scratch scratch;
	const std::string document = "<rml><head><link type=\"text/rcss\" href=\"panel.rcss\"/></head>"
	                             "<body><div id=\"panel\"/></body></rml>";
	const std::string sheet =
	    "#panel { display: block; width: 100px; height: 50px; background-color: #336699; }";
	scratch.Put("base/ui/panel.rml", document);
	scratch.Put("base/ui/panel.rcss", sheet);
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	const Ui::DocumentHandle panel = ui.LoadDocument("ui/panel.rml");
	ui.Show(panel);
	ui.Update(0.0);

	scratch.Remove("base/ui/panel.rcss");
	CHECK(ui.ReloadChanged() == 0);
	ui.Update(0.1);
	CHECK(ui.IsShown(panel));
	CHECK(DrawnWidth(ui.Overlay()) == doctest::Approx(100.0f));
	CHECK_THROWS_AS(ui.SetLanguage("en"), std::runtime_error);
	ui.Update(0.2);
	CHECK(DrawnWidth(ui.Overlay()) == doctest::Approx(100.0f));

	scratch.Put("base/ui/panel.rcss", sheet);
	CHECK(ui.ReloadChanged() == 1);
	ui.Update(0.3);
	CHECK(DrawnWidth(ui.Overlay()) == doctest::Approx(100.0f));

	// One that never had it is read again without it.
	scratch.Put(
	    "base/ui/bare.rml", "<rml><head><link type=\"text/rcss\" href=\"none.rcss\"/></head>"
	                        "<body><p id=\"text\">one</p></body></rml>");
	const Ui::DocumentHandle bare = ui.LoadDocument("ui/bare.rml");
	scratch.Put(
	    "base/ui/bare.rml", "<rml><head><link type=\"text/rcss\" href=\"none.rcss\"/></head>"
	                        "<body><p id=\"text\">two!</p></body></rml>");
	CHECK(ui.ReloadChanged() == 2);
	CHECK(ui.ElementText(bare, "text") == "two!");
}


TEST_CASE("Ui: a document read again keeps its handle, its data model and the model's events")
{
	RegisterTypes();
	Scratch scratch;
	scratch.Put("base/ui/market.rml", kMarketDocument);
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	ui.LoadFont("fonts/DroidSans.ttf");
	Venue venue{"Ostra Highport", Standing::Grey, 1250000, {{"Copper", 12, 400}}};
	Ui::DataModel &model = ui.CreateDataModel("market");
	model.Bind("venue", &venue);
	std::vector<std::string> bought;
	model.BindEvent(
	    "buy", [&bought](const Rml::VariantList &arguments)
	    { bought.push_back(arguments[0].Get<std::string>()); });
	const Ui::DocumentHandle document = ui.LoadDocument("ui/market.rml");
	ui.Show(document);
	ui.Update(0.0);

	std::string edited = kMarketDocument;
	edited.replace(edited.find("goods</p>"), 9, "goods for sale</p>");
	scratch.Put("base/ui/market.rml", edited);
	CHECK(ui.ReloadChanged() == 1);
	ui.Update(0.1);
	CHECK(ui.IsShown(document));
	CHECK(ui.ElementText(document, "count") == "1 goods for sale");
	CHECK(ui.ElementText(document, "station") == "Ostra Highport");

	venue.station = "Corva Refinery";
	model.Changed("venue");
	ui.Update(0.2);
	CHECK(ui.ElementText(document, "station") == "Corva Refinery");
	CHECK(ui.Click(document, "buy-0"));
	ui.Update(0.3);
	CHECK(bought == std::vector<std::string>{"Copper"});
	CHECK(ui.Problems() == 0);

	// A document that no longer loads leaves the one read before, and is not tried again until it
	// changes again.
	scratch.Remove("base/ui/market.rml");
	CHECK(ui.ReloadChanged() == 0);
	ui.Update(0.4);
	CHECK(ui.IsShown(document));
	CHECK(ui.ElementText(document, "count") == "1 goods for sale");
	CHECK(ui.ReloadChanged() == 0);
	scratch.Put("base/ui/market.rml", kMarketDocument);
	CHECK(ui.ReloadChanged() == 1);
	ui.Update(0.5);
	CHECK(ui.ElementText(document, "count") == "1 goods");
}


TEST_CASE("Ui: RmlUi's debugger draws into the overlay while it is shown, and nothing once hidden")
{
	Scratch scratch;
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	ui.LoadFont("fonts/DroidSans.ttf");
	ui.Update(0.0);
	CHECK(ui.Overlay().Draws().empty());

	ui.ShowDebugger(true);
	ui.Update(0.1);
	CHECK_FALSE(ui.Overlay().Draws().empty());
	CHECK(ui.OpenDocuments() == 0);

	ui.ShowDebugger(false);
	ui.Update(0.2);
	CHECK(ui.Overlay().Draws().empty());
	ui.ShowDebugger(true);
	ui.Update(0.3);
	CHECK_FALSE(ui.Overlay().Draws().empty());
	CHECK(ui.Problems() == 0);
}


TEST_CASE("Ui: a document's image is decoded on the I/O worker, and drawn once it is there")
{
	Scratch scratch;
	scratch.Put("base/ui/wide.ppm", Ppm(4, 2));
	scratch.Put("base/ui/tall.ppm", Ppm(3, 6));
	scratch.Put("base/ui/frame.ppm", Ppm(5, 5));
	scratch.Put("base/ui/gallery.rml", kGalleryDocument);
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{scratch.Files(), worker, {.hotReload = false}};
	Ui::UiSystem ui{scratch.Files(), 640, 480, &resources};
	const Ui::DocumentHandle document = ui.LoadDocument("ui/gallery.rml");
	ui.Show(document);
	ui.Update(0.0);

	// Until the manager has them the images draw nothing, and each is laid out at its size from the
	// first, read from its header.
	CHECK(resources.Loading() == 3);
	CHECK(DrawnWidth(ui.Overlay(), 4) == 0.0f);
	CHECK(DrawnWidth(ui.Overlay(), 3) == 0.0f);
	CHECK(DrawnWidth(ui.Overlay(), 5) == 0.0f);
	ui.Update(0.1);
	CHECK(DrawnWidth(ui.Overlay(), 4) == 0.0f);

	worker.WaitIdle();
	resources.Update();
	CHECK(resources.Loading() == 0);
	ui.Update(0.2);
	CHECK(DrawnWidth(ui.Overlay(), 4) == doctest::Approx(64.0f));
	CHECK(DrawnWidth(ui.Overlay(), 3) == doctest::Approx(3.0f));
	CHECK(DrawnWidth(ui.Overlay(), 5) == doctest::Approx(40.0f));

	// The document read again draws them at once: RmlUi keeps the textures by path.
	scratch.Put("base/ui/gallery.rml", std::string{kGalleryDocument} + "\n");
	CHECK(ui.ReloadChanged() == 1);
	ui.Update(0.3);
	CHECK(resources.Loading() == 0);
	CHECK(DrawnWidth(ui.Overlay(), 4) == doctest::Approx(64.0f));
	CHECK(DrawnWidth(ui.Overlay(), 3) == doctest::Approx(3.0f));
	CHECK(ui.Problems() == 0);
}


TEST_CASE("Ui: an image still decoding when its document is read again is drawn in the one read again")
{
	Scratch scratch;
	scratch.Put("base/ui/wide.ppm", Ppm(4, 2));
	scratch.Put("base/ui/tall.ppm", Ppm(3, 6));
	scratch.Put("base/ui/frame.ppm", Ppm(5, 5));
	scratch.Put("base/ui/gallery.rml", kGalleryDocument);
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{scratch.Files(), worker, {.hotReload = false}};
	Ui::UiSystem ui{scratch.Files(), 640, 480, &resources};
	const Ui::DocumentHandle document = ui.LoadDocument("ui/gallery.rml");
	ui.Show(document);
	ui.Update(0.0);
	CHECK(resources.Loading() == 3);

	scratch.Put("base/ui/gallery.rml", std::string{kGalleryDocument} + "\n");
	CHECK(ui.ReloadChanged() == 1);
	ui.Update(0.1);
	worker.WaitIdle();
	resources.Update();
	ui.Update(0.2);
	CHECK(ui.IsShown(document));
	CHECK(DrawnWidth(ui.Overlay(), 4) == doctest::Approx(64.0f));
	CHECK(DrawnWidth(ui.Overlay(), 3) == doctest::Approx(3.0f));
	CHECK(ui.Problems() == 0);
}


namespace
{
constexpr const char *kAtlasDocument =
    "<rml><head><style>@spritesheet sheet { src: atlas.ppm; tile: 2px 0px 3px 8px; }"
    " img { display: block; } #framed { display: block; width: 30px; height: 80px;"
    " decorator: image(tile); }</style></head><body><img id=\"plain\" src=\"atlas.ppm\"/>"
    "<img id=\"sprite\" sprite=\"tile\"/><div id=\"framed\"/></body></rml>";


// The furthest across it each draw of the texture of that width reaches.
std::vector<float> Reaches(const Render::Overlay &overlay, std::uint32_t width)
{
	std::vector<float> reaches;
	for (const Render::OverlayDraw &draw : overlay.Draws())
	{
		const Render::OverlayTexture *pTexture = overlay.FindTexture(draw.texture);
		if (pTexture == nullptr || pTexture->width != width)
			continue;
		float reach = 0.0f;
		for (std::uint32_t index = 0; index < draw.indexCount; ++index)
			reach = std::max(
			    reach, overlay
			               .Vertices()
			                   [static_cast<std::size_t>(draw.vertexOffset) +
			                    overlay.Indices()[draw.firstIndex + index]]
			               .uv.x);
		reaches.push_back(reach);
	}
	return reaches;
}
} // namespace


TEST_CASE("Ui: an image, a sprite and a decorator sharing an atlas each draw their own texels of it")
{
	Scratch scratch;
	scratch.Put("base/ui/atlas.ppm", Ppm(8, 8));
	scratch.Put("base/ui/atlas.rml", kAtlasDocument);
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{scratch.Files(), worker, {.hotReload = false}};
	Ui::UiSystem ui{scratch.Files(), 640, 480, &resources};
	ui.Show(ui.LoadDocument("ui/atlas.rml"));
	ui.Update(0.0);
	CHECK(resources.Loading() == 1);
	worker.WaitIdle();
	resources.Update();
	ui.Update(0.1);

	// All of it, then the tile's columns 2 to 4, twice.
	const std::vector<float> reaches = Reaches(ui.Overlay(), 8);
	REQUIRE(reaches.size() == 3);
	CHECK(reaches[0] == doctest::Approx(1.0f));
	CHECK(reaches[1] == doctest::Approx(0.625f));
	CHECK(reaches[2] == doctest::Approx(0.625f));
	CHECK(ui.Problems() == 0);
}


TEST_CASE("Ui: an atlas changed between its layout and its decode is laid out by the one decoded")
{
	Scratch scratch;
	const std::string atlas = Ppm(8, 4096);
	scratch.Put("base/ui/atlas.ppm", atlas);
	scratch.Put("base/ui/atlas.rml", kAtlasDocument);
	Jobs::IoWorker worker;
	std::promise<void> gate;
	worker.Enqueue([opened = gate.get_future().share()] { opened.wait(); }, [] {});
	Resource::ResourceManager resources{scratch.Files(), worker, {.hotReload = false}};
	Ui::UiSystem ui{scratch.Files(), 640, 480, &resources};
	const std::uint64_t before = scratch.Files().BytesRead();
	const Ui::DocumentHandle document = ui.LoadDocument("ui/atlas.rml");
	ui.Show(document);
	ui.Update(0.0);

	// Laid out from its header alone.
	CHECK(scratch.Files().BytesRead() - before < atlas.size());
	scratch.Put("base/ui/atlas.ppm", Ppm(16, 8));
	gate.set_value();
	for (const double time : {0.1, 0.2})
	{
		worker.WaitIdle();
		resources.Update();
		ui.Update(time);
	}
	const std::vector<float> reaches = Reaches(ui.Overlay(), 16);
	REQUIRE(reaches.size() == 3);
	CHECK(reaches[0] == doctest::Approx(1.0f));
	CHECK(reaches[1] == doctest::Approx(0.3125f));
	CHECK(reaches[2] == doctest::Approx(0.3125f));
	CHECK(ui.IsShown(document));
	CHECK(ui.Problems() == 0);
}


TEST_CASE("Ui: an image missing or that does not decode is logged once, and stays blank")
{
	Scratch scratch;
	scratch.Put("base/ui/broken.ppm", "not an image");
	const std::string document =
	    "<rml><head><style>img { display: block; width: 20px; height: 20px; }</style></head><body>"
	    "<img src=\"missing.ppm\"/><img src=\"broken.ppm\"/></body></rml>";
	scratch.Put("base/ui/broken.rml", document);
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{scratch.Files(), worker, {.hotReload = false}};
	Ui::UiSystem ui{scratch.Files(), 640, 480, &resources};
	ui.Show(ui.LoadDocument("ui/broken.rml"));
	ui.Update(0.0);
	worker.WaitIdle();
	resources.Update();
	CHECK(resources.Loading() == 0);
	ui.Update(0.1);
	ui.Update(0.2);
	CHECK(ui.Problems() == 2);
	CHECK(ui.Overlay().Textures().empty());

	// Nor again for the document read again.
	scratch.Put("base/ui/broken.rml", document + "\n");
	CHECK(ui.ReloadChanged() == 1);
	ui.Update(0.3);
	worker.WaitIdle();
	resources.Update();
	ui.Update(0.4);
	CHECK(ui.Problems() == 2);
	CHECK(ui.Overlay().Textures().empty());
}


TEST_CASE("Ui: the mouse over a shown document's element is the UI's, and elsewhere the scene's")
{
	Scratch scratch;
	scratch.Put(
	    "base/ui/panel.rml",
	    "<rml><head><style>#panel { display: block; position: absolute; left: 10px; top: 10px;"
	    " width: 100px; height: 100px; }</style></head><body><div id=\"panel\"/></body></rml>");
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	const Ui::DocumentHandle document = ui.LoadDocument("ui/panel.rml");
	ui.Show(document);
	ui.Update(0.0);

	ui.Context().ProcessMouseMove(50, 50, 0);
	CHECK(ui.WantsMouse());
	ui.Context().ProcessMouseMove(400, 400, 0);
	CHECK_FALSE(ui.WantsMouse());

	// No element that takes text has focus, so keys are the game's.
	CHECK_FALSE(ui.WantsKeyboard());

	ui.Hide(document);
	ui.Update(0.1);
	ui.Context().ProcessMouseMove(50, 50, 0);
	CHECK_FALSE(ui.WantsMouse());
}


TEST_CASE("Ui: a slider that has the focus leaves the keys to the game")
{
	Scratch scratch;
	scratch.Put(
	    "base/ui/slider.rml",
	    "<rml><head><style>body { width: 100%; height: 100%; }"
	    " input { display: block; width: 200px; height: 20px; tab-index: auto; }</style></head>"
	    "<body><input id=\"slider\" type=\"range\" min=\"0\" max=\"10\"/>"
	    "<input id=\"name\" type=\"text\"/></body></rml>");
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	ui.LoadFont("fonts/DroidSans.ttf");
	const Ui::DocumentHandle document = ui.LoadDocument("ui/slider.rml");
	ui.Show(document);
	ui.Update(0.0);
	Rml::Context &context = ui.Context();
	const auto next = [&]() -> std::string
	{
		context.ProcessKeyDown(Rml::Input::KI_TAB, 0);
		return context.GetFocusElement()->GetId();
	};
	CHECK(next() == "slider");
	CHECK_FALSE(ui.WantsKeyboard());
	CHECK(next() == "name");
	CHECK(ui.WantsKeyboard());
}


TEST_CASE("Ui: a text field pastes from the clipboard the UI is given, and copies to it")
{
	Scratch scratch;
	scratch.Put(
	    "base/ui/fields.rml",
	    "<rml><head><style>body { font-family: Droid Sans; font-size: 16px; }"
	    " input { display: block; position: absolute; left: 10px; width: 300px; height: 20px; }"
	    " #key { top: 10px; } #token { top: 50px; }</style></head><body>"
	    "<input id=\"key\" type=\"text\"/><input id=\"token\" type=\"password\"/></body></rml>");
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	ui.LoadFont("fonts/DroidSans.ttf");
	std::string desktop = "4f2a9c";
	ui.SetClipboard(
	    {[&desktop] { return desktop; }, [&desktop](const std::string &text) { desktop = text; }});
	const Ui::DocumentHandle document = ui.LoadDocument("ui/fields.rml");
	ui.Show(document);
	ui.Update(0.0);
	Rml::Context &context = ui.Context();
	const auto click = [&context](int x, int y)
	{
		context.ProcessMouseMove(x, y, 0);
		context.ProcessMouseButtonDown(0, 0);
		context.ProcessMouseButtonUp(0, 0);
	};

	click(50, 20);
	REQUIRE(ui.WantsKeyboard());
	context.ProcessKeyDown(Rml::Input::KI_V, Rml::Input::KM_CTRL);
	ui.Update(0.1);
	CHECK(ui.ElementAttribute(document, "key", "value") == "4f2a9c");

	// The masked field pastes as well, and a selection copied goes to the desktop's clipboard.
	click(50, 60);
	context.ProcessKeyDown(Rml::Input::KI_V, Rml::Input::KM_CTRL);
	ui.Update(0.2);
	CHECK(ui.ElementAttribute(document, "token", "value") == "4f2a9c");
	desktop = "none";
	click(50, 20);
	context.ProcessKeyDown(Rml::Input::KI_A, Rml::Input::KM_CTRL);
	context.ProcessKeyDown(Rml::Input::KI_C, Rml::Input::KM_CTRL);
	CHECK(desktop == "4f2a9c");
	CHECK(ui.Problems() == 0);
}


TEST_CASE("Ui: a vector of bool, whose elements have no address, is refused by name")
{
	Scratch scratch;
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	std::vector<bool> flags{false, true};
	Ui::DataModel &model = ui.CreateDataModel("flags");
	const std::string refused = Test::Refusal<std::logic_error>([&] { model.Bind("flags", &flags); });
	CHECK(Test::Contains(refused, "flags"));
}


TEST_CASE("Ui: what cannot work is refused when it is set up, by name")
{
	RegisterTypes();
	Scratch scratch;
	Ui::UiSystem ui{scratch.Files(), 640, 480};

	// RmlUi is one instance a process.
	CHECK_THROWS_AS(Ui::UiSystem(scratch.Files(), 640, 480), std::logic_error);

	CHECK_THROWS_AS(ui.LoadDocument("ui/missing.rml"), std::runtime_error);
	CHECK_THROWS_AS(ui.LoadFont("fonts/missing.ttf"), std::runtime_error);

	Ui::DataModel &model = ui.CreateDataModel("checks");
	Venue venue;
	model.Bind("venue", &venue);
	CHECK_THROWS_AS(model.Bind("venue", &venue), std::logic_error);
	model.BindEvent("buy", [](const Rml::VariantList &) {});
	CHECK_THROWS_AS(model.BindEvent("buy", [](const Rml::VariantList &) {}), std::logic_error);

	HoldsOpaque holds;
	CHECK_THROWS_WITH_AS(
	    model.Bind("holds", &holds),
	    "DataModel: 'holds.opaque' is of a type the UI cannot show (one Reflect has not registered)",
	    std::logic_error);
}


TEST_CASE("Ui: a font whose header or tables do not fit it is refused before FreeType reads it")
{
	using namespace std::string_literals;
	const auto be = [](std::uint32_t value, int bytes)
	{
		std::string text;
		for (int index = bytes - 1; index >= 0; --index)
			text.push_back(static_cast<char>((value >> (8 * index)) & 0xffu));
		return text;
	};
	const std::string header = be(0x00010000, 4) + be(1, 2) + std::string(6, '\0');
	Scratch scratch;
	scratch.Put("base/fonts/text.ttf", "not a font, if long enough to be read as one");
	scratch.Put("base/fonts/table-past.ttf", header + "glyf" + be(0, 4) + be(1000, 4) + be(16, 4));
	scratch.Put("base/fonts/too-many.ttf", be(0x00010000, 4) + be(100, 2) + std::string(22, '\0'));
	scratch.Put("base/fonts/no-fonts.ttc", "ttcf"s + be(0x00010000, 4) + be(0, 4));
	scratch.Put("base/fonts/font-past.ttc", "ttcf"s + be(0x00010000, 4) + be(1, 4) + be(4096, 4));
	scratch.Put("base/fonts/large.ttf", header + std::string(std::size_t{32} * 1024 * 1024, '\0'));
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	const auto refusal = [&ui](const char *path)
	{
		try
		{
			ui.LoadFont(path);
		}
		catch (const std::runtime_error &error)
		{
			return std::string{error.what()};
		}
		return std::string{};
	};
	CHECK(refusal("fonts/text.ttf") == "The font 'fonts/text.ttf' is not a TrueType or OpenType font");
	CHECK(
	    refusal("fonts/table-past.ttf") ==
	    "The font 'fonts/table-past.ttf' has a table of 16 bytes at 1000, past its end");
	CHECK(
	    refusal("fonts/too-many.ttf") ==
	    "The font 'fonts/too-many.ttf' lists 100 tables, which its directory does not hold");
	CHECK(
	    refusal("fonts/no-fonts.ttc") ==
	    "The font 'fonts/no-fonts.ttc' is a collection of 0 fonts, which its header does not hold");
	CHECK(
	    refusal("fonts/font-past.ttc") ==
	    "The font 'fonts/font-past.ttc' has a table directory past its end");
	CHECK(
	    refusal("fonts/large.ttf") ==
	    "The font 'fonts/large.ttf' is 33554444 bytes, more than the 33554432 a font may be");
	CHECK(refusal("fonts/Karla-Regular.ttf").empty());

	// A face that names no family, which RmlUi read a null name from, found by the font fuzz target.
	scratch.Put("base/fonts/unnamed.ttf", FixtureFont(false));
	CHECK(refusal("fonts/unnamed.ttf") == "UiSystem: the font 'fonts/unnamed.ttf' did not load");
}


// The rmlui-null-glyphs patch (docs/faults-of-others.md): FreeType gives such a glyph its size and no
// bitmap, which RmlUi copied from.
TEST_CASE("Ui: a glyph too large for FreeType to draw goes without a picture")
{
	// The least units to the em FreeType takes, and so a glyph of 40,000 pixels, past the 32,767 it
	// draws.
	constexpr std::uint32_t kLeastUnitsPerEm = 16;
	Scratch scratch;
	scratch.Put("base/fonts/huge.ttf", FixtureFont(true, kLeastUnitsPerEm));
	scratch.Put(
	    "base/ui/huge.rml", "<rml><head><style>body { font-family: Fixture; font-size: 800px; }</style>"
	                        "</head><body><p>日</p></body></rml>");
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	ui.LoadFont("fonts/huge.ttf");
	const Ui::DocumentHandle document = ui.LoadDocument("ui/huge.rml");
	ui.Show(document);
	ui.Update(0.0);
	CHECK(ui.IsShown(document));
}


TEST_CASE("Ui: a font cut short or with bytes changed is refused or draws, and reads nothing past it")
{
	const std::string whole = Core::ReadTextFile(
	    std::filesystem::path(JETTISON_ASSET_SOURCE_DIR) / "fonts/Karla-Regular.ttf");
	REQUIRE(!whole.empty());
	Scratch scratch;
	scratch.Put(
	    "base/ui/text.rml",
	    "<rml><head><style>body { font-family: Karla; font-size: 20px; }</style></head>"
	    "<body><p>Fuzzy jackdaws, 0123456789 &amp; more.</p></body></rml>");
	std::size_t loaded = 0;
	std::size_t refused = 0;
	std::size_t copy = 0;
	const auto load = [&](const std::string &bytes)
	{
		const std::string path = "fonts/malformed-" + std::to_string(copy++) + ".ttf";
		scratch.Put("base/" + path, bytes);
		Ui::UiSystem ui{scratch.Files(), 640, 480};
		try
		{
			ui.LoadFont(path);
			++loaded;
		}
		catch (const std::runtime_error &error)
		{
			CHECK(std::string_view{error.what()}.find(path) != std::string_view::npos);
			++refused;
		}
		ui.Show(ui.LoadDocument("ui/text.rml"));
		ui.Update(0.0);
	};
	for (std::size_t length = 0; length < whole.size(); length += 1 + length / 4)
		load(whole.substr(0, length));
	for (std::size_t at = 0; at < whole.size(); at += 1 + at / 8)
	{
		std::string changed = whole;
		changed[at] = static_cast<char>(changed[at] ^ 0x5a);
		load(changed);
	}
	CHECK(loaded >= 1);
	CHECK(refused >= 1);
}


TEST_CASE("Ui: a document too large or nested too deep is refused before RmlUi parses it")
{
	const auto nested = [](std::size_t depth)
	{
		std::string text = "<rml><body>";
		for (std::size_t level = 2; level < depth; ++level)
			text += "<div a='/>'>";
		for (std::size_t level = 2; level < depth; ++level)
			text += "</div>";
		return text + "</body></rml>";
	};
	Scratch scratch;
	scratch.Put("base/ui/deepest.rml", nested(256));
	scratch.Put("base/ui/too-deep.rml", nested(257));
	scratch.Put(
	    "base/ui/large.rml",
	    "<rml><body>" + std::string(std::size_t{1} * 1024 * 1024, ' ') + "</body></rml>");
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	ui.LoadDocument("ui/deepest.rml");
	CHECK_THROWS_WITH_AS(
	    ui.LoadDocument("ui/too-deep.rml"), "UiSystem: the document 'ui/too-deep.rml' did not load",
	    std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    ui.LoadDocument("ui/large.rml"), "UiSystem: the document 'ui/large.rml' did not load",
	    std::runtime_error);
}


TEST_CASE(
    "Ui: a document cut short or with bytes changed is refused or loads, and reads nothing past it")
{
	const std::string whole =
	    Core::ReadTextFile(std::filesystem::path(JETTISON_ASSET_SOURCE_DIR) / "ui/saves.rml");
	REQUIRE(!whole.empty());
	Scratch scratch;
	Ui::UiSystem ui{scratch.Files(), 640, 480};
	ui.LoadFont("fonts/DroidSans.ttf");
	std::size_t loaded = 0;
	std::size_t copy = 0;
	const auto load = [&](const std::string &bytes)
	{
		const std::string path = "ui/malformed-" + std::to_string(copy++) + ".rml";
		scratch.Put("base/" + path, bytes);
		try
		{
			const Ui::DocumentHandle document = ui.LoadDocument(path);
			ui.Show(document);
			ui.Update(0.0);
			ui.Close(document);
			++loaded;
		}
		catch (const std::runtime_error &error)
		{
			CHECK(std::string_view{error.what()}.find(path) != std::string_view::npos);
		}
	};
	for (std::size_t length = 0; length < whole.size(); length += 1 + length / 8)
		load(whole.substr(0, length));
	for (std::size_t at = 0; at < whole.size(); at += 7)
	{
		std::string changed = whole;
		changed[at] = static_cast<char>(changed[at] ^ 0x5a);
		load(changed);
	}
	CHECK(loaded >= 1);
}
