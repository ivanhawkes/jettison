---
title: 'Sun shadows'
description: 'Phase 5d'
date: '2026-11-11'
author: Ivan Hawkes
params:
    completionDate: '2026-11-11'
    due: null
    dependencies: null
    references:
        - p2-ep-ph05-space-rendering
---

Phase 5d, sun shadows.

<!--more-->

## Work

Done 2026-11-11. Four cascades of 2048² in one reversed-depth array image (`sun-shadows`, a pass at
the head of the pass list that clears each layer and draws every mesh into it), split by the
practical scheme (blend 0.8) between the near plane and a 400 m shadow distance. Each cascade covers
the bounding sphere of its slice of the view, so its texel size depends only on the projection, and
its centre is snapped to whole texels in the sun's frame measured from the camera's frame origin
(`CameraView::frameOrigin`, the body an orbit camera circles), in double precision. `shadow_depth`
is `mesh.vert` built with `SHADOW_DEPTH`, a vertex stage alone, drawn with depth clamp (now a
required device feature) and a slope bias; the lighting include selects a cascade by view depth
through `shadows.glsl`, which `render/Shadows.h` compiles as C++, offsets the receiver along its
normal, takes nine filtered comparison taps, and blends into the next cascade across the last tenth
of each. F4 shows the cascades.

## Exit criterion

Met: in `orbit.yaml` the hub shadows the collar and the collar the dock-side half of the hub, seen
from the opening 160 m in the fourth cascade and from 45 m in the second (F4 shows the hub, one
cylinder through the collar, darker under the sun alone on the collar's far side); with the camera
still, two frames three seconds apart differ only in the windows' emission and the planet's limb
while the station crosses some 100 km of the system. The render suite checks that a point fixed to a
moving station lands at the same place within its texel to a thousandth of one as the camera orbits
and turns (and that it slides by more than a twentieth when the grid is fixed to the system
instead), that turning keeps every texel's size, and that every depth a cascade is selected for
lands inside its map with the border to spare. The smoke test runs the cascades in both scenes under
validation and synchronization validation, 36 s to 40 s on lavapipe.
