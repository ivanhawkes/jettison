# Films on screens in the world (docs/video.md): AV1 and Opus in WebM, read by nestegg, decoded by
# dav1d and libopus, private libraries behind Film.h and Films.h, which name none of their types. Its
# pictures go to render's screens and its sound to audio's mixer; nothing of it reaches the
# simulation. The tests play the test content's films (source/test/content/films) with no device.
find_package(Threads REQUIRED)

jettison_add_module(video
	DEPENDS
		core
		platform
		vfs
		scene
		render
		audio
	HEADERS
		include/jettison/video/Film.h
		include/jettison/video/Films.h
	SOURCES
		src/Film.cpp
		src/Films.cpp
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/VideoTests.cpp
	PUBLIC_LIBRARIES
		EnTT::EnTT
	PRIVATE_LIBRARIES
		dav1d
		nestegg
		opus
		Threads::Threads
)

if(TARGET jettison_video_tests)
	target_compile_definitions(jettison_video_tests PRIVATE
		JETTISON_TEST_CONTENT_DIR="${PROJECT_SOURCE_DIR}/source/test/content")
endif()
