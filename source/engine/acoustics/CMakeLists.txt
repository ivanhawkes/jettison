# How places sound: signal processing alone, over spans of samples, with no mixer, file or scene in it, so
# another program can use it. audio's nodes run it on the mix thread.
jettison_add_module(acoustics
	DEPENDS
		core
	HEADERS
		include/jettison/acoustics/Reverb.h
	SOURCES
		src/Reverb.cpp
	TESTS
		tests/ReverbTests.cpp
)
