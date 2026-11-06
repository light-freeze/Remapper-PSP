# MacroFire 3.2.9 audit: UI and crash risks

Source: `../reference/MacroFire-main` (`readme.txt`, `manual_*.txt`, `mfmain.c`, `mfmenu/mfMenuMain.c`, `functions/remap.c`).
The original docs are in Japanese. Summaries below are translated.

## What the on-device UI can do

| Feature | On PSP? | Notes |
|---|---|---|
| Open menu in-game | Yes | Default hotkey is **Vol+ and Vol− together**, which also changes the volume. Configurable. |
| Engine on/off | Yes | The engine is **off at every launch** (`Startup = Off`) unless the ini is edited, so remaps don't apply until you open the menu and enable it. A toggle hotkey is also available. |
| Add a remap | Yes | Triangle adds an entry, then a "press the button(s)" capture dialog runs. Combos, analog directions, Home/Note/Screen/Vol and headphone-remote buttons are supported. |
| Set the remap target | Yes | Circle on an entry runs a second capture dialog. |
| Delete / clear | Yes | Square deletes the selected entry. Clear is in a separate column. |
| Save / load a remap file | Yes | Uses a file-browser dialog plus an on-screen keyboard to type a path. |
| **Bind a remap file to a game** | **No** | Requires editing `macrofire.ini` by hand: add a `[GAMEID]` section with `Remap = ms0:/...` and `Startup = On`. The menu does show the game ID at the top so you know what to type. |
| Rapid-fire, macros, analog dead zone/sensitivity | Yes | Out of scope for us. Analog tuning may be worth keeping. |
| Alternative buttons for broken keys | ini only | |

The main gap is that per-game remapping, the feature we care about, cannot be set up on the PSP.
Remaps made in the menu are lost when the game exits unless you save them to a file, and a saved file still won't load automatically until you edit the ini.

Remap screen usability problems:
- It has two columns (the list, plus Load/Save/Clear) and you switch between them with **L/R**. That's not discoverable.
- The list shows only the *source* buttons. The target is shown for the selected row only, in a box at the bottom. You can't see the whole mapping at once.
- It's a sparse list of entries you add yourself, not a table of every button. To find out what a button does, you have to scroll through entries.
- Text-only rendering with an 8×8 bitmap font. The English strings are rough; the readme admits "the English is too bad" and lists "improve the Remap UI" under future plans.
- Low-memory mode, used when it can't allocate a backup framebuffer, redraws only on input, so the menu flickers or leaves garbage on screen.
- Accept/cancel follows the system's O/X setting. That part is good.

## Crash and compatibility risks in the code

1. **Suspends every thread while the menu is open.** (`mfmenu_get_target_threads` / `sceKernelSuspendThread`.)
   This includes game audio, streaming and network threads. Plugins started *before* MacroFire aren't suspended. Ones that suspend and resume all threads themselves, like screenshot plugins, will resume the game behind the menu. The readme acknowledges this causes freezes.
2. **Takes over the display and allocates framebuffers from the game's user memory.** (`mfmenu_alloc_buffers`, up to 3 × ~270 KB.)
   Games that use almost all of their RAM can fail when they allocate later. The `ForcedLowMemoryMode` option exists because of this.
3. **Hooks input through `sceSysconSetDebugHandlers`.**
   This is a single global slot, and the hook runs at the syscon-packet level in interrupt context. MacroFire rewrites packet bytes and recomputes a checksum, and a source comment notes that sleep fails without the checksum. It does button conversion and analog float math inside the handler. It only coexists with one other plugin using the same API, and only if it loads first.
4. **Mounts and unmounts the UMD itself at startup** to read `PARAM.SFO` (`sceUmdActivate`/`sceUmdDeactivate` in `mf_init`). This races the game's own UMD access.
5. **Waits a fixed 12 seconds after a game boots**, then reads the UMD again. Remaps don't work during that time, and the delay is a guess at when loading has finished.
6. **Mutes audio through the sysreg** while the menu is open (`sceSysregAudioIoDisable`).
7. **Written for 3.80-era firmware** (`PSP_FW_VERSION = 380`) and tested on 5.00 M33 / 5.50 GEN. It was never designed for 6.6x or ARK, so it depends on NID resolution and on old syscon packet layouts.

## How Remapper should avoid these

| Risk | Plan |
|---|---|
| Syscon debug handler | Hook the sceCtrl read/peek/latch syscalls with `sctrlHENPatchSyscall`, the way ARK's own `vshctrl` does. No interrupt-context work and no single-slot conflicts. **Open question:** remapping *away* from Vol/Note/Screen also needs a kernel-side hook so the system doesn't change the volume as well. Needs investigation. |
| UMD mount and 12 s delay | Read the game ID from the kernel game-info block that ARK fills before plugins start, with a fallback to `sctrlGetInitPARAM("DISC_ID")`. **Done in the scaffold.** Hooks can install right away. |
| Suspending all threads | Suspend only the game's user-mode threads, keep a record, and always resume exactly that set. Skip audio threads where possible. Hold the menu off until the game has been running for a few seconds. |
| Framebuffer memory | Allocate from kernel or extra-RAM partitions, never the game's user partition. If allocation fails, draw over the live framebuffer without a backup instead of giving up. |
| Config | Auto-load `ms0:/SEPLUGINS/remapper/<GAMEID>.ini`, falling back to `default.ini`. Auto-save when the menu closes. Use a simple format that's readable by hand. |

## Proposed on-device UI (for discussion)

```
 Remapper            Lumines (ULUS10013)      [Profile: this game]
 ------------------------------------------------------------------
   Physical         ->  Game sees
   Triangle             Triangle
 > Vol +                Triangle         *
   Vol -                (system)
   L                    L
   ...
 ------------------------------------------------------------------
 X: change   □: reset row   △: disable   SELECT: profile   START: save & exit
```

- One table listing every physical input, so the whole mapping is visible.
- Changing a row asks "press the button the game should see". No typing or paths.
- A profile switcher: this game / global default / copy from the default.
- Changes save automatically when you exit. Config files still exist for anyone who wants to edit them by hand.
- The menu hotkey shouldn't double as a volume action. Something like holding Home or Note might work; to be decided.
