# How places sound: signal processing alone, over spans of samples, with no mixer, file or scene in it, so
# another program can use it. audio's nodes run it on the mix thread.
jettison_add_module(acoustics
	DEPENDS
		core
	HEADERS
		include/jettison/acoustics/Air.h
		include/jettison/acoustics/Linings.h
		include/jettison/acoustics/Modes.h
		include/jettison/acoustics/Reflections.h
		include/jettison/acoustics/Reverb.h
	SOURCES
		src/Air.cpp
		src/Four.h
		src/Linings.cpp
		src/Modes.cpp
		src/Reflections.cpp
		src/Reverb.cpp
	TESTS
		tests/AirTests.cpp
		tests/LiningTests.cpp
		tests/ModeTests.cpp
		tests/ReflectionTests.cpp
		tests/ReverbTests.cpp
)
