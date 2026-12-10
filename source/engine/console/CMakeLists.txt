# The developer console as text (docs/ui.md, "The console"): commands, console variables, the log,
# history and completion. It draws nothing and needs no presentation, so the CPU engine has it too;
# devtools puts it on screen with ImGui.
jettison_add_module(console
	DEPENDS
		core
		reflect
	HEADERS
		include/jettison/console/Console.h
	SOURCES
		src/Console.cpp
	TESTS
		tests/ConsoleTests.cpp
)
