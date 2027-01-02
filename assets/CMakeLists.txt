# The engine's own assets, what the shell needs to start and draw with no game's content mounted:
# the shaders and their programs, the fonts, the saves screen and its stylesheet, what headphones are
# heard by, cloths to make garments of, the library a mod's scripts are built with for MIDI (bindings,
# which script_bindings writes out), and the strings of the engine's modules. A game's content (the
# test content is source/test/content) mounts over them as "base" (app/Mounts.h).
file(GLOB JETTISON_PROGRAM_DESCRIPTORS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.program.yaml")
jettison_add_assets(jettison_assets
	SOURCE "${CMAKE_CURRENT_SOURCE_DIR}"
	OUTPUT "${CMAKE_CURRENT_BINARY_DIR}"
	DIRECTORIES audio bindings cloths strings ui
	CONFIGURED fonts
	FILES ${JETTISON_PROGRAM_DESCRIPTORS}
)
jettison_compile_shaders(jettison_assets
	shaders/debug_line.vert
	shaders/debug_line.frag
	shaders/depth_prepass.frag
	shaders/mesh.vert
	shaders/mesh.frag
	shaders/meshlet.task
	shaders/atmosphere.frag
	shaders/brdf_lut.frag
	shaders/exposure.comp
	shaders/glass.frag
	shaders/glossy_blur.frag
	shaders/glossy_change.frag
	shaders/glossy_history.frag
	shaders/glossy_rays.frag
	shaders/haze.frag
	shaders/imgui.frag
	shaders/particle.vert
	shaders/particle.frag
	shaders/particle_picture.frag
	shaders/particle_ribbon.vert
	shaders/particle_ribbon.frag
	shaders/particle_volume.vert
	shaders/particle_volume.frag
	shaders/particles.comp
	shaders/particles_sort.comp
	shaders/meter.comp
	shaders/bloom_down.frag
	shaders/bloom_up.frag
	shaders/cluster_bounds.comp
	shaders/cluster_decals.comp
	shaders/cluster_lights.comp
	shaders/deform.comp
	shaders/depth_pyramid.comp
	shaders/cost.frag
	shaders/cost.geom
	shaders/depth_of_field.frag
	shaders/depth_of_field_circles.frag
	shaders/depth_of_field_mix.frag
	shaders/depth_of_field_tiles.frag
	shaders/flare_bright.frag
	shaders/flare_discs.frag
	shaders/laid_tent.frag
	shaders/lens_flares.frag
	shaders/motion_blur.frag
	shaders/motion_blur_mix.frag
	shaders/motion_blur_sweeps.frag
	shaders/motion_blur_tiles.frag
	shaders/outline_flood.frag
	shaders/outline_seed.frag
	shaders/outlines.frag
	shaders/output.frag
	shaders/overdraw_shown.frag
	shaders/overlay.vert
	shaders/overlay.frag
	shaders/overlay_filter.frag
	shaders/picture.vert
	shaders/picture.frag
	shaders/picture_prepass.frag
	shaders/planet.frag
	shaders/plant.vert
	shaders/plant.frag
	shaders/plant_place.comp
	shaders/probe_fill.comp
	shaders/probe_light.frag
	shaders/ray_check.comp
	shaders/rays_view.frag
	shaders/screen_picture.frag
	shaders/shafts_light.comp
	shaders/shafts_steady.comp
	shaders/shafts_sum.comp
	shaders/shadow_blur.frag
	shaders/shadow_change.frag
	shaders/shadow_depth_masked.frag
	shaders/shadow_history.frag
	shaders/shadow_rays.frag
	shaders/sky.frag
	shaders/skin_lut.frag
	shaders/ssao.frag
	shaders/ssao_blur.frag
	shaders/ssao_spread.frag
	shaders/still_things.comp
	shaders/temporal.frag
	shaders/temporal_depths.comp
	shaders/unlit.frag
	shaders/water.frag
	shaders/water_beneath.frag
	shaders/water_waves.comp
)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/mesh_triplanar.vert DEFINES TRIPLANAR)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.frag OUTPUT shaders/mesh_triplanar.frag DEFINES TRIPLANAR)
# The ground of a terrain: the triplanar program's vertices, its own fragment stage.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/ground.vert DEFINES TRIPLANAR)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.frag OUTPUT shaders/ground.frag DEFINES TRIPLANAR GROUND)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/unlit.vert DEFINES UNLIT)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/planet.vert DEFINES PLANET)
# Glass reads what the default program does but the tangent frame, which it has no normal map for:
# mesh.vert under the glass program's name, with GLASS.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/glass.vert DEFINES GLASS)
# Water, which reads where it is on it (docs/rendering.md, "Water").
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/water.vert DEFINES WATER)
# And its surface from beneath, whose rays start on it and need nothing handed on.
foreach(program IN ITEMS water_beneath water_beneath_rays water_beneath_traced water_beneath_laid)
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/mesh.vert OUTPUT shaders/${program}.vert DEFINES WATER)
endforeach()
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/water_beneath.frag OUTPUT shaders/water_beneath_rays.frag DEFINES RAY_QUERY)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/water_beneath.frag OUTPUT shaders/water_beneath_traced.frag DEFINES TRACES_HALF RAY_QUERY)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/water_beneath.frag OUTPUT shaders/water_beneath_laid.frag DEFINES READS_HALF)
# The views of cost (docs/rendering.md, "The views of cost"), which nothing else is drawn by.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/cost.vert DEFINES COSTS)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/meshlet.mesh OUTPUT shaders/cost.mesh DEFINES COSTS)
# What chooses what is drawn, while the culling is held still (docs/rendering.md, "The culling held still"): each in the
# place of the program it is named for (PipelineCache::HoldCulling), which nothing else is drawn by.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/meshlet.task OUTPUT shaders/meshlet_held.task DEFINES HELD)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/still_things.comp OUTPUT shaders/still_things_held.comp DEFINES HELD)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/plant_place.comp OUTPUT shaders/plant_place_held.comp DEFINES HELD)
# The view of overdraw counts by the vertices of whatever it counts.
foreach(variant IN ITEMS "overdraw mesh" "water_overdraw mesh WATER")
	separate_arguments(variant)
	list(POP_FRONT variant program vertices)
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/${vertices}.vert OUTPUT shaders/${program}.vert DEFINES COSTS ${variant})
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/overdraw.frag OUTPUT shaders/${program}.frag)
endforeach()
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/meshlet.mesh OUTPUT shaders/overdraw.mesh DEFINES COSTS)
foreach(program IN ITEMS picture particle particle_volume particle_ribbon)
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/${program}.vert OUTPUT shaders/${program}_overdraw.vert)
endforeach()
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particle.vert OUTPUT shaders/particle_picture_overdraw.vert DEFINES PICTURE)
foreach(program IN ITEMS picture particle particle_picture particle_volume particle_ribbon)
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/overdraw.frag OUTPUT shaders/${program}_overdraw.frag DEFINES NO_OBJECT)
endforeach()
# What is lit again with SHOWS_VIEW, under its name with _view (Render::kViewVariantSuffix), for the views that show
# what a lit program has made of a surface.
foreach(variant IN ITEMS "mesh_view" "mesh_triplanar_view TRIPLANAR" "ground_view TRIPLANAR GROUND")
	separate_arguments(variant)
	list(POP_FRONT variant program)
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/mesh.vert OUTPUT shaders/${program}.vert DEFINES SHOWS_VIEW ${variant})
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/meshlet.mesh OUTPUT shaders/${program}.mesh DEFINES SHOWS_VIEW ${variant})
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/mesh.frag OUTPUT shaders/${program}.frag DEFINES SHOWS_VIEW ${variant})
endforeach()
# The sun's shadow pass: the mesh vertex stage alone, into a cascade.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/shadow_depth.vert DEFINES SHADOW_DEPTH)
# The opaque depth prepass: the mesh vertex stage into the view, with the normal, the object's ID and the
# surface's movement (docs/rendering-effects.md, "Temporal anti-aliasing") for depth_prepass.frag.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/depth_prepass.vert DEFINES DEPTH_PREPASS MOTION)
# The two for an alpha-tested material, which test its base colour's alpha (docs/rendering.md,
# "Alpha-tested materials"): the vertex stage with the sets and colour, and the prepass's fragment stage
# with the test; the cascade's fragment stage is shadow_depth_masked.frag.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/shadow_depth_masked.vert DEFINES SHADOW_DEPTH ALPHA_TEST)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/depth_prepass_masked.vert
	DEFINES DEPTH_PREPASS ALPHA_TEST MOTION)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/depth_prepass.frag OUTPUT shaders/depth_prepass_masked.frag DEFINES ALPHA_TEST)
# A plant's prepass, whose depth is laid without a test of its pixels.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/plant.vert OUTPUT shaders/plant_prepass.vert DEFINES DEPTH_PREPASS)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/picture.vert OUTPUT shaders/picture_prepass.vert DEFINES DEPTH_PREPASS)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/picture.vert OUTPUT shaders/picture_rays.vert DEFINES RAY_QUERY)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/depth_prepass.frag OUTPUT shaders/plant_prepass.frag DEFINES WHOLE)
# An outlined transparent draw's object ID alone, laid over the opaque surfaces' after the prepass
# (Renderer::RecordDepthPrepass): the prepass's vertex stage, and its fragment stage with OBJECT_ID.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/object_id.vert DEFINES DEPTH_PREPASS)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/depth_prepass.frag OUTPUT shaders/object_id.frag DEFINES OBJECT_ID)
# The movement of what is drawn over a surface and lays no depth, a refractive material, a fringe of soft
# coverage and an outline, over that of what is behind it.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/overlaid_motion.vert DEFINES DEPTH_PREPASS MOTION)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/overlaid_motion_water.vert
	DEFINES DEPTH_PREPASS MOTION WATER)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/depth_prepass.frag OUTPUT shaders/overlaid_motion_water.frag DEFINES OVERLAID)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/depth_prepass.frag OUTPUT shaders/overlaid_motion.frag DEFINES OVERLAID)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/overlaid_motion_masked.vert
	DEFINES DEPTH_PREPASS ALPHA_TEST MOTION)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/depth_prepass.frag OUTPUT shaders/overlaid_motion_masked.frag
	DEFINES ALPHA_TEST OVERLAID)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/outlines.frag OUTPUT shaders/outlines_motion.frag DEFINES MOTION)
# The meshlets' mesh stage, under each meshlet program's name with its vertex stage's variant
# (meshlet.mesh); the task stage, meshlet.task, is every meshlet program's.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/meshlet.mesh OUTPUT shaders/mesh.mesh)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/meshlet.mesh OUTPUT shaders/mesh_triplanar.mesh DEFINES TRIPLANAR)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/meshlet.mesh OUTPUT shaders/ground.mesh DEFINES TRIPLANAR)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/meshlet.mesh OUTPUT shaders/unlit.mesh DEFINES UNLIT)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/meshlet.mesh OUTPUT shaders/shadow_depth.mesh DEFINES SHADOW_DEPTH)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/meshlet.mesh OUTPUT shaders/depth_prepass.mesh DEFINES DEPTH_PREPASS MOTION)
# The probes' fill in its two steps: the rays, and what they come to.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/probe_fill.comp OUTPUT shaders/probe_ask.comp DEFINES PROBE_ASK)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/probe_fill.comp OUTPUT shaders/probe_gather.comp DEFINES PROBE_GATHER)
# The particles' step for those that land on what the camera sees.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particles.comp OUTPUT shaders/particles_land.comp DEFINES LANDS)
# And for those that a field reaches, or that leave particles in another emitter.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particles.comp OUTPUT shaders/particles_pushed.comp DEFINES PUSHED)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particles.comp OUTPUT shaders/particles_pushed_land.comp DEFINES PUSHED LANDS)
# The particles drawn in a transparent pass of their own, after the opaque pass has laid its
# depth: faded where they near the surface behind them.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particle.vert OUTPUT shaders/particle_soft.vert)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particle.frag OUTPUT shaders/particle_soft.frag DEFINES SOFT)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particle.vert OUTPUT shaders/particle_light.vert DEFINES LIGHT_ALONE)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particle.frag OUTPUT shaders/particle_light.frag DEFINES SOFT LIGHT_ALONE)
# The particles with pictures, lit from their vertices.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particle.vert OUTPUT shaders/particle_picture.vert DEFINES PICTURE)
# Each lit program again with RAY_QUERY, under its name with _rays (Render::kRayVariantSuffix): the sun's
# shadow by a ray, in place of the cascades' (docs/rendering.md, "Sun shadows"). A stage that hands on
# nothing for the ray is the program's own.
foreach(variant IN ITEMS "mesh_rays" "mesh_triplanar_rays TRIPLANAR" "ground_rays TRIPLANAR" "glass_rays GLASS"
		"water_rays WATER")
	separate_arguments(variant)
	list(POP_FRONT variant program)
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/mesh.vert OUTPUT shaders/${program}.vert DEFINES RAY_QUERY ${variant})
endforeach()
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/meshlet.mesh OUTPUT shaders/mesh_rays.mesh DEFINES RAY_QUERY)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/meshlet.mesh OUTPUT shaders/mesh_triplanar_rays.mesh DEFINES RAY_QUERY TRIPLANAR)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/meshlet.mesh OUTPUT shaders/ground_rays.mesh DEFINES RAY_QUERY TRIPLANAR)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.vert OUTPUT shaders/planet_rays.vert DEFINES PLANET)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particle.vert OUTPUT shaders/particle_rays.vert)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particle.vert OUTPUT shaders/particle_soft_rays.vert)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particle.vert OUTPUT shaders/particle_picture_rays.vert DEFINES PICTURE RAY_QUERY)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particle_ribbon.vert OUTPUT shaders/particle_ribbon_rays.vert)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.frag OUTPUT shaders/mesh_rays.frag DEFINES RAY_QUERY)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.frag OUTPUT shaders/mesh_triplanar_rays.frag DEFINES RAY_QUERY TRIPLANAR)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/mesh.frag OUTPUT shaders/ground_rays.frag DEFINES RAY_QUERY TRIPLANAR GROUND)
# And the two whose reflections a surface may have glossy, for its opaque draws (docs/rendering.md, "Glossy
# reflections"): Render::kGlossyVariantSuffix.
foreach(variant IN ITEMS "mesh_glossy" "mesh_triplanar_glossy TRIPLANAR")
	separate_arguments(variant)
	list(POP_FRONT variant program)
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/mesh.vert OUTPUT shaders/${program}.vert DEFINES RAY_QUERY ${variant})
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/meshlet.mesh OUTPUT shaders/${program}.mesh DEFINES RAY_QUERY ${variant})
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/mesh.frag OUTPUT shaders/${program}.frag DEFINES RAY_QUERY GLOSSY ${variant})
endforeach()
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/plant.vert OUTPUT shaders/plant_rays.vert DEFINES RAY_QUERY)
foreach(program IN ITEMS glass picture planet particle particle_picture particle_ribbon plant water)
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/${program}.frag OUTPUT shaders/${program}_rays.frag DEFINES RAY_QUERY)
endforeach()
# Ambient occlusion by rays, in place of the samples of the screen (docs/rendering-effects.md).
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/ssao.frag OUTPUT shaders/ssao_rays.frag DEFINES RAY_QUERY)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/ssao.frag OUTPUT shaders/ssao_half.frag DEFINES HALF_SIZE)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/ssao.frag OUTPUT shaders/ssao_half_rays.frag DEFINES RAY_QUERY HALF_SIZE)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/ssao_spread.frag OUTPUT shaders/ssao_half_blur.frag DEFINES HALF_SIZE)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/shafts_light.comp OUTPUT shaders/shafts_light_rays.comp DEFINES RAY_QUERY)
# The soft shadows' passes again for a lamp's, which differ from the sun's.
foreach(program IN ITEMS shadow_rays shadow_history shadow_blur)
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/${program}.frag OUTPUT shaders/${program}_lamp.frag DEFINES LAMP)
endforeach()
# The glossy reflections' last pass where a ray is for more pixels than one.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/glossy_blur.frag OUTPUT shaders/glossy_blur_between.frag DEFINES BETWEEN)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particle.frag OUTPUT shaders/particle_soft_rays.frag DEFINES RAY_QUERY SOFT)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/sky.frag OUTPUT shaders/sky_capture.frag DEFINES CAPTURE)
# The exposure again at a cut, which the frame just drawn is shown at.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/exposure.comp OUTPUT shaders/exposure_cut.comp DEFINES AT_CUT)
# A UI draw coloured by a CSS gradient: the overlay's stages, its fragment stage with GRADIENT.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/overlay.vert OUTPUT shaders/overlay_gradient.vert)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/overlay.frag OUTPUT shaders/overlay_gradient.frag DEFINES GRADIENT)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/prefilter.frag OUTPUT shaders/prefilter_specular.frag DEFINES SPECULAR)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/prefilter.frag OUTPUT shaders/prefilter_irradiance.frag)
# The output pass over many samples of one recorded frame (docs/recording.md): one adds a sample's light to
# the rest's, and one shows their mean.
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/output.frag OUTPUT shaders/frame_mean.frag DEFINES ADDS_SAMPLE)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/output.frag OUTPUT shaders/output_mean.frag DEFINES SHOWS_MEAN)
# Water's rays at half the size, and water that reads what they met, under its name with _traced and _laid
# (Render::kTracedVariantSuffix, kLaidVariantSuffix; docs/rendering.md, "Water").
foreach(variant IN ITEMS "traced TRACED_ALONE RAY_QUERY" "laid TRACED_LAID")
	separate_arguments(variant)
	list(POP_FRONT variant program)
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/mesh.vert OUTPUT shaders/water_${program}.vert DEFINES WATER ${variant})
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/water.frag OUTPUT shaders/water_${program}.frag DEFINES ${variant})
endforeach()
# What may be transparent again with LENS_LAYER, under its name with _lens (Render::kLensVariantSuffix): the depth
# depth of field counts it by (lens_layer.glsl).
foreach(variant IN ITEMS "glass GLASS" "mesh" "water WATER")
	separate_arguments(variant)
	list(POP_FRONT variant program)
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/mesh.vert OUTPUT shaders/${program}_lens.vert DEFINES ${variant})
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/${program}.frag OUTPUT shaders/${program}_lens.frag DEFINES LENS_LAYER)
endforeach()
foreach(program IN ITEMS particle_volume particle_ribbon)
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/${program}.vert OUTPUT shaders/${program}_lens.vert)
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/${program}.frag OUTPUT shaders/${program}_lens.frag DEFINES LENS_LAYER)
endforeach()
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particle.vert OUTPUT shaders/particle_lens.vert)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particle.frag OUTPUT shaders/particle_lens.frag DEFINES SOFT LENS_LAYER)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particle.vert OUTPUT shaders/particle_picture_lens.vert DEFINES PICTURE)
jettison_compile_shader_variant(jettison_assets
	SOURCE shaders/particle_picture.frag OUTPUT shaders/particle_picture_lens.frag DEFINES LENS_LAYER)
# Every full-screen program's vertex stage is the one triangle.
foreach(program IN ITEMS output output_mean frame_mean sky sky_capture atmosphere brdf_lut skin_lut prefilter_specular
		prefilter_irradiance ssao ssao_rays ssao_half ssao_half_rays ssao_half_blur ssao_blur ssao_spread probe_light
		bloom_down bloom_up outline_seed outline_flood outlines
		depth_of_field depth_of_field_circles depth_of_field_mix
		depth_of_field_tiles motion_blur motion_blur_mix motion_blur_sweeps motion_blur_tiles
		flare_bright flare_discs lens_flares overlay_filter rays_view screen_picture outlines_motion temporal shadow_rays shadow_change
		shadow_history shadow_blur shadow_rays_lamp shadow_history_lamp shadow_blur_lamp glossy_change
		glossy_history glossy_blur glossy_blur_between glossy_rays haze laid_tent overdraw_shown)
	jettison_compile_shader_variant(jettison_assets
		SOURCE shaders/fullscreen.vert OUTPUT shaders/${program}.vert)
endforeach()

# The staged assets as one pack beside them, as a shipped build has them (assets.pack, which the
# shell mounts when there is no assets directory, or given with --assets). Not built by default:
# the smoke test builds it, and the sample's content pack, and runs from them.
jettison_add_pack(jettison_assets_pack
	SOURCE "${CMAKE_CURRENT_BINARY_DIR}"
	OUTPUT "${CMAKE_CURRENT_BINARY_DIR}.pack"
	DIRECTORIES audio bindings fonts shaders strings ui
	DEPENDS jettison_assets
)
