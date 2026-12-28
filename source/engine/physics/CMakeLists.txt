# Jolt in double precision, as a service of the simulation world. Jolt is private: its headers and
# its AVX2 flags stay in this module's translation units, and the engine sees bodies as entities.
jettison_add_module(physics
	DETERMINISTIC
	LABELS fingerprint
	DEPENDS
		core
		jobs
		math
		platform
		profile
		reflect
		serialise
		sim
		vfs
	HEADERS
		include/jettison/physics/Character.h
		include/jettison/physics/CollisionFile.h
		include/jettison/physics/Components.h
		include/jettison/physics/Flight.h
		include/jettison/physics/Joint.h
		include/jettison/physics/Keepers.h
		include/jettison/physics/Layer.h
		include/jettison/physics/Parts.h
		include/jettison/physics/PhysicsWorld.h
		include/jettison/physics/PieceWatch.h
		include/jettison/physics/Shape.h
		include/jettison/physics/SnapshotPicker.h
		include/jettison/physics/Wheels.h
	SOURCES
		src/BuiltShapes.cpp
		src/BuiltShapes.h
		src/Characters.cpp
		src/Characters.h
		src/CollisionFile.cpp
		src/Components.cpp
		src/Convert.h
		src/Flight.cpp
		src/FrameWorld.cpp
		src/FrameWorld.h
		src/Joints.cpp
		src/Joints.h
		src/JoltRuntime.cpp
		src/JoltRuntime.h
		src/Keepers.cpp
		src/Layer.cpp
		src/Parts.cpp
		src/PhysicsLog.h
		src/PhysicsWorld.cpp
		src/PieceWatch.cpp
		src/Pieces.cpp
		src/Pieces.h
		src/Shapes.cpp
		src/Shapes.h
		src/SnapshotPicker.cpp
		src/Wheels.cpp
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/AuthoredTests.cpp
		tests/CharacterTests.cpp
		tests/CollisionFileTests.cpp
		tests/HeightFieldTests.cpp
		tests/JointTests.cpp
		tests/KeeperTests.cpp
		tests/PartsTests.cpp
		tests/PhysicsTests.cpp
		tests/PieceTests.cpp
		tests/ReplayTests.cpp
		tests/RoomTests.cpp
		tests/RunTimeFrameTests.cpp
		tests/WheelsTests.cpp
	PUBLIC_LIBRARIES
		glm
		EnTT::EnTT
	PRIVATE_LIBRARIES
		Jolt
)

# Jolt's profiler hooks (src/JoltProfile.cpp), linked by Jolt itself, so whatever links Jolt has
# them: Jolt references them from most of its objects, and an archive member is only pulled in for
# a symbol something before it needs.
add_library(jettison_jolt_profile STATIC src/JoltProfile.cpp)
target_link_libraries(jettison_jolt_profile PRIVATE Jolt Jettison::Profile $<BUILD_INTERFACE:jettison_warnings>)
set_target_properties(jettison_jolt_profile PROPERTIES FOLDER "Engine")
target_link_libraries(Jolt PUBLIC jettison_jolt_profile)
