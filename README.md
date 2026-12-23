# CubeBake — Automatic Impostors for O3DE

**Beta 0.1.0 • Windows • MIT**

A standalone O3DE gem for baking static meshes into multi-view impostors and automatic distance-based LODs, with foliage support. This is an independent third-party gem, not an official or endorsed O3DE product. The internal gem identifier remains `BoxImpostor` for compatibility with existing projects.

## Features

- Six-face, eight-corner, combined fourteen-view and shared surface capture layouts.
- Connected surface reconstruction and packed color atlas.
- Optional automatic four-tier impostor chain, including a color-only far billboard that shares LOD 3's atlas.
- Optional foliage lighting, shadow casting, fitted panels and depth rejection.
- Capture, preview and LOD debugging in the Editor.

## Capture layouts

The dotted lines show the capture directions. Muted cameras sit behind the cube.

| Six faces | Eight corners | Combined · 14 views |
| --- | --- | --- |
| ![Six green cameras centered on the cube faces](docs/images/cubebake-six-faces-tinted.png) | ![Eight purple cameras aimed inward from the cube corners](docs/images/cubebake-eight-corners-tinted.png) | ![All 14 cameras on one cube, with green face cameras and purple corner cameras](docs/images/cubebake-combined-14-views.png) |
| One view straight in from each face. | One diagonal view from each corner. | Both sets in a single bake. |

## Installation (Windows)

Initial beta targets O3DE SDK 2.8.0 (`o3de-sdk==2.8.0`); other SDK versions and platforms have not been verified. This is a source gem, so a C++ build environment compatible with your O3DE installation is required. The gem requires Atom Feature Common and Common Features Atom. It does not require the original ImpostorGem, other impostor gems or VolumeTexture.

1. Clone or download this repository into a folder outside your project, for example `C:/O3DE/ExternalGems/CubeBake`.
2. In O3DE Project Manager, register/add that folder as a local gem, then enable **CubeBake (Beta)** for your project.
3. Rebuild the project and open the Editor. Allow Asset Processor to finish compiling shaders.
4. Add the **Eight-corner Box Impostor** component to an entity with a Mesh component.
5. Select a capture layout or enable **Generate automatic LOD chain**, choose a preset and click **Bake / Rebake**. Wait until the baked material is ready. Use **Preview proxy** to inspect the result, or turn preview off to test automatic LOD switching.

Do not register this copy alongside another gem with the same `BoxImpostor` identifier. It replaces that gem when updating an existing project.

For an equivalent command-line installation, run from the engine root (substitute your paths):

```bat
scripts\o3de.bat register -gp "C:\O3DE\ExternalGems\CubeBake" -espp "C:\Projects\MyGame"
scripts\o3de.bat enable-gem -gp "C:\O3DE\ExternalGems\CubeBake" -pp "C:\Projects\MyGame"
```

Rebuild your project after enabling the gem. See the official [registering gems](https://docs.o3de.org/docs/user-guide/project-config/register-gems/) and [enabling gems](https://docs.o3de.org/docs/user-guide/project-config/add-remove-gems/) guides.

## Quick start and documentation

- [Settings and troubleshooting](docs/USER_GUIDE.md) — solid objects, foliage, shadows, performance, and bake recovery.
- [Beta editor test checklist](docs/BETA_TEST_CHECKLIST.md) — validate baking, LODs, saving, reopening, and performance.
- [Changelog](CHANGELOG.md) — initial beta scope.

## Synthetic reconstruction proof

![Synthetic cube, sphere and torus appearance comparison](docs/images/synthetic-appearance-proof.png)

Original procedural test shapes: captured reference (left), texture-backed surface reconstruction (right). This standalone earlier proof exercises texture-backed intersection and appearance assignment with analytic fixtures, not a screenshot of the final O3DE baker or a production-quality guarantee.

## Automatic LODs (Balanced preset)

| Level | Method | Tile resolution | Enter screen height |
| --- | --- | ---: | ---: |
| 0 | Original mesh | — | — |
| 1 | 14-view connected surface | 256 | 18% |
| 2 | Eight-corner connected surface | 128 | 6% |
| 3 | Six-face connected surface | 64 | 2% |
| 4 | Camera-facing color-only billboard | Reuses LOD 3 | 0.75% |

Transitions include hysteresis. The performance and quality presets use different budgets and thresholds. LOD 4 does not perform surface-depth reconstruction or cast reconstructed shadows. It allocates no additional texture atlas. Far views may have reduced parallax and coverage; use connected tiers for closer objects.

Current solid bakes simplify the source mesh directly; foliage uses capture-derived depth charts. Retired voxel-grid-to-surface and observation-fusion grid reconstruction builders are not included. The optional foliage lighting grid is only used during baking to estimate light visibility, not to reconstruct the surface.

## Development status

This is an experimental beta under active development, provided as source code. The Windows Editor/runtime targets and shaders were built successfully with O3DE SDK 2.8.0. Test appearance and performance in your own scenes. Source assets and baked materials are not included; bake your own meshes in your project.

## Licensing

CubeBake is licensed under the [MIT License](LICENSE.md). Existing third-party copyrights and licensing terms are preserved; see [Third-party notices](THIRD_PARTY_NOTICES.md) for exact upstream license texts and dependency credits. For the papers and public technical discussions that informed development, see [Research and acknowledgments](RESEARCH.md).

### Terrain-cell batching

Enable `r_meshInstancingEnabled` in the project's graphics quality settings.
Check **Batch in terrain cells** on any shared-surface LOD tier. Matching baked
materials and render settings can share a draw group in each 64-meter cell.
The checkbox is off by default and can be changed without rebaking.
