# The add-ons' suites (docs/terrain.md, "Ground made in Blender"; docs/clothes.md), which run Blender with
# no window, and skip where there is none. The target is for scripts/affected.py, which finds a suite by its directory's.
if(JETTISON_BUILD_TESTS)
	add_custom_target(jettison_blender_addons SOURCES
		addons/jettison_clothes.py addons/jettison_gltf_export.py addons/jettison_ground.py
		bring_clothes.py test_jettison_clothes.py test_jettison_ground.py)
	set_property(TARGET jettison_blender_addons PROPERTY FOLDER "Tools")
	foreach(addon IN ITEMS clothes ground)
		add_test(NAME blender_${addon} COMMAND python3 -m pytest -q -p no:cacheprovider
			"${CMAKE_CURRENT_SOURCE_DIR}/test_jettison_${addon}.py")
	endforeach()
endif()
