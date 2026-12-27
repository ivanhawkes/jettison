# The ground add-on's suite (docs/terrain.md, "Ground made in Blender"), which runs Blender with no window, and
# skips where there is none. The target is for scripts/affected.py, which finds a suite by its directory's.
if(JETTISON_BUILD_TESTS)
	add_custom_target(jettison_blender_addons SOURCES
		addons/jettison_gltf_export.py addons/jettison_ground.py test_jettison_ground.py)
	set_property(TARGET jettison_blender_addons PROPERTY FOLDER "Tools")
	add_test(NAME blender_ground COMMAND python3 -m pytest -q -p no:cacheprovider
		"${CMAKE_CURRENT_SOURCE_DIR}/test_jettison_ground.py")
endif()
