---
title: 'A grade blended between two tables'
description: 'A scene''s change of grade blended over time'
date: '2026-12-02'
author: Ivan Hawkes
params:
    completionDate: '2026-12-02'
    due: null
    dependencies: null
    references: null
---

A grade blended between two tables, J22's row.

<!--more-->

The output pass holds a "from" and a "to" table (descriptor bindings 3 and 4) and shows
`mix(grade_from, grade_to, t)`, each graded by its own strength (`output.frag`;
`Render::BlendGrades` is the same arithmetic on the CPU).

**A scene's change of grade:** `Scene::ColourGradeComponent::blend`, seconds (default 0, at once),
saved and loaded with the grade and refused below 0; when the table or the strength changes the
renderer cross-fades from what was shown to the new grade over it, by the frame's own time, once the
new table is in, the old one showing while it loads.

**A sequence's own look:** a sequence file may name a `grade` (`lut`, `strength` 0 to 1, default 1;
refused without a table or out of range, `Sequence::gradeLut`, `gradeStrength`), carried by
`SequencePlayerComponent` and `IRenderer::SetSequenceGrade` with the sequence's weight as `t`, in
over the first shot's blend and out over the blend out, the scene's grade as "from". A scene's grade
that changes under a sequence's grade shows once it ends, at once, and a grade changed again
mid-blend blends from the one it was heading to. Exit criterion as met: the render suite holds
`BlendGrades` to a whole mix being the grade alone, none, the grade from, and the mixes between, in
and out of no grade; the scene suite round-trips the component's `blend`, defaults it to 0 and
refuses a negative one, reads a sequence's grade and refuses one without a table or with a strength
outside 0 to 1, and shows the player carrying it with the weight at 0, 0.5 and 1 and back to 0.5;
all reference frames unchanged to the pixel on lavapipe, `graded` included, and a scene with `blend:
0.0001` captured equal to it, one with `blend: 1` between it and the ungraded orbit. **Corrected by
the J21–J23 cross-review**, 2026-12-03: the sequence's grade has a table of its own (binding 7),
mixed over the scene's two by the sequence's weight, so a scene's fade or change of grade carries on
under a sequence and the sequence's end uploads nothing (`d7557893`); a scene's grade taken away
fades out over its last blend (`be1de2cd`) ([colour
grading](../../../rendering-effects.md#colour-grading),
[sequences](../../../animation.md#sequences))
