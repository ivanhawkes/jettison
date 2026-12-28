# The AI that knows no genre (docs/ai.md): utility decisions, behaviour trees, graph
# search, courses round spheres, steering, which flies a body through physics' flight controls, and the
# meshes and the walking of characters.
# Space transit (cruise, gates, lanes, galaxy routes) is the space module's.
jettison_add_module(ai
	DETERMINISTIC
	LABELS fingerprint
	DEPENDS
		core
		math
		physics
		profile
		reflect
		serialise
		sim
		spatial
		time
		vfs
	HEADERS
		include/jettison/ai/BehaviourTree.h
		include/jettison/ai/Courses.h
		include/jettison/ai/Helm.h
		include/jettison/ai/Navigation.h
		include/jettison/ai/Pathfinding.h
		include/jettison/ai/Steering.h
		include/jettison/ai/Types.h
		include/jettison/ai/UtilityAi.h
		include/jettison/ai/Walking.h
	SOURCES
		src/Ai.cpp
		src/BehaviourTree.cpp
		src/Courses.cpp
		src/Helm.cpp
		src/HelmAttach.h
		src/Navigation.cpp
		src/Pathfinding.cpp
		src/Steering.cpp
		src/UtilityAi.cpp
		src/Walking.cpp
	TESTS
		tests/BehaviourTreeTests.cpp
		tests/CoursesTests.cpp
		tests/HelmTests.cpp
		tests/PathfindingTests.cpp
		tests/SteeringTests.cpp
		tests/UtilityAiTests.cpp
	PUBLIC_LIBRARIES
		glm
		EnTT::EnTT
)
