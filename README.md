# arqDOS

A libretro core, with its own standalone app, for DOS PCs, for ARM and x86 handhelds. It is at its
start: it builds and loads, and runs no games yet. docs/ROADMAP.md has the plan.

## Legal

- **Your own games.** arqDOS comes with no games and doesn't download any. Play only games you own.
- **Independent.** arqDOS is not affiliated with or endorsed by IBM, Microsoft, Intel or any other maker
  of the hardware and software it stands in for. Their names are trademarks of their owners.

## Building

    git submodule update --init
    cmake -B build
    cmake --build build

makes `arq_dos_libretro.so`. Add `-DARQ_DOS_APP=ON` for the app (it needs SDL2). `ctest --test-dir build`
runs the tests that need no files.

## License

GPL-2.0-or-later: see LICENSE. Arqulators, its submodule, lists its own parts' licenses.
