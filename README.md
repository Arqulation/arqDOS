# arqDOS

An emulator of DOS PCs, from the 8088 to the Pentium MMX, and of NEC's PC-98, as a libretro core and an app of its own, for ARM and
x86 handhelds. DOS games start from a zip: the PC has a BIOS and a DOS of arqDOS's own. [docs/ROADMAP.md](docs/ROADMAP.md) has what is
done, what comes next and what is still a guess.

## DOS games

Open a `.zip` or `.7z` with the game in it, or a single `.exe`, `.com` or `.bat`. A list of its programs comes up, with
the likeliest marked: press A or Enter to start it, or choose another, which is then the one marked the next time. Program List can start the
likeliest at once instead.

What a game writes is kept beside your saves. Your own files are never changed.

- **Processor** is picked by the year in the file's name, as in `Name (1993).zip`. Choose another if a game runs too fast, too slowly or
  not at all.
- **Graphics Card** is a VGA with SVGA modes unless you choose an older one, or a game comes with the Tandy 1000's own BASIC. **3dfx Voodoo** adds the 3D card.
- **Sound Card** is a Sound Blaster 16 at port 220, IRQ 7, DMA 1 and 5: choose that in a game's setup. The **Gravis Ultrasound** is an
  option of its own.
- **Discs and disks:** `.cue`, `.chd`, `.iso`, `.ccd`, `.mds` and `.ecm` are drive D, in the game's zip too; `.img` and `.ima` are floppies, or a
  hard disk with a DOS of your own. A `.m3u` lists several.

**Keys.** Every button can be any key or mouse button (the options under Keys). Select opens a keyboard on the screen, and the right stick is
the mouse. Joystick makes the left stick and the D-pad a joystick.

Some 3,500 games have a **controller layout** of their own, which is used by itself: it knows the game by its files. The layouts are the work of
Jemy Murphy and bigjim's Keyb2Joypad Project, with fixes by DOSBox Pure. A button you change under Keys stays yours, and what
a layout has on Select is on L3. L opens the further keys a game has, by their names, where its layout has some. A game's setup program has the usual keys. Controller Layouts turns them off.

## The PC-98

Its disk images (`.d88`, `.88d`, `.d98`, `.98d`, `.fdi`, `.hdm`, `.fdd`, `.nfd`, `.hdi`, `.nhd`) start as a PC-98 by themselves, and so do CDs in a folder named
`pc98`. Games on CD want NEC's DOS installed on the hard disk first, from your own copy.

## Files it can use

They go in the frontend's system folder. DOS games need none of them.

| File | For |
|---|---|
| `arqDOS.sf2` | General MIDI music, with any SoundFont of that name |
| `MT32_CONTROL.ROM`, `MT32_PCM.ROM` | the Roland MT-32 |
| `CM32L_CONTROL.ROM`, `CM32L_PCM.ROM` | the Roland CM-32L |
| `np2kai/BIOS.ROM`, `np2kai/ITF.ROM`, `np2kai/FONT.ROM` | the PC-98, which needs all three |
| `np2kai/d8000.rom` | the PC-98's hard disk |
| `ym2608_adpcm_rom.bin` | the PC-98's drums |

## Building

```sh
git submodule update --init
cmake -S . -B build && cmake --build build
```

`build/arq_dos_libretro.so` is the core. `-DARQ_DOS_APP=ON` builds the app as well (it needs SDL2). `-DARQ_DOS_RECOMPILER=OFF` is for
systems that let no program make code: slower, but the same otherwise. `ctest --test-dir build` runs the tests that need no files.

## Legal

- **Your own games.** arqDOS comes with no games and doesn't download any. Play only games you own.
- **Independent.** arqDOS is not affiliated with or endorsed by IBM, Microsoft, Intel, NEC or any other maker of the hardware and software
  it stands in for. Their names are trademarks of their owners.

## License

GPL-2.0-or-later: see [LICENSE](LICENSE). [THIRD-PARTY.txt](THIRD-PARTY.txt) has the notices of the parts made by others, and Arqulators, the
submodule, lists its own parts' licenses.
