jettison_add_module(sim
	DETERMINISTIC
	LABELS fingerprint
	DEPENDS
		core
		math
		time
		ecs
		jobs
		reflect
		serialise
		vfs
	HEADERS
		include/jettison/sim/Authored.h
		include/jettison/sim/CommandQueue.h
		include/jettison/sim/Controller.h
		include/jettison/sim/Events.h
		include/jettison/sim/Order.h
		include/jettison/sim/Predictor.h
		include/jettison/sim/Reason.h
		include/jettison/sim/SaveGame.h
		include/jettison/sim/SimWorld.h
		include/jettison/sim/DefinitionRegistry.h
		include/jettison/sim/Snapshot.h
		include/jettison/sim/Stepper.h
	SOURCES
		src/Authored.cpp
		src/CommandQueue.cpp
		src/Controller.cpp
		src/DefinitionRegistry.cpp
		src/Predictor.cpp
		src/Reason.cpp
		src/SaveGame.cpp
		src/SimWorld.cpp
		src/Snapshot.cpp
		src/Stepper.cpp
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/AuthoredTests.cpp
		tests/DefinitionTests.cpp
		tests/FastForwardTests.cpp
		tests/PredictorTests.cpp
		tests/ReasonTests.cpp
		tests/SaveGameTests.cpp
		tests/SimTests.cpp
		tests/SnapshotTests.cpp
)

if(TARGET jettison_sim_tests)
	# A definition's migration edits a YAML::Node.
	target_link_libraries(jettison_sim_tests PRIVATE yaml-cpp::yaml-cpp)
endif()
