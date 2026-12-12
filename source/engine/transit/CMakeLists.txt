# Transit, of no genre (docs/transit.md): motion profiles, which say in closed form
# how far a vehicle, a lift or a train has come along its way by a time; passages, which carry an
# entity out of physics along a way and bring it out clear of what is there; portals, which take an
# entity out of its frame for a set time and bring it out at an exit in any frame; slots, which
# one entity holds at a time with others waiting, a gated portal's among them; and links, which join
# two places while the world runs, and the routes over them.
jettison_add_module(transit
	DETERMINISTIC
	LABELS fingerprint
	DEPENDS
		ai
		core
		physics
		reflect
		serialise
		sim
		time
	HEADERS
		include/jettison/transit/Link.h
		include/jettison/transit/Passage.h
		include/jettison/transit/Path.h
		include/jettison/transit/Portal.h
		include/jettison/transit/Profile.h
		include/jettison/transit/Slot.h
		include/jettison/transit/Types.h
	SOURCES
		src/Link.cpp
		src/Passage.cpp
		src/Path.cpp
		src/Portal.cpp
		src/Profile.cpp
		src/Types.cpp
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/LinkTests.cpp
		tests/PassageTests.cpp
		tests/PortalTests.cpp
		tests/ProfileTests.cpp
		tests/SlotTests.cpp
	PUBLIC_LIBRARIES
		glm
		EnTT::EnTT
)
