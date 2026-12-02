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
