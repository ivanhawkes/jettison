# DETERMINISTIC: Random is part of the save format, and the bounds tests and the vector and integer
# helpers are called from simulation code (the dock's berths, ai's courses), so their results must
# not depend on whether the compiler fused a multiply and an add.
jettison_add_module(math
	DETERMINISTIC
	DEPENDS
		core
	HEADERS
		include/jettison/math/Bounds.h
		include/jettison/math/Colour.h
		include/jettison/math/Intersect.h
		include/jettison/math/Spline.h
		include/jettison/math/Easing.h
		include/jettison/math/Integer.h
		include/jettison/math/Vector.h
		include/jettison/math/Random.h
		include/jettison/math/Tangents.h
	SOURCES
		src/Colour.cpp
		src/Easing.cpp
		src/Integer.cpp
		src/Random.cpp
		src/Spline.cpp
		src/Tangents.cpp
	TESTS
		tests/BoundsTests.cpp
		tests/ColourTests.cpp
		tests/CurveTests.cpp
		tests/IntegerTests.cpp
		tests/VectorTests.cpp
		tests/IntersectTests.cpp
		tests/RandomTests.cpp
		tests/TangentTests.cpp
	PUBLIC_LIBRARIES
		glm
	PRIVATE_LIBRARIES
		mikktspace
)
