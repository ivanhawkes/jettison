#include <jettison/ui/UiSystem.h>

#include <jettison/reflect/Reflect.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison;

namespace
{
struct Berth
{
	std::string ship;
	bool taken{false};
};

struct Dock
{
	std::vector<Berth> berths{{"Ostra", false}, {"Kestrel", true}, {"Wren", false}};
};

constexpr const char *kDocument = R"rml(<rml>
<head><style>
	body { font-family: Droid Sans; font-size: 16px; width: 400px; height: 300px; }
	h1, p, div { display: block; }
	.through { pointer-events: none; }
	.unseen { visibility: hidden; }
</style></head>
<body data-model="dock">
	<h1>The  dock
		&amp; its berths</h1>
	<p>There are <em>{{dock.berths.size}}</em> berths, <span id="most">9</span> at most</p>
	<p id="empty" data-if="dock.berths.size == 0">None</p>
	<p id="quiet"></p>
	<div id="rows">
		<div data-for="berth : dock.berths">
			<span id="ship">{{berth.ship}}</span>
			<button data-class-disabled="berth.taken" data-event-click="land(berth.ship)"><em>Land</em> here</button>
		</div>
	</div>
	<div class="through"><button id="under" data-event-click="land('under')">Under</button></div>
	<div class="unseen"><button id="unseen" data-event-click="land('unseen')">Unseen</button></div>
	<div id="line" data-event-click="land('line')"><span>Any</span><span id="word">berth</span></div>
	<input id="name" type="text" value="Wren"/>
	<input id="token" type="password" value="4f2a9c"/>
	<input id="lights" type="checkbox"/>
	<input id="off" type="checkbox" checked disabled/>
	<input id="speed" type="range" min="0" max="10" value="4"/>
	<select id="cargo"><option value="cu">Copper</option><option value="sn" selected>Tin</option></select>
</body>
</rml>
)rml";


// A UI over the engine's fonts and the document above, its model and what was pressed.
class Fixture : public Test::Scratch
{
  public:
	Fixture() : Test::Scratch{"elements-tests"}
	{
		static const bool registered = []
		{
			Reflect::RegisterType<Berth>("ElementsTests.Berth")
			    .Field<&Berth::ship>("ship")
			    .Field<&Berth::taken>("taken");
			Reflect::RegisterType<Dock>("ElementsTests.Dock").Field<&Dock::berths>("berths");
			return true;
		}();
		(void)registered;
		files.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
		std::filesystem::create_directories(Path("base"));
		files.AddMount({"base", Path("base"), false});
		Put("base/ui/dock.rml", kDocument);
		pUi = std::make_unique<Ui::UiSystem>(files, 640, 480);
		pUi->LoadFont("fonts/DroidSans.ttf");
		pModel = &pUi->CreateDataModel("dock");
		pModel->Bind("dock", &dock);
		pModel->BindEvent(
		    "land", [this](const Rml::VariantList &arguments)
		    { landed.push_back(arguments[0].Get<std::string>()); });
		document = pUi->LoadDocument("ui/dock.rml");
		pUi->Show(document);
		pUi->Update(0.0);
	}


	// What is told of the document, an element a line: its name, kind and text, its value after =, and
	// + or - for one that can be pressed or is disabled.
	std::vector<std::string> Told() const
	{
		std::vector<std::string> lines;
		for (const Ui::ElementInfo &element : pUi->Elements("ui/dock.rml"))
			lines.push_back(
			    element.name + " " + element.kind + ": " + element.text +
			    (element.value ? "=" + *element.value : "") +
			    (!element.enabled   ? ""
			     : *element.enabled ? "+"
			                        : "-"));
		return lines;
	}


	std::string Refusal(std::string_view name, std::string_view shown = "ui/dock.rml")
	{
		try
		{
			pUi->Press(shown, name);
		}
		catch (const std::invalid_argument &refusal)
		{
			return refusal.what();
		}
		return "pressed";
	}

	Vfs::FileSystem files;
	Dock dock;
	std::vector<std::string> landed;
	std::unique_ptr<Ui::UiSystem> pUi;
	Ui::DataModel *pModel{nullptr};
	Ui::DocumentHandle document;
};
} // namespace


TEST_CASE("Elements: what a person could read or use is told in order, and nothing hidden or secret")
{
	const Fixture fixture;
	CHECK(
	    fixture.Told() == std::vector<std::string>{
	                          "body/h1[1] h1: The dock & its berths",
	                          "body/p[1] p: There are 3 berths, 9 at most",
	                          "most span: 9",
	                          "ship span: Ostra",
	                          "rows/div[1]/button[1] button: Land here+",
	                          "rows/div[2]/span[1] span: Kestrel",
	                          "rows/div[2]/button[1] button: Land here-",
	                          "rows/div[3]/span[1] span: Wren",
	                          "rows/div[3]/button[1] button: Land here+",
	                          "under button: Under",
	                          "line div: Any berth+",
	                          "word span: berth",
	                          "name text: =Wren",
	                          "token password: ",
	                          "lights checkbox: =off+",
	                          "off checkbox: =on-",
	                          "speed range: =4.000000",
	                          "cargo select: Tin=sn+",
	                      });
}


TEST_CASE("Elements: a repeated row's button is pressed by its place, and one that cannot be says why")
{
	Fixture fixture;
	const Ui::ElementInfo pressed = fixture.pUi->Press("ui/dock.rml", "rows/div[3]/button[1]");
	CHECK(pressed.text == "Land here");
	CHECK(fixture.landed == std::vector<std::string>{"Wren"});

	// A click on what is in something pressed is a click on that.
	fixture.pUi->Press("ui/dock.rml", "word");
	CHECK(fixture.landed == std::vector<std::string>{"Wren", "line"});

	CHECK(fixture.Refusal("rows/div[2]/button[1]") == "'rows/div[2]/button[1]' is disabled");
	CHECK(fixture.Refusal("off") == "'off' is disabled");
	CHECK(fixture.Refusal("empty") == "'empty' is hidden");
	CHECK(fixture.Refusal("unseen") == "'unseen' is hidden");
	CHECK(fixture.Refusal("under") == "'under' does nothing when it is pressed");
	CHECK(fixture.Refusal("name") == "'name' does nothing when it is pressed");
	CHECK(fixture.Refusal("rows/div[9]") == "'rows/div[9]' is no element of the document");
	CHECK(fixture.landed.size() == 2);

	// A row fewer: its button is there no more, and those before it have the names they had.
	fixture.dock.berths.pop_back();
	fixture.pModel->Changed("dock");
	fixture.pUi->Update(0.1);
	CHECK(fixture.Refusal("rows/div[3]/button[1]") != "pressed");
	CHECK(fixture.Refusal("rows/div[1]/button[1]") == "pressed");
	CHECK(fixture.pUi->Problems() == 0);
}


TEST_CASE("Elements: a box is ticked by a press, and a select's options are told once it is open")
{
	Fixture fixture;
	const auto told = [&fixture](std::string_view line)
	{
		fixture.pUi->Update(0.1);
		const std::vector<std::string> lines = fixture.Told();
		return std::ranges::find(lines, line) != lines.end();
	};
	fixture.pUi->Press("ui/dock.rml", "lights");
	CHECK(told("lights checkbox: =on+"));

	fixture.pUi->Press("ui/dock.rml", "cargo");
	CHECK(told("cargo/selectbox[1]/option[1] option: Copper+"));
	fixture.pUi->Press("ui/dock.rml", "cargo/selectbox[1]/option[1]");
	CHECK(told("cargo select: Copper=cu+"));
	CHECK_FALSE(told("cargo/selectbox[1]/option[1] option: Copper+"));
}


TEST_CASE("Elements: a document is known by its path while it is shown, on the frame or on a screen")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.pUi;
	fixture.Put(
	    "base/ui/note.rml", "<rml><head><style>body { font-family: Droid Sans; }</style></head>"
	                        "<body><button id=\"go\">Go</button></body></rml>");
	ui.LoadDocument("ui/note.rml");
	const Ui::DocumentHandle second = ui.LoadDocument("ui/note.rml", ui.CreateScreen(64, 64));
	CHECK(ui.ShownDocuments() == std::vector<std::string>{"ui/dock.rml"});
	CHECK(
	    fixture.Refusal("go", "ui/note.rml") ==
	    "the document 'ui/note.rml' is not shown: there is ui/dock.rml");
	CHECK_THROWS_AS(ui.Elements("ui/note.rml"), std::invalid_argument);

	ui.Show(second);
	ui.Update(0.1);
	CHECK(ui.ShownDocuments() == std::vector<std::string>{"ui/dock.rml", "ui/note.rml#2"});
	CHECK(ui.Elements("ui/note.rml#2").size() == 1);
	CHECK(
	    fixture.Refusal("go", "ui/note.rml#2") ==
	    "'ui/note.rml#2' is on a screen in the world, which no mouse reaches");

	ui.Hide(second);
	ui.Hide(fixture.document);
	CHECK(fixture.Refusal("line") == "the document 'ui/dock.rml' is not shown: none is");
}
