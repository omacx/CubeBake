# Third-party notices

CubeBake-specific source is distributed under the [MIT License](LICENSE.md). Third-party files retain the copyright notices and license terms applicable to them. This repository distributes source code; it does not distribute the O3DE SDK or its binaries.

## Open 3D Engine (O3DE)

Copyright (c) Contributors to the Open 3D Engine Project.

CubeBake uses O3DE APIs, the Atom renderer, component and module scaffolding, CMake templates, and editor facilities. Files with O3DE copyright headers and `Apache-2.0 OR MIT` SPDX identifiers retain those notices and their dual-license terms. The upstream license texts are included here for convenience:

- [O3DE MIT license](LICENSES/O3DE-MIT.txt) — [upstream](https://github.com/o3de/o3de/blob/development/LICENSE_MIT.TXT).
- [O3DE Apache License 2.0](LICENSES/O3DE-Apache-2.0.txt) — [upstream](https://github.com/o3de/o3de/blob/development/LICENSE_APACHE2.TXT).
- [O3DE licensing overview](https://github.com/o3de/o3de/blob/development/LICENSE.txt).

CubeBake is an independent third-party gem for O3DE. It is not an official O3DE product and is not sponsored or endorsed by the Open 3D Foundation. O3DE names and marks belong to their respective rights holders; see the [O3DE brand guidelines](https://o3de.org/brand-guidelines/).

## meshoptimizer

Uses meshoptimizer. Copyright (c) 2016-2025, Arseny Kapoulkine.

- Version: [v0.23](https://github.com/zeux/meshoptimizer/tree/v0.23), commit `3e9d1ff`.
- License: MIT, [bundled original notice](Code/ThirdParty/meshoptimizer/LICENSE.md).
- Bundled files: `allocator.cpp`, `simplifier.cpp`, and `meshoptimizer.h`. The source snapshot and license match their upstream Git objects at v0.23.
- Functionality: source-mesh simplification during baking. Host builds may resolve the meshoptimizer library through the O3DE SDK's third-party package system; the bundled header and source are retained with their original notices.

## Other engine dependencies

CubeBake's editor uses Qt through O3DE (including Qt image and UI facilities). Atom, AzCore, AzFramework and AzToolsFramework are provided by the installed engine. Their license terms, including Qt and other SDK dependency terms, are not replaced by CubeBake's MIT license. No Qt or engine binaries are bundled in this repository. Anyone distributing a compiled package with additional libraries or engine components should include the notices and meet the distribution terms that apply to those components.

## Research and external references

See [RESEARCH.md](RESEARCH.md) for research and conceptual inspiration, distinguished from code bundled in the gem. This document and the MIT license do not grant rights to third-party patents, trademarks, assets, or research publications.
