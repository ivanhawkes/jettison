# The renderer: its interface (IRenderer.h), the frame's CPU side, and the Vulkan backend behind
# it. The backend's headers are private (src/vulkan), and Vulkan is a private library, so no Vulkan
# type reaches a module that links render. It draws a scene (engine/scene) by what the scene names,
# loading the models through the resource manager.
jettison_add_module(render
	DEPENDS
		animation
		geometry
		jobs
		math
		profile
		reflect
		resource
		scene
		serialise
		vfs
	HEADERS
		include/jettison/render/Atmosphere.h
		include/jettison/render/Camera.h
		include/jettison/render/Canopy.h
		include/jettison/render/Clusters.h
		include/jettison/render/Costs.h
		include/jettison/render/ColourGrade.h
		include/jettison/render/Culling.h
		include/jettison/render/DebugDraw.h
		include/jettison/render/DebugViews.h
		include/jettison/render/Decals.h
		include/jettison/render/DepthPyramid.h
		include/jettison/render/DisplayState.h
		include/jettison/render/DrawBatches.h
		include/jettison/render/FarHills.h
		include/jettison/render/FontFile.h
		include/jettison/render/FrameData.h
		include/jettison/render/FrameStats.h
		include/jettison/render/GeometryBudget.h
		include/jettison/render/Haze.h
		include/jettison/render/IRenderer.h
		include/jettison/render/LightShafts.h
		include/jettison/render/Mesh.h
		include/jettison/render/MeshletCull.h
		include/jettison/render/MeshletResidency.h
		include/jettison/render/Overlay.h
		include/jettison/render/Particles.h
		include/jettison/render/PassList.h
		include/jettison/render/Plants.h
		include/jettison/render/WaterWaves.h
		include/jettison/render/PostProcess.h
		include/jettison/render/Probes.h
		include/jettison/render/Procedural.h
		include/jettison/render/RayTracing.h
		include/jettison/render/SceneView.h
		include/jettison/render/Screen.h
		include/jettison/render/Screenshot.h
		include/jettison/render/Shadows.h
		include/jettison/render/Temporal.h
		include/jettison/render/Texture.h
	SOURCES
		src/Atmosphere.cpp
		src/Camera.cpp
		src/Canopy.cpp
		src/Clusters.cpp
		src/ColourGrade.cpp
		src/Culling.cpp
		src/DebugDraw.cpp
		src/Decals.cpp
		src/DepthPyramid.cpp
		src/DrawBatches.cpp
		src/Exposure.cpp
		src/FarHills.cpp
		src/FontFile.cpp
		src/GeometryBudget.cpp
		src/GradeBlend.cpp
		src/GradeBlend.h
		src/Haze.cpp
		src/Debris.cpp
		src/MeshletCull.cpp
		src/MeshletResidency.cpp
		src/Overlay.cpp
		src/Particles.cpp
		src/LightLobes.h
		src/LightShafts.cpp
		src/PassList.cpp
		src/Plants.cpp
		src/WaterWaves.cpp
		src/PostProcess.cpp
		src/Probes.cpp
		src/Procedural.cpp
		src/RayTracing.cpp
		src/RenderLog.h
		src/SceneView.cpp
		src/Screenshot.cpp
		src/Shadows.cpp
		src/Temporal.cpp
		src/Texture.cpp
		src/vulkan/AccelerationStructures.cpp
		src/vulkan/AccelerationStructures.h
		src/vulkan/Micromap.cpp
		src/vulkan/Micromap.h
		src/vulkan/DeviceCapabilities.cpp
		src/vulkan/DeviceCapabilities.h
		src/vulkan/DeviceChoice.cpp
		src/vulkan/DeviceChoice.h
		src/vulkan/DeviceContext.cpp
		src/vulkan/DeviceContext.h
		src/vulkan/Enumerate.h
		src/vulkan/Environment.cpp
		src/vulkan/Environment.h
		src/vulkan/FrameMean.cpp
		src/vulkan/FrameMean.h
		src/vulkan/GpuProfiler.cpp
		src/vulkan/GpuProfiler.h
		src/vulkan/MaterialCache.cpp
		src/vulkan/MaterialCache.h
		src/vulkan/Memory.cpp
		src/vulkan/MeshletPagePool.cpp
		src/vulkan/MeshletPagePool.h
		src/vulkan/MeshletStreamer.cpp
		src/vulkan/MeshletStreamer.h
		src/vulkan/Model.cpp
		src/vulkan/Model.h
		src/vulkan/ModelCache.cpp
		src/vulkan/ModelCache.h
		src/vulkan/ModelGltf.cpp
		src/vulkan/ModelMeshlets.cpp
		src/vulkan/ModelOpacity.cpp
		src/vulkan/OverlayRenderer.cpp
		src/vulkan/OverlayRenderer.h
		src/vulkan/PassBarriers.cpp
		src/vulkan/PassBarriers.h
		src/vulkan/PipelineCache.cpp
		src/vulkan/PipelineCache.h
		src/vulkan/PipelineCacheFile.cpp
		src/vulkan/PipelineCacheFile.h
		src/vulkan/PlantRenderer.cpp
		src/vulkan/PlantRenderer.h
		src/vulkan/ProgramFiles.cpp
		src/vulkan/ProgramFiles.h
		src/vulkan/RayScene.cpp
		src/vulkan/RayScene.h
		src/vulkan/Renderer.cpp
		src/vulkan/RendererCosts.cpp
		src/vulkan/RendererDebris.cpp
		src/vulkan/RendererDecals.cpp
		src/vulkan/RendererHaze.cpp
		src/vulkan/RendererProbes.cpp
		src/vulkan/RendererRecording.cpp
		src/vulkan/RendererFarHills.cpp
		src/vulkan/RendererShafts.cpp
		src/vulkan/Renderer.h
		src/vulkan/SceneDraws.cpp
		src/vulkan/SceneDraws.h
		src/vulkan/ShaftGrid.cpp
		src/vulkan/ShaftGrid.h
		src/vulkan/StillRenderer.cpp
		src/vulkan/StillRenderer.h
		src/vulkan/ScreenRenderer.cpp
		src/vulkan/ScreenRenderer.h
		src/vulkan/Swapchain.cpp
		src/vulkan/Swapchain.h
		src/vulkan/TextureUpload.cpp
		src/vulkan/TextureUpload.h
		src/vulkan/VulkanRenderer.cpp
		src/vulkan/WaterTiles.cpp
		src/vulkan/WaterTiles.h
		src/vulkan/Window.cpp
		src/vulkan/Window.h
		src/vulkan/ProbeField.cpp
		src/vulkan/ProbeField.h
		src/vulkan/imgui/FontFaces.cpp
		src/vulkan/imgui/FontFaces.h
		src/vulkan/imgui/ImGuiRenderer.cpp
		src/vulkan/imgui/ImGuiRenderer.h
	TEST_LIBRARIES jettison_test_support
	TESTS
		tests/AtmosphereTests.cpp
		tests/BrdfTests.cpp
		tests/CameraTests.cpp
		tests/CanopyTests.cpp
		tests/ClusterTests.cpp
		tests/ColourGradeTests.cpp
		tests/ConstantTableTests.cpp
		tests/CopyBufferTests.cpp
		tests/CutTests.cpp
		tests/CullingTests.cpp
		tests/DecalTests.cpp
		tests/DeformTests.cpp
		tests/DebugDrawTests.cpp
		tests/CostViewTests.cpp
		tests/SurfaceViewTests.cpp
		tests/DebugViewTests.cpp
		tests/DepthPyramidTests.cpp
		tests/DeviceCapabilitiesTests.cpp
		tests/DeviceChoiceTests.cpp
		tests/DeviceFixture.cpp
		tests/DeviceFixture.h
		tests/DisplayStateTests.cpp
		tests/FontFacesTests.cpp
		tests/GeometryBudgetTests.cpp
		tests/GlossyReflectionTests.cpp
		tests/GpuProfilerTests.cpp
		tests/GradeBlendTests.cpp
		tests/HazeTests.cpp
		tests/HeldCullingTests.cpp
		tests/InjectedResultTests.cpp
		tests/LightShapeTests.cpp
		tests/DrawBatchTests.cpp
		tests/EnvironmentTests.cpp
		tests/ExposureTests.cpp
		tests/FarHillsTests.cpp
		tests/LargeWorldTests.cpp
		tests/LensTests.cpp
		tests/MaterialCacheTests.cpp
		tests/MaterialSampleTests.cpp
		tests/MaterialTests.cpp
		tests/MeshletCullTests.cpp
		tests/ModelTests.cpp
		tests/ModelUploadTests.cpp
		tests/OverlayRendererTests.cpp
		tests/OverlayTests.cpp
		tests/ParticleTests.cpp
		tests/PipelineCacheTests.cpp
		tests/PassListTests.cpp
		tests/PlantsTests.cpp
		tests/PostProcessTests.cpp
		tests/ProbeTests.cpp
		tests/ProceduralTests.cpp
		tests/ProgramFilesTests.cpp
		tests/RayQueryTests.cpp
		tests/RayTracingTests.cpp
		tests/RecordingTests.cpp
		tests/ScreenRendererTests.cpp
		tests/ScreenshotTests.cpp
		tests/ShadowTests.cpp
		tests/SoftShadowTests.cpp
		tests/Stage.h
		tests/StillThingsTests.cpp
		tests/SwapchainTests.cpp
		tests/TemporalTests.cpp
		tests/TextureTests.cpp
		tests/ViewTests.cpp
		tests/WaterTests.cpp
		tests/WindowWaitTests.cpp
	# The cases that draw whole frames, those of an effect with a history many of them.
	TEST_PARTS
		frames "Display state:*,Lens flares:*,Lights:*,Motion blur:*,Reflections:*,Screens:*,Views:*"
		swapchain "Swapchain:*"
		haze "Fog:*,Haze:*"
		light_shafts "Light shafts:*"
		glossy "Glossy reflections:*"
		glossy_lights "Glossy reflections of a light:*"
		glossy_over_time "Glossy reflections over time:*"
		soft_shadows "Soft shadows*"
		temporal "Temporal:*"
		exposure "Exposure:*"
		cuts "Cuts:*"
	PUBLIC_LIBRARIES
		glm
		EnTT::EnTT
	PRIVATE_LIBRARIES
		Vulkan::Vulkan
		glfw
		ktx_read
		stb
		yaml-cpp::yaml-cpp
		fastgltf
		GPUOpen::VulkanMemoryAllocator
		"$<LINK_GROUP:RESCAN,imgui_backends,imgui>"
)

# The cluster grid's functions are clusters.glsl compiled as C++ (Clusters.cpp), so the CPU
# reference runs the source the cluster programs do; the shadow cascades' selection and lookup are
# shadows.glsl, so the fit is checked against the source the lighting include runs (Shadows.cpp).
target_include_directories(jettison_render PRIVATE "${PROJECT_SOURCE_DIR}/assets/shaders/include")

# The texture and material tests read the files the engine's assets and the test content ship
# (the program descriptors; the test content's KTX 2 texture and materials), not copies of them, and
# the model tests the asteroid the test content's build generates and cooks; the BRDF tests compile
# the shaders' own lighting includes as C++; the tests that run on a device (DeviceFixture.h) read the
# engine's compiled shaders from where the build wrote them, and the material sample test its own
# probe of material.glsl.
if(TARGET jettison_render_tests)
	jettison_compile_shaders(jettison_render_tests tests/material_sample.comp tests/ray_probe.comp)
	jettison_compile_shader_variant(jettison_render_tests
		SOURCE tests/constant_table.frag OUTPUT tests/shaders/constant_table.frag)
	jettison_compile_shader_variant(jettison_render_tests
		SOURCE ../../../assets/shaders/fullscreen.vert OUTPUT tests/shaders/constant_table.vert)
	target_compile_definitions(jettison_render_tests PRIVATE
		JETTISON_RENDER_TEST_SHADER_DIR="${CMAKE_CURRENT_BINARY_DIR}/tests"
		JETTISON_ASSET_SOURCE_DIR="${PROJECT_SOURCE_DIR}/assets"
		JETTISON_TEST_CONTENT_DIR="${PROJECT_SOURCE_DIR}/source/test/content"
		JETTISON_COOKED_CONTENT_DIR="$<TARGET_PROPERTY:jettison_test_content,JETTISON_ASSET_DIRECTORY>"
		JETTISON_ENGINE_ASSET_DIR="$<TARGET_PROPERTY:jettison_assets,JETTISON_ASSET_DIRECTORY>")
	add_dependencies(jettison_render_tests jettison_test_content jettison_assets)
	target_include_directories(jettison_render_tests PRIVATE
		"${PROJECT_SOURCE_DIR}/assets/shaders/include")
	# The pass list's barriers are tested through the backend's private header (vulkan/PassBarriers.h),
	# so the tests see the Vulkan the module keeps private.
	# The screenshot test reads back the PNG it wrote through stb_image, which Texture.cpp compiles.
	# The dev tools' font loader is tested against ImGui's atlas, so the tests see imgui's headers:
	# the module links imgui privately, which is where the header rule puts it, and a test target is
	# the same case as the backend's implementation (docs/build-and-gates.md, "The libraries a target
	# links").
	target_link_libraries(jettison_render_tests PRIVATE Vulkan::Vulkan stb imgui glfw)
	# The suite's own (DeviceFixture.cpp) is called in its place.
	target_link_options(jettison_render_tests PRIVATE "LINKER:--wrap=glfwInitHint")

	# lavapipe takes a thread a core unless told, and frames as small as the cases' keep four busy: side by
	# side with the rest, the parts took 105 s with four each, 120 s with 24 and 123 s with two.
	get_directory_property(tests TESTS)
	set_tests_properties(${tests} PROPERTIES ENVIRONMENT LP_NUM_THREADS=4)
endif()
