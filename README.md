# Doom on Galaxy Fit3

This is the DoomGeneric port for Galaxy Fit3 **SM-R390** running the
combined App Hub firmware based on **R390XXU0AZA3**. This repository
starts with **v8**, which uses nine enlarged touchscreen buttons.

## Install

Use a compatible IWAD, such as the Doom shareware IWAD. The installer
expects it on the band at `/user/apps/doom.wad`. Install the launcher
`fitdoom.f3a` if needed, then send `fitdoom.f3d` from the Android installer.
Enable **Allow replacement** if an engine module is already installed.

Open **App Hub → My apps → Doom Engine**. Tap **Check WAD**, **Check game RAM**,
**Reserve game RAM**, then **Start engine**.

## Build

Install Python 3 and Arm GNU Toolchain 14.3.Rel1 for `arm-none-eabi`.
Set `ARM_GNU_BIN` to the toolchain's `bin` directory.

```sh
export ARM_GNU_BIN=/path/to/arm-gnu-toolchain/bin
python3 build-engine.py
python3 build-launcher.py
```

The commands produce `build/fitdoom.f3d` and `build/fitdoom.f3a`.

## License

The port and launcher are GPL-2.0-or-later. See the DoomGeneric license
and copyright notices in the [upstream source](doomgeneric/).
Obtain your IWAD separately. Samsung firmware and game data are not
included.
