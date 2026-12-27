# What is so and what has just happened, for presentation to answer (docs/cues.md): tags held on a
# registry's entities or on the world, and cues sent and heard by name. It knows no one who sends or
# answers, so any module may.
jettison_add_module(cues
	DEPENDS
		core
	HEADERS
		include/jettison/cues/CueQueue.h
		include/jettison/cues/Tags.h
	SOURCES
		src/CueQueue.cpp
		src/Tags.cpp
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/CuesTests.cpp
	PUBLIC_LIBRARIES
		EnTT::EnTT
		glm
)
