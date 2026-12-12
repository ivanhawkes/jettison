# The CPU host a game starts through: one session's file system, definitions, world and scripts,
# built in phases from the game's explicit composition, with no window, renderer or sample content.
jettison_add_module(host
	LABELS smoke
	DEPENDS
		core
		reflect
		script
		serialise
		sim
		time
		vfs
	HEADERS
		include/jettison/host/Package.h
		include/jettison/host/Session.h
		include/jettison/host/WorldContent.h
	SOURCES
		src/Package.cpp
		src/Session.cpp
		src/WorldContent.cpp
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/HostTests.cpp
)
