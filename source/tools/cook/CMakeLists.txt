# The cook: a source tree of models, images and other content into the tree a game reads
# (docs/dense-geometry-and-ray-tracing.md, "The cook"). CPU only, so it builds with presentation off.
# The cooking is a library, which the tool and its suite link. It links ktx, libktx's encoder, never
# ktx_read beside it (source/external/CMakeLists.txt says why), and compiles stb_image's
# implementation in Texture.cpp.
#
# Making a picture's KTX 2 is a library of its own, whose code the record names beside the whole cook's: a loose
# image takes minutes and the rest seconds, so it is cooked again only when that code changes. Its name is the
# hash of a program never run, which is that code with all it links and nothing besides, so nothing is bumped by hand.
add_library(jettison_cook_texture STATIC Texture.cpp Texture.h)
target_include_directories(jettison_cook_texture PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(jettison_cook_texture
	PUBLIC Jettison::Geometry glm
	PRIVATE Jettison::Jobs ktx stb jettison_warnings)
add_executable(jettison_cook_texture_code TextureCode.cpp)
target_link_libraries(jettison_cook_texture_code PRIVATE jettison_cook_texture jettison_warnings)
# Without its symbols and debug information, which no byte of a picture hangs on.
target_link_options(jettison_cook_texture_code PRIVATE LINKER:--strip-all)
set(texture_code "${CMAKE_CURRENT_BINARY_DIR}/generated/TextureCodeHash.h")
add_custom_command(
	OUTPUT "${texture_code}"
	COMMAND "${CMAKE_COMMAND}" -DPROGRAM=$<TARGET_FILE:jettison_cook_texture_code> "-DOUTPUT=${texture_code}"
		-P "${CMAKE_CURRENT_SOURCE_DIR}/HashTextureCode.cmake"
	DEPENDS jettison_cook_texture_code HashTextureCode.cmake
	COMMENT "Hashing the code that makes a picture's KTX 2"
	VERBATIM
)
set_target_properties(jettison_cook_texture jettison_cook_texture_code PROPERTIES FOLDER "Tools")

add_library(jettison_cook_tree STATIC "${texture_code}"
	Biomes.cpp Biomes.h CookLog.h CookTree.cpp CookTree.h MaterialValues.cpp MaterialValues.h MetaHuman.cpp MetaHuman.h Settings.cpp Settings.h Terrain.cpp Terrain.h
	FarGround.cpp FarGround.h Garments.cpp Garments.h GroundMaps.cpp GroundMaps.h Landform.cpp Landform.h Pictures.cpp Pictures.h Plants.cpp Plants.h Profile.cpp Profile.h Roads.cpp Roads.h Roadside.cpp Roadside.h
	ThreadBudget.cpp ThreadBudget.h Watch.cpp Watch.h Water.cpp Water.h)
target_include_directories(jettison_cook_tree PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
# The far ground is blended by the ground program's own arithmetic, compiled as C++ (FarGround.cpp).
target_include_directories(jettison_cook_tree PRIVATE "${PROJECT_SOURCE_DIR}/assets/shaders/include"
	"${CMAKE_CURRENT_BINARY_DIR}/generated")
# The cook's record names the cook by its program's build ID, so every program linking it has one.
target_link_options(jettison_cook_tree PUBLIC "LINKER:--build-id")
target_link_libraries(jettison_cook_tree
	PUBLIC Jettison::Geometry
	PRIVATE jettison_cook_texture jettison_collision_bake jettison_navigation_bake Jettison::Animation Jettison::Jobs Jettison::Physics Jettison::Platform
		Jettison::Serialise
		Jettison::Reflect Jettison::Core Jettison::Math fastgltf glm ktx openriglogic_dna stb yaml-cpp::yaml-cpp
		jettison_warnings)
set_property(TARGET jettison_cook_tree PROPERTY FOLDER "Tools")

add_executable(jettison_cook main.cpp)
set_property(TARGET jettison_cook PROPERTY FOLDER "Tools")
target_link_libraries(jettison_cook PRIVATE jettison_cook_tree Jettison::Core jettison_warnings)
# Its build ID is then the hash of its code, and not of its debug information: a comment cooks nothing again, but
# where it moves a line that logs or asserts, whose number is code. To step through the cook, debug its suite, which links the same library; a sanitised tree keeps the
# lines for its reports.
if(NOT JETTISON_SANITIZE)
	target_link_options(jettison_cook PRIVATE LINKER:--strip-debug)
endif()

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
