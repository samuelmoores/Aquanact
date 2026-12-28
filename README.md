# Aquanact Engine

Aquanact is a C++20 game engine and editor for building and running interactive 3D projects. The repository includes the engine, an editor, a standalone game target, a project build tool, and a sample project.

## Features

- Scene and entity editing with reusable components
- Camera paths, cutscenes, and in-editor camera previews
- GameGUI authoring for panels, buttons, text, images, and progress bars
- Input mapping, audio, particles, physics, and lighting tools
- Project-specific C++ components and build workflows
- OpenGL renderer with Windows, macOS, and web build configuration

## Repository layout

| Path | Contents |
| --- | --- |
| `include/Engine` | Public engine headers |
| `src/Engine` | Engine and editor implementation |
| `projects` | Sample and user projects |
| `resources`, `shaders`, `spritesheets` | Runtime resources |
| `external`, `vcpkg-overlays` | Third-party integrations and dependency patches |
| `docs` | Build guides and engine documentation |
| `plans`, `reports` | Development plans and implementation reports |
| `tests` | Focused engine tests |

## Build

The project uses CMake, Ninja, and vcpkg. Set `VCPKG_ROOT` to your vcpkg checkout before configuring.

### macOS (Apple Silicon)

```sh
cmake --preset macos-arm64-debug
cmake --build out/build/macos-arm64-debug --target AquanactEngine
./out/build/macos-arm64-debug/AquanactEngine
```

### Windows (x64)

Use the x64 Native Tools Command Prompt for Visual Studio, then run:

```powershell
cmake --preset x64-debug
cmake --build --preset x64-debug --target AquanactEngine
.\out\build\x64-debug\AquanactEngine.exe
```

See [docs/building.md](docs/building.md) for prerequisites, platform details, and release builds. The Windows presets contain machine-specific Visual Studio paths that may need adjustment.

## Documentation

- [Build and run](docs/building.md)
- [Build speed tips](docs/build-speed.md)
- [Engine GUI](docs/EngineGUI.txt)
- [Input system](docs/InputSystem.txt)
- [Add a component](docs/AddingComponents.txt)
- [Component quick start](docs/ComponentQuickStart.txt)
- [macOS porting notes](docs/platforms/macos-porting-notes.md)
- [LightFormer research paper](docs/references/LightFormer.pdf)

## Tests

After configuring a build, run the available CTest suite from its build directory. For the macOS Debug preset:

```sh
ctest --test-dir out/build/macos-arm64-debug --output-on-failure
```

## Project status

Aquanact is under active development. Build and runtime support depends on the platform configuration; see the build guide and platform notes before relying on a target.
