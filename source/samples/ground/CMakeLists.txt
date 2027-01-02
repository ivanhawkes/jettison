# The ground sample (docs/sample-game.md): a rover driven on the ground under gravity and a walker on
# a stroll, a game of no space composed into the shell (App::Game). It links the shell alone, and the smoke test runs it.
add_library(jettison_sample_ground STATIC
	include/jettison/sample/Drill.h
	include/jettison/sample/GroundGame.h
	include/jettison/sample/PadLamp.h
	include/jettison/sample/RoverInput.h
	src/Course.cpp
	src/Course.h
	src/Drill.cpp
	src/Ground.cpp
	src/Ground.h
	src/GroundGame.cpp
	src/Jointed.cpp
	src/Jointed.h
	src/PadLamp.cpp
	src/Ramblers.cpp
	src/Ramblers.h
	src/RoverInput.cpp
	src/Vehicles.cpp
	src/Vehicles.h
	src/Wood.cpp
	src/Wood.h
)
target_include_directories(jettison_sample_ground
	PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
	PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(jettison_sample_ground PUBLIC Jettison::App PRIVATE jettison_warnings)
# Its world's rules are stepped with the simulation (docs/coding-standards.md, "Simulation code").
target_compile_options(jettison_sample_ground PRIVATE -ffp-contract=off)
set_property(TARGET jettison_sample_ground PROPERTY FOLDER "Samples")

# Its content, mounted as "base" over the engine's assets: its scene, its package description, the
# walker's model, made in Blender, with its materials, control file and blend space, the sequence its
# steps are seen in, the ground's heights and grid, the vehicles and what draws them, their engine and its sounds, and its
# settings screen. Staged, then cooked, as the test content is (source/test/CMakeLists.txt), since the walker's blend keeps its clips in step on the
# foot contacts and plays them at the speeds the cook finds.
set(ground_source "${CMAKE_CURRENT_BINARY_DIR}/assets-source")
set(ground_cooked "${CMAKE_CURRENT_BINARY_DIR}/assets")
jettison_add_assets(jettison_sample_ground_assets_source
	SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/assets"
	OUTPUT "${ground_source}"
	DIRECTORIES animations cinematics defs groups materials scene ui
	CONFIGURED audio models terrain textures
	FILES mod.yaml
)
# The ground materials have one home, the test content, and are staged from there: at configure, after the
# call above, which clears what the sample's own directories do not hold.
set(test_content "${PROJECT_SOURCE_DIR}/source/test/content")
file(GLOB_RECURSE ground_materials CONFIGURE_DEPENDS
	"${test_content}/textures/ground/*" "${test_content}/materials/ground/*")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ground_materials})
file(COPY "${test_content}/textures/ground" DESTINATION "${ground_source}/textures")
file(COPY "${test_content}/materials/ground" DESTINATION "${ground_source}/materials")
set_property(TARGET jettison_sample_ground_assets_source PROPERTY FOLDER "Samples")
add_custom_target(jettison_sample_ground_assets
	COMMAND jettison_cook "${ground_source}" "${ground_cooked}"
	COMMENT "Cooking the ground sample's content"
	VERBATIM
)
add_dependencies(jettison_sample_ground_assets jettison_sample_ground_assets_source jettison_cook)
set_property(TARGET jettison_sample_ground_assets PROPERTY JETTISON_ASSET_DIRECTORY "${ground_cooked}")
set_property(TARGET jettison_sample_ground_assets PROPERTY FOLDER "Samples")

add_executable(ground main.cpp)
jettison_use_shared_assets(ground)
jettison_use_content(ground jettison_sample_ground_assets)
set_property(TARGET ground PROPERTY FOLDER "Samples")
target_link_libraries(ground PRIVATE jettison_sample_ground jettison_warnings)

if(JETTISON_BUILD_TESTS)
	# The small ground where four biomes meet, which the reference views of a border are of
	# (source/test/frames/views.txt): made again when the sample's content, the cook or the script changes.
	set(biome_ground "${CMAKE_CURRENT_BINARY_DIR}/biome-ground")
	file(GLOB_RECURSE ground_assets CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/*")
	add_custom_command(
		OUTPUT "${biome_ground}/made"
		COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/make_biome_ground.py"
			--build-dir "${PROJECT_BINARY_DIR}" --biomes on --out "${biome_ground}"
		COMMAND ${CMAKE_COMMAND} -E touch "${biome_ground}/made"
		DEPENDS make_biome_ground.py jettison_cook ${ground_assets} ${ground_materials}
		COMMENT "Making the ground of several biomes"
		VERBATIM
	)
	add_custom_target(jettison_biome_ground DEPENDS "${biome_ground}/made")
	add_dependencies(jettison_biome_ground jettison_sample_ground_assets)
	set_property(TARGET jettison_biome_ground PROPERTY FOLDER "Samples")
	add_dependencies(ground jettison_biome_ground)

	add_executable(jettison_sample_ground_tests
		tests/AuthoredTests.cpp tests/CourseTests.cpp tests/DrillTests.cpp tests/GroundTests.cpp tests/HillsTests.cpp
		tests/JointedTests.cpp tests/RamblersTests.cpp tests/VehicleTests.cpp)
	target_include_directories(jettison_sample_ground_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
	# The prediction cases play their network on the net module's DelayLine.
	target_link_libraries(jettison_sample_ground_tests PRIVATE
		jettison_sample_ground jettison_net Jettison::TestSupport doctest::doctest_with_main
		jettison_warnings)
	# The walker's case reads the cooked tree, its clips' foot contacts and speeds the cook's.
	target_compile_definitions(jettison_sample_ground_tests PRIVATE
		JETTISON_GROUND_CONTENT="${CMAKE_CURRENT_SOURCE_DIR}/assets"
		JETTISON_GROUND_COOKED="${ground_cooked}"
		JETTISON_GROUND_SCENE="${CMAKE_CURRENT_SOURCE_DIR}/assets/scene/main.yaml"
		JETTISON_ASSET_SOURCE_DIR="${PROJECT_SOURCE_DIR}/assets"
		JETTISON_TEST_MODS_DIR="${PROJECT_SOURCE_DIR}/source/test/mods")
	add_dependencies(jettison_sample_ground_tests jettison_sample_ground_assets)
	set_property(TARGET jettison_sample_ground_tests PROPERTY FOLDER "Test")
	add_test(NAME sample-ground COMMAND jettison_sample_ground_tests)
	set_tests_properties(sample-ground PROPERTIES LABELS smoke)

	# The add-ons' suites open its hills in Blender, so a change to them is one to those (scripts/affected.py).
	add_dependencies(jettison_blender_addons jettison_sample_ground_assets_source)

	# Its content, by the check an agent or an editor makes of its own.
	add_test(NAME sample-ground-content
		COMMAND ground --check --user-dir "${CMAKE_CURRENT_BINARY_DIR}/check-user")
endif()
