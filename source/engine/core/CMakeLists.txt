jettison_add_module(core
	HEADERS
		include/jettison/core/Assert.h
		include/jettison/core/Bytes.h
		include/jettison/core/Config.h
		include/jettison/core/Descriptor.h
		include/jettison/core/File.h
		include/jettison/core/FileLock.h
		include/jettison/core/Handle.h
		include/jettison/core/Hash.h
		include/jettison/core/Log.h
		include/jettison/core/Sorted.h
		include/jettison/core/StringId.h
		include/jettison/core/Text.h
		include/jettison/core/Version.h
	SOURCES
		src/Assert.cpp
		src/Config.cpp
		src/Descriptor.cpp
		src/File.cpp
		src/FileLock.cpp
		src/Log.cpp
		src/StringId.cpp
		src/SystemCalls.h
		src/Text.cpp
		src/Version.cpp
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/AssertTests.cpp
		tests/BytesTests.cpp
		tests/ConfigTests.cpp
		tests/DescriptorTests.cpp
		tests/FileTests.cpp
		tests/HandleTests.cpp
		tests/HashTests.cpp
		tests/LogTests.cpp
		tests/SortedTests.cpp
		tests/TextTests.cpp
	PRIVATE_LIBRARIES
		spdlog::spdlog
		yaml-cpp::yaml-cpp
)

# The version a save records as the one that wrote it (Version.h).
set_source_files_properties(src/Version.cpp PROPERTIES
	COMPILE_DEFINITIONS "JETTISON_ENGINE_VERSION=\"${PROJECT_VERSION}\"")
