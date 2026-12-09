jettison_add_module(reflect
	DEPENDS
		core
	HEADERS
		include/jettison/reflect/Reflect.h
	SOURCES
		src/Reflect.cpp
	TESTS
		tests/ReflectTests.cpp
	PUBLIC_LIBRARIES
		EnTT::EnTT
	PRIVATE_LIBRARIES
		glm
)

# The leaf tests name GLM's types.
if(TARGET jettison_reflect_tests)
	target_link_libraries(jettison_reflect_tests PRIVATE glm)
endif()
