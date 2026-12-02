# Materials with shader maps of their own

How Kadan gives a creator's material its own shaders. [Material coverage](MATERIAL_COVERAGE.md)
lists what works, and [Material research](internals/materials.md) covers the game's original
shaders.

## Material pipeline

A creator material carries its own cooked material export, inline shader map, and shader library.
The map's resource hash names the library. Tsuchi opens the mod's library when mounting the mod,
before its packages load. The game creates shader resources through its own renderer.

Kadan writes the permutation list, shader payloads and bindings, shader-map image, cooked material,
and library. The permutation list accounts for vertex factories, lighting policies, blend modes,
and usage flags. Exports do not copy the game's shader library. A mod must keep its material, map,
payloads, and library identities consistent.

The native compile route uses Unreal Engine 4.26's material translator and shader source, DXC's
HLSL-to-SPIR-V output, Kadan's SPIR-V front end, and the Maxwell backend. The compiler receives the
renderer settings and interface patches required by the game. The shader format participates in
Unreal's compile workers and Derived Data Cache. The earlier hand-written material emitter remains
as a fallback with narrower coverage.

Features that need renderer pipelines the game lacks, including hair strands, single-layer water,
and runtime virtual textures, need runtime renderer work. Compiling a shader can't add a pipeline.
Unsupported stages and tessellation are refused.

## Compiling isn't rendering

A material that compiles may still look wrong in the game, and matching an original program's
numbers doesn't prove how it renders. Mark a feature **seen in the game** only after its own effect
has been seen there. Being able to see the object isn't enough. A result in an emulator isn't a
console result.

Differences in the list of programs aren't rendering faults on their own. Unreal and the game
include different permutations, and some game permutations are never used.

## Traps

- **Checking game content can run out of memory.** An export that checks whether assets match the
  game's can load thousands of meshes and textures. Release them in batches, and compare texture
  sizes before loading their data. When this wasn't done, an export used over 10 GiB before it
  compiled a single shader.
- **Releasing them runs garbage collection.** Keep weak references to objects across those calls
  and check them afterward. Raw pointers may no longer be valid.
- **A flat test object can mislead.** A plane seen edge-on can't show a masked cutout. Use a solid
  object, and compare it with the same view in the editor.
