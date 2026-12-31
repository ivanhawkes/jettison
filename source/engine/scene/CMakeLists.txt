# The presentation scene: its components, its file, the systems that animate it and compose its
# transforms, the camera rigs and the cinematics that move through it, and the proxies of the
# simulation's entities from its snapshots. It names no device; the renderer reads it
# (docs/architecture.md, "Simulation and presentation").
jettison_add_module(scene
	DEPENDS
		animation
		core
		cues
		geometry
		jobs
		math
		profile
		reflect
		resource
		serialise
		sim
		vfs
	HEADERS
		include/jettison/scene/CameraRigs.h
		include/jettison/scene/Components.h
		include/jettison/scene/Decals.h
		include/jettison/scene/EventCue.h
		include/jettison/scene/Fields.h
		include/jettison/scene/Scene.h
		include/jettison/scene/SceneSystems.h
		include/jettison/scene/Sequence.h
		include/jettison/scene/Shape.h
		include/jettison/scene/SimProxies.h
		include/jettison/scene/Terrain.h
	SOURCES
		src/CameraRigs.cpp
		src/Decals.cpp
		src/EventCue.cpp
		src/Fields.cpp
		src/FlickerFile.h
		src/Light.cpp
		src/Rail.h
		src/Scene.cpp
		src/SceneSystems.cpp
		src/Sequence.cpp
		src/SimProxies.cpp
		src/Terrain.cpp
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/CameraRigTests.cpp
		tests/DecalTests.cpp
		tests/EventCueTests.cpp
		tests/GroupTests.cpp
		tests/SceneTests.cpp
		tests/SequenceTests.cpp
		tests/SimProxiesTests.cpp
		tests/TerrainTests.cpp
	PUBLIC_LIBRARIES
		glm
		EnTT::EnTT
)

# What a field does at a place is fields.glsl compiled as C++ (Fields.cpp), the source the particles run.
target_include_directories(jettison_scene PRIVATE "${PROJECT_SOURCE_DIR}/assets/shaders/include")

# The scene tests load the test content's scenes and models (source/test/content) and hold the ground
# sample's camera moves to their numbers (its cinematics/moves.sequence.yaml), and drive a control
# rig the animation suite's fixture writes with Epic's DNA library.
if(TARGET jettison_scene_tests)
	target_compile_definitions(jettison_scene_tests PRIVATE
		JETTISON_TEST_CONTENT_DIR="${PROJECT_SOURCE_DIR}/source/test/content"
		JETTISON_ASSET_SOURCE_DIR="${PROJECT_SOURCE_DIR}/assets"
		JETTISON_GROUND_ASSETS_DIR="${PROJECT_SOURCE_DIR}/source/samples/ground/assets")
	target_include_directories(jettison_scene_tests PRIVATE
		"${PROJECT_SOURCE_DIR}/source/engine/animation/tests")
	target_link_libraries(jettison_scene_tests PRIVATE openriglogic_dna)
endif()
