---
title: 'Tag-based control'
description: 'J52''s fourth step: tags move controls'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references:
        - p0-ep-j52-blend-shapes-in-four-steps
---

Tag-based control, J52d, J52's fourth step.

<!--more-->

**Tags:** `Animation::AnimationTagsComponent` holds an entity's dotted tags as counted holds
(`HoldTag`, `ReleaseTag`), each by its text and each tag and its parents by `Core::StringId`'s hash,
so `HasTag` matches a parent in one lookup, whatever order the tags were held in.

**The file:** `animations/<name>.control.yaml` (`Animation::ControlFile`, `ReadControlFile`,
`RegisterControlFileLoader`) names layers, each with joints and shapes, and rules in order, each
`all`, `any` and `none` of tags, a `layer` and `clip` with its `fade`, `weight`, `speed` and `loop`,
and `shapes` by name; a layer named twice or not at all, a clip on no layer, a rule that does
nothing, a tag that is not one, a negative fade or speed and a weight outside 0 to 1 are refused
naming the file and the rule.

**Chosen:** `RunControl`, in the scene update on the worker pool, takes on each layer and for each
shape the first rule that holds; a changed winner gives the layer's player its clip and fade, so
J53's `PosePlayer` cross-fades it, its weight moved over the fade, and fades a shape's value and
hold; a new revision of the file builds the control again.

**Laid:** `PoseRig` lays the control's layers between the entity's player and the game's layers,
mixes its shapes in and adds its wrinkle regions to `ShapeWeightsComponent`'s;
`AnimationLayer::shapes` and `Rig::ShapeMask` mask a layer's shapes, `ApplyLayer` taking the mask.

**Set:** a scene entity's `control`; a sequence's `tags` track (`Scene::SequenceTag`), held while
its time is in the span and held again each frame; the console's `tag <entity> <tag> [off]`.
**Decided** ([decisions](../../../decisions.md#animation-and-cinematics)): the file names every
layer, none built in; one fade a rule; a layer's weight set at once from no rule; counted holds; a
sequence's tags held again each frame.

**Left:** tags from scripts, clip events and voices, and the ground sample's walker, which waits on
J55's ([roadmap](../../00-epics/characters/p0-ep-j52-blend-shapes-in-four-steps.md)).

**Test content:** `animations/face.control.yaml` (an expression layer, Squint for `face.mood.angry`
with the mouth's corners down and the nose wrinkled, Raise for `face.mood.surprised`, and a speech
layer masked to `jawOpen` playing Talk), `cinematics/tags.sequence.yaml` and `scene/tags.yaml`. Exit
criterion as met: the animation suite reads a control file and refuses twelve broken ones naming the
file and the rule; holds a tag with its parents, counted, and lets go only what is held; picks the
first rule that holds, its `any` matched by a parent tag, cross-fades to the new winner when another
tag stops the first (the pose and the set shapes half-way through as expected), masks the speech
layer to its shape, cuts on a new revision, and gives the same pose to the bit for all 24 orders of
four tags held in one frame; the scene suite poses a model's clip from its tag through a scene's
control file on the workers as on the caller, to the bit, refuses a control on no model, and a
sequence's tag track holds its tag 1.5 s in and lets it go by its end, its broken tracks refused; a
new reference view, `tags` (at rest, angry from the sequence's track, surprised and talking from the
console), checked by eye; the other 37 are unchanged to the pixel ([tag-based
control](../../../characters.md#tag-based-control), [tags and the control
file](../../../animation.md#tags-and-the-control-file))
