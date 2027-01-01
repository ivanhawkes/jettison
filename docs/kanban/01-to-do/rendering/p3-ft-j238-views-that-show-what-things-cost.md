---
title: 'Views that show what things cost'
description: 'Texels, triangles, and what is too much'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p6-ep-j79-texture-streaming
        - p4-ft-j237-a-town-of-hundreds
---

Debug views by which an artist sees at a glance what has more than it needs, and where a scene's budget goes.

<!--more-->

The user's (2027-01-01): a view of texel density, to spot an object with more texels than it needs, and the same for triangles, to keep an eye on budgets. The [views there are](../../../rendering.md#the-debug-views) are for finding faults of light and motion, and none says what a thing costs.

## For all of them

- A **key on the screen** of what the colours mean, and the number and the name of the thing under the mouse.
- By the console's `view` and F3 as the others, and by a run's option, so that a picture or a film of one can be taken.
- Blue is less than is wanted, green right, red more, and the marks are the game's to set.
- Nothing is paid while none is shown.

## Asked for

1. **Texels** (`view texels`), three questions, which one picture cannot answer:
   - **From here:** texels a pixel. Blue is blurred, and red is finer than the screen can show from where the camera is. Alone it misleads, as all that is far off is red.
   - **In the world:** texels a metre, against the game's mark, so that a crate and the wall behind it match.
   - **Ever:** the finest level that the run has wanted of each texture, which streaming's feedback knows already. One whose finest was never wanted, after an artist has walked all over the place, is too large. It is the surest of the three, and is a list as well as a colour, with the memory that would be saved.
2. **Triangles** (`view triangles`): pixels a triangle, of the level that is drawn. Under about four pixels they cost more than they show. And a metre's triangles of the finest level, as for texels.

## Suggested with them

Not chosen by the user yet, and in the order of their use to an artist:

3. **The worst first:** a list in the dev tools of what is in the scene by texture memory, triangles, draws and the size of its acceleration structure, with the scene's totals against its marks; a line chosen lights the thing up. A picture says where; this says what to mend first.
4. **Overdraw** (`view overdraw`): how many times each pixel is shaded. Leaves, smoke, glass and fire are dear by this and by little else.
5. **Levels of detail** (`view levels`): each thing in its level's colour, and white where it has none to change to.
6. **What a material says** (`view albedo`, `roughness`, `metal`), unlit, with what no real surface has marked: a colour blacker than coal or whiter than snow, or half a metal.
7. **A checker** over every surface (`view checker`), to see a texture stretched, turned or at another size than its neighbour's.
8. **The culling held still:** the camera flies on while what is drawn stays as chosen from where it was, so that what is drawn for nothing is seen.
9. **Shadows' cost:** which things are drawn again into the sun's maps this frame, and how many lamps' rays each place takes, which `shadow-rays` has in part.

The octree's view is [J237](../network-and-scripts/p4-ft-j237-a-town-of-hundreds.md)'s, and walkers' ground and physics' shapes have theirs.

**Done when** an object made with four times the texels, and one with ten times the triangles, that its neighbours have are each plain to see in their view and named by it; the list names both first; a texture never wanted whole is found by a walk through the ground sample; and a frame with no view on costs what it did.
