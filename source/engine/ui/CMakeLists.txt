# The game UI: RmlUi, public to the shell and a game, which use its context (UiSystem::Context); its
# debugger is private, and FreeType, RmlUi's own, reads which characters a face has.
# It draws into render's Overlay, a plain draw list the renderer reads, so the edge to render is to
# its CPU side only (docs/ui.md). The tests run RmlUi with no device.
jettison_add_module(ui
	DEPENDS
		core
		input
		profile
		reflect
		render
		resource
		scene
		vfs
	HEADERS
		include/jettison/ui/Amount.h
		include/jettison/ui/DataModel.h
		include/jettison/ui/InputNames.h
		include/jettison/ui/PanelPlace.h
		include/jettison/ui/Published.h
		include/jettison/ui/StringTable.h
		include/jettison/ui/Subtitles.h
		include/jettison/ui/SubtitleText.h
		include/jettison/ui/UiSystem.h
		include/jettison/ui/ValueModel.h
	SOURCES
		src/Amount.cpp
		src/DataModel.cpp
		src/DocumentElements.cpp
		src/DocumentElements.h
		src/InputNames.cpp
		src/KeyElement.cpp
		src/KeyElement.h
		src/Panels.cpp
		src/Published.cpp
		src/Reach.cpp
		src/Reach.h
		src/RmlInterfaces.cpp
		src/RmlInterfaces.h
		src/Rules.cpp
		src/Rules.h
		src/Shapes.cpp
		src/Shapes.h
		src/StringTable.cpp
		src/Subtitles.cpp
		src/SubtitleText.cpp
		src/UiInput.cpp
		src/UiLog.h
		src/UiState.h
		src/UiSystem.cpp
		src/ValueModel.cpp
		src/ValueModelState.h
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/EdgeTests.cpp
		tests/ElementsTests.cpp
		tests/InputNamesTests.cpp
		tests/ModUiTests.cpp
		tests/PanelTests.cpp
		tests/PublishedTests.cpp
		tests/RuleTests.cpp
		tests/ShapeTests.cpp
		tests/ScreenTests.cpp
		tests/StringTableTests.cpp
		tests/SubtitlesTests.cpp
		tests/UiTests.cpp
	PUBLIC_LIBRARIES
		EnTT::EnTT
		glm
		RmlUi::Core
	PRIVATE_LIBRARIES
		Freetype::Freetype
		RmlUi::Debugger
		yaml-cpp::yaml-cpp
)

# RmlUi lets a program add data views (Rml::Factory::RegisterDataViewInstancer), a document's rules here, and
# keeps the headers they are made by with its sources.
get_target_property(rmlui_target RmlUi::Core ALIASED_TARGET)
get_target_property(rmlui_core_directory ${rmlui_target} SOURCE_DIR)
target_include_directories(jettison_ui SYSTEM PRIVATE "${rmlui_core_directory}/..")

# The tests read the fonts the engine's assets ship.
if(TARGET jettison_ui_tests)
	target_compile_definitions(jettison_ui_tests PRIVATE
		JETTISON_ASSET_SOURCE_DIR="${PROJECT_SOURCE_DIR}/assets"
		JETTISON_TEST_CONTENT_DIR="${PROJECT_SOURCE_DIR}/source/test/content")
endif()
