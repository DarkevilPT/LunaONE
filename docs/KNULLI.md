# LunaONE on KNULLI handhelds (experimental)

LunaONE runs on [KNULLI](https://knulli.org) handhelds built on the Allwinner H700, first of all the Anbernic RG35XX Plus. It shows the library of the Google TV version in full screen, driven by the built-in controls, and plays games in 720p at 30 frames a second.

This version is experimental. It was built without the handheld and its drawing checked in a virtual machine. On 2026-12-02 the project's author ran it on an RG35XX Plus and reported that it works.

## Install

1. Extract `LunaONE-V…-KNULLI-aarch64.zip`. It holds `LunaONE.sh`, a `lunaone` folder and an `images` folder.
2. Copy all three into the `roms/ports` folder of the SD card, which is `/userdata/roms/ports` on the handheld. Use a card reader, or KNULLI's network share. If `roms/ports/images` already exists, merge the folders.
3. On the handheld, update the games list. **LunaONE** then appears under **Ports**.

In the Ports list, LunaONE shows its logo (`images/LunaONE-image.png`) and the description *Custom Amazon Luna cloud gaming client.*:
- Each time it starts, `LunaONE.sh` runs `lunaone/gamelist.py`. The script writes LunaONE's entry in `gamelist.xml` (name, description, picture) and changes no other entry; it leaves an unreadable list alone.
- EmulationStation keeps its own copy of the list. When it reloads the list after a game, it first saves its own LunaONE entry (the play count changed), without the picture. So a few seconds after the game, `LunaONE.sh` writes the entry, asks KNULLI to reload, writes it again and reloads once more. EmulationStation then reads the entry with its picture and keeps it. The script stops once a reload leaves the entry in place (at most four rounds).
- `lunaone/gamelist.log` records each step. If the picture still does not show, send that file.

KNULLI from 2024 on is needed: the program asks for glibc 2.36 or later.

## Use

| Where | Buttons |
| --- | --- |
| Library | D-pad to move, A to choose, B to go back, START for the menu |
| Library | SELECT + START pressed briefly: search with the purple keyboard (START searches, SELECT closes) |
| Library | MENU, or SELECT + START held for 5 seconds: back to KNULLI |
| Sign-in | Choose the country, then **Create a code**. Scan the QR code with a phone and confirm the code on Amazon's page. |
| Launch screen | B cancels |
| Game | L1 + R1 + SELECT: technical info (FPS, bitrate, connection, battery) on or off |
| Game | SELECT + START pressed briefly: the on-screen keyboard |
| Game | MENU, or SELECT + START held for 5 seconds: back to the library |

The handheld has no sticks. **Settings › Controller › D-pad as left stick** makes the D-pad push the game's left stick, diagonals included. Since V1.8, three more rows of **Settings › Controller** help in game, all off by default: **SELECT + A / B / X / Y** push the right stick toward the button's place (X up, B down, Y left, A right on the RG35XX Plus; two buttons side by side make a diagonal), **SELECT + L1 / R1** click the left or right stick (L3 / R3), and **SELECT + D-pad** sends the real D-pad while the D-pad is the left stick. SELECT alone still reaches the game; SELECT + START stays the keyboard, and L1 + R1 + SELECT the info.

Since V1.6, the on-screen keyboard (SELECT + START since V1.7) is resized with L2 / R2 and faded with L1 / R1, each pressed alone (40 % to 100 % and 20 % to 100 %). The **@#&** key (or L3, on handhelds with sticks) shows the symbols, and SELECT closes it. **Settings › Controller** keeps its size, opacity and place.

Since V1.4, a USB keyboard and mouse plugged into the handheld also play in game, as on a computer. **Settings › Controller › Keyboard in game › Automatic** gives real keys and the mouse to the games that accept them, and makes them a controller in the others (arrows or W A S D move, Space is A, the mouse is the right stick after a click; full table in [DESKTOP.md](DESKTOP.md#keyboard-and-mouse-in-game)). The pointer is captured when the game asks for it. Otherwise it is the game's own pointer, but only when no controller is in use: the handheld's built-in controls count as one, so on the handheld itself the pointer stays hidden and the mouse works without it. Space + Esc or Ctrl + Alt + Shift + Q leaves the game, and Ctrl + Alt + Shift + Z frees the mouse. Esc alone now goes to the game; on the launch screen it still cancels.

On its first start, LunaONE chooses the **Low** quality profile: Baseline, 720p, 30 frames a second, 5 Mbit/s. That stream is the lightest for the H700 to decode. **Settings › Quality profile** can change it.

**Settings › Advanced settings › Video optimization** has two switches, both **on by default** since V1.5:
- **Deblocking filter** reduces visual compression artifacts: the blocks that can stay on the picture, even when nothing moves.
- **Low latency mode** decodes each picture as soon as it arrives.

On most handhelds they make the picture cleaner and smoother. If the game stutters, turn the deblocking filter off first in **Settings › Advanced settings**: it is the one that costs the most. Settings saved by V1.4 or before switch to the new defaults once. Thanks to **Kronos256**, who found this combination on a ROCKNIX RGB30 (RK3566) and suggested these settings.

## When something goes wrong

LunaONE writes two logs in its folder on the SD card:
- `lunaone/lunaone.log`: what the program prints;
- `lunaone/data/runtime.log`: its journal, with the display, the renderer, the controllers SDL sees and the stream's counters.

The sign-in and the settings are also in `lunaone/data`. Do not share that folder: it holds the Amazon sign-in.

## How it works

- **Display.** The library is drawn in software into a picture (`app/knulli/canvas.cpp`), with stb_truetype for the text and stb_image for the covers. SDL shows that picture, so no particular graphics driver is needed.
- **Video.** The H.264 stream is decoded in software by a small static FFmpeg, on three threads. Unless **Deblocking filter** is on, it skips the deblocking filter. SDL shows the YUV picture scaled to the screen.
- **Environment variables.** When set, they take precedence over the settings.
  - `LUNAONE_DEBLOCK=1` keeps the deblocking filter (`0` skips it).
  - `LUNAONE_LOW_DELAY=1` decodes with slice threads only, for less latency (`0` uses frame threads).
  - `LUNAONE_DECODE_THREADS=n` sets the number of decoder threads.
- **Libraries.** SDL2 and libcurl come from KNULLI. FFmpeg, Opus, Mbed TLS, the C++ library and the fonts ship with LunaONE.
- **Controls.** KNULLI usually gives SDL a mapping for the built-in controls. When it does not, `LunaONE.sh` asks PortMaster, if it is installed. Failing that, LunaONE builds a mapping from EmulationStation's `es_input.cfg`, as KNULLI does for its emulators. If A and B end up swapped, use **Settings › Controller › Swap A/B**.
- **Data folder.** KNULLI runs as root from an SD card that may be exFAT, so the KNULLI build accepts a data folder that the file system cannot make private.

## Build

The archive is built natively on Debian 12 arm64: glibc 2.36, GCC 12, and the SDL2 2.26 and libcurl headers.
1. Install the packages:

   ```sh
   sudo apt-get install build-essential cmake ninja-build pkg-config libsdl2-dev libcurl4-openssl-dev \
     fonts-dejavu-core zip
   ```

2. Build a small static FFmpeg from Debian's source package (`apt-get source ffmpeg`), keeping only the H.264 decoder:

   ```sh
   ./configure --prefix=$HOME/ffmpeg-static --enable-static --disable-shared --enable-pic --disable-programs \
     --disable-doc --disable-debug --disable-everything --enable-decoder=h264 --enable-parser=h264 \
     --disable-avdevice --disable-avformat --disable-avfilter --disable-swresample --disable-postproc \
     --disable-network --disable-autodetect
   make -j6 && make install
   ```

3. Build LunaONE:

   ```sh
   cmake -S . -B build-knulli -G Ninja -DCMAKE_BUILD_TYPE=Release -DLUNACORE_BUILD_KNULLI_APP=ON \
     -DLUNAONE_FFMPEG_PREFIX=$HOME/ffmpeg-static
   cmake --build build-knulli
   ```

4. Pack the archive. It holds `LunaONE.sh`, plus a `lunaone` folder with:
   - the stripped `LunaONE` program;
   - `LunaONE.png`;
   - `DejaVuSans.ttf`, `DejaVuSans-Bold.ttf` and `DejaVuSansMono.ttf` in `fonts/`;
   - the licenses.

To check the drawing without a handheld, run `SDL_VIDEODRIVER=offscreen LUNAONE_SNAPSHOT=shot.bmp ./LunaONE`. It saves the 640 × 480 screen after 8 seconds. `LUNAONE_SNAPSHOT_DEMO=1` adds demo covers, and `LUNAONE_SNAPSHOT_KEYS=right,down` presses keys first.
