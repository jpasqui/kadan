# Package formats

Rules for reading the game's cooked packages. A reader that guesses can produce believable but wrong
data, so refuse anything unknown and leave the output unchanged. Being able to read a package
doesn't mean it can be imported, edited or exported.

## Values

- **A missing tag isn't zero.** It may mean an inherited value, a class default or a game default.
  The package alone can't tell you which.
- **JSON loses types.** Names, enums, references and paths can all become plain text, and parsing
  that text can't recover which they were. Use the typed decoder (`core/property_decoder.h`) when
  the difference matters.
- **Unreal's generic serializer rounds large `uint64` IDs.** Keep the original number's text. When
  comparing floats, keep their exact bits, including negative zero.
- **Maps don't store struct types.** To read a map of structs, get the types from the owner's
  schema. Never guess a GUID because reading the value as a struct failed.

## Blueprints

`core/blueprint_native_plan.h` plans a Blueprint from its cooked package:

- **A missing function signature doesn't mean it has no parameters.** Leave it missing so that the
  graph reports it as unsupported. Use an empty list only when the function is known to take none.
- **The source hash doesn't cover everything.** `RequireSource` catches changed package bytes. The
  caller must also discard cached plans when a dependency, the loaded Unreal declarations or the
  planner version changes.

## Version checks

The specialized readers accept retoc's versionless packages and Unreal 4.26 packages with summary
versions 864 and 522. Unreal packages also need these custom versions:

| Reader | Required versions |
| --- | --- |
| Static meshes | Rendering 44, AnimPhys 17, ExternalPhysics 40, FortniteMain 43, Release 38, Framework 37, Editor 40, FortniteRelease 1 |
| Lighting | Rendering 44, Mobile 3, ReflectionCapture 1 |

Don't loosen the shared package reader to accept a special case. A retoc package shows how the data
was stored, not which platform it came from.

## Meshes

- The collision reader supports one format: a PhysX 3.4 CPU triangle mesh, version 14, with BVH33
  and RTree version 1. It refuses convex, mirrored, BVH34 and GRB data.
- **Relabelling isn't conversion.** `RelabelPhysX` only changes a format's name, from `PhysXPC` to
  `PhysXGeneric`. It doesn't convert the data or prove that it works on Switch.
- A mesh's navigation collision is input for a navigation build, not a finished navigation mesh.

## Lighting registries

Compare registries by GUID and by full object path, not by map order, export number or file offset.
Those can change when a file moves without changing its lighting. Float bits are part of the
content.

`core/lighting_sun.h` changes GUIDs but doesn't remove other lighting data. Finding a light's GUID
in a file also doesn't prove that a rebuilt light matches the original.
