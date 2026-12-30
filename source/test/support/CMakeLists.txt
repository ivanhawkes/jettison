# What the engine's suites share, and a game's suites may link too (Jettison::TestSupport): a scratch
# directory of a run's own, the log's records captured, a refusal's message and a text check, a GLB with
# its JSON edited, and an ImGui context with no renderer. Built whatever the configuration, as Manifest's suites link it from
# a build of the engine with no suites of its own; HeadlessImGui.h needs imgui, and TreeSource.h, a tree of
# parts' glTF, geometry and fastgltf, which a suite that includes one links itself.
add_library(jettison_test_support STATIC
	src/LogCapture.cpp
	src/Scratch.cpp
)
add_library(Jettison::TestSupport ALIAS jettison_test_support)
target_sources(jettison_test_support PUBLIC FILE_SET HEADERS BASE_DIRS include FILES
	include/jettison/test/Checks.h
	include/jettison/test/Glb.h
	include/jettison/test/HeadlessImGui.h
	include/jettison/test/LogCapture.h
	include/jettison/test/Scratch.h
	include/jettison/test/TreeSource.h
)
target_link_libraries(jettison_test_support PUBLIC jettison_core PRIVATE jettison_warnings)
set_target_properties(jettison_test_support PROPERTIES FOLDER "Test")

if(JETTISON_BUILD_TESTS)
	add_executable(jettison_test_support_tests tests/SupportTests.cpp)
	target_link_libraries(jettison_test_support_tests PRIVATE
		jettison_test_support doctest::doctest_with_main jettison_warnings)
	set_target_properties(jettison_test_support_tests PROPERTIES FOLDER "Test")
	add_test(NAME test_support COMMAND jettison_test_support_tests)
endif()
