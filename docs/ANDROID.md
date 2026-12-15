# LunaONE Android and Google TV

The app targets ARM64 and 32-bit ARM devices running Android 8.0 or later. It uses the same C++ Amazon registration, catalog, search and WebRTC session code as the desktop clients. Android provides HTTPS, H.264 decoding to a SurfaceView and audio output. A paired or wired Android gamepad uses the existing Luna input encoder. Since V1.7, generic pads that send numbered buttons (BUTTON_1 to BUTTON_12, as many retro pads do) are read with the standard layout (Y, B, A, X, L1, R1, L2, R2, Select, Start, L3, R3), and a pad whose Select sends Back counts as Select: Select + Start opens the keyboard instead of leaving the game. Since V1.8, **Settings › Controller › Buttons and sticks** has three Select combinations for controllers without sticks, off by default and active in game only: **Select + A / B / X / Y** push the right stick toward the button's place (top up, bottom down, two side by side a diagonal), **Select + L1 / R1** click the left or right stick (L3 / R3), and **Select + D-pad** sends the real D-pad while **D-pad as left stick** is on. A button pressed with Select keeps that job until it is let go. Select alone still reaches the game, as a short tap once let go or as it is when held longer than 0.4 s or joined by another button; Select + Start and LB + RB + Select stay LunaONE's shortcuts. The code is `app/src/input/select_combos.hpp`, used by `LunaStreamSession::UpdateGamepad`, as on the other platforms.

## Build in VS Code

Install JDK 17, CMake 3.25 or later, Ninja and the Android SDK. Use SDK Platform 35, Build Tools 35.0.0, NDK 28.2.13676358 and Platform Tools for ADB. Set `JAVA_HOME` and `ANDROID_HOME` to those installations.

```sh
app/android/build-apk.sh
```

The script builds and signs `build/android/LunaONE-Android-GoogleTV.apk` with a local development key. It packages both `arm64-v8a` and `armeabi-v7a` and verifies the APK signature and alignment before producing the file.

Set `LUNACORE_ANDROID_NATIVE_DIR` to a local CMake build directory if the workspace is in a synced folder. The signed APK still goes to `build/android`.

## Test on an Android device

1. Install the APK and open **LunaONE**.
2. Choose the Amazon country, create a code and scan the QR to open the official Amazon page.
3. Return to the catalog, search for **Sonic** and tap its cover to launch.
4. Connect a gamepad and check movement, audio and video for at least 30 seconds.
5. Tap **Quitter** or press Back and check that the catalog returns and the next session can start.

## Test on Google TV

1. Install the same APK and open **LunaONE** from the TV launcher.
2. Use the remote's directional pad to select **Créer un code**. Scan the QR code displayed on the TV with a phone, then enter the Amazon code.
3. Navigate the cover carousel with the directional pad. Press OK on a title or move right to **Jouer**. The **Rechercher** field uses the TV keyboard.

A USB or Bluetooth keyboard and mouse also play in game. With **Keyboard in game › Automatic** (the default since V1.4), games that accept a keyboard and mouse get real keys and the mouse; the others get them as a controller: arrows or Z Q S D (W A S D) move the left stick, Space is A, Esc B, X and Y their buttons, Enter Menu and Tab View, and the mouse is the right stick after a click (full table in [DESKTOP.md](DESKTOP.md#keyboard-and-mouse-in-game)). When the game asks for a captured mouse, Android's pointer capture hides the pointer and sends only movements. A right click or the mouse's back button stays in the game instead of acting as Back. A free mouse shows the game's own pointer, as Luna's web client does; no pointer shows while a controller is connected or the on-screen controller is shown, but the mouse still works. Space + Esc leaves the game. A controller in hand keeps priority.
4. Check that Sonic plays with video and audio and responds to the controller. Press Back or select **Quitter**. The previous catalog selection should regain focus.

The TV layout can also be opened on a connected Android test instance through its launcher alias.

```sh
adb shell am start -a android.intent.action.MAIN \
  -c android.intent.category.LEANBACK_LAUNCHER -n app.lunacore.android/.TvLauncher
```

## LunaCore validation on 2026-11-19

The ARM64 native library built with NDK r28c. The APK signature, Java-to-native entry points and 16 KB alignment were verified. A JVM smoke test confirmed that the Android HTTPS client rejects cleartext and URLs containing user information. The nine macOS regression tests passed.

The user confirmed that LunaCore opened and launched a game in the local ARM64 BlueStacks instance running Android 13. Playback on a physical Android device, sustained performance and Bluetooth or USB controller input still need dedicated tests.

Google TV 0.2 compiled for both ARM ABIs and uses the same signing certificate as Android 0.1. The APK signature, ZIP alignment, launcher alias, banner and icon were verified.

The 0.3 APK (version code 12) compiled for both ARM ABIs with the redesigned sign-in screen, and keeps the certificate of 0.1 and 0.2, so it installs over them.

The 0.4 APK (version code 13) adds in-app updates and keeps the same certificate.

The APK installed through ADB on a physical Smart TV Pro running Android 14 with an `armeabi-v7a` userspace. The TV launcher resolved `TvLauncher`, the app cold-started, and the initial focus landed on **Créer un code**. Amazon accepted device registration, and the TV loaded Luna catalog pages.

A first live session decoded 1,512 video frames and received 1,565 audio packets. Luna accepted the session termination. The second Sonic session decoded 16,586 frames, received 14,276 audio packets and recorded 932 changes in Xbox controller state. The user confirmed picture, sound, controller response and return to the catalog with the TV remote.

The user also confirmed a successful play test of Star Wars Racer on the Google TV.

## Sign-in screen on a TV

On a TV, the sign-in screen is laid out on a 960 × 540 dp page that `FitFrame` scales to fit, centred, inside the TV's safe area: 5 % of each edge stays clear, as Android TV recommends for sets that crop their edges (overscan). The page keeps its proportions whatever the TV's resolution, density or font size, and no longer leaves the picture on the sides. It sits in the library's frame, as on Google TV:
- the library's header, with the logo, the clock and connection, and Réglages;
- the menu, with Connexion selected;
- the section heading;
- below these, dark panels: the form on the left, and the three sign-in steps on the right, replaced by the QR code and the Amazon code once one is created.

Buttons follow the library's style: light like Jouer for the main one, dark otherwise. On a phone, the same panels are stacked and the page scrolls when it is taller than the screen.

The library shows ten games at a time. The "10 précédents" and "10 suivants" buttons beside the page number bring the previous or next ten; at either end the button stays, dimmed. Pulling the row of covers past its last cover also shows the next ten, and past its first cover the previous ten. The layout still needs a look on a physical TV.

## Updates

In **Settings › About**, select **Check for updates** or the version line. When GitHub has a newer release, the dialog offers **Install version V…**. LunaONE downloads the APK, checks its size and SHA-256 (GitHub's, or else the release's `SHA256SUMS.txt`), and opens Android's package installer on it through `UpdateProvider`, a read-only content provider for that one file. Android asks to confirm the update and, the first time, to allow LunaONE to install apps (`REQUEST_INSTALL_PACKAGES`). The APK is signed with the same key as before, so it installs over the old version and keeps the sign-in and settings; the installer's last screen opens the new version.

## Updates from the app

Since V1.0, **Settings › About › Install version …** downloads the new APK from the GitHub release, checks its size and SHA-256, and opens Android's installer. GitHub answers a release download with a redirect to its file host (`release-assets.githubusercontent.com`). LunaONE's HTTPS client follows that redirect only for GET requests from github.com to a `*.githubusercontent.com` host on port 443, and drops the request's headers on the way. The 0.4 and 0.5 APKs did not follow it, so they cannot update themselves: install the current APK by hand once.

### Virtual gamepad and system bars (V1.1)

On a phone or tablet, the virtual gamepad has the editor of the iPhone: hold its show/hide button to move, resize or hide each control and to change the size (20 % to 140 %) and opacity of the whole gamepad. Tablets (smallest width 600 dp or more) keep thumb-sized controls. The status bar and the navigation buttons stay hidden on every screen, not only in game; a swipe from the edge shows them for a moment over the app.

### On-screen keyboard and editor (V1.6)

The purple keyboard and the virtual gamepad's editor are drawn by the shared C++ painters (`PaintGameKeyboard`, `PaintTouchPad`). A recording canvas (`app/android/src/main/cpp/recording_canvas.hpp`) turns their shapes into a flat list of numbers and texts, which `CanvasReplay.java` draws with `android.graphics.Canvas`; text widths are measured in Java through JNI. The keyboard follows every finger (`nativeTouch`), and can be resized (40 % to 100 %), faded (20 % to 100 %) and moved by holding its line of text or its edge for 3 seconds. The editor is a card with size and opacity sliders, a purple halo on the selected control, and its own − and + (« Cette fenêtre »); held for 3 seconds, it moves.

### Low latency mode and sensitivity (V1.5)

**Settings › Advanced settings › Video optimization › Low latency mode** is on by default. It asks MediaCodec for low-latency decoding (Android 11's `low-latency` key, and the Qualcomm, Amlogic, Exynos, MediaTek and HiSilicon vendor keys). If the decoder refuses the request, it is configured again without these keys. Turn the mode off there if a TV shows a broken picture. Android's hardware decoders always apply their deblocking filter, so Android has no row for it.

**Settings › Controller › Stick sensitivity** and **Mouse sensitivity** go from 25 % to 200 % (100 % by default).
