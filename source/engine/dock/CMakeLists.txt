# Platforms' berths and the vehicles on them (docs/history/catalogue.md, entry 31): a simulation
# module, above ai, whose steering flies a vehicle in, and physics, which clamps it.
jettison_add_module(dock
	DETERMINISTIC
	LABELS fingerprint
	DEPENDS
		ai
		core
		math
		physics
		profile
		reflect
		serialise
		sim
		time
	HEADERS
		include/jettison/dock/Definitions.h
		include/jettison/dock/Docks.h
	SOURCES
		src/Definitions.cpp
		src/Docks.cpp
		src/Types.cpp
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/DefinitionTests.cpp
		tests/PadTests.cpp
		tests/ApproachTests.cpp
		tests/ClampTests.cpp
	PUBLIC_LIBRARIES
		glm
		EnTT::EnTT
)

# The suites read the vehicles and platforms kept in tests/fixtures from the retired space sample, and
# fly in a frame of their own (tests/Fixture.h).
if(TARGET jettison_dock_tests)
	target_compile_definitions(jettison_dock_tests PRIVATE
		JETTISON_DOCK_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
endif()
