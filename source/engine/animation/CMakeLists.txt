# The clip player and its rig, with the rig's loader: a glTF file's hierarchy, skin and clips, read
# through the resource manager from the model file's one parse (Geometry::GltfFile), which
# render's geometry is made from too; and clip files, keyframed tracks on named scene nodes with their
# events. Nothing here knows the device, so the scene's systems sample clips without the renderer.
jettison_add_module(animation
	DEPENDS
		cues
		geometry
		math
		reflect
		resource
		serialise
	HEADERS
		include/jettison/animation/BlendSpace.h
		include/jettison/animation/Clip.h
		include/jettison/animation/ClipFile.h
		include/jettison/animation/ClothFile.h
		include/jettison/animation/Components.h
		include/jettison/animation/ControlFile.h
		include/jettison/animation/ControlRig.h
		include/jettison/animation/Garments.h
		include/jettison/animation/PlacedRod.h
		include/jettison/animation/Playback.h
		include/jettison/animation/Pose.h
		include/jettison/animation/Rig.h
		include/jettison/animation/RigLoader.h
	SOURCES
		src/BlendSpace.cpp
		src/Clip.cpp
		src/ClipFile.cpp
		src/ClothFile.cpp
		src/ControlFile.cpp
		src/ControlRig.cpp
		src/Garments.cpp
		src/Playback.cpp
		src/Pose.cpp
		src/PoseTargets.cpp
		src/PoseTargets.h
		src/Rig.cpp
		src/RigLoader.cpp
		src/Sync.h
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/AnimationTests.cpp
		tests/ControlMachineTests.cpp
		tests/ControlRigFixture.h
		tests/ControlRigTests.cpp
		tests/GarmentsTests.cpp
		tests/PoseTargetsTests.cpp
	PUBLIC_LIBRARIES
		glm
	PRIVATE_LIBRARIES
		fastgltf
		openriglogic
)

# The rig loader's test reads the test content's models (source/test/content), and the control rig's
# writes its DNA with Epic's DNA library.
if(TARGET jettison_animation_tests)
	target_compile_definitions(jettison_animation_tests PRIVATE
		JETTISON_TEST_CONTENT_DIR="${PROJECT_SOURCE_DIR}/source/test/content"
		JETTISON_ASSET_SOURCE_DIR="${PROJECT_SOURCE_DIR}/assets")
	target_link_libraries(jettison_animation_tests PRIVATE openriglogic_dna)
endif()
