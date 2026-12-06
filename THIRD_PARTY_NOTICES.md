# Third-Party Notices & Attributions

**Endfield Factory Optimizer** is an unofficial, non-commercial fan-made project for *Arknights: Endfield* and is not affiliated with, endorsed by, sponsored by, or associated with Hypergryph or Gryphline.

This project's original source code is licensed under the [MIT License](LICENSE). Third-party game assets, community data tables, and open-source libraries used in source or binary distributions remain subject to their respective rights and licenses below.

---

## 1. Game Content & Trademarks

- ***Arknights: Endfield*** game data, facility icons (`web/public/images/facilities/*.png`), item/recipe/building tables (`data/`), names, and trademarks are the property of **Hypergryph / Gryphline**.
- If you are a rights holder or upstream maintainer requesting removal or modification of any asset or table, please open an issue on the [GitHub repository](https://github.com/lollipop03/Endfield_Factory_Optimizer).

---

## 2. Community Data & Icon Sources

Synced via `scripts/sync_game_data.py`:

| Source | Repository / URL | Usage | Upstream License |
|---|---|---|---|
| **EnKAD** | https://enkad.enka.network/ | Primary source for in-game facility PNG icons | Community asset host (game art © Hypergryph / Gryphline) |
| **endfield-calc** (`JamboChen`) | https://github.com/JamboChen/endfield-calc | Items, recipes, locales (`en`, `ko`, `ja`, `zh-Hans`, `zh-Hant`), and fallback facility icon | MIT License (Copyright © 2026 JamboChen) |
| **EndfieldData** (`rmxlinux`) | https://github.com/rmxlinux/EndfieldData | Building, logistics, power-pole, and i18n text tables | No upstream repository license declared |

---

## 3. C++ / WebAssembly Dependencies

Fetched at build time via CMake `FetchContent` (or system packages) and statically linked into native and/or WebAssembly builds:

| Library | Repository / URL | Pinned Version | Targets | License |
|---|---|---|---|---|
| **nlohmann/json** | https://github.com/nlohmann/json | `v3.11.3` | Core, CLI, Native GUI, WASM | MIT License (Copyright © 2013–2023 Niels Lohmann) |
| **raylib** | https://github.com/raysan5/raylib | `5.5` | Legacy Native GUI (`BUILD_NATIVE_GUI=ON`) | zlib/libpng License (Copyright © 2013–2024 Ramon Santamaria) |
| **Dear ImGui** | https://github.com/ocornut/imgui | `v1.92.9b-docking` | Legacy Native GUI | MIT License (Copyright © 2014–2026 Omar Cornut) |
| **rlImGui** | https://github.com/raylib-extras/rlImGui | `5c17e70e98ae9f50ca94bdcad0e3b3536b46a203` | Legacy Native GUI | zlib/libpng License (Copyright © 2020–2021 Jeffery Myers) |
| **Emscripten SDK** | https://emscripten.org/ | `7.0.1` (CI) | WebAssembly runtime & toolchain | Dual MIT / University of Illinois/NCSA Open Source License (Copyright © 2010–2014 Emscripten authors) |

---

## 4. Web Runtime & Build Dependencies

Runtime libraries bundled into `web/dist/` (see `web/package.json` and `web/package-lock.json` for exact resolved versions):

- **React** & **React DOM** (`^19.0.0`, https://react.dev/) — MIT License (Copyright © Meta Platforms, Inc. and affiliates).

Build, lint, and test devDependencies (not shipped at runtime): **Vite** (MIT), **@vitejs/plugin-react** (MIT), **Vitest** (MIT), **TypeScript** (Apache-2.0), **ESLint** / **@eslint/js** / **typescript-eslint** / **eslint-plugin-react-hooks** / **globals** / **@types/react** / **@types/react-dom** (MIT).

---

## 5. Academic Reference

- Multi-threaded cooperative Simulated Annealing (`engine/src/optimizer/CompactorSA.cpp`, `CompactorMT.cpp`) adapts the periodic state-exchange strategy from:
  > Vales-Alonso, J., Fernández, J., González-Castaño, F. J., & Caballero, A. (2003). *"A parallel optimization approach for controlling allele diversity in conservation schemes."* *Mathematical Biosciences*, 183(2), 161–173.

---

## Summary of Applicable Permissive Licenses

### MIT License (applies to `nlohmann/json`, `Dear ImGui`, `JamboChen/endfield-calc`, `React`, `React DOM`, `Emscripten`)

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

### zlib/libpng License (applies to `raylib`, `rlImGui`)

This software is provided "as-is", without any express or implied warranty. In no event will the authors be held liable for any damages arising from the use of this software. Permission is granted to anyone to use this software for any purpose, including commercial applications, and to alter it and redistribute it freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not claim that you wrote the original software. If you use this software in a product, an acknowledgment in the product documentation would be appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
