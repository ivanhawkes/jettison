---
title: 'The material library'
description: 'glTF material names bind library materials'
date: '2026-11-29'
author: Ivan Hawkes
params:
    completionDate: '2026-11-29'
    due: null
    dependencies: null
    references: null
---

The material library, J65, placed by the user the same day: a glTF material's name binds the library
material of that name, `<name>.material.yaml` anywhere under `materials/`, which the cook finds
(`Cook::CookTree`), refusing, naming the model and the name, a material with no name or a name with
no file or more than one; it writes the file's virtual path into the cooked GLB's material extras
(`Geometry::LibraryMaterial`, read back by `GltfFile::LibraryMaterial`, which refuses one that is
not a string or is empty), and folds each name's files and their bytes into the model's cook key,
the names kept in the cook record; `kCookVersion` 7. The cook reads a library file's texture `uv`
roles and its `vertexColor` (yaml-cpp) and refuses, naming the model, the file and the role, one
that reads a role a primitive it is on lacks, per primitive, J64's runtime fallback staying for a
material a scene binds. The model loader takes the path for each primitive
(`ModelPrimitive::material`), refusing one that is not a virtual path, and draws it as a named
material in place of the glTF's own values; a mesh's `material` still overrides it, a transparent
one draws as the default, logged, and an uncooked GLB draws its base-colour images as before, its
warning naming the cook. The test content binds its crates, arm, asteroids, station kit and J51's
figure (each of its three meshes) to library materials, the crates' and the arm's images now texture
files of their own, and the nineteen reference frames, J51's figures among them, are unchanged to
the pixel. The cook, cook-CLI, geometry and watcher suites write to a directory of their run's own,
not a fixed `/tmp` path. Exit criterion as met: the cook suite binds a model's material by name from
a subdirectory of the library, cooks it again as its file changes, refuses a name with no file, a
name with two and a material with none, and a library material reading a role its mesh lacks; the
geometry suite carries the path through a cook and reads it back, refuses malformed material extras,
and refuses a role one primitive lacks while another has it; the render suite reads a cooked crate's
library materials and refuses a path that is not a virtual one ([the material
library](../../../rendering.md#the-material-library), [decisions](../../../decisions.md#rendering))

<!--more-->
