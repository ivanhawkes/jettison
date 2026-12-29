# The game's sound: miniaudio behind AudioSystem.h, which names no miniaudio type, so miniaudio is a
# private library. It reads sounds through the VFS, what happens as cues, its definitions through sim (an edge
# down a tier: nothing in sim sees it), and the presentation
# world's transforms through scene, and tells its faces what they say (Animation::SpeechComponent). The tests run miniaudio with no device and mix its output.
jettison_add_module(audio
	DEPENDS
		acoustics
		core
		cues
		math
		reflect
		resource
		vfs
		animation
		sim
		scene
	HEADERS
		include/jettison/audio/AudioSystem.h
		include/jettison/audio/DrivenSounds.h
		include/jettison/audio/DuckRules.h
		include/jettison/audio/Echoes.h
		include/jettison/audio/EventSounds.h
		include/jettison/audio/LightSounds.h
		include/jettison/audio/Rooms.h
		include/jettison/audio/SoundRanks.h
		include/jettison/audio/SoundSources.h
		include/jettison/audio/Structures.h
		include/jettison/audio/SurfaceSounds.h
	SOURCES
		src/AudioSystem.cpp
		src/Decibels.h
		src/DrivenSounds.cpp
		src/DuckNode.cpp
		src/DuckNode.h
		src/DuckRules.cpp
		src/Echoes.cpp
		src/EchoNode.cpp
		src/EchoNode.h
		src/EventSounds.cpp
		src/Follow.h
		src/LightSounds.cpp
		src/Line.h
		src/MixClock.h
		src/ModesNode.cpp
		src/ModesNode.h
		src/MuffleFilter.h
		src/PitchResampler.cpp
		src/PitchResampler.h
		src/ReflectionNode.cpp
		src/ReflectionNode.h
		src/RoomNode.cpp
		src/RoomNode.h
		src/Rooms.cpp
		src/SoundRanks.cpp
		src/SoundSources.cpp
		src/SoundWays.cpp
		src/Structures.cpp
		src/SurfaceSounds.cpp
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/AudioTests.cpp
		tests/ClockTests.cpp
		tests/EchoTests.cpp
		tests/HeadphoneTests.cpp
		tests/RankTests.cpp
		tests/RoomTests.cpp
	PUBLIC_LIBRARIES
		EnTT::EnTT
		glm
	PRIVATE_LIBRARIES
		miniaudio
)

# The tests play the test content's sounds (source/test/content), give miniaudio allocation callbacks
# that fail (src/MiniaudioAllocator.h), and move a face with a control rig the animation suite's
# fixture writes with Epic's DNA library.
if(TARGET jettison_audio_tests)
	target_compile_definitions(jettison_audio_tests PRIVATE
		JETTISON_TEST_CONTENT_DIR="${PROJECT_SOURCE_DIR}/source/test/content"
		JETTISON_ASSET_SOURCE_DIR="${PROJECT_SOURCE_DIR}/assets")
	target_include_directories(jettison_audio_tests PRIVATE
		"${PROJECT_SOURCE_DIR}/source/engine/animation/tests")
	target_link_libraries(jettison_audio_tests PRIVATE miniaudio openriglogic_dna)
endif()
