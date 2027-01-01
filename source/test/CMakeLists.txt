# The engine's test content (content/), which render_test mounts over the engine's assets as "base":
# static scenes (a planet and a station at real scale, a ringed giant, the transparent pass's, the
# post chain's and the levels of detail's benches, the texture table's, models and a skinned clip), a
# fixture program of sixteen texture slots, their materials, textures and models, a clip, a sequence,
# a grade, a few sounds, a duck rule, UI documents and what is said in four languages.
# The engine's suites read the sources; everything else reads the tree jettison_cook makes of them
# (docs/dense-geometry-and-ray-tracing.md, "The cook"). The sources are staged as the cook's source
# tree, content-source/, where the dense test meshes are generated beside them, and cooked into
# content/, which the cook's record makes cheap when nothing changed, as the packer runs on every
# build. Its pack, content.pack beside the cooked tree, is built for the smoke test's packed run.
set(content_source "${CMAKE_CURRENT_BINARY_DIR}/content-source")
set(content_cooked "${CMAKE_CURRENT_BINARY_DIR}/content")
jettison_add_assets(jettison_test_content_source
	SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/content"
	OUTPUT "${content_source}"
	DIRECTORIES animations cinematics defs films grades groups materials models scene strings ui
	CONFIGURED audio textures
	FILES mod.yaml shaders/slots.program.yaml
)
set_property(TARGET jettison_test_content_source PROPERTY FOLDER "Test")

# The dense test meshes' generator, CPU only. The same bytes in every build type: no contraction into
# FMAs, which a build type could do differently.
add_executable(jettison_test_meshes test_meshes.cpp)
target_link_libraries(jettison_test_meshes PRIVATE Jettison::Core Jettison::Geometry Jettison::Math fastgltf glm
	jettison_warnings)
target_compile_options(jettison_test_meshes PRIVATE -ffp-contract=off)
set_property(TARGET jettison_test_meshes PROPERTY FOLDER "Test")
# What it writes, named so that a mesh the staging's configure removes with the models it does not
# know is generated again.
set(test_meshes
	models/asteroids/asteroid-large.glb
	models/asteroids/asteroid-small.glb
	models/asteroids/asteroid-shard.glb
	models/asteroids/asteroid-chunk.glb
	models/station/station-corridor.glb
	models/station/station-junction.glb
	models/station/station-panel.glb
	models/station/station-hab.glb
	models/station/station-truss.glb
	models/characters/figure.glb
	models/characters/figure-levels.glb
	models/characters/face.glb
	models/props/window.glb
	models/props/material-ball.glb
	models/characters/eye.glb
	models/props/fade-sheet.glb
	models/characters/hair-cards.glb
)
list(TRANSFORM test_meshes PREPEND "${content_source}/")
add_custom_command(
	OUTPUT ${test_meshes}
	COMMAND jettison_test_meshes "${content_source}"
	DEPENDS jettison_test_meshes
	COMMENT "Generating the dense test meshes"
	VERBATIM
)

add_custom_target(jettison_test_content
	COMMAND jettison_cook "${content_source}" "${content_cooked}"
	DEPENDS ${test_meshes}
	COMMENT "Cooking the test content"
	VERBATIM
)
add_dependencies(jettison_test_content jettison_test_content_source jettison_cook)
set_property(TARGET jettison_test_content PROPERTY JETTISON_ASSET_DIRECTORY "${content_cooked}")
# The fixture programs, compiled into the cooked tree beside their descriptors, which the cook leaves
# alone, as it does every file its record does not name; masked_probe is a stage the render suite
# installs under mesh's name, with no descriptor of its own.
jettison_compile_shaders(jettison_test_content content/shaders/slots.frag content/shaders/masked_probe.frag)
jettison_compile_shader_variant(jettison_test_content
	SOURCE ../../assets/shaders/mesh.vert OUTPUT content/shaders/slots.vert DEFINES UNLIT)
set_property(TARGET jettison_test_content PROPERTY FOLDER "Test")
# The pack names what the game reads, not the whole tree, so the cook's record (cook-record.yaml)
# stays out: a new top-level directory or file of the content is named here as well.
set(content_packed animations audio cinematics collision defs films grades groups materials models mod.yaml
	scene shaders strings textures ui)
jettison_add_pack(jettison_test_content_pack
	SOURCE "${content_cooked}"
	OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/content.pack"
	DIRECTORIES ${content_packed}
	DEPENDS jettison_test_content
)
if(JETTISON_BUILD_TESTS)
	# Packs the cooked tree as the target does, into the test's own file, since a test builds nothing.
	add_test(NAME test_content_pack COMMAND "${CMAKE_COMMAND}" -DPACKER=$<TARGET_FILE:jettison_pack>
		-DSOURCE=${content_cooked} -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/content-check.pack
		"-DDIRECTORIES=${content_packed}" -P "${CMAKE_CURRENT_SOURCE_DIR}/CheckContentPack.cmake")
	add_test(NAME test_content_cooked COMMAND "${CMAKE_COMMAND}" -DREADELF=${CMAKE_READELF}
		-DCOOK=$<TARGET_FILE:jettison_cook> -DTEXTURE_CODE=$<TARGET_FILE:jettison_cook_texture_code>
		-DRECORD=${content_cooked}/cook-record.yaml -P "${CMAKE_CURRENT_SOURCE_DIR}/CheckContentCooked.cmake")
endif()

# The render smoke harness. It was "test" until CTest arrived: CMake reserves that target name once
# testing is enabled, and Ninja generates a phony source/test/test for the directory's tests,
# which an executable of that name in this directory collides with.
add_executable(render_test main.cpp)
jettison_use_shared_assets(render_test)
jettison_use_content(render_test jettison_test_content)
set_property(TARGET render_test PROPERTY FOLDER "Test")
target_link_libraries(render_test PRIVATE Jettison::App jettison_warnings)
if(JETTISON_BUILD_TESTS)
	# The hall's lights against its sounds and its sparks, in a recording on lavapipe.
	set(hall_output "${CMAKE_CURRENT_BINARY_DIR}/hall")
	file(MAKE_DIRECTORY "${hall_output}")
	add_test(NAME hall COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/check_hall.py" $<TARGET_FILE:render_test>
		"${content_cooked}" "${hall_output}")
	# A run on a virtual display is on X11, and no window of it on the desktop.
	if(JETTISON_GLFW_X11)
		set(window_output "${CMAKE_CURRENT_BINARY_DIR}/window-system")
		file(MAKE_DIRECTORY "${window_output}")
		add_test(NAME window_system COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/check_window_system.py"
			$<TARGET_FILE:render_test> "${PROJECT_SOURCE_DIR}/scripts/lib/headless.sh" "${window_output}")
	endif()
endif()

# The belt benchmark (J72): the station kit with 10,000 rocks, each a body in the simulation and a
# proxy in the scene, over the same content.
add_executable(belt_benchmark belt_benchmark.cpp)
jettison_use_shared_assets(belt_benchmark)
jettison_use_content(belt_benchmark jettison_test_content)
set_property(TARGET belt_benchmark PROPERTY FOLDER "Test")
target_link_libraries(belt_benchmark PRIVATE Jettison::App Jettison::Physics jettison_warnings)

# The control rig benchmark (J81): a MetaHuman's rig, read from outside the repository, evaluated a
# frame for one head and for many on the worker pool.
add_executable(control_rig_benchmark control_rig_benchmark.cpp)
set_property(TARGET control_rig_benchmark PROPERTY FOLDER "Test")
target_link_libraries(control_rig_benchmark PRIVATE Jettison::Animation Jettison::Jobs jettison_warnings)

# The control benchmark (J155): a crowd's moves chosen by a machine and by rules, and posed.
add_executable(control_benchmark control_benchmark.cpp)
set_property(TARGET control_benchmark PROPERTY FOLDER "Test")
target_link_libraries(control_benchmark PRIVATE
	Jettison::Animation Jettison::Geometry Jettison::Jobs jettison_warnings)

# The joint benchmark (J143): a step of a hundred bodies free, hung by a joint each and in one chain.
add_executable(joint_benchmark joint_benchmark.cpp)
set_property(TARGET joint_benchmark PROPERTY FOLDER "Test")
target_link_libraries(joint_benchmark PRIVATE Jettison::Physics Jettison::Sim jettison_warnings)

# What the engine's RigLogic evaluates for a MetaHuman's face, for its check against Unreal's (J81d).
add_executable(control_rig_dump control_rig_dump.cpp)
set_property(TARGET control_rig_dump PROPERTY FOLDER "Test")
target_link_libraries(control_rig_dump PRIVATE Jettison::Animation Jettison::Core jettison_warnings)

# Devtools alone, as Manifest's terminal tool links it: no Vulkan loader or GLFW among its NEEDED,
# and it runs with neither mapped (Manifest's runtime distribution contract, R06).
add_executable(devtools_alone devtools_alone.cpp)
target_link_libraries(devtools_alone PRIVATE Jettison::Devtools jettison_warnings)
set_property(TARGET devtools_alone PROPERTY FOLDER "Test")
if(JETTISON_BUILD_TESTS)
	add_test(NAME devtools_alone COMMAND "${CMAKE_COMMAND}" -DREADELF=${CMAKE_READELF}
		-DEXECUTABLE=$<TARGET_FILE:devtools_alone> -P "${CMAKE_CURRENT_SOURCE_DIR}/CheckDevtoolsAlone.cmake")
endif()

if(JETTISON_FUZZ)
	add_subdirectory(fuzz)
endif()

# One executable linking the engine and every third-party library it has (see
# source/external/CMakeLists.txt). The gate runs it after the Debug build. The libraries the
# engine links privately are named here as well, because the probe calls each of them directly.
if(JETTISON_DEPENDENCY_PROBE)
	add_executable(dependency_probe dependency_probe.cpp)
	target_link_libraries(dependency_probe PRIVATE
		Jettison::App
		Jettison::Physics
		glfw
		imgui
		stb
		yaml-cpp::yaml-cpp
		fastgltf
		doctest::doctest
		spdlog::spdlog
		Tracy::TracyClient
		GPUOpen::VulkanMemoryAllocator
		mikktspace
		recast
		meshoptimizer
		Jolt
		Freetype::Freetype
		RmlUi::RmlUi
		miniaudio
		dav1d
		opus
		nestegg
		ktx_read
		zstd::zstd
		wamr
		enet
		sodium
		openriglogic
		jettison_warnings
	)
	set_property(TARGET dependency_probe PROPERTY FOLDER "Test")
	if(JETTISON_BUILD_TESTS)
		add_test(NAME dependency_probe COMMAND dependency_probe)
	endif()
endif()
