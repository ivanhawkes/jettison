# The sound lab (docs/sample-game.md, "The sound lab"): rooms to walk through, with a panel that tunes them as they are
# heard.
add_library(jettison_sample_sound_lab STATIC
	src/LabGame.cpp
	src/LabGame.h
	src/LabKeys.cpp
	src/LabKeys.h
	src/LabLive.cpp
	src/LabLive.h
	src/LabMidi.cpp
	src/LabMidi.h
	src/LabMusic.cpp
	src/LabMusic.h
	src/LabScreens.cpp
	src/LabSend.cpp
	src/LabSend.h
	src/LabWire.cpp
	src/LabWire.h
	src/LabWorld.cpp
	src/LabWorld.h
	src/Plan.cpp
	src/Plan.h
	src/Tuning.cpp
	src/Tuning.h
)
target_include_directories(jettison_sample_sound_lab PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(jettison_sample_sound_lab PUBLIC Jettison::App PRIVATE jettison_warnings)
target_compile_options(jettison_sample_sound_lab PRIVATE -ffp-contract=off)
set_property(TARGET jettison_sample_sound_lab PROPERTY FOLDER "Samples")

set(lab_source "${CMAKE_CURRENT_BINARY_DIR}/assets-source")
set(lab_cooked "${CMAKE_CURRENT_BINARY_DIR}/assets")
jettison_add_assets(jettison_sample_sound_lab_assets_source
	SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/assets"
	OUTPUT "${lab_source}"
	DIRECTORIES defs groups materials scene ui
	CONFIGURED audio textures
	FILES mod.yaml
)
# What other content is the home of is staged from there, after the call above, which clears what the lab's own
# directories do not hold: the ground sample's surfaces and steps, and the two rooms' furniture and lamps.
set(ground "${PROJECT_SOURCE_DIR}/source/samples/ground/assets")
set(test_content "${PROJECT_SOURCE_DIR}/source/test/content")
function(lab_stage from)
	foreach(path IN LISTS ARGN)
		cmake_path(GET path PARENT_PATH directory)
		file(COPY "${from}/${path}" DESTINATION "${lab_source}/${directory}")
		set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${from}/${path}")
	endforeach()
endfunction()
file(GLOB shared RELATIVE "${ground}" CONFIGURE_DEPENDS
	"${ground}/defs/surfaces/*.yaml" "${ground}/defs/sounds/step*.yaml" "${ground}/audio/effects/*.wav")
lab_stage("${ground}" ${shared} defs/sounds/clap.yaml)
file(GLOB shared RELATIVE "${test_content}" CONFIGURE_DEPENDS
	"${test_content}/materials/rooms/*.yaml" "${test_content}/textures/rooms/*/*")
foreach(ground_material IN ITEMS concrete dirt grass gravel rock tarmac)
	list(APPEND shared
		textures/ground/${ground_material}/${ground_material}-color.ktx2
		textures/ground/${ground_material}/${ground_material}-orm.ktx2)
endforeach()
lab_stage("${test_content}" ${shared}
	audio/voice/hail.wav
	groups/armchair.yaml groups/corridor-lamp.yaml groups/lounge-lamp.yaml groups/low-table.yaml
	groups/planter.yaml groups/sideboard.yaml groups/sofa.yaml
	materials/effects/fitting.material.yaml materials/ground/dirt.material.yaml
	models/rooms/armchair.glb models/rooms/corridor-panel.glb models/rooms/lounge-panel.glb
	models/rooms/low-table.glb models/rooms/pot-fern.glb models/rooms/pot-fig.glb models/rooms/pot-lily.glb
	models/rooms/planter.glb models/rooms/sideboard.glb models/rooms/sofa.glb
	textures/ground/dirt/dirt-normal.ktx2)
set_property(TARGET jettison_sample_sound_lab_assets_source PROPERTY FOLDER "Samples")
add_custom_target(jettison_sample_sound_lab_assets
	COMMAND jettison_cook "${lab_source}" "${lab_cooked}"
	COMMENT "Cooking the sound lab's content"
	VERBATIM
)
add_dependencies(jettison_sample_sound_lab_assets jettison_sample_sound_lab_assets_source jettison_cook)
set_property(TARGET jettison_sample_sound_lab_assets PROPERTY JETTISON_ASSET_DIRECTORY "${lab_cooked}")
set_property(TARGET jettison_sample_sound_lab_assets PROPERTY FOLDER "Samples")

add_executable(sound-lab main.cpp)
jettison_use_shared_assets(sound-lab)
jettison_use_content(sound-lab jettison_sample_sound_lab_assets)
set_property(TARGET sound-lab PROPERTY FOLDER "Samples")
target_link_libraries(sound-lab PRIVATE jettison_sample_sound_lab jettison_warnings)
# Where the panel's button writes what was tuned: the files' homes, not what is staged of them.
target_compile_definitions(sound-lab PRIVATE
	JETTISON_SOUND_LAB_ROOMS="${CMAKE_CURRENT_SOURCE_DIR}/assets/defs/rooms"
	JETTISON_SOUND_LAB_SURFACES="${CMAKE_CURRENT_SOURCE_DIR}/assets/defs/surfaces"
	JETTISON_SOUND_LAB_STRUCTURES="${CMAKE_CURRENT_SOURCE_DIR}/assets/defs/structures"
	JETTISON_SOUND_LAB_HELMETS="${CMAKE_CURRENT_SOURCE_DIR}/assets/defs/helmets"
	JETTISON_SOUND_LAB_SHARED_SURFACES="${ground}/defs/surfaces")

if(JETTISON_BUILD_TESTS)
	add_executable(jettison_sample_sound_lab_tests tests/LabTests.cpp)
	target_link_libraries(jettison_sample_sound_lab_tests PRIVATE
		jettison_sample_sound_lab Jettison::TestSupport doctest::doctest_with_main jettison_warnings)
	target_compile_definitions(jettison_sample_sound_lab_tests PRIVATE
		JETTISON_SOUND_LAB_CONTENT="${CMAKE_CURRENT_SOURCE_DIR}/assets"
		JETTISON_SOUND_LAB_SURFACES="${ground}/defs/surfaces"
		JETTISON_SOUND_LAB_COOKED="${lab_cooked}"
		JETTISON_SOUND_LAB_GUIDE="${PROJECT_SOURCE_DIR}/docs/tuning-rooms.md"
		JETTISON_ASSET_SOURCE_DIR="${PROJECT_SOURCE_DIR}/assets")
	add_dependencies(jettison_sample_sound_lab_tests jettison_sample_sound_lab_assets)
	set_property(TARGET jettison_sample_sound_lab_tests PROPERTY FOLDER "Test")
	add_test(NAME sample-sound-lab COMMAND jettison_sample_sound_lab_tests)
	set_tests_properties(sample-sound-lab PROPERTIES LABELS smoke)
endif()
