# The collision baker: a model's collision shape into the file physics reads
# (physics/CollisionFile.h), world content a server collides with and reads no model for. The baking is
# a library, which the cook (source/tools/cook) calls for every model it cooks.
add_library(jettison_collision_bake STATIC Bake.cpp Bake.h)
target_include_directories(jettison_collision_bake PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(jettison_collision_bake
	PUBLIC Jettison::Physics Jettison::Geometry
	PRIVATE fastgltf jettison_warnings)
# The same model bakes to the same bytes in every build type, as a simulation module computes: a
# node's transform fused into FMAs or not would move a point by a rounding.
target_compile_options(jettison_collision_bake PRIVATE -ffp-contract=off)
set_property(TARGET jettison_collision_bake PROPERTY FOLDER "Tools")

# The suite bakes the models in tests/models, written for it, the project's own.
if(JETTISON_BUILD_TESTS)
	add_executable(jettison_collision_bake_tests tests/BakeTests.cpp)
	target_link_libraries(jettison_collision_bake_tests PRIVATE
		jettison_collision_bake Jettison::Sim Jettison::Vfs doctest::doctest_with_main
		jettison_warnings)
	target_compile_definitions(jettison_collision_bake_tests PRIVATE
		JETTISON_BAKE_MODELS="${CMAKE_CURRENT_SOURCE_DIR}/tests/models")
	set_target_properties(jettison_collision_bake_tests PROPERTIES FOLDER "Test")
	add_test(NAME bake_collision COMMAND jettison_collision_bake_tests)
endif()
