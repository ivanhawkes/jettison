# The cook: a source tree of models, images and other content into the tree a game reads
# (docs/dense-geometry-and-ray-tracing.md, "The cook"). CPU only, so it builds with presentation off.
# The cooking is a library, which the tool and its suite link. It links ktx, libktx's encoder, never
# ktx_read beside it (source/external/CMakeLists.txt says why), and compiles stb_image's
# implementation in Texture.cpp.
add_library(jettison_cook_tree STATIC
	Biomes.cpp Biomes.h CookLog.h CookTree.cpp CookTree.h MaterialValues.cpp MaterialValues.h MetaHuman.cpp MetaHuman.h Settings.cpp Settings.h Terrain.cpp Terrain.h
	FarGround.cpp FarGround.h Garments.cpp Garments.h GroundMaps.cpp GroundMaps.h Landform.cpp Landform.h Pictures.cpp Pictures.h Plants.cpp Plants.h Profile.cpp Profile.h Roads.cpp Roads.h Roadside.cpp Roadside.h Texture.cpp Texture.h
	ThreadBudget.cpp ThreadBudget.h Watch.cpp Watch.h Water.cpp Water.h)
target_include_directories(jettison_cook_tree PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
# The far ground is blended by the ground program's own arithmetic, compiled as C++ (FarGround.cpp).
target_include_directories(jettison_cook_tree PRIVATE "${PROJECT_SOURCE_DIR}/assets/shaders/include")
# The cook's record names the cook by its program's build ID, so every program linking it has one.
target_link_options(jettison_cook_tree PUBLIC "LINKER:--build-id")
target_link_libraries(jettison_cook_tree
	PUBLIC Jettison::Geometry
	PRIVATE jettison_collision_bake jettison_navigation_bake Jettison::Animation Jettison::Jobs Jettison::Physics Jettison::Platform
		Jettison::Serialise
		Jettison::Reflect Jettison::Core Jettison::Math fastgltf glm ktx openriglogic_dna stb yaml-cpp::yaml-cpp
		jettison_warnings)
set_property(TARGET jettison_cook_tree PROPERTY FOLDER "Tools")

add_executable(jettison_cook main.cpp)
set_property(TARGET jettison_cook PROPERTY FOLDER "Tools")
target_link_libraries(jettison_cook PRIVATE jettison_cook_tree Jettison::Core jettison_warnings)

# The suite writes its fixture tree, the project's own, into a temporary directory and cooks it.
if(JETTISON_BUILD_TESTS)
	add_executable(jettison_cook_tests tests/CookTests.cpp)
	target_compile_definitions(jettison_cook_tests PRIVATE
		JETTISON_COOK_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
	target_include_directories(jettison_cook_tests PRIVATE "${PROJECT_SOURCE_DIR}/assets/shaders/include")
	target_link_libraries(jettison_cook_tests PRIVATE
		jettison_cook_tree Jettison::Ai Jettison::Animation Jettison::Physics Jettison::Core fastgltf glm ktx openriglogic_dna stb
		yaml-cpp::yaml-cpp jettison_test_support doctest::doctest_with_main jettison_warnings)
	set_target_properties(jettison_cook_tests PROPERTIES FOLDER "Test")
	add_test(NAME cook COMMAND jettison_cook_tests)

	# Its walk's contacts are found on the test content's walker, which Blender made.
	target_compile_definitions(jettison_cook_tests PRIVATE
		JETTISON_TEST_CONTENT_DIR="${PROJECT_SOURCE_DIR}/source/test/content"
		JETTISON_GROUND_ASSETS_DIR="${PROJECT_SOURCE_DIR}/source/samples/ground/assets")

	# The tool's exit codes, run as a process.
	add_executable(jettison_cook_cli_tests tests/CommandLineTests.cpp)
	target_compile_definitions(jettison_cook_cli_tests PRIVATE
		JETTISON_COOK_PATH="$<TARGET_FILE:jettison_cook>")
	target_link_libraries(jettison_cook_cli_tests PRIVATE Jettison::Core doctest::doctest_with_main jettison_warnings)
	add_dependencies(jettison_cook_cli_tests jettison_cook)
	set_target_properties(jettison_cook_cli_tests PROPERTIES FOLDER "Test")
	add_test(NAME cook_cli COMMAND jettison_cook_cli_tests)
endif()
