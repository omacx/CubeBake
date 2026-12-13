# Beta editor acceptance checklist

Use a separate test scene or a backup of your test project. This checklist is for the user to run in the editor; the source build and standalone tests do not prove these visual/editor cases. Do not remove existing materials until the replacement is verified.

- [ ] Enable only one copy of BoxImpostor; build the project and wait for Asset Processor.
- [ ] Add the component to a simple cube, sphere or other self-owned opaque mesh. Bake a single 14-view tier; check front, side, rear and overhead views. Verify the Bake button re-enables without repeated Cancel.
- [ ] Bake a source-connected 8-view and 6-view tier; verify all layouts display and materials survive save/reopen.
- [ ] Enable automatic LOD chain, Balanced. Bake once, confirm four tiers (LOD 1–4), no extra capture for the far billboard, and no missing material references.
- [ ] Disable Preview proxy. Move the camera through each threshold, orbit, and return; verify original mesh and each LOD transition in editor and Play mode.
- [ ] Save, close and reopen the level. Verify the same LOD materials and switching without an additional bake.
- [ ] Repeat on an alpha-tested tree/bush with Foliage mode. Check coverage, light direction and lighting through day/night changes; enable volume visibility only if desired, rebake once.
- [ ] Test ground/object shadows and scene shadow settings, including optional simplified reconstruction. Compare shadow coverage and maximum distance.
- [ ] Duplicate many trees, keeping one fixed camera and identical lighting. Compare impostor-on/off and shadows-on/off GPU frame time and memory. Disable debug overlays while measuring.
- [ ] Cancel during a rebake and verify the last valid material remains available. Save again and re-open.
- [ ] Record known limitations and any blockers before announcing the beta publicly.
