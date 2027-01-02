# The app shell: argument parsing, the lifecycle and frame loop, and the headless smoke sequence.
# RunRenderApplication is the entry point render_test and the samples call. platform is a
# dependency before the shell calls into it, because linking it is what puts the start-up CPU check
# (platform/src/CpuBaseline.h) into every executable the shell is in.
jettison_add_module(app
	DEPENDS
		ai
		animation
		audio
		console
		core
		cues
		devtools
		ecs
		host
		input
		jobs
		math
		physics
		platform
		profile
		reflect
		render
		resource
		scene
		script
		serialise
		sim
		time
		ui
		vfs
		video
	HEADERS
		include/jettison/app/AppArguments.h
		include/jettison/app/Areas.h
		include/jettison/app/DisplaySettings.h
		include/jettison/app/Fonts.h
		include/jettison/app/Footing.h
		include/jettison/app/Game.h
		include/jettison/app/HeadSettings.h
		include/jettison/app/Mounts.h
		include/jettison/app/Obstruction.h
		include/jettison/app/PanelDefinition.h
		include/jettison/app/PoseParts.h
		include/jettison/app/RenderApplication.h
		include/jettison/app/Rumble.h
		include/jettison/app/SmokeSequence.h
		include/jettison/app/ViewOverlay.h
	SOURCES
		src/AppArguments.cpp
		src/Application.cpp
		src/Application.h
		src/ConsoleSocket.cpp
		src/ConsoleSocket.h
		src/Description.cpp
		src/Description.h
		src/DisplayControl.cpp
		src/DisplayControl.h
		src/Fonts.cpp
		src/Footing.cpp
		src/FramePacer.h
		src/Game.cpp
		src/GlfwInput.cpp
		src/GlfwInput.h
		src/HeadSettings.cpp
		src/HudPanels.cpp
		src/HudPanels.h
		src/ModActions.cpp
		src/ModActions.h
		src/ModFiles.cpp
		src/ModFiles.h
		src/ModMidi.cpp
		src/ModMidi.h
		src/ModScreens.cpp
		src/ModScreens.h
		src/ModSettings.cpp
		src/Mods.cpp
		src/Mods.h
		src/ModsScreen.cpp
		src/ModsScreen.h
		src/ModSettings.h
		src/Mounts.cpp
		src/Obstruction.cpp
		src/PadMotors.cpp
		src/PadMotors.h
		src/PoseParts.cpp
		src/RenderApplication.cpp
		src/RunLog.h
		src/Recorder.cpp
		src/Recorder.h
		src/Rumble.cpp
		src/Saves.cpp
		src/Saves.h
		src/Settings.cpp
		src/Settings.h
		src/SetupText.cpp
		src/SetupText.h
		src/SmokeSequence.cpp
		src/StepThread.cpp
		src/StepThread.h
		src/SubtitlesScreen.cpp
		src/SubtitlesScreen.h
		src/TellCommands.cpp
		src/TellCommands.h
		src/ViewList.cpp
		src/ViewList.h
		src/CostList.cpp
		src/CostList.h
		src/ViewsPanel.cpp
		src/ViewsPanel.h
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/AppArgumentsTests.cpp
		tests/ConsoleSocketTests.cpp
		tests/DisplaySettingsTests.cpp
		tests/Fixture.h
		tests/FontsTests.cpp
		tests/FootingTests.cpp
		tests/GameTests.cpp
		tests/GlfwInputTests.cpp
		tests/HudPanelsTests.cpp
		tests/MeterModTests.cpp tests/ModActionsTests.cpp
		tests/MidiModTests.cpp
		tests/ModScreensTests.cpp
		tests/ModSettingsTests.cpp
		tests/ModsScreenTests.cpp
		tests/ModsTests.cpp
		tests/MountsTests.cpp
		tests/PadMotorsTests.cpp
		tests/PanelModTests.cpp
		tests/ReasonsTests.cpp
		tests/RecorderTests.cpp
		tests/RumbleTests.cpp
		tests/RunLogTests.cpp
		tests/SavesTests.cpp
		tests/SettingsTests.cpp
		tests/SetupTextTests.cpp
		tests/SmokeSequenceTests.cpp
		tests/SubtitlesScreenTests.cpp
		tests/TellCommandsTests.cpp
		tests/CostListTests.cpp
		tests/ViewListTests.cpp
	PRIVATE_LIBRARIES
		glfw
		sodium
)

# The game tests hold the engine's assets to what the engine ships, and the test content apart.
if(TARGET jettison_app_tests)
	target_compile_definitions(jettison_app_tests PRIVATE
		JETTISON_ASSET_SOURCE_DIR="${PROJECT_SOURCE_DIR}/assets"
		JETTISON_TEST_CONTENT_DIR="${PROJECT_SOURCE_DIR}/source/test/content")
	# The test mods' scripts in each language, against the bindings of the script suite's types, which its
	# suite holds to them.
	set(script_tests "${PROJECT_SOURCE_DIR}/source/engine/script/tests")
	set(test_mods "${PROJECT_SOURCE_DIR}/source/test/mods")
	foreach(mod loot meter)
		foreach(language c rs)
			jettison_add_script(jettison_test_mod_${mod}_${language} ALL
				OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/test-mods/${mod}-${language}.wasm"
				SOURCES "${test_mods}/${mod}/src/${mod}.${language}"
				INCLUDES "${script_tests}/scripts")
		endforeach()
	endforeach()

	# A library and the two mods that use it, each in one language, against bindings of its own beside them.
	foreach(script larder.c basket.c pantry.rs)
		string(REPLACE "." ";" parts "${script}")
		list(GET parts 0 mod)
		jettison_add_script(jettison_test_mod_${mod} ALL
			OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/test-mods/${mod}.wasm"
			SOURCES "${test_mods}/${mod}/src/${script}"
			INCLUDES "${script_tests}/scripts")
	endforeach()
	foreach(mod synth who)
		jettison_add_script(jettison_test_mod_${mod} ALL
			OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/test-mods/${mod}.wasm"
			SOURCES "${test_mods}/${mod}/src/${mod}.rs")
	endforeach()

	# What the input suites play an instrument with, over the kernel's sequencer.
	target_include_directories(jettison_app_tests PRIVATE
		"${script_tests}" "${PROJECT_SOURCE_DIR}/source/engine" "${PROJECT_SOURCE_DIR}/source/engine/input/src")
	target_compile_definitions(jettison_app_tests PRIVATE
		JETTISON_SCRIPT_TEST_MODULES="${PROJECT_BINARY_DIR}/source/engine/script/test-scripts"
		JETTISON_TEST_MODS_DIR="${test_mods}"
		JETTISON_TEST_MOD_SCRIPTS="${CMAKE_CURRENT_BINARY_DIR}/test-mods")
	# The reasons' words are checked for every module's reasons.
	target_link_libraries(jettison_app_tests PRIVATE jettison_ai jettison_dock jettison_net)
	# The set-ups' texts are made as a stranger would.
	target_link_libraries(jettison_app_tests PRIVATE sodium)
	# The Views panel's items are pressed through ImGui.
	target_link_libraries(jettison_app_tests PRIVATE imgui)
endif()
