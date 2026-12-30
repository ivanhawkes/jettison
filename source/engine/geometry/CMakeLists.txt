# Triangle meshes as the cook and the loaders see them: a glTF file read, cooked or not (GltfFile), and
# a model cooked into the engine's GLB, its meshes given levels of detail (Cook.h), and its meshlet
# page file (Meshlets.h); and the material and program files a mesh is drawn with (Material.h). CPU
# only, so the cook and the CPU-only SDK build it; the device never appears here
# (docs/dense-geometry-and-ray-tracing.md, "Where the code goes").
jettison_add_module(geometry
	DEPENDS
		math
		reflect
		serialise
	HEADERS
		include/jettison/geometry/Cook.h
		include/jettison/geometry/Garment.h
		include/jettison/geometry/GltfBuilder.h
		include/jettison/geometry/GltfFile.h
		include/jettison/geometry/Material.h
		include/jettison/geometry/MaterialTextures.h
		include/jettison/geometry/Meshlets.h
		include/jettison/geometry/Opacity.h
		include/jettison/geometry/PoseDriver.h
		include/jettison/geometry/Tangents.h
		include/jettison/geometry/Terrain.h
		include/jettison/geometry/TextureMap.h
		include/jettison/geometry/Tree.h
	SOURCES
		src/Cook.cpp
		src/Extras.h
		src/Garment.cpp
		src/GeometryLog.h
		src/GltfBuilder.cpp
		src/GltfFile.cpp
		src/LevelError.cpp
		src/LevelError.h
		src/Material.cpp
		src/MaterialTextures.cpp
		src/Meshlets.cpp
		src/Opacity.cpp
		src/PoseDriver.cpp
		src/Tangents.cpp
		src/Terrain.cpp
		src/TextureMap.cpp
		src/Thickness.cpp
		src/Thickness.h
		src/Tree.cpp
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/GarmentTests.cpp
		tests/GeometryTests.cpp
		tests/GltfBuilderTests.cpp
		tests/MaterialTests.cpp
		tests/OpacityTests.cpp
		tests/PoseDriverTests.cpp
		tests/TangentTests.cpp
		tests/TerrainTests.cpp
		tests/TreeTests.cpp
	PUBLIC_LIBRARIES
		fastgltf
	PRIVATE_LIBRARIES
		fastgltf::simdjson
		meshoptimizer
		meshoptimizer_clusterlod
		mikktspace
)

# A masked program is held to the layout alpha_test.glsl reads, compiled as C++ (Material.cpp).
target_include_directories(jettison_geometry PRIVATE "${PROJECT_SOURCE_DIR}/assets/shaders/include")

# The suite cooks the test content's models (source/test/content), and reads the engine's program
# descriptors (assets/shaders).
if(TARGET jettison_geometry_tests)
	target_compile_definitions(jettison_geometry_tests PRIVATE
		JETTISON_TEST_CONTENT_DIR="${PROJECT_SOURCE_DIR}/source/test/content"
		JETTISON_ASSET_SOURCE_DIR="${PROJECT_SOURCE_DIR}/assets")
endif()
