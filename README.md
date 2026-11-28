# Doom on Galaxy Fit3

This is the DoomGeneric port for Galaxy Fit3 **SM-R390** running the
combined App Hub firmware based on **R390XXU0AZA3**. This repository
starts with **v8**, which uses nine enlarged touchscreen buttons.

## Install

Download **Fit3 App Installer 1.7** and `fitdoom-v11.f3x` from the
[latest GitHub release](https://github.com/Gustavoppw/fit3-doom/releases/latest).
Use the installer to send the `.f3x` and a compatible IWAD, such as the
Doom shareware IWAD. The installer stores the IWAD at `/user/apps/doom.wad`.
Open the installed **Doom Engine** version directly from **App Hub**.

Tap **Check WAD**, **Check game RAM**, **Reserve game RAM**, then **Start
engine**. The `.f3x` contains the loader and engine in one App Hub slot.
The watch needs the combined AZA3 App Hub firmware and its Bluetooth app
transfer support.

In v11, **OK** is at the top left and **Forward** is at the top center.
To save, open **Menu → Save Game**, choose one of **Save 1–Save 6**,
then press **OK** again to confirm. Open **Menu → Load Game** to resume.
The slots are stored on the band and are available after reopening Doom.
Keep the same IWAD installed to use its saves.

Fit3 App Installer 1.7 or later puts newer Doom packages in the existing
App Hub slot. Close Doom on the band before installing the update.

## Build

Install Python 3 and Arm GNU Toolchain 14.3.Rel1 for `arm-none-eabi`.
Set `ARM_GNU_BIN` to the toolchain's `bin` directory.

```sh
export ARM_GNU_BIN=/path/to/arm-gnu-toolchain/bin
python3 build-engine.py
python3 build-launcher.py
```

The commands produce `build/fitdoom.f3d` and `build/fitdoom.f3a`.

For the single-file package, install NumPy, Pillow, and DejaVu Sans Mono.
Clone [fit3-toolkit](https://github.com/yksen/fit3-toolkit) at
`c9ecea8a3278553c3e768d648dc090fc4725de4f`, then run from this repository:

```sh
PATH="$ARM_GNU_BIN:$PATH" python3 build-f3x.py /path/to/fit3-toolkit --version 11
```

This produces `build/fitdoom.f3x`. The App Hub loads a small launcher that
streams the embedded engine from the remainder of the same file. Use
Installer 1.5 or later for this extended package.
Increase `--version` for a new Doom release so the installer can recognize the upgrade.

## License

The port and launcher are GPL-2.0-or-later. See the DoomGeneric license
and copyright notices in the [upstream source](doomgeneric/).
The `.f3x` bridge is GPL-3.0-or-later and uses Apache-2.0 Fit3 toolkit
helpers and a bitmap derived from DejaVu Sans Mono. See [f3x](f3x/).
Obtain your IWAD separately. Samsung firmware and game data are not
included.
