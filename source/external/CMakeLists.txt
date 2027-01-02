include(FetchContent)
# The patches below are applied with git, to a clone put back as it was first, so a changed list
# applies again.
find_package(Git REQUIRED)
if(JETTISON_PRESENTATION)
	find_package(Vulkan REQUIRED)
endif()

# Every third-party dependency, pinned. Versions were last reviewed on 2026-11-10 against each
# project's newest release; where a pin is older than that, the comment on it says why. The
# whole set is linked into one executable by source/test/dependency_probe.cpp, which the gate
# builds and runs, so a duplicate symbol, an ABI-affecting define that disagrees between two
# libraries, or a dependency that drags in a second copy of another is a gate failure rather
# than a surprise in a later phase.
#
# Plain variables set here reach this directory and the dependencies added from it, never the
# project's own targets. Two matter for every dependency below: everything is static, because
# RmlUi declares BUILD_SHARED_LIBS as an option defaulting to ON and every later dependency
# would follow it; and no dependency builds its own tests, because KTX-Software includes CTest,
# which turns BUILD_TESTING on for whoever comes after it.
set(BUILD_SHARED_LIBS OFF)
set(BUILD_TESTING OFF)

# A dependency that declares a CMake older than 3.13 gets the old option() behaviour, which
# deletes a plain variable of the same name instead of honouring it. Tracy 0.13.1 is one: without
# this, the settings in its block below were discarded and it configured with its own defaults.
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)

# A patched dependency's patch step echoes its patches' hash. ExternalProject runs a patch step again
# only when the step's command changes, so without the hash an edited patch would never reach a tree
# that fetched the dependency before; the patch files are also configure dependencies, so editing one
# reconfigures.
function(jettison_patches_hash out)
	set(hashes "")
	foreach(patch IN LISTS ARGN)
		file(SHA256 "${patch}" hash)
		string(APPEND hashes "${hash}")
		set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${patch}")
	endforeach()
	string(SHA256 digest "${hashes}")
	set(${out} "${digest}" PARENT_SCOPE)
endfunction()

# EnTT 4 requires C++20 and CMake 3.28. Its one break in this tree was registry::has<>, which
# is all_of<> now.
set(ENTT_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(ENTT_BUILD_BENCHMARK OFF CACHE BOOL "" FORCE)
set(ENTT_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  entt
  GIT_REPOSITORY https://github.com/skypjack/entt.git
  GIT_TAG v4.0.0
  GIT_SHALLOW TRUE
  SYSTEM
)
FetchContent_MakeAvailable(entt)

# A type takes its number from one counter the first time any thread names it, and the I/O worker
# names types as it reads files.
target_compile_definitions(EnTT INTERFACE ENTT_USE_ATOMIC)

# The geometry ABI the shaders and buffers agree on - sizeof(Vertex) 108, sizeof(FrameUBO) 192,
# and the zero-to-one depth range below - was measured when the tree moved from 0.9.9.8 to
# 1.0.1, and is asserted on every version since by the dependency probe, so a GLM update that
# moves a buffer layout fails the gate instead of the frame.
FetchContent_Declare(
  glm
  GIT_REPOSITORY https://github.com/g-truc/glm.git
  GIT_TAG 1.0.3
  GIT_SHALLOW TRUE
  SOURCE_SUBDIR _fetchcontent_no_cmake
)
FetchContent_MakeAvailable(glm)
add_library(glm INTERFACE)
target_include_directories(glm SYSTEM INTERFACE "${glm_SOURCE_DIR}")

# GLM's configuration is a compile definition, on the target that carries the headers: these
# macros have to be set before the first GLM include, and a header can only guarantee that for
# files that include it first. Model.h used to carry them, which leaves every other
# translation unit one include order away from a different GLM. Measured: with
# GLM_FORCE_DEPTH_ZERO_TO_ONE glm::perspective(45, 1.25, 0.1, 10) has [2][2] -1.010101 and
# [3][2] -0.101010, the zero-to-one depth range this renderer's viewport is set up for; without
# it the same call gives -1.020202 and -0.202020, the -1..1 range, and the scene renders with
# depth mapped somewhere else entirely.
target_compile_definitions(glm INTERFACE
  GLM_FORCE_DEPTH_ZERO_TO_ONE
  GLM_ENABLE_EXPERIMENTAL
)

# GLM_FORCE_RADIANS is gone: GLM 1.0 has no degree mode, and radians were already the default
# in 0.9.9.8. GLM_FORCE_DEFAULT_ALIGNED_GENTYPES is gone with it, for a different reason - GLM
# disables aligned gentypes on this compiler (GLM_LANG carries no CXXMS flag, which the feature
# requires), so it changed nothing here: sizeof(glm::vec3) is 12 and alignof 4 on both versions,
# and the vertex stride the shaders read has always been the compact 108 bytes.

# The window, fonts, game UI, audio, dev tools and image decoding: presentation only.
if(JETTISON_PRESENTATION)
	set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
	set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
	set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
	# Window backends. The desktop is Wayland's. clang-debug has X11 beside it, for the smoke test and the
	# captures under a virtual display, where GLFW chooses as it starts: scripts/lib/headless.sh names X11 to
	# it, or a desktop's Wayland session would have the window.
	option(JETTISON_GLFW_WAYLAND "Build GLFW with its Wayland backend" ON)
	option(JETTISON_GLFW_X11 "Build GLFW with its X11 backend, for a virtual display" OFF)
	# The sanitised trees have X11 alone: where both were asked for a display, libwayland stayed loaded and
	# leaked 192 bytes at exit, which LeakSanitizer reports against code we do not own (measured with
	# clang-asan on wayland 1.26.0).
	set(GLFW_BUILD_WAYLAND ${JETTISON_GLFW_WAYLAND} CACHE BOOL "" FORCE)
	set(GLFW_BUILD_X11 ${JETTISON_GLFW_X11} CACHE BOOL "" FORCE)
	# 3.5.1, not 3.5.0: upstream skipped 3.5 after publishing an incorrect tag for it.
	FetchContent_Declare(
	  glfw
	  GIT_REPOSITORY https://github.com/glfw/glfw.git
	  GIT_TAG 3.5.1
	  GIT_SHALLOW TRUE
	  SYSTEM
	)
	FetchContent_MakeAvailable(glfw)
	# Which device a joystick's slot is, for its motors (app/src/PadMotors.h).
	target_sources(glfw PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/glfw/JoystickPath.c")

	# Fonts, behind ui (phase 8b): one FreeType for the executable, which RmlUi's font engine and ImGui's
	# rasteriser (imgui_freetype, below) both link, so the game UI and the dev tools draw text alike and
	# there is one copy of its symbols. OVERRIDE_FIND_PACKAGE answers RmlUi's find_package(Freetype) with
	# this build, so a system FreeType can never be picked up on one machine and not another. The
	# optional codecs are off: the engine loads TrueType and OpenType fonts, and each codec is a
	# system library that would be found on a developer's machine and missing on a runner. In every
	# presentation tree since 8b, because ui links it.
	block()
		set(FT_DISABLE_ZLIB ON)
		set(FT_DISABLE_BZIP2 ON)
		set(FT_DISABLE_PNG ON)
		set(FT_DISABLE_HARFBUZZ ON)
		set(FT_DISABLE_BROTLI ON)
		set(SKIP_INSTALL_ALL ON)
		FetchContent_Declare(
		  freetype
		  GIT_REPOSITORY https://github.com/freetype/freetype.git
		  GIT_TAG VER-2-15-0
		  GIT_SHALLOW TRUE
		  SYSTEM
		  EXCLUDE_FROM_ALL
		  OVERRIDE_FIND_PACKAGE
		)
		FetchContent_MakeAvailable(freetype)
	endblock()
	add_library(Freetype::Freetype ALIAS freetype)

	# Game UI, behind ui (phase 8b). The samples, Lua, Tracy and the plugins are off; RmlUi's own
	# warnings are not this project's gate. Its containers stay the third-party ones it bundles
	# (robin_hood maps), which its public headers carry to the shell and a game through ui. In every
	# presentation tree since 8b. Six patches. rmlui-null-glyphs.patch is for two null pointers FreeType
	# hands over that FreeTypeInterface.cpp follows, each found by the font fuzz target (2026-11-28):
	# a face whose file names no family has a null family_name, which was copied into a string, a
	# null read in strlen; and a glyph FreeType rendered no bitmap for, a null buffer under a width
	# and rows, was copied from row by row. The patch files such a face under no family, which
	# RmlUi then refuses to load, and takes such a glyph as one of no bitmap. rmlui-render-managers.patch
	# is for contexts of several render interfaces, which the screens in the world are (J122,
	# 2026-12-13): the box shadows kept by their look, and the decorators kept in a style sheet, were
	# handed to a context whose render interface had not made them, so the second of two screens with
	# one shadow drew it into the first. Each is kept by the render manager too.
	# rmlui-closed-views.patch is for a closed document's data views, which ran once more in the next
	# update: a data-for whose list had grown left aliases by element address, which a later element at
	# that address took, and showed another row. A view whose element has left the model is skipped.
	# The other three are for shapes that are round and fills that glide (J245, 2027-01-02).
	# rmlui-round-corners.patch has a corner's radius held to the border box, as CSS has it, and not to
	# what is inside the border, which left a round button with a border flat on four sides; keeps its parts
	# of a pixel; and gives a curve as many points as it takes to look like one. rmlui-glides.patch has a
	# progress element's fill end part of the way through a pixel, with its start held still, and a property
	# that data-style sets, or the value of a progress, go to its new value by the element's transition, as
	# a class's does. rmlui-shadows-apart.patch draws a box over its shadow and not in one texture with it,
	# so that what the box holds meets its border with nothing behind them seen between.
	block()
		set(RMLUI_SAMPLES OFF)
		set(RMLUI_FONT_ENGINE freetype)
		set(RMLUI_LUA_BINDINGS OFF)
		set(RMLUI_TRACY_PROFILING OFF)
		set(RMLUI_WARNINGS_AS_ERRORS OFF)
		jettison_patches_hash(rmlui_patches_hash
			"${CMAKE_CURRENT_SOURCE_DIR}/patches/rmlui-null-glyphs.patch"
			"${CMAKE_CURRENT_SOURCE_DIR}/patches/rmlui-render-managers.patch"
			"${CMAKE_CURRENT_SOURCE_DIR}/patches/rmlui-closed-views.patch"
			"${CMAKE_CURRENT_SOURCE_DIR}/patches/rmlui-round-corners.patch"
			"${CMAKE_CURRENT_SOURCE_DIR}/patches/rmlui-glides.patch"
			"${CMAKE_CURRENT_SOURCE_DIR}/patches/rmlui-shadows-apart.patch")
		FetchContent_Declare(
		  RmlUi
		  GIT_REPOSITORY https://github.com/mikke89/RmlUi.git
		  GIT_TAG 6.3
		  GIT_SHALLOW TRUE
		  PATCH_COMMAND "${GIT_EXECUTABLE}" -C <SOURCE_DIR> checkout -- .
		  COMMAND "${CMAKE_COMMAND}" -E echo "patches ${rmlui_patches_hash}"
		  COMMAND "${GIT_EXECUTABLE}" -C <SOURCE_DIR> apply "${CMAKE_CURRENT_SOURCE_DIR}/patches/rmlui-null-glyphs.patch"
		    "${CMAKE_CURRENT_SOURCE_DIR}/patches/rmlui-render-managers.patch"
		    "${CMAKE_CURRENT_SOURCE_DIR}/patches/rmlui-closed-views.patch"
		    "${CMAKE_CURRENT_SOURCE_DIR}/patches/rmlui-round-corners.patch"
		    "${CMAKE_CURRENT_SOURCE_DIR}/patches/rmlui-glides.patch"
		    "${CMAKE_CURRENT_SOURCE_DIR}/patches/rmlui-shadows-apart.patch"
		  SYSTEM
		  EXCLUDE_FROM_ALL
		)
		FetchContent_MakeAvailable(RmlUi)
	endblock()

	# Audio, behind audio (phase 8c). The libvorbis and libopus decoders are off: each is a system
	# library found on one machine and not another, and miniaudio decodes WAV, FLAC, MP3 and, with
	# stb_vorbis, Ogg Vorbis itself.
	# Its playback backends (PulseAudio, ALSA, JACK) are loaded at run time, not linked. In every
	# presentation tree since 8c. Three patches. For speed, miniaudio-gains.patch has the loop that gives a
	# sound its gains, twice for each sound mixed, know that it has one channel or two, where upstream has
	# a TODO. The samples are the same to the bit, and 40 sounds mix in 34 us for each 10 ms, not 52
	# (2026-12-28, J182). For Ogg Vorbis, miniaudio-vorbis.patch compiles stb_vorbis in, gives it a file
	# whole, so that its length is known and it is sought to the sample, asks it before the MP3 decoder,
	# which may find a frame in any file (2026-12-31, J213). The stb_vorbis miniaudio carries is 1.22 of 2021,
	# which is wrong with 5.1 and unsafe with a file made to do harm, so it is replaced by the newest there
	# is, the dev branch's of 2026-12-08, 1.25 and five commits: one file by its commit and its hash, since
	# a branch may be written anew. stb-vorbis-bad-files.patch mends what is still wrong in that one.
	block()
		set(MINIAUDIO_NO_LIBVORBIS ON)
		set(MINIAUDIO_NO_LIBOPUS ON)
		set(MINIAUDIO_BUILD_EXAMPLES OFF)
		set(MINIAUDIO_BUILD_TESTS OFF)
		set(MINIAUDIO_BUILD_TOOLS OFF)
		set(stb_vorbis_file "${FETCHCONTENT_BASE_DIR}/stb_vorbis-142a31d6.c")
		file(DOWNLOAD
			https://raw.githubusercontent.com/nothings/stb/142a31d651b375e93e1c43db82b1c9b49d59c126/stb_vorbis.c
			"${stb_vorbis_file}"
			EXPECTED_HASH SHA256=e2de39615080a5b3bbfe7e0457c28b3f8d577a8251d4e8cfb91474284c5446c2)
		jettison_patches_hash(miniaudio_patches_hash
			"${CMAKE_CURRENT_SOURCE_DIR}/patches/miniaudio-gains.patch"
			"${CMAKE_CURRENT_SOURCE_DIR}/patches/miniaudio-vorbis.patch"
			"${CMAKE_CURRENT_SOURCE_DIR}/patches/stb-vorbis-bad-files.patch")
		FetchContent_Declare(
		  miniaudio
		  GIT_REPOSITORY https://github.com/mackron/miniaudio.git
		  GIT_TAG 0.11.26
		  GIT_SHALLOW TRUE
		  PATCH_COMMAND "${GIT_EXECUTABLE}" -C <SOURCE_DIR> checkout -- .
		  COMMAND "${CMAKE_COMMAND}" -E echo "patches ${miniaudio_patches_hash}"
		  COMMAND "${CMAKE_COMMAND}" -E copy "${stb_vorbis_file}" <SOURCE_DIR>/extras/stb_vorbis.c
		  COMMAND "${GIT_EXECUTABLE}" -C <SOURCE_DIR> apply "${CMAKE_CURRENT_SOURCE_DIR}/patches/miniaudio-gains.patch"
		    "${CMAKE_CURRENT_SOURCE_DIR}/patches/miniaudio-vorbis.patch"
		    "${CMAKE_CURRENT_SOURCE_DIR}/patches/stb-vorbis-bad-files.patch"
		  SYSTEM
		  EXCLUDE_FROM_ALL
		)
		FetchContent_MakeAvailable(miniaudio)
		# Its mixing thread synchronises with the caller through its own atomics, which ThreadSanitizer
		# sees only in instrumented code: uninstrumented, every sound it starts reads as a race.
		if ("thread" IN_LIST JETTISON_SANITIZE)
			target_compile_options(miniaudio PRIVATE -fsanitize=thread)
		endif()
		# The one library that is fuzzed (source/test/fuzz/Vorbis.cpp), its pages' checksums let pass. The
		# checks left out are of what C leaves undefined and every compiler of ours does alike.
		if (JETTISON_FUZZ)
			target_compile_definitions(miniaudio PRIVATE FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION)
			target_compile_options(miniaudio PRIVATE -fsanitize=fuzzer-no-link,address,undefined
				-fno-sanitize=float-cast-overflow,shift,alignment,pointer-overflow -fno-sanitize-recover=all)
		endif()
	endblock()

	# Films on screens in the world, behind video (J123; docs/decisions.md, "Rendering" and "Audio").
	# AV1 pictures by dav1d, VideoLAN's decoder: the AV1 reference for speed, BSD 2-clause. Its build
	# is Meson's alone, so the fetched tree is built by Meson and Ninja through ExternalProject, as a
	# static library of 8-bit pictures (the card's colour; 10 bits are out until asked for), with its
	# x86 assembly through NASM. It is built for release in every tree, a debug one included: its C
	# alone is several times slower, and nothing of ours is in it to debug.
	find_program(JETTISON_MESON meson REQUIRED)
	find_program(JETTISON_NASM nasm REQUIRED)
	FetchContent_Declare(
	  dav1d
	  GIT_REPOSITORY https://code.videolan.org/videolan/dav1d.git
	  GIT_TAG 1.5.5
	  GIT_SHALLOW TRUE
	  SOURCE_SUBDIR _fetchcontent_no_cmake
	)
	FetchContent_MakeAvailable(dav1d)
	include(ExternalProject)
	set(dav1d_build "${CMAKE_CURRENT_BINARY_DIR}/dav1d-meson")
	set(dav1d_library "${dav1d_build}/src/libdav1d.a")
	ExternalProject_Add(
	  dav1d_meson
	  SOURCE_DIR "${dav1d_SOURCE_DIR}"
	  BINARY_DIR "${dav1d_build}"
	  DOWNLOAD_COMMAND ""
	  CONFIGURE_COMMAND
	    "${CMAKE_COMMAND}" -E env "CC=${CMAKE_C_COMPILER}" "NASM=${JETTISON_NASM}"
	    "${JETTISON_MESON}" setup --reconfigure "${dav1d_build}" "${dav1d_SOURCE_DIR}"
	    --buildtype=release -Db_ndebug=true --default-library=static -Dbitdepths=8
	    -Denable_tools=false -Denable_examples=false -Denable_tests=false -Denable_docs=false
	  BUILD_COMMAND "${CMAKE_MAKE_PROGRAM}" -C "${dav1d_build}" src/libdav1d.a
	  BUILD_BYPRODUCTS "${dav1d_library}"
	  INSTALL_COMMAND ""
	  EXCLUDE_FROM_ALL TRUE
	)
	# The version header is generated into the build tree, and dav1d.h includes it by its bare name.
	file(MAKE_DIRECTORY "${dav1d_build}/include/dav1d")
	find_package(Threads REQUIRED)
	add_library(dav1d STATIC IMPORTED GLOBAL)
	set_target_properties(dav1d PROPERTIES IMPORTED_LOCATION "${dav1d_library}")
	target_include_directories(dav1d SYSTEM INTERFACE
	  "${dav1d_SOURCE_DIR}/include" "${dav1d_build}/include" "${dav1d_build}/include/dav1d")
	target_link_libraries(dav1d INTERFACE Threads::Threads ${CMAKE_DL_LIBS} m)
	add_dependencies(dav1d dav1d_meson)

	# A film's sound: libopus decodes the bare Opus packets a WebM holds, BSD 3-clause. miniaudio's Opus
	# path stays off above: it reads Ogg files through libopusfile and libogg besides.
	block()
		set(OPUS_BUILD_PROGRAMS OFF)
		set(OPUS_BUILD_TESTING OFF)
		set(OPUS_BUILD_SHARED_LIBRARY OFF)
		set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF)
		set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF)
		FetchContent_Declare(
		  opus
		  GIT_REPOSITORY https://github.com/xiph/opus.git
		  GIT_TAG v1.6.1
		  GIT_SHALLOW TRUE
		  SYSTEM
		  EXCLUDE_FROM_ALL
		)
		FetchContent_MakeAvailable(opus)
	endblock()

	# A film's WebM, read by nestegg: one C file that only reads, ISC, which Firefox demuxes WebM with
	# and fuzzes; libwebm is C++ several times the size, most of it a writer. It cuts no releases, so
	# this is its newest commit (2026-09-17). Its build is autotools, so the one file is built here.
	FetchContent_Declare(
	  nestegg
	  GIT_REPOSITORY https://github.com/mozilla/nestegg.git
	  GIT_TAG 767aab25013acefbdcc6d68a2a7a2c9081303e3f
	  SOURCE_SUBDIR _fetchcontent_no_cmake
	)
	FetchContent_MakeAvailable(nestegg)
	add_library(nestegg STATIC EXCLUDE_FROM_ALL "${nestegg_SOURCE_DIR}/src/nestegg.c")
	target_include_directories(nestegg SYSTEM PUBLIC "${nestegg_SOURCE_DIR}/include")

	FetchContent_Declare(
	  imgui
	  GIT_REPOSITORY https://github.com/ocornut/imgui.git
	  GIT_TAG c1aaac65e896a45f81f47a4d68f9959e0f86c859 # v1.93.0
	  SOURCE_SUBDIR _fetchcontent_no_cmake
	)
	FetchContent_MakeAvailable(imgui)
	add_library(imgui STATIC
	  "${imgui_SOURCE_DIR}/imgui.cpp"
	  "${imgui_SOURCE_DIR}/imgui_draw.cpp"
	  "${imgui_SOURCE_DIR}/imgui_demo.cpp"
	  "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
	  "${imgui_SOURCE_DIR}/imgui_tables.cpp"
	  "${imgui_SOURCE_DIR}/misc/freetype/imgui_freetype.cpp"
	)
	target_include_directories(imgui SYSTEM PUBLIC
	  "${imgui_SOURCE_DIR}"
	  "${imgui_SOURCE_DIR}/misc/freetype"
	)
	# ImGui rasterises its fonts with FreeType, the build RmlUi's font engine uses (above). The definition
	# is public: ImGui's configuration has to agree in every translation unit that includes imgui.h.
	target_compile_definitions(imgui PUBLIC IMGUI_ENABLE_FREETYPE)
	target_link_libraries(imgui PUBLIC Freetype::Freetype)
	# The GLFW and Vulkan backends apart from the core, linked by render alone: a consumer of the dev
	# tools that never draws (Manifest's terminal tool) needs no Vulkan loader or window system.
	add_library(imgui_backends STATIC
	  "${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp"
	  "${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp"
	)
	target_include_directories(imgui_backends SYSTEM PUBLIC "${imgui_SOURCE_DIR}/backends")
	target_compile_definitions(imgui_backends PRIVATE GLFW_INCLUDE_NONE)
	target_link_libraries(imgui_backends PUBLIC imgui glfw Vulkan::Vulkan)
endif()

# stb has no releases; this is the head of master on 2026-11-10. Header-only, fetched in every tree:
# the image implementation is compiled once in each program that decodes images, render's
# src/vulkan/MaterialCache.cpp and the cook's Texture.cpp (source/tools/cook), which are never linked
# together. KTX-Software carries a copy of the headers on a private include path.
FetchContent_Declare(
  stb
  GIT_REPOSITORY https://github.com/nothings/stb.git
  GIT_TAG 4e9b368bfc071e97206ea5c6adba68dd0cbf8897
  SOURCE_SUBDIR _fetchcontent_no_cmake
)
FetchContent_MakeAvailable(stb)
add_library(stb INTERFACE)
target_include_directories(stb SYSTEM INTERFACE "${stb_SOURCE_DIR}")

FetchContent_Declare(
    yaml-cpp
    GIT_REPOSITORY https://github.com/jbeder/yaml-cpp.git
    GIT_TAG yaml-cpp-0.9.0
    GIT_SHALLOW TRUE
    SYSTEM
)
FetchContent_MakeAvailable(yaml-cpp)

# fastgltf downloads the simdjson and simdutf amalgamations it was released against (simdjson
# 5.1.0 for fastgltf 1.0.1) at configure time. Its own pin is the tested one, so it stays, one
# patch release behind simdjson's 5.1.1.
set(FASTGLTF_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(FASTGLTF_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(FASTGLTF_ENABLE_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  fastgltf
  GIT_REPOSITORY https://github.com/spnda/fastgltf.git
  GIT_TAG v1.0.1
  GIT_SHALLOW TRUE
  SYSTEM
)
FetchContent_MakeAvailable(fastgltf)

# MetaHuman's DNA, behind the cook's MetaHuman.cpp (J76, docs/characters.md): Epic's OpenRigLogic, MIT
# (its LICENSE, read 2026-12-02), the reader of the format Epic wrote, which knows every version of it
# (2.1 to 2.8 on this branch; a MetaHuman from Unreal 5.9's beta writes 2.5 for the head, 2.8 for the
# body) and converts its axes; RigLogic itself, below, joined it with J81a. The 5.8 branch, which Epic calls
# production-ready (main is experimental), at its newest commit. Its own CMake writes headers into its
# source tree and adds install, uninstall and packaging targets, so the DNA library and the four it
# stands on (pma, trio, status, and terse and tdm, header-only) are built from its sources here instead.
FetchContent_Declare(
  openriglogic
  GIT_REPOSITORY https://github.com/EpicGames/openriglogic.git
  GIT_TAG d3d329bbd6992ac38adc1c1b24203ceb998f75c0
  SOURCE_SUBDIR _fetchcontent_no_cmake
)
FetchContent_MakeAvailable(openriglogic)
file(GLOB_RECURSE openriglogic_dna_sources CONFIGURE_DEPENDS
	"${openriglogic_SOURCE_DIR}/src/dna/*.cpp"
	"${openriglogic_SOURCE_DIR}/src/pma/*.cpp"
	"${openriglogic_SOURCE_DIR}/src/trio/*.cpp"
	"${openriglogic_SOURCE_DIR}/src/status/*.cpp")
add_library(openriglogic_dna STATIC EXCLUDE_FROM_ALL ${openriglogic_dna_sources})
target_include_directories(openriglogic_dna SYSTEM PUBLIC "${openriglogic_SOURCE_DIR}/include")
target_include_directories(openriglogic_dna PRIVATE "${openriglogic_SOURCE_DIR}/src")

# RigLogic itself, behind animation's ControlRig.cpp (J81, docs/characters.md): a MetaHuman's controls
# into joints, shapes and wrinkle-map weights, from the same checkout. Scalar alone, as its own build is
# without RL_BUILD_WITH_SSE or _AVX, so its results do not hang on the CPU it runs on; a vectorised
# build is J81's to measure. Every rotation order its own build defaults to, so a DNA of any order
# evaluates; the cook converts a MetaHuman's to xyz.
file(GLOB_RECURSE openriglogic_sources CONFIGURE_DEPENDS "${openriglogic_SOURCE_DIR}/src/riglogic/*.cpp")
add_library(openriglogic STATIC EXCLUDE_FROM_ALL ${openriglogic_sources})
target_include_directories(openriglogic PRIVATE "${openriglogic_SOURCE_DIR}/src")
target_compile_definitions(openriglogic PRIVATE
	RL_BUILD_WITH_XYZ_ROTATION_ORDER RL_BUILD_WITH_XZY_ROTATION_ORDER RL_BUILD_WITH_YXZ_ROTATION_ORDER
	RL_BUILD_WITH_YZX_ROTATION_ORDER RL_BUILD_WITH_ZXY_ROTATION_ORDER RL_BUILD_WITH_ZYX_ROTATION_ORDER)
target_link_libraries(openriglogic PUBLIC openriglogic_dna)

# Unit tests: every engine module's suite links doctest_with_main, and the dependency probe links
# doctest. Fetched in every tree, probe or not, because every tree runs the unit tests.
block()
	set(DOCTEST_WITH_TESTS OFF)
	set(DOCTEST_NO_INSTALL ON)
	FetchContent_Declare(
	  doctest
	  GIT_REPOSITORY https://github.com/doctest/doctest.git
	  GIT_TAG v2.5.3
	  GIT_SHALLOW TRUE
	  SYSTEM
	  EXCLUDE_FROM_ALL
	)
	FetchContent_MakeAvailable(doctest)
endblock()

# Logging, behind core's Log.h. std::format rather than the bundled fmt, so the executable carries
# one formatting library: SPDLOG_USE_STD_FORMAT is a public definition of the spdlog target. In
# every tree since phase 2, because core links it.
block()
	set(SPDLOG_USE_STD_FORMAT ON)
	set(SPDLOG_BUILD_EXAMPLE OFF)
	set(SPDLOG_BUILD_TESTS OFF)
	set(SPDLOG_INSTALL OFF)
	FetchContent_Declare(
	  spdlog
	  GIT_REPOSITORY https://github.com/gabime/spdlog.git
	  GIT_TAG v1.17.0
	  GIT_SHALLOW TRUE
	  SYSTEM
	  EXCLUDE_FROM_ALL
	)
	FetchContent_MakeAvailable(spdlog)
endblock()

# Tangent generation, behind geometry's Tangents.h: the reference MikkTSpace, which is what glTF
# specifies. It has no releases and one commit. In every tree since phase 2, because geometry links
# it.
# Unpatched: its patch step only undoes the patch a tree fetched before 2026-11-29 holds.
FetchContent_Declare(
  mikktspace
  GIT_REPOSITORY https://github.com/mmikk/MikkTSpace.git
  GIT_TAG 3e895b49d05ea07e4c2133156cfa94369e19e409
  PATCH_COMMAND "${GIT_EXECUTABLE}" -C <SOURCE_DIR> checkout -- .
  SOURCE_SUBDIR _fetchcontent_no_cmake
)
FetchContent_MakeAvailable(mikktspace)
add_library(mikktspace STATIC EXCLUDE_FROM_ALL "${mikktspace_SOURCE_DIR}/mikktspace.c")
target_include_directories(mikktspace SYSTEM PUBLIC "${mikktspace_SOURCE_DIR}")

# Navigation meshes, baked by the cook and by nothing that runs (source/tools/navigation): Recast, the
# usual tool for them, zlib. Chosen over a cut of the ground into rectangles of ours, which made ten times
# the polygons of a room set askew (J156). Detour, its other half, is not built: it takes a tile's offsets
# as they are, unchecked, and can shut part of a mesh only by baking tiles as the game runs. Its last release
# is of May 2023, so the pin is its main of 2026-02-27. Built from its sources, whose own project makes
# warnings errors and builds a demo, without FMAs, so that every build type bakes the same bytes.
# mergeRegionHoles (RecastContour.cpp) reads an entry of an array past those it has written, by the wrong
# index (their issue 442, open since 2023, and pull request 860), so what it bakes could hang on what was in
# memory: the baker gives it an allocator that clears (NavigationBake.cpp).
FetchContent_Declare(
  recastnavigation
  GIT_REPOSITORY https://github.com/recastnavigation/recastnavigation.git
  GIT_TAG 9f4ce64458dfae86e1239c525ddc219c4e9e06f1
  SOURCE_SUBDIR _fetchcontent_no_cmake
)
FetchContent_MakeAvailable(recastnavigation)
file(GLOB recast_sources "${recastnavigation_SOURCE_DIR}/Recast/Source/*.cpp")
add_library(recast STATIC EXCLUDE_FROM_ALL ${recast_sources})
target_include_directories(recast SYSTEM PUBLIC "${recastnavigation_SOURCE_DIR}/Recast/Include")
target_compile_options(recast PRIVATE -ffp-contract=off)
target_compile_definitions(recast PUBLIC RC_DISABLE_ASSERTS)

# Mesh optimisation, behind geometry: vertex cache and fetch order, simplification for levels of
# detail, the vertex and index codecs of the cooked GLB's EXT_meshopt_compression, and the meshlet
# hierarchy of the page file with the meshlet codec. Chosen
# because it is the reference for all three (its author wrote the extension), MIT, plain C++ with no
# dependencies, and deterministic for the same input, which the cook's same-bytes rule needs.
# In every tree, because geometry is a CPU module.
block()
	set(MESHOPT_BUILD_DEMO OFF)
	set(MESHOPT_BUILD_GLTFPACK OFF)
	set(MESHOPT_BUILD_SHARED_LIBS OFF)
	set(MESHOPT_INSTALL OFF)
	FetchContent_Declare(
	  meshoptimizer
	  GIT_REPOSITORY https://github.com/zeux/meshoptimizer.git
	  GIT_TAG v1.3
	  GIT_SHALLOW TRUE
	  SYSTEM
	  EXCLUDE_FROM_ALL
	)
	FetchContent_MakeAvailable(meshoptimizer)

	# clusterlod.h, which builds the meshlet hierarchy (Geometry::CookMeshlets): a header in the
	# release's demo folder, by meshoptimizer's author and under its MIT licence, compiled into
	# geometry's Meshlets.cpp, the one file that defines CLUSTERLOD_IMPLEMENTATION.
	add_library(meshoptimizer_clusterlod INTERFACE)
	target_include_directories(meshoptimizer_clusterlod SYSTEM INTERFACE "${meshoptimizer_SOURCE_DIR}/demo")
	target_link_libraries(meshoptimizer_clusterlod INTERFACE meshoptimizer)
endblock()

# Profiling, behind profile's Profile.h. Held at 0.13.1, two releases behind upstream's 0.15.0:
# Tracy's client and profiler must speak the same protocol version, which changes between minor
# releases, and the profiler the devenv nixpkgs pin provides is 0.13.1. Move this pin and the
# profiler together. On demand: a zone records nothing until a profiler connects,
# on localhost only, though the client's own threads run. In every tree since phase 2, because profile links it; with
# JETTISON_PROFILE off, TracyClient.cpp compiles to nothing and the macros expand to nothing.
# TRACY_ENABLE and the other settings are public definitions of the TracyClient target, so every
# translation unit that includes Tracy.hpp agrees on them.
option(JETTISON_PROFILE "Compile the Tracy profiler client in (TRACY_ENABLE)" OFF)
block()
	set(TRACY_ENABLE ${JETTISON_PROFILE})
	set(TRACY_ON_DEMAND ON)
	set(TRACY_ONLY_LOCALHOST ON)
	set(TRACY_STATIC ON)
	# One handler for the fatal signals, the engine's (Platform::InstallCrashHandler), which writes
	# the report; Tracy's would send the crash to a profiler that is rarely connected.
	set(TRACY_NO_CRASH_HANDLER ON)
	FetchContent_Declare(
	  tracy
	  GIT_REPOSITORY https://github.com/wolfpld/tracy.git
	  GIT_TAG v0.13.1
	  GIT_SHALLOW TRUE
	  SYSTEM
	  EXCLUDE_FROM_ALL
	)
	FetchContent_MakeAvailable(tracy)
endblock()

if(JETTISON_PRESENTATION)
	# GPU memory. Header-only, and built against the same Vulkan headers as the renderer; render
	# compiles the implementation in one translation unit (src/vulkan/Memory.cpp), and its public
	# headers forward-declare VMA's handles, so the dependency stays private.
	FetchContent_Declare(
	  VulkanMemoryAllocator
	  GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
	  GIT_TAG v3.5.0
	  GIT_SHALLOW TRUE
	  SYSTEM
	  EXCLUDE_FROM_ALL
	)
	FetchContent_MakeAvailable(VulkanMemoryAllocator)
endif()

# Textures: KTX 2 files with Basis Universal transcoding, behind render's Texture.h, and their
# encoding in the cook. v4.4.2, not v5.0.0-rc2: phase 5 was to move to v5 if it was out of release
# candidate, and on 2026-11-11 its newest tag is still rc2. Every tree fetches it, the CPU-only ones
# too, since the cook (source/tools/cook) is built in every tree; it stays EXCLUDE_FROM_ALL, so a
# tree builds only what it links: ktx_read for render, ktx (the encoder) for the cook.
#  - render links ktx_read (transcode and upload) and the cook ktx, never both in one program: both
#    compile the same Basis Universal transcoder.
#  - libktx compiles its own zstd 1.5.5 (external/basisu/zstd/zstd.c, public ZSTD_* symbols),
#    in v4.4.2 and still in v5.0.0-rc2, with no option to use another. A second zstd in the same
#    executable is duplicate symbols, or two versions of one library resolving each other's calls,
#    so ktx_read and ktx are built against the engine's zstd (below) instead: its copy is taken out of
#    each target's sources and the engine's headers put before its own (docs/decisions.md, "Files,
#    packs and mods").
#  - Vulkan upload is on only where there is Vulkan: a CPU tree has none to find.
#  - ETC unpacking is off: it is Ericsson's code under its own licence, and desktop GPUs do not
#    need ETC. OpenGL upload, tools, tests and documentation are off. KTX 1 stays on, although
#    the engine reads KTX 2 only: with KTX_FEATURE_KTX1 off, ktx_read's texture.c still calls
#    ktxTexture1_constructFromStreamAndHeader, which is then not compiled, and the link fails.
#  - The clone is spelled out rather than left to GIT_SHALLOW, for two reasons. CMake's shallow
#    clone passes --no-single-branch, which fetches the tip of every one of KTX's 45 refs: a
#    234 MiB pack, against 85 MiB for the tag alone (measured 2026-11-10). And the repository
#    keeps prebuilt binaries in Git LFS, which a machine with the LFS filter installed globally
#    would download into the dependency tree; the clone switches the filter off, so those files
#    are pointers, and none of the library's sources are among them. It is a git clone, not a
#    release archive, because KTX's version script runs git in its source directory and stops
#    the configure when that fails.
#  - The ASTC encoder KTX bundles compiles with -Werror by default. Under the devenv toolchain a
#    Debug build fails on it: the Nix compiler wrapper defines _FORTIFY_SOURCE, and glibc 2.44
#    warns that it needs optimisation, which -O0 does not have. A dependency's warnings are not
#    this project's gate, so ASTCENC_WERROR is off.
#  - libktx publicly defines DEBUG in Debug builds. It is linked privately by whatever uses it,
#    so the definition stays out of public engine headers.
#  - Four patches (patches/), applied to the clone as it stands, so a changed list applies again:
#    - ktx-uastc-rdo-hash.patch: Basis Universal's UASTC rate-distortion pass hashes a key's
#      padding, four bytes nothing writes, into its history table, so a lookup could miss what it
#      holds and the same image encode to other bytes. Found by the cook's tree giving a different
#      UASTC block one run in six (2026-11-28), and by valgrind (an uninitialised value from
#      uastc_rdo_blocks into the table's hash); the patch hashes the key's two members alone.
#      Basis Universal has it fixed since v1.50 (fb721b9, 2024, which gives the key a member in the
#      padding's place), and KTX-Software from v5.0.0-rc2 on, so the patch goes when the pin moves
#      past v4.4.2 (https://github.com/BinomialLLC/basis_universal/issues/494).
#    - ktx-writer-leak.patch: writing a texture that names its writer (KTXwriter) takes the entry
#      out of the key-value list to append libktx's version and never frees it, which
#      LeakSanitizer fails the cook for in the sanitised tree; the patch frees it. KTX-Software's
#      main fixes it in ktxHashList_DeleteEntry, which frees the entry itself (2026-11-28), so the
#      patch goes when the pin moves past v4.4.2: kept, it would free the entry twice.
#    - ktx-short-header-leak.patch: a file shorter than a KTX 2 header leaks the memory stream
#      ktxTexture2_CreateFromMemory made for it (ktxMem_create_ro), since the header's read is the
#      one failure in ktxTexture2_constructFromStream that returns before the stream is the
#      texture's, which every later failure destructs with it. LeakSanitizer fails render's suite
#      for it, which refuses such files; the patch destructs the stream there. Unfixed in
#      KTX-Software's main on 2026-11-28 (lib/src/texture2.c).
#    - ktx-etc1s-data.patch, for two of an ETC1S texture's data a fuzzed file broke, each found by
#      the ktx2 fuzz target (2026-11-28). Its palettes and Huffman tables are decoded from its
#      supercompression global data and the decoders' failures ignored (lib/basis_transcode.cpp), so
#      a file whose tables do not decode was transcoded with empty ones, where Basis Universal asserts
#      (decode_huffman, m_code_sizes.size()) in a Debug tree and reads past them in another; the
#      patch refuses the file as libktx refuses other bad data (KTX_FILE_DATA_ERROR). And a run
#      length longer than 32 bits asserted (decode_vlc, assert(0)) where the transcoder goes on to
#      refuse the run as longer than the slice; the patch leaves that refusal alone to answer.
#
# zstd, for pack files (vfs, phase 11a) and for libktx's supercompressed textures, one copy for
# all. The library alone, static, from zstd's own CMake build: no programs, no legacy formats
# (frames older than 0.8, which nothing here wrote), no threads, since the packer compresses each
# file on its own and a file is read whole.
block()
	set(ZSTD_BUILD_PROGRAMS OFF)
	set(ZSTD_BUILD_TESTS OFF)
	set(ZSTD_BUILD_CONTRIB OFF)
	set(ZSTD_BUILD_SHARED OFF)
	set(ZSTD_BUILD_STATIC ON)
	set(ZSTD_LEGACY_SUPPORT OFF)
	set(ZSTD_MULTITHREAD_SUPPORT OFF)
	FetchContent_Declare(
	  zstd
	  GIT_REPOSITORY https://github.com/facebook/zstd.git
	  GIT_TAG v1.5.7
	  GIT_SHALLOW TRUE
	  SOURCE_SUBDIR build/cmake
	  SYSTEM
	  EXCLUDE_FROM_ALL
	)
	FetchContent_MakeAvailable(zstd)
endblock()
add_library(zstd::zstd ALIAS libzstd_static)

block()
	set(KTX_FEATURE_TESTS OFF)
	set(KTX_FEATURE_TOOLS OFF)
	set(KTX_FEATURE_DOC OFF)
	set(KTX_FEATURE_JNI OFF)
	set(KTX_FEATURE_PY OFF)
	set(KTX_FEATURE_GL_UPLOAD OFF)
	set(KTX_FEATURE_VK_UPLOAD ${JETTISON_PRESENTATION})
	set(KTX_FEATURE_ETC_UNPACK OFF)
	set(KTX_FEATURE_LOADTEST_APPS OFF)
	set(BASISU_SUPPORT_OPENCL OFF)
	set(ASTCENC_WERROR OFF)
	find_package(Git REQUIRED)
	jettison_patches_hash(ktx_patches_hash
		"${CMAKE_CURRENT_SOURCE_DIR}/patches/ktx-uastc-rdo-hash.patch"
		"${CMAKE_CURRENT_SOURCE_DIR}/patches/ktx-writer-leak.patch"
		"${CMAKE_CURRENT_SOURCE_DIR}/patches/ktx-short-header-leak.patch"
		"${CMAKE_CURRENT_SOURCE_DIR}/patches/ktx-etc1s-data.patch")
	FetchContent_Declare(
	  KTX-Software
	  DOWNLOAD_COMMAND "${CMAKE_COMMAND}" -E rm -rf <SOURCE_DIR>
	  COMMAND "${GIT_EXECUTABLE}" -c advice.detachedHead=false clone --quiet
	    --depth 1 --single-branch --branch v4.4.2
	    --config filter.lfs.smudge= --config filter.lfs.process= --config filter.lfs.required=false
	    https://github.com/KhronosGroup/KTX-Software.git <SOURCE_DIR>
	  PATCH_COMMAND "${GIT_EXECUTABLE}" -C <SOURCE_DIR> checkout -- .
	  COMMAND "${CMAKE_COMMAND}" -E echo "patches ${ktx_patches_hash}"
	  COMMAND "${GIT_EXECUTABLE}" -C <SOURCE_DIR> apply
	    "${CMAKE_CURRENT_SOURCE_DIR}/patches/ktx-uastc-rdo-hash.patch"
	    "${CMAKE_CURRENT_SOURCE_DIR}/patches/ktx-writer-leak.patch"
	    "${CMAKE_CURRENT_SOURCE_DIR}/patches/ktx-short-header-leak.patch"
	    "${CMAKE_CURRENT_SOURCE_DIR}/patches/ktx-etc1s-data.patch"
	  SYSTEM
	  EXCLUDE_FROM_ALL
	)
	FetchContent_MakeAvailable(KTX-Software)
endblock()
# libktx's texture2.c and writer2.c include <zstd.h> and <zstd_errors.h> from its private copy's
# directory, which is taken off its include path with the copy, so they compile against the headers of
# the library they link. They use the stable API alone (ZSTD_decompressDCtx, ZSTD_compressCCtx and the
# error codes), which 1.5.5 and 1.5.7 share.
foreach(target IN ITEMS ktx_read ktx)
	foreach(property IN ITEMS SOURCES INCLUDE_DIRECTORIES)
		get_target_property(ktx_items ${target} ${property})
		list(FILTER ktx_items EXCLUDE REGEX "basisu/zstd(/zstd\\.c)?>?$")
		set_property(TARGET ${target} PROPERTY ${property} ${ktx_items})
	endforeach()
	target_link_libraries(${target} PRIVATE zstd::zstd)
endforeach()

# Physics, behind physics' PhysicsWorld.h (phase 7a). Every setting here is one the engine has to
# agree with:
#  - Double precision, because simulation positions are doubles in a frame
#    (docs/coordinates.md). CROSS_PLATFORM_DETERMINISTIC, because the simulation must give the
#    same answer in every build of the engine: without it Jolt compiles with
#    -ffp-contract=fast, and whether a multiply and an add are fused then depends on the
#    optimisation level, so a replay recorded in a Debug build can diverge in Release. Under it
#    Jolt turns contraction off, as the coding standards do for the engine's simulation code, and
#    never defines JPH_USE_FMADD.
#  - RTTI and exceptions on, as in the rest of the executable. A class the engine derives from a
#    Jolt base compiled without RTTI needs type information the library never emitted.
#  - Assertions in a Debug tree only. JPH_ENABLE_ASSERTS is a public definition and adds members to
#    some of Jolt's classes, which is why it is one setting per tree rather than per file; none of
#    them changes a step, so a Debug and a Release tree step to the same bytes (the physics suite
#    pins them). physics routes a failed assertion through the engine's.
#  - The external profiler: Jolt's zones become Tracy's (physics/src/JoltProfile.cpp) rather than
#    Jolt's own sampling profiler, which keeps global state and a mutex for a dump nothing reads.
#  - The debug renderer on, as Jolt's default has it in Debug and Release, the configurations the
#    presets build: the dev tools draw bodies' shapes with it (physics' SnapshotPicker::DrawBodies).
#    It adds drawing code and no state, so it changes no step, save or hash.
#  - The Vulkan and CPU compute backends off (they serve hair and cloth), and Jolt's own
#    warnings-as-errors, install, LTO, flag overrides and sample programs off, so it builds with
#    the toolchain's flags and nothing else.
# Jolt adds its instruction-set flags (-mavx2 -mbmi -mpopcnt -mlzcnt -mf16c) as PUBLIC compile
# options, so they reach every target that links it. physics links it privately, so its own
# translation units are compiled for AVX2 and nothing above it is; the engine's CPU baseline is
# x86-64 with AVX2 either way, which is the decided minimum (docs/decisions.md, "Build and platform"), and
# USE_AVX512 stays off, because raising it is a new decision.
#
# Jolt's own sources, unpatched: a save holds none of Jolt's state (docs/physics.md), which was all
# the one patch Jolt had served. The patch step puts back any of its sources a clone still holds
# from it, which the update step leaves, a clone at its tag being taken as up to date.
block()
	set(DOUBLE_PRECISION ON)
	set(CROSS_PLATFORM_DETERMINISTIC ON)
	set(CPP_RTTI_ENABLED ON)
	set(CPP_EXCEPTIONS_ENABLED ON)
	if(CMAKE_BUILD_TYPE STREQUAL "Debug")
		set(USE_ASSERTS ON)
	endif()
	set(JPH_USE_EXTERNAL_PROFILE ON)
	set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE ON)
	set(JPH_USE_VK OFF)
	set(JPH_USE_CPU_COMPUTE OFF)
	set(ENABLE_ALL_WARNINGS OFF)
	set(ENABLE_INSTALL OFF)
	set(INTERPROCEDURAL_OPTIMIZATION OFF)
	set(OVERRIDE_CXX_FLAGS OFF)
	set(TARGET_UNIT_TESTS OFF)
	set(TARGET_HELLO_WORLD OFF)
	set(TARGET_PERFORMANCE_TEST OFF)
	set(TARGET_SAMPLES OFF)
	set(TARGET_VIEWER OFF)
	find_package(Git REQUIRED)
	FetchContent_Declare(
	  JoltPhysics
	  GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
	  GIT_TAG v5.6.0
	  GIT_SHALLOW TRUE
	  PATCH_COMMAND "${GIT_EXECUTABLE}" -C <SOURCE_DIR> checkout -- .
	  SOURCE_SUBDIR Build
	  SYSTEM
	  EXCLUDE_FROM_ALL
	)
	FetchContent_MakeAvailable(JoltPhysics)

	# A world's step on Jolt's pool (PhysicsSettings::threads) hands its jobs over by atomics in Jolt's
	# job system, which ThreadSanitizer sees only in instrumented code: uninstrumented, its temporary
	# allocator, inlined into the engine's instrumented units too, reads as a race between jobs.
	if ("thread" IN_LIST JETTISON_SANITIZE)
		target_compile_options(Jolt PRIVATE -fsanitize=thread)
	endif()
endblock()

# Scripting (phase 11b), behind script's ScriptHost.h. WAMR was chosen over wasmtime as the phase
# began (docs/decisions.md, "Scripts"). WAMR's top-level CMakeLists.txt is the build for WAMR's own
# iwasm program, with AOT and WASI on by default. The library is built from WAMR's documented
# embedding script instead, in a directory of its own, because that script sets C flags and compile
# definitions for the whole directory it runs in; wamr/CMakeLists.txt says what is on, and what its
# one patch is for.
jettison_patches_hash(wamr_patches_hash "${CMAKE_CURRENT_SOURCE_DIR}/wamr/fuel-left.patch")
FetchContent_Declare(
  wamr
  GIT_REPOSITORY https://github.com/bytecodealliance/wasm-micro-runtime.git
  GIT_TAG WAMR-2.4.5
  GIT_SHALLOW TRUE
  PATCH_COMMAND "${GIT_EXECUTABLE}" -C <SOURCE_DIR> checkout -- .
  COMMAND "${CMAKE_COMMAND}" -E echo "patches ${wamr_patches_hash}"
  COMMAND "${GIT_EXECUTABLE}" -C <SOURCE_DIR> apply "${CMAKE_CURRENT_SOURCE_DIR}/wamr/fuel-left.patch"
  SOURCE_SUBDIR _fetchcontent_no_cmake
)
FetchContent_MakeAvailable(wamr)
add_subdirectory(wamr)

# The network transport, behind net (N02): ENet, reliable-ordered and unreliable-sequenced channels
# over UDP, so one stack carries an idle game's requests and a real-time game's snapshots and inputs
# (decided 2026-11-20). TCP through Asio would serve the first and not the second; yojimbo's connect
# tokens would shape the game's accounts. 1.3.18 is the newest release. Its build puts its headers
# on the directory, not the target, so the target is given them here. Unpatched: its patch step only
# undoes the patch a tree fetched before 2026-11-29 holds.
FetchContent_Declare(
  enet
  GIT_REPOSITORY https://github.com/lsalzman/enet.git
  GIT_TAG v1.3.18
  GIT_SHALLOW TRUE
  PATCH_COMMAND "${GIT_EXECUTABLE}" -C <SOURCE_DIR> checkout -- .
  SYSTEM
)
FetchContent_MakeAvailable(enet)
target_include_directories(enet SYSTEM INTERFACE "${enet_SOURCE_DIR}/include")

# Bearer tokens' randomness, digests and constant-time checks in net (N02), and its encryption
# later. libsodium's own build is autotools, so it comes through robinlinden's CMake build of it,
# whose submodule pins libsodium's stable branch (2026-01-06, 1.0.20 by its version header): static
# and fetched as the rest of the set is (the user's, 2026-11-20). nixpkgs ships it shared only, which
# was N01's first plan, through devenv.nix. The wrapper has no release tags; this is its newest
# commit.
block()
	set(SODIUM_DISABLE_TESTS ON)
	FetchContent_Declare(
	  sodium
	  GIT_REPOSITORY https://github.com/robinlinden/libsodium-cmake.git
	  GIT_TAG 9b2848dfc1b917a9410f0de9d81059b26cbfaa8d
	  GIT_SUBMODULES libsodium
	  SYSTEM
	)
	FetchContent_MakeAvailable(sodium)
endblock()

# Optimised in a Debug tree too, as what the cook spends its time in: at -O0 Basis Universal's encoder alone made
# the test content's textures a gate's longest work (docs/dense-geometry-and-ray-tracing.md, "The cook").
# Each gives the same bytes as in Release, which the cook and the pinned state hashes hold them to.
foreach(target IN ITEMS ktx_read ktx libzstd_static Jolt meshoptimizer recast)
	target_compile_options(${target} PRIVATE $<$<CONFIG:Debug>:-O2>)
endforeach()

# The dependency probe (source/test/CMakeLists.txt; docs/build-and-gates.md, "The dependency probe")
# links every library the engine has, so the whole set is proven to link together (and calls all but
# two, which it names). It needs JETTISON_PRESENTATION, since it links Jettison::App.
#
# A library added here is configured inside a block(), as Jolt is above, because option names are
# generic (Jolt's DOUBLE_PRECISION, INTERPROCEDURAL_OPTIMIZATION and ENABLE_INSTALL) and a cache
# entry for one of them would configure whichever other dependency reads the same name. Plain
# variables in a block reach the dependency added inside it and nothing after it.
option(JETTISON_DEPENDENCY_PROBE "Build the probe that links every library the engine has" ON)
