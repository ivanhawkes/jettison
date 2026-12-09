# The developer console and dev tools over ImGui (docs/ui.md, "The console"). The console
# itself draws nothing and is tested as text; Views.cpp puts it on screen, and its tests run ImGui
# with no renderer. The ImGui renderer, the Vulkan side, stays in render.
jettison_add_module(devtools
	DEPENDS
		core
		reflect
	HEADERS
		include/jettison/devtools/Console.h
		include/jettison/devtools/Theme.h
		include/jettison/devtools/Views.h
	SOURCES
		src/Console.cpp
		src/Theme.cpp
		src/Views.cpp
	TESTS
		tests/ConsoleTests.cpp
		tests/ThemeTests.cpp
		tests/ViewTests.cpp
	PUBLIC_LIBRARIES
		imgui
)

# The theme's tests load the fonts the assets ship, to check the mono face the console finds.
if(TARGET jettison_devtools_tests)
	target_compile_definitions(jettison_devtools_tests PRIVATE
		JETTISON_ASSET_SOURCE_DIR="${PROJECT_SOURCE_DIR}/assets")

	# The tests model the path a colour takes to the frame with math's sRGB transfer function.
	target_link_libraries(jettison_devtools_tests PRIVATE Jettison::Math)
endif()
