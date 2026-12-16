# Remapper

<p align="center">
  <img src="docs/images/icon0_logo.png">
</p>

Per-game button remapping for the PSP, for consoles running the ARK-4 or ARK-5 custom firmware (ARK-5 is not yet
tested on hardware) designed to be easy to use and configurable directly on the PSP.

Remapper is a plugin paired with an application. The plugin can remap inputs for a game, changing what input the 
game sees when you press a remapped input. The application scans for installed applications and whatever title's 
in the UMD drive, giving you an interface to make remappings and change which one is applied to a title. There's no
need to edit config files by hand, do it all from the PSP.

The plugin automatically applies the mapping when that game starts. It will never touch games without a remapping or
inputs on the XMB.

![](docs/images/remapper_002.png)

![](docs/images/remapper_003.png)

![](docs/images/remapper_004.png)

![](docs/images/remapper_005.png)

Remapper has two parts:

- **`remapper.prx`** is a kernel plugin with no on-screen interface. When a game starts, it checks whether that
  game has a remapping in use and, if so, applies it.
- **The Remapper app** is a homebrew app where you choose a game and set up its remappings. This application
  controls the settings of remapper.prx.

## Features

- **Per-game remappings.** Each game has its own named remappings, never shared with other games. You choose
  one of them, or "No remapping", per game.
- **Supported games:** PSP ISOs, UMDs, PSN titles, homebrew and PlayStation 1 titles.
- **Any input to any button.** Map a button to another button.
- **2 buttons simulpressed.** Map one button to press two other buttons simultaneously (`Circle + Square`).
- **Chords pressed in order.** Map one button to two presses in a row (`Circle -> Square`). The delay between
  them is adjustable (18-300 ms, default 66 ms). The first button will be held while the second button is pressed.
- **Analog stick directions as inputs.** Pushing the stick past an adjustable threshold can press a button
  instead of moving the stick, and a button can push the stick fully in a direction.
- **System buttons as inputs.** Vol +, Vol -, Note and Screen can be mapped to game buttons or the stick. While
  that game runs, a mapped system button stops doing its usual job (volume, brightness...), except while the
  Home menu is open, where it works normally.
- **Switch remappings in game.** Give a game a switch button, or a combo of up to 3 buttons, and holding it
  moves to that game's next remapping. A notice in the top-left corner shows which one is in use, e.g.
  "Remapper: Boss fight (2/3)". The hold time is adjustable (0-2 s; 0 switches at once). The buttons still
  reach the game until the whole combo is down. Switching in game doesn't change which remapping the game
  starts with. PS1 titles don't show the notice.
- **The UMD drive.** The app lists the disc in the UMD drive at the top of the game list with a "UMD" tag. It
  never spins up the drive if "Disable UMD Drive" is on in ARK's settings.

## Requirements

- A PSP running ARK-4 or ARK-5.

  > **Note:** Remapper is developed and tested on ARK-4. Initial development and hardware testing has been 
  done on a PSP-1001, but it should support any model. ARK-5 support has been checked against ARK-5's source
  code but hasn't been tested on a console yet. If you use ARK-5, please report whether it works.
- PPSSPP and other emulators can't run kernel plugins, so Remapper needs a real PSP.

## Installation

1. Download a release, or build it yourself (see [Building](#building)).
2. Copy the contents of `dist/` to the root of the memory stick, so that you have:
   - `SEPLUGINS/remapper.prx`
   - `PSP/GAME/REMAPPER/EBOOT.PBP`
3. Add these lines to `SEPLUGINS/PLUGINS.TXT`. Create the file if it doesn't exist.

   ```
   game, ms0:/SEPLUGINS/remapper.prx, on
   pops, ms0:/SEPLUGINS/remapper.prx, on
   ```

   - The `game` line covers PSP games, UMDs, PSN titles and homebrew. The `pops` line covers PS1 titles.
   - On a PSP Go with Remapper on internal storage, use `ef0:` instead of `ms0:`.
   - Don't add a `vsh` line: Remapper never acts in the XMB.
4. Restart the console, or reset VSH, so that ARK loads the plugin.

The app warns you if `remapper.prx` is missing from `PLUGINS.TXT` or turned off there.

## Usage

1. Open **Remapper** from the Game menu. It lists the games it finds in `ISO/` and `PSP/GAME/` on the memory
   stick and on the PSP Go's internal storage, plus the disc in the UMD drive.
2. Choose a game to see its remappings, then choose an action:

   | Button | Action |
   |---|---|
   | Accept | Use the selected remapping |
   | Triangle | Edit it |
   | Square | Delete it |
   | Select | Rename it |

   Choose **+ New remapping...** to create one, or **No remapping** to turn remapping off for that game.
   Choose **In-game switching** to set the button or combo that switches between the game's remappings while
   you play: press Accept on "Switch button", then press 1 to 3 buttons together and release. Set the hold
   time with Left/Right. Changes are saved when you leave with Back.
3. In the editor, the left column lists each input and the right column shows what the game sees when you
   press it.
   - **Set a mapping:** select an input and press Accept, then press the button or buttons it should become.
     - Press two buttons together for a simultaneous chord.
     - Press one, then the other, for a chord pressed in order.
     - The mapping is set once you release everything.
   - **Other editor buttons:**
     - Triangle maps the input to nothing.
     - Square resets the input to its default.
     - Select resets every input.
     - Start saves.
   - **Page 2** (switch pages with L/R) holds the stick threshold and chord delay sliders.
4. Start the game. The remapping in use applies straight away.

## Configuration files

The app writes everything for you, but the files are plain text and can be edited by hand. They're in
`SEPLUGINS/remapper/` on the memory stick (or on internal storage on a PSP Go).

- **`titles.txt`** records which remapping each game uses: `<game> = <remapping name>`.
  - A PSP or PS1 game is identified by its disc ID, e.g. `ULUS10041`.
  - Homebrew is identified by its folder, e.g. `PSP/GAME/MYAPP`.
- **`profiles/<game>/<name>.txt`** holds one remapping, one line per input. In the game's folder name, `/` is
  replaced by `_`.

  ```
  Cross = Circle
  Circle = Cross
  Triangle = R > Circle
  Square = L + R
  StickUp = Up
  VolUp = Start
  Note = None
  StickThreshold = 0.30
  ChordDelay = 66
  ```

  - Inputs that aren't listed keep their normal function.
  - `A + B` presses both buttons at once. `A > B` presses A, then B after `ChordDelay` milliseconds.
  - `None` disables the input.
  - Input names: `Up`, `Down`, `Left`, `Right`, `Triangle`, `Circle`, `Cross`, `Square`, `L`, `R`, `Start`,
    `Select`, `StickUp`, `StickDown`, `StickLeft`, `StickRight`, `VolUp`, `VolDown`, `Note`, `Screen`.
  - `StickThreshold` is how far the stick must be pushed for a `Stick` input to count: 0 is the centre, 1 is the
    edge, and the default is 0.20.

- **`profiles/<game>/settings.ini`** holds the game's in-game switching setting:

  ```
  SwitchButton = R + Screen
  SwitchHold = 1.0
  ```

  - `SwitchButton` is 1 to 3 buttons (not stick directions) joined with `+`, or `None`.
  - `SwitchHold` is how long to hold them, in seconds (0.0-2.0). Let go sooner, and the game gets them as a
    short press. With 0 the switch happens as soon as all are down.
  - Remappings are switched in name order, wrapping around after the last.
  - A system button in the combo stops doing its usual job in that game, except in the Home menu.

Every time a game starts, the plugin writes `SEPLUGINS/remapper/log.txt`, which helps when something doesn't
work as expected.

## Building

You need the [pspdev](https://github.com/pspdev/pspdev) toolchain on your `PATH`. Remapper is built with
v20241201.

```
make          # builds both parts into dist/
make clean
make test     # runs the unit tests for the shared remap code (needs a native gcc)
```

- `build.sh` wraps `make` with the toolchain paths for a WSL setup.
- On Windows, `build.ps1` runs `build.sh` inside WSL.

| Folder | Contents |
|---|---|
| `plugin/` | The kernel plugin (`remapper.prx`) |
| `app/` | The configuration app (`EBOOT.PBP`) |
| `common/` | The button table, file parsing and remap logic used by both |
| `tests/` | Unit tests for `common/` |
| `deploy/` | An example `PLUGINS.TXT` |

The app's icon is `app/ICON0.png` (144x80).

## License

MIT. See [LICENSE](LICENSE).
