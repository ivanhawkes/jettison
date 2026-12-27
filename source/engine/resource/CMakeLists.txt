jettison_add_module(resource
	DEPENDS
		core
		jobs
		profile
		vfs
	HEADERS
		include/jettison/resource/ResourceHandle.h
		include/jettison/resource/ResourceManager.h
	SOURCES
		src/ResourceManager.cpp
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/ResourceTests.cpp
)
