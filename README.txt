Corresponding source for the Fit3 Doom Engine module and launcher.

Prerequisites
Python 3 and Arm GNU Toolchain 14.3.Rel1 for arm-none-eabi.

Point ARM_GNU_BIN to the toolchain's bin directory, then run:
    python3 build-engine.py
    python3 build-launcher.py

The resulting build/fitdoom.f3a and build/fitdoom.f3d are the launcher
and native engine module. No WAD or proprietary firmware files are
included. The port and launcher are GPL-2.0-or-later. See the engine's
license in doomgeneric/LICENSE and notices in upstream sources.
