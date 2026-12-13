# CubeBake 0.1.0 beta — user guide

## What to bake

CubeBake is for static meshes, including alpha-tested foliage. It creates a texture-backed proxy at a selected screen-height threshold. It is suited to medium and distant LODs, not a replacement for every close-up or animated mesh.

Start with the existing Mesh component and add **Eight-corner Box Impostor** (the catalog lists **CubeBake (Beta)**). Use `Preview proxy` only while inspecting a bake, then turn it off to test automatic switching. Bake-related controls must be applied through Bake / Rebake; runtime/live controls can be changed after baking, subject to the existing material supporting them.

## Recommended starting settings

| Setting | Solid object | Alpha-tested tree/bush |
| --- | --- | --- |
| Capture layout | Shared surface atlas (14 views) | Shared surface atlas (14 views) |
| Tile resolution | 128–256 | 256 |
| Padding | 0.08 | 0.08–0.10 |
| Alpha threshold | 0.5 | Match source material; try 0.1 for thin leaves |
| Generate automatic LOD chain | Balanced | Balanced |
| Foliage mode [Bake] | Off | On |
| Dynamic foliage lighting [Bake/Live] | Not needed | On |
| Bake source lighting into color [Bake] | Off for moving lights | Off for moving lights |
| Volume lighting visibility [Bake/Live] | Off | Try On; rebake |
| Fit billboard strips [Bake/Live] | On | On |
| Early depth rejection | On | On |
| Scene depth search limit [Live] | On | On (falls back when unsupported) |
| Cast scene shadows [Live] | Off initially | Off initially |

For a manual single tier, 0.08 screen height is an initial threshold; choose a distance where appearance is acceptable. On automatic tiers, use the preset thresholds below instead. Fit strips is conservative and may not save work from every perspective. Foliage settings are starting points, not guaranteed material matches.

### Preset thresholds and resolution

Screen height is a fraction of the view height. Hysteresis avoids rapid toggling; actual transitions are offset from nominal heights.

| Preset | LOD 1 tile / height | LOD 2 tile / height | LOD 3 tile / height | LOD 4 height |
| --- | --- | --- | --- | --- |
| Performance | 128 / 12% | 64 / 4% | 64 / 1.2% | 0.4% |
| Balanced | 256 / 18% | 128 / 6% | 64 / 2% | 0.75% |
| Quality | 512 / 25% | 256 / 8% | 128 / 2.5% | 1% |

The first source-connected tier captures fourteen views, the subsequent tiers reuse capture data for eight and six directions, and LOD 4 uses the six-face color atlas without reconstructing depth. Do not judge distant LOD quality by zooming in on LOD 4. The original Mesh is LOD 0.

### Lighting and shadows

For a moving sun or day/night cycle, use dynamic lighting and leave source lighting baked into color disabled. Select the directional light if using cached self-shadow. Volume lighting visibility is an optional **bake-time lighting estimator**, not a runtime voxel surface or additional volume texture. Its result may approximate foliage illumination and will not reproduce every material effect.

For important landmarks, enable **Cast scene shadows [Live]**. A shadow distance of zero means no limit. For a forest, consider limiting shadow distance and enabling **Simplified shadow reconstruction [Live]** for foliage. **Scene shadow coverage [Live]** controls coverage/transmission rather than a universal FPS multiplier; use filtered engine shadows. Turning scene shadows off removes the shadow draw item. The color-only far billboard does not cast reconstructed shadows. Bake cached self-shadow is a separate feature from casting scene shadows onto other surfaces.

### Debugging performance

- **Show panel outlines [Live]** displays fitted proxy boundaries.
- **Show overdraw / ray work [Live]** identifies misses/hits and approximate work within a single impostor. It is NOT accumulated scene overdraw or GPU timing. Turn both debug options off for benchmarking.
- Use component Texture memory for the atlas estimate, and renderer profiling for actual residency/frame time. Test one change at a time in the same view, with the same shadow settings and source mesh LOD.
- Scene depth search limits may fall back on unsupported pipelines, orthographic cameras and MSAA >1. The proxy still respects scene depth; this is an optimization fallback.

## Troubleshooting and limits

- **Bake is slow or stays at 100%:** The capture may be complete while Asset Processor imports generated images and materials. Inspect Status and Asset Processor errors. If it stalls, use Cancel and preserve the previously valid baked material; retry after processing completes. Report the status, settings and log excerpt if reproducible.
- **Proxy is missing:** Verify Mesh is loaded, baked material is ready and Preview proxy is on. Check the project output folder and Asset Processor for failed assets. Re-bake stale or missing assets; do not delete the only working bake before confirming the replacement.
- **LOD is not switching:** Disable Preview proxy; use Editor LOD and LOD measurement, check screen height thresholds and hysteresis. Verify in Play mode too.
- **Leaves are missing or blocky:** Use Foliage mode with alpha-tested materials, check the source cutoff and raise tile resolution only if needed. Extremely thin/multiple overlapped leaf layers may remain approximate. Transparent/blended, animated, deforming and skinned meshes are not supported as faithful representations.
- **Colors or lighting differ:** Do not compare baked source lighting under a changed sun/sky without rebaking; use dynamic mode when lights move. Captured normals and simplified surface appearance have unavoidable approximations.
- **Shadows are too expensive:** Turn effects off or reduce the scene shadow distance before lowering coverage. Profile in-game; do not infer performance solely from a debug color.
- **Old development versions:** Do not register two copies with gem identifier `BoxImpostor`. Keep your old material assets until a new beta bake has been verified. Retired experiment layouts are not offered as new bakes.
- **Compatibility:** Windows and SDK 2.8.0 only verified so far. CubeBake is source-only; let the engine resolve its SDK dependencies. No guarantee is made for other SDKs, platforms, render pipelines, or production scenes.

## Reporting a beta issue

Please use a reproducible simple asset (one you are allowed to share), engine version, capture layout, resolution, threshold, lighting settings, whether the preview is enabled, screenshots, and the relevant log excerpt. Avoid posting personal paths, proprietary assets, or full project data.
