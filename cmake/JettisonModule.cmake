# jettison_add_module(<name>
#     [NAMESPACE <Name>]
#     [DETERMINISTIC]
#     [HEADERS <file>...]
#     [SOURCES <file>...]
#     [TESTS <file>...]
#     [TEST_LIBRARIES <target>...]
#     [LABELS <label>...]
#     [TEST_PARTS <name> <test cases>...]
#     [DEPENDS <module>...]
#     [PUBLIC_LIBRARIES <target>...]
#     [PRIVATE_LIBRARIES <target>...])
#
# One engine module: the static library jettison_<name>, its alias Jettison::<Name>, the public
# header set under include/ (#include <jettison/<name>/Thing.h>), src/ as the private include
# path, the project's warnings, and a doctest executable registered with CTest. Paths are relative
# to the module's directory. NAMESPACE defaults to the name with its first letter capitalised, and
# is the alias, the exported name and the C++ namespace under Jettison::.
#
# TEST_LIBRARIES are what the suite links beyond the module, doctest and the warnings: the
# engine's test support (source/test/support) where the suite uses it, and no other suite links it.
#
# LABELS are the suite's CTest labels: `fingerprint` for a suite that pins state hashes and `smoke`
# for one that starts and serves a session, the two kinds the gate's Release and CPU passes run
# (docs/build-and-gates.md, "The gate").
#
# TEST_PARTS splits a long suite into CTest tests that run side by side: each pair is a test called
# <module>.<name> and the cases it runs, as a doctest filter, and the test called by the module's name
# runs the rest, so a case no filter has is still run.
#
# DEPENDS names engine modules, which become public dependencies, and each one must already exist.
# CMake links a cycle between static libraries without complaint, so the order modules are added
# in is the dependency graph's topological order, and an edge that points at a module not yet
# added - upward, or sideways to a sibling added later - stops the configure. See
# docs/architecture.md for the tiers.
#
# DETERMINISTIC marks a simulation module (docs/coding-standards.md, "Simulation code"): it
# compiles with -ffp-contract=off, so whether a multiply and an add fuse into one FMA does not
# depend on the optimisation level.
function(jettison_add_module name)
	cmake_parse_arguments(PARSE_ARGV 1 arg
		"DETERMINISTIC"
		"NAMESPACE"
		"HEADERS;SOURCES;TESTS;TEST_LIBRARIES;LABELS;TEST_PARTS;DEPENDS;PUBLIC_LIBRARIES;PRIVATE_LIBRARIES")
	if(arg_UNPARSED_ARGUMENTS)
		message(FATAL_ERROR "jettison_add_module(${name}): unknown arguments: ${arg_UNPARSED_ARGUMENTS}")
	endif()
	if(NOT arg_NAMESPACE)
		string(SUBSTRING "${name}" 0 1 first)
		string(SUBSTRING "${name}" 1 -1 rest)
		string(TOUPPER "${first}" first)
		set(arg_NAMESPACE "${first}${rest}")
	endif()

	set(target "jettison_${name}")
	add_library(${target} STATIC)
	add_library(Jettison::${arg_NAMESPACE} ALIAS ${target})
	set_target_properties(${target} PROPERTIES
		EXPORT_NAME ${arg_NAMESPACE}
		FOLDER "Engine")

	target_sources(${target}
		PUBLIC FILE_SET HEADERS BASE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/include" FILES ${arg_HEADERS}
		PRIVATE ${arg_SOURCES})
	target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

	set(module_dependencies)
	foreach(dependency IN LISTS arg_DEPENDS)
		if(NOT TARGET jettison_${dependency})
			message(FATAL_ERROR
				"jettison_add_module(${name}): depends on '${dependency}', which has not been added. "
				"Modules are added lowest tier first, so this edge points up or sideways "
				"(docs/architecture.md, Module dependencies).")
		endif()
		list(APPEND module_dependencies jettison_${dependency})
	endforeach()

	# The warnings are the project's build rule, not part of the interface: BUILD_INTERFACE keeps
	# them out of the exported targets, so the game repository compiles with its own.
	target_link_libraries(${target}
		PUBLIC ${module_dependencies} ${arg_PUBLIC_LIBRARIES}
		PRIVATE ${arg_PRIVATE_LIBRARIES} $<BUILD_INTERFACE:jettison_warnings>)

	if(arg_DETERMINISTIC)
		target_compile_options(${target} PRIVATE -ffp-contract=off)
	endif()

	set_property(GLOBAL APPEND PROPERTY JETTISON_MODULES ${target})

	# Into the package's export set, headers with it. The private include path is PRIVATE and the
	# warnings are BUILD_INTERFACE above, so neither reaches the export.
	if(JETTISON_INSTALL)
		include(GNUInstallDirs)
		install(TARGETS ${target} EXPORT JettisonTargets
			FILE_SET HEADERS DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
	endif()

	if(JETTISON_BUILD_TESTS AND arg_TESTS)
		set(tests "${target}_tests")
		add_executable(${tests} ${arg_TESTS})
		target_include_directories(${tests} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
		target_link_libraries(${tests} PRIVATE
			${target} ${arg_TEST_LIBRARIES} doctest::doctest_with_main jettison_warnings)
		if(arg_DETERMINISTIC)
			target_compile_options(${tests} PRIVATE -ffp-contract=off)
		endif()
		set_target_properties(${tests} PROPERTIES FOLDER "Test")
		set(registered ${name})
		set(apart)
		while(arg_TEST_PARTS)
			list(POP_FRONT arg_TEST_PARTS part cases)
			add_test(NAME ${name}.${part} COMMAND ${tests} "--test-case=${cases}")
			list(APPEND registered ${name}.${part})
			list(APPEND apart "${cases}")
		endwhile()
		if(apart)
			list(JOIN apart "," apart)
			set(apart "--test-case-exclude=${apart}")
		endif()
		add_test(NAME ${name} COMMAND ${tests} ${apart})
		if(arg_LABELS)
			set_tests_properties(${registered} PROPERTIES LABELS "${arg_LABELS}")
		endif()
	endif()
endfunction()


# jettison_check_dependencies(SAMPLES <directory>)
#
# Holds the modules to their dependencies (docs/architecture.md, "Module dependencies"), called once
# every target is added: it stops the configure when a module has a target defined under SAMPLES in
# its link closure, reached through any target, whatever the target is called; or when a link of any
# target in a module's closure has a generator expression anywhere in it that the check cannot read a
# target from, since a helper's conditional link would otherwise drop out of the closure. A module
# added later is held to it from the start. The suites are not modules.
function(jettison_check_dependencies)
	cmake_parse_arguments(PARSE_ARGV 0 arg "" "SAMPLES" "")
	get_property(modules GLOBAL PROPERTY JETTISON_MODULES)
	set(wrappers "BUILD_INTERFACE|BUILD_LOCAL_INTERFACE|INSTALL_INTERFACE|LINK_ONLY|TARGET_NAME")
	foreach(target IN LISTS modules)
		# Every target it links, through every one of them, whatever its name: a sample's library, or
		# a helper that carries one, need not be named jettison_*. A link wrapped in a
		# generator expression that only says where it applies is the target inside it.
		set(closure)
		set(pending ${target})
		while(pending)
			list(POP_FRONT pending current)
			get_target_property(private ${current} LINK_LIBRARIES)
			get_target_property(public ${current} INTERFACE_LINK_LIBRARIES)
			set(links ${private} ${public})
			while(links)
				list(POP_FRONT links link)
				while(link MATCHES "^\\$<(${wrappers}):(.*)>$")
					set(link "${CMAKE_MATCH_2}")
				endwhile()
				# A group or a library feature: the targets after the feature's name.
				if(link MATCHES "^\\$<(LINK_GROUP|LINK_LIBRARY):[^,>]*,(.*)>$")
					string(REPLACE "," ";" grouped "${CMAKE_MATCH_2}")
					list(PREPEND links ${grouped})
					continue()
				endif()
				if(link MATCHES "\\$<")
					message(FATAL_ERROR
						"${current} links '${link}', an expression the dependency check cannot follow; "
						"name the target (docs/architecture.md, Module dependencies).")
				endif()
				if(NOT TARGET "${link}")
					continue()
				endif()
				get_target_property(aliased ${link} ALIASED_TARGET)
				if(aliased)
					set(link ${aliased})
				endif()
				if(NOT link IN_LIST closure)
					list(APPEND closure ${link})
					list(APPEND pending ${link})
				endif()
			endwhile()
		endwhile()

		foreach(linked IN LISTS closure)
			get_target_property(directory ${linked} SOURCE_DIR)
			cmake_path(IS_PREFIX arg_SAMPLES "${directory}" NORMALIZE sample)
			if(sample)
				message(FATAL_ERROR
					"${target} depends on ${linked}, a sample's, directly or through another module; "
					"no engine module may (docs/architecture.md, Module dependencies).")
			endif()
		endforeach()
	endforeach()
endfunction()
