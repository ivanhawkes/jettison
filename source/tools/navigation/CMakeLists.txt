# The navigation baker: what is solid in the cooked tree into the meshes walkers go by (ai/Navigation.h),
# world content. The cook (source/tools/cook) bakes with it, last of all.
add_library(jettison_navigation_bake STATIC NavigationBake.cpp NavigationBake.h)
target_include_directories(jettison_navigation_bake PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(jettison_navigation_bake
	PUBLIC Jettison::Ai Jettison::Physics
	PRIVATE Jettison::Geometry Jettison::Sim Jettison::Vfs recast jettison_warnings)
# The same bytes in every build type, as the collision baker's are.
target_compile_options(jettison_navigation_bake PRIVATE -ffp-contract=off)
set_property(TARGET jettison_navigation_bake PROPERTY FOLDER "Tools")

# Its suite also walks a world over what it bakes, since the ai module links no baker.
if(JETTISON_BUILD_TESTS)
	add_executable(jettison_navigation_bake_tests
		tests/BakeTests.cpp tests/Rooms.h tests/WalkingTests.cpp tests/WayTests.cpp)
	target_link_libraries(jettison_navigation_bake_tests PRIVATE
		jettison_navigation_bake Jettison::Sim Jettison::Spatial Jettison::Vfs Jettison::Jobs
		jettison_test_support doctest::doctest_with_main jettison_warnings)
	target_compile_options(jettison_navigation_bake_tests PRIVATE -ffp-contract=off)
	set_target_properties(jettison_navigation_bake_tests PROPERTIES FOLDER "Test")
	add_test(NAME navigation COMMAND jettison_navigation_bake_tests)
	set_tests_properties(navigation PROPERTIES LABELS fingerprint)
endif()
