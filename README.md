# Inkwell Files

Inkwell Files: a fast native file manager built with Inkwell UI.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="https://raw.githubusercontent.com/megashrieks/inkwell-files/assets/grid-dark.png">
  <source media="(prefers-color-scheme: light)" srcset="https://raw.githubusercontent.com/megashrieks/inkwell-files/assets/grid-light.png">
  <img alt="Inkwell Files grid view" src="https://raw.githubusercontent.com/megashrieks/inkwell-files/assets/grid-dark.png">
</picture>

## Highlights

- **Native GPU rendering**: Direct3D 11 on Windows, OpenGL on Linux, and Metal on macOS, with zero idle CPU usage and an immediate CPU-rasterized first frame while the GPU initializes.
- **List and grid views**: Switch seamlessly between grouped card grids with live image thumbnails and a virtualized sortable details list.
- **Multi-tab browsing**: Open, switch, and close tabs with full keyboard navigation and per-folder sort memory.
- **Sidebar and folder tree**: Quick access to pinned places, folder bookmarks, mounted drives, and expandable directory trees.
- **Instant search and filter**: Filter large folders on the fly without blocking the UI thread; all directory listings, watchers, and file operations run asynchronously on worker threads.
- **Command palette**: Press `Ctrl+K` for fuzzy-matched navigation, file actions, view toggles, and theme switching.
- **200+ built-in themes**: Light, dark, and system color modes with live preview in the theme picker.
- **Undoable file operations**: Copy, move, rename, delete, trash, drag and drop, and conflict resolution with multi-step undo.
- **Tiny standalone binary**: Written in C++20 with no CMake, no STL, and no third-party runtime dependencies.

## Screenshots

| Light | Dark |
| --- | --- |
| ![List view (light)](https://raw.githubusercontent.com/megashrieks/inkwell-files/assets/list-light.png) | ![List view (dark)](https://raw.githubusercontent.com/megashrieks/inkwell-files/assets/list-dark.png) |
| **List view (Light)** | **List view (Dark)** |
| ![Grid view (light)](https://raw.githubusercontent.com/megashrieks/inkwell-files/assets/grid-light.png) | ![Grid view (dark)](https://raw.githubusercontent.com/megashrieks/inkwell-files/assets/grid-dark.png) |
| **Grid view (Light)** | **Grid view (Dark)** |
| ![Theme picker (light)](https://raw.githubusercontent.com/megashrieks/inkwell-files/assets/theme-light.png) | ![Command palette (dark)](https://raw.githubusercontent.com/megashrieks/inkwell-files/assets/palette-dark.png) |
| **Theme picker** | **Command palette** |

## CLI Usage

```text
files [options] [folder]
```

Options:

- `[folder]` : Folder to open on startup (defaults to the last opened folder, or your home folder).
- `--system-title-bar` : Use the operating system title bar instead of the integrated tab bar.
- `-h`, `--help` : Print usage information and exit.
- `-v`, `--version` : Print version information and exit.

## Download

Prebuilt standalone binaries are published on the [GitHub Releases](https://github.com/megashrieks/inkwell-files/releases) page:

- **Windows (x64)**: `inkwell-files-<version>-windows-x64.zip`
- **Linux (x64)**: `inkwell-files-<version>-linux-x64.tar.gz`
- **macOS (arm64)**: `inkwell-files-<version>-macos-arm64.tar.gz`

## Building from Source

Clone [megashrieks/inkwell](https://github.com/megashrieks/inkwell) (see the [documentation site](https://megashrieks.github.io/inkwell/)) at the commit pinned in `INKWELL_REV` into `deps/inkwell`, or set the `INKWELL_DIR` environment variable to an existing checkout:

```sh
git clone https://github.com/megashrieks/inkwell.git deps/inkwell
git -C deps/inkwell checkout "$(cat INKWELL_REV)"
```

Requirements:

- Clang 23.1.7 (`clang-cl` on Windows with Visual Studio C++ build tools and Windows SDK `fxc` and `rc`, or `clang++` 23+ on Linux/macOS)
- Linux: X11 and OpenGL development headers (`libx11-dev`, `libxkbcommon-dev`, `libegl-dev`, `libgl-dev`)
- macOS: Command Line Tools / Metal compiler (`xcrun`)

Windows:

```bat
build.bat release
build.bat debug
build.bat release tests
```

Linux and macOS:

```sh
./build.sh release
./build.sh debug
./build.sh release tests
```

## License

MIT. See [LICENSE](LICENSE).
