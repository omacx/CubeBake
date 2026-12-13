# Research and acknowledgments

CubeBake was developed as an experimental O3DE impostor and automatic LOD gem. The following publications and public technical discussions informed the design or were consulted during development. References acknowledge the original researchers and developers; they do not imply that CubeBake reproduces their published algorithms in full, uses their source code, or is affiliated with them.

## Image-based reconstruction

- Carlos Andújar, Javier Boo, Pere Brunet, Marta Fairén, Isabel Navazo, Pere-Pau Vázquez and Àlvar Vinacua. **Omni-directional Relief Impostors.** *Computer Graphics Forum*, 26(3), 553–560, 2007. [DOI: 10.1111/j.1467-8659.2007.01078.x](https://doi.org/10.1111/j.1467-8659.2007.01078.x). Background for multi-directional depth capture, relief views and coverage selection. CubeBake uses project-specific capture directions and reconstruction.
- Stefan Jeschke and Michael Wimmer. **Textured Depth Meshes for Real-Time Rendering of Arbitrary Scenes.** Eurographics Workshop on Rendering, 2002. [Publication](https://www.cg.tuwien.ac.at/research/publications/2002/Jeschke-2002-TDMR/). Background for combining reduced surface geometry with detailed captured appearance; CubeBake does not implement the paper's specific voxel-based construction process.
- Jonathan Shade, Steven J. Gortler, Li-wei He and Richard Szeliski. **Layered Depth Images.** SIGGRAPH 1998, 231–242. [DOI: 10.1145/280814.280882](https://doi.org/10.1145/280814.280882). Historical background for depth samples beyond the first visible surface and occlusion experiments.
- Matthias Zwicker, Hanspeter Pfister, Jeroen van Baar and Markus Gross. **Surface Splatting.** SIGGRAPH 2001, 371–378. [Publication](https://dash.harvard.edu/entities/publication/73120378-88f8-6bd4-e053-0100007fdf3b). Related literature for surface-oriented sample footprints. The bounded footprint experiment is not the complete EWA surface-splatting algorithm.

## Ray intersection

- Sven Woop, Carsten Benthin and Ingo Wald. **Watertight Ray/Triangle Intersection.** *Journal of Computer Graphics Techniques*, 2(1), 65–82, 2013. [Publication](https://jcgt.org/published/0002/01/05/). The shared-surface intersection code uses the published ray-aligned edge-function approach to avoid missed shared edges. CubeBake's implementation is integrated into its own texture-backed traversal and surface representation.

## Rendering optimization inspiration

- [TruestoryStd, public discussion of silhouette-fitted horizontal strips for octahedral impostors](https://x.com/TruestoryStd/status/2126707814534176974). The demonstration prompted a fitted-strip experiment. CubeBake computes conservative object-space band bounds and projects them in its own vertex shader; the discussion is credited as inspiration, not as a source-code dependency or verification of a particular commercial game's implementation.
- [O3DE directional light controller](https://github.com/o3de/o3de/blob/development/Gems/AtomLyIntegration/CommonFeatures/Code/Source/CoreLights/DirectionalLightComponentController.cpp): engine integration reference for directional lighting and shadow direction.

## Software dependencies

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for the full licensing inventory and links to the original notices for O3DE and meshoptimizer. No paper figures, third-party demo assets, or game source code are included in this repository. The cited material is not relicensed by CubeBake. Citation is not patent clearance or an assertion of endorsement.
