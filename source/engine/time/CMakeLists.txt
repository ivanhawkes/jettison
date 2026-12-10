# DETERMINISTIC: the simulation reads its time from SimClock and its step count from the
# accumulator, so none of their arithmetic may depend on whether the compiler fused a multiply and an
# add.
jettison_add_module(time
	DETERMINISTIC
	DEPENDS
		core
	HEADERS
		include/jettison/time/Clock.h
		include/jettison/time/FixedStep.h
	SOURCES
		src/Clock.cpp
		src/FixedStep.cpp
	TESTS
		tests/ClockTests.cpp
		tests/FixedStepTests.cpp
)
