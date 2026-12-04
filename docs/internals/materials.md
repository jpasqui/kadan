# Material research

What was worked out from the game's original shaders. The code can't show where most of this came
from, and a wrong guess can still compile. [OWN_SHADER_MAPS](../OWN_SHADER_MAPS.md) covers how
Kadan builds shader maps, and [SWITCH2_SHADERS](../SWITCH2_SHADERS.md) covers Switch 2.

The lighting rules below apply to the built-in pixel compiler (`core/custom_material_*.h`). It's the
fallback: creator materials use the Unreal shader route by default
(`P4NativeCustomCompilerBridge.h`).

Matching the original's numbers, compiling, and rendering correctly in the game are three separate
results. One doesn't prove another.

## Shader map identity

- A shader map's **ID hash** and the archive's **ResourceHash** are different. Format 3 rows use the
  ID hash. `ResourceHash` only finds the map in its archive.
- A pixel payload's marker is `0x5053`: the engine's `'PS'`, stored little-endian.
- Refuse a pass or vertex factory you can't identify. Don't infer it from its place in the archive.
- Header layouts can't replace missing uniform identities.
- Fog uses the View's shared clamp sampler, not the header's default sampler.

## Lighting inputs with misleading names

The original opaque shader passes different values than the old helper names suggest:

| Input | What the original passes |
| --- | --- |
| C4 ambient tint and occlusion polynomial | Base color **after** decals |
| Reflection response's `materialAO` | The C4 reflection occlusion factor |
| Reflection response's `screenAO` | The material's own AO |
| Reflection response's shadow AO | The directional shadow **before** C4 strength, or 1 if that branch is skipped |

Indirect light is multiplied by diffuse reflectance, which doesn't include AO. The occlusion factor
is applied once, later, before the ambient term is added.

## The final order matters

Rounding depends on the order, so keep each multiply-add (MAD) as the original has it:

1. Multiply indirect light by diffuse reflectance after captures. Then MAD it with the C4 factor
   and add C4 ambient. If there's no indirect light, use C4 ambient alone.
2. Add direct diffuse and specular, then MAD the reflection terms with that sum. Multiplying the
   reflection first changes the rounding.
3. Add the result of step 1.
4. If there's emissive light, limit it to at least 0 and add it.
5. Apply fog with a MAD, then multiply by `PreExposure`. Output alpha is 0.

The last direct-light step is a MUL followed by a MAD. Don't apply reflection occlusion or material
AO again at the end.

## Missing isn't zero

Some lighting policies have no source for a value, so the tools use 0 or 1 as a placeholder. Don't
treat that as a measured value:

- Without a lightmap or sky, there's no indirect light. Reflections without a lightmap don't use
  indirect brightness.
- The volumetric directional shadow isn't a baked shadow mask. It's 1 when its branch is missing.
- Whether a creator material has emissive light comes from its graph, not its blend mode.

## Responses you can't infer

Read these from the original material or shader. Names, blend modes and lighting policies don't
determine them:

- **Decals:** color only, or color and roughness.
- **Directional specular:** the surface shadow, or its own shadow blended using View word 2592.
- **Two-sided indirect light:** foliage uses a separate response. Its texture-read order depends on
  that response and on whether there's a skylight.

Volumetric and high-quality lightmaps also use different formulas for bent-normal visibility.

## What recovery can't restore

- **Anisotropy:** the original shader normalizes the tangent, which loses its authored length and
  the original editor connection. Without a tangent map, `(1,0,0)` is only a standard direction.
- **The sun's disk:** recovery must match the whole formula, not just the fields it reads. It also
  checks the View's name hash (`f10cd51552e37c76`), layout (`166705f7`) and active resource bit.
  Constructor resources 52 and 53 are the transmittance texture (byte 4576) and its sampler (4584).
  Shader slots come from the source's own resource table instead.
- The disk formula uses these View bytes: 3072 (direction), 3168 (luminance), 3200 (cosine of half
  the apex angle), 3248 (camera origin), 3264 (planet center), 3368 and 3372 (bottom and top
  radius) and 3436 (capture mask). Byte 3200 is part of the formula, not a material setting.

## Parameter collections differ between game builds

`MPC_Env` has seven scalars in 1.1.1 and nine in 2.0.0 (Nintendo Switch): 2.0.0 adds
`TranslucencyProjectionShadowIndex` and `EffectPhotoModeFadeOpacity` after the seven. A collection's
buffer holds its scalars four to a row, then its vectors, so every vector of `MPC_Env` is 16 bytes
later in 2.0.0 (`ShadowProjectionParams02` is at byte 96, not 80). The first seven scalars keep
their bytes. Each build's shaders read their own layout, so find a collection parameter by its name
in the collection the material names, not by a byte offset. Known by reading `MPC_Env` and
`MPC_Camera` of both builds as Kadan imports them (`MPC_Camera` is the same in both). The game's
other collections weren't compared.

## Mesh sections the game doesn't draw

When one LOD of a static mesh has a section whose material has the draw order GroundSoft, the game
draws only that LOD's GroundSoft sections. `C4MaterialDrawOrder` is a setting of the master, and an
instance can't override it.

Export ships a creator's static mesh that has such a LOD as it is and names it in the export's
notes. **What ships** names it too, on the row of a level or Blueprint of the creator's own. It
isn't refused: the mod is valid, the game draws it by its own rule, and the rule is only partly
known.

- **Seen in the game (1.1.1 and 2.0.0, Eden, docked, by swapping materials on live components
  through Tsuchi):** LOD 0 of the stock ground mesh `SM_stg_Area003_G_GroundM00` drew whole with
  every slot on its GroundSoft instance, and whole with every slot on its `_LOD1` instance, whose
  draw order is the default. With one slot on the `_LOD1` instance and the rest GroundSoft, that
  slot's section wasn't drawn. With one slot GroundSoft and the rest on `_LOD1` instances, only
  that slot's section was drawn. A tester's mesh with four slots on `_SoftOff` instances and one on
  `MI_stg_Area003_G_Ground63` drew only the fifth, and drew whole with all five on GroundSoft
  instances. Static and Movable components behaved the same.
- **Seen on 2.0.0 only:** in the same mesh, otherwise GroundSoft, a slot wasn't drawn with an
  instance of `M_stg_Wall_Opaque_00_Master`, `M_stg_Ground_Opaque_00_Master`,
  `M_stg_Background_Masked_00_Master` (masked) or `M_stg_WaterSurface_Master` (translucent, draw
  order XluUseSceneColor). Each of the four was drawn when it was on every slot.
- **In the cooked 1.1.1 files:** none of the 525 ground meshes has a LOD that mixes GroundSoft with
  another draw order. Their LOD 0 is all GroundSoft or all default, and their lower LODs are all
  default, so the rule is about one LOD, not the whole mesh. The plain instances, such as
  `MI_stg_Area003_G_Ground60`, have `M_stg_Ground_Layer_Soft_Opaque_00_Master`, which sets
  GroundSoft. The `_SoftOff`, `_LOD1` and `_LOD2` instances have
  `M_stg_Ground_Layer_Opaque_00_Master`, which doesn't. The game's ground Blueprints, such as
  `MDL_stg_Area003_G_GroundM26`, keep the `_SoftOff` instances on a second mesh component.
- **Not the cause:** `bC4MaterialParam11`. In the 1.1.1 files the `_SoftOff` instances override it
  on and the `_LOD1` instances leave it off, and in the game both go undrawn beside a GroundSoft
  slot (1.1.1 and 2.0.0). What the flag does is unknown.
- **Inferred:** that the draw order is the setting that decides. The masters tested differ in more
  than it. Kadan goes by the draw order because five masters without GroundSoft behaved alike.
- **Unknown:** why the renderer does this, and whether it holds for skeletal meshes, which Kadan
  doesn't check.

The export reads the master of each of the game's materials from the game's own cooked package,
because the project's copy can be wrong or missing. The mod's own masters are read from Kadan's
settings, which is what Kadan cooks. When a draw order can't be read, the notes say so. **What
ships** reads the project's copies only and says nothing of a LOD with a master it holds no
settings for, so it can miss what the export's notes say.

A component that keeps its Blueprint template's mesh and materials is checked in that Blueprint, so
the game's Blueprints placed in a level get no note.
