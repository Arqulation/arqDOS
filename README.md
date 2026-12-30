# arqDOS

A libretro core, with its own standalone app, for DOS PCs, for ARM and x86 handhelds. It has
an 8088, 80286, 80386, 80486 or Pentium, CGA, EGA, VGA, SVGA, 3dfx Voodoo, Tandy and Hercules graphics, AdLib, Sound Blaster, Gravis Ultrasound and Tandy sound,
General MIDI and the MT-32 (with a SoundFont or its ROMs), and starts many games straight from a zip.
docs/ROADMAP.md has the scope, what works and the plan.

## Legal

- **Your own games.** arqDOS comes with no games and doesn't download any. Play only games you own.
- **Independent.** arqDOS is not affiliated with or endorsed by IBM, Microsoft, Intel or any other maker
  of the hardware and software it stands in for. Their names are trademarks of their owners.

## Building

    git submodule update --init
    cmake -B build
    cmake --build build

makes `arq_dos_libretro.so`. `-DARQ_DOS_RECOMPILER=OFF` is for systems that let no program make code: slower, but the same otherwise. Add `-DARQ_DOS_APP=ON` for the app (it needs SDL2). `ctest --test-dir build`
runs the tests that need no files.

## License

GPL-2.0-or-later: see LICENSE. Arqulators, its submodule, lists its own parts' licenses.
