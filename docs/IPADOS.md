# LunaONE on iPhone and iPad

LunaONE for iPhone and iPad shows the same sign-in and library screen as Google TV, Windows, Linux and the Mac. That screen is `ui/library_scene`, drawn with Core Graphics by `app/ipados/scene_controller.mm` and sized to fit the window. Playback uses UIKit. The same C++ engine handles the device-code flow, Luna catalog and jobs, WebRTC, and controller encoding. The iPad build uses an ephemeral URLSession for HTTPS and the Apple SDK's TLS trust store. The video, audio and Extended Gamepad adapters are shared with macOS.

The iPad registers as its own Amazon device. The session file lives in the app's private Application Support directory, which is excluded from backups.

## Build and install locally

LunaONE targets iOS and iPadOS 17 or later. Open the LunaCore folder in VS Code and use Xcode for compilation, automatic development signing and device deployment. Use your Apple Development team ID in the device preset.

```sh
cmake --preset ipados -DLUNACORE_APPLE_TEAM_ID=YOUR_TEAM_ID
open build/ipados/LunaONE.xcodeproj
```

Choose the `LunaONE-iOS` scheme and your paired iPad as the destination in Xcode. Enable Developer Mode on the iPad and run the scheme to install the app. The Run action uses `RelWithDebInfo` to optimize the stream while preserving debug symbols. The bundle ID defaults to `app.lunacore.ipados` and can be overridden with `LUNACORE_IPADOS_BUNDLE_ID`. [Xcode device builds and signing](https://developer.apple.com/documentation/xcode/building-and-running-an-app) · [Apple Developer Mode instructions](https://developer.apple.com/documentation/xcode/enabling-developer-mode-on-a-device)

For the simulator on an Apple Silicon Mac:

```sh
cmake --preset ipados-simulator
cmake --build --preset ipados-simulator
```

## Apple Watch mirror

On an iPhone paired with an Apple Watch, LunaONE shows the game on the watch. The iPhone streams and decodes the game as usual and sends the watch a small JPEG of the picture, about eight times a second, each one once the watch has shown the previous one. The watch's buttons join the controller connected to the iPhone, if any:

| On the watch | In the game |
| --- | --- |
| **A** and **B** on screen | A and B, held as long as your finger stays on them |
| Digital Crown | D-pad up and down |
| Long press on the picture | Menu (Start) |

watchOS gives apps no hardware video decoder, restricts the network connections a stream needs and accepts no gamepad, so the game itself always runs on the iPhone.

The watch app is a SwiftUI target embedded in the iPhone app. It needs the iOS and watchOS platforms in Xcode (Xcode › Settings › Components), and the same Apple Development team as the iPhone app:

```sh
cmake --preset ipados -DLUNACORE_APPLE_TEAM_ID=YOUR_TEAM_ID -DLUNACORE_BUILD_WATCH_APP=ON
open build/ipados/LunaONE.xcodeproj
```

Run the `LunaONE-iOS` scheme on the iPhone: the watch app installs with it on the paired watch. Its bundle ID is the iPhone app's followed by `.watchkitapp`. Open LunaONE on the watch, then start a game on the iPhone.

## Video optimization and sensitivity (V1.5)

**Settings › Advanced settings › Video optimization** has two switches, both on by default:
- **Deblocking filter**: the video chip always applies H.264's own filter. This setting adds a pass on the GPU (Metal), which turns the small steps left at the edges of flat 8 × 8 blocks into ramps and leaves real edges and textures alone. The picture is then drawn by Metal instead of AVFoundation. If Metal keeps failing, LunaONE goes back to AVFoundation for the rest of the game (`metal_fallback` in the journal).
- **Low latency mode**: VideoToolbox decodes in real time.

**Settings › Controller › Stick sensitivity** scales the sticks sent to the game, the on-screen controller's included, from 25 % to 200 %. On iPhone, the interface is 20 % larger.

## On-screen keyboard and editor (V1.6)

The purple keyboard (View + Menu, or « ABC »; in the library, View + Menu opens the search with it) can be resized from 40 % to 100 % and faded from 20 % to 100 %: with the **−** and **+** beside its line of text, or LT / RT (size) and LB / RB (opacity) pressed alone. Holding its line of text or its edge for 3 seconds lets a finger drag it anywhere. Several fingers type at once, each on the key it lands on, or on the nearest one. L3 or « @#& » shows the symbols, View closes it. Settings › Controller › "Taille du clavier virtuel", "Opacité du clavier virtuel" and "Position du clavier virtuel" keep these choices.

The on-screen controller's editor is a card, drawn by the shared `PaintTouchPad` through Core Graphics (`app/apple/core_graphics_canvas.hpp`): a size slider and an opacity slider with − and +, Reset or Hide, and Done. The selected control has a purple halo. The card's own − and + (« Cette fenêtre ») make it smaller or fainter, and holding it for 3 seconds moves it. A display link animates it while the editor is open.

## Updates

**Check for updates** tells whether GitHub has a newer version. An iPhone or iPad app must be signed again for each device, so LunaONE cannot install it itself: download the new IPA from GitHub and install it with AltStore or Sideloadly.

## Test a game

Select your Amazon market and create a code. Scan the QR code from another device or use the Amazon button on the same device, then enter the displayed code. The screen is drawn for landscape: an iPhone stays on its side, and an iPad turns freely, with the screen centred when it is upright. The content keeps clear of the iPhone's notch. The sign-in screen sits in the library's frame, as on Google TV. Tap a game to select it, then tap it again (or Play) to start the native stream. Drag the covers sideways to browse. The library shows ten games at a time:
- "10 suivants" and "10 précédents" bring the next or previous ten;
- pulling the row past its last cover does the same. The search opens with an on-screen keyboard. A hardware keyboard and a controller also drive the screen.

Since V1.2, a USB or Bluetooth keyboard also plays in game, as a controller: arrows or Z Q S D (W A S D) move the left stick, Space is A, Esc B, X and Y their buttons, Enter Menu and Tab View (full table in [DESKTOP.md](DESKTOP.md#keyboard-and-mouse-in-game)). Space + Esc leaves the game. A controller in hand keeps priority.

During a game without a controller, an on-screen controller is laid out like an Xbox controller. It has two sticks, the D-pad, A B X Y, LB/RB/LT/RT, LS/RS, View and Menu. A small button at the top centre shows or hides it for the current game. Settings › Controller › "Manette tactile" turns it off entirely: then nothing of it shows, not even that button. On a phone held upright, View and Menu sit between the D-pad and A B X Y, so that no two controls touch. Settings › Controller sets its opacity, from 5 % to 100 %, and its size, from 20 % to 140 %. On an iPad its controls stay thumb-sized (a unit of 3.3 points instead of 4.2). Holding the show/hide button for 0.6 s opens the editor: drag a control to move it, resize it with − and + or two fingers, hide it or show it again, and change the size and opacity of the whole controller. A, B, X and Y are four separate controls there; a layout saved before V1.3, where they moved together, gives each button the place and size it had. Beside show/hide, a tap on « ABC » opens or closes the on-screen keyboard, and holding it opens the editor too. In the editor, show/hide and « ABC » move and resize like the controls; selected, the opacity slider sets their own opacity, from 0 % (out of sight, still answering a tap) to 100 %, 60 % by default. Settings › Controller › "Opacité du bouton Manette" sets the same opacity for show/hide. "Bouton du clavier virtuel" hides « ABC » entirely, and View + Menu still opens and closes the keyboard. LB + RB + View shows or hides the stream's info; View + Menu held 5 seconds leaves the game. Since V1.8, **Settings › Controller › Buttons and sticks** has three combinations with View (Share on PlayStation, − on Nintendo) for controllers without sticks, off by default and active in game only: **View + A / B / X / Y** push the right stick toward the button's place (top up, bottom down, two side by side a diagonal), **View + LB / RB** click the left or right stick (L3 / R3), and **View + D-pad** sends the real D-pad while **D-pad as left stick** is on. A button pressed with View keeps that job until it is let go. View alone still reaches the game, as a short tap once let go or as it is when held longer than 0.4 s or joined by another button; View + Menu and LB + RB + View stay LunaONE's shortcuts. They work with a Bluetooth controller and with the on-screen controller's View (`app/src/input/select_combos.hpp`). Done saves the layout, one per orientation, in the settings; Reset, or Settings › Controller › "Disposition de la manette tactile" › D’origine, restores the original one. The left stick's centre is where the thumb lands, and a short push already walks. A connected controller hides the on-screen one. Pair a Bluetooth gamepad from iPad settings to control the game. Use the close button to return to the catalog. The Xcode console reports picture and input counts when playback ends.

## LunaCore validation on 2026-11-19

| Check | Result |
| --- | --- |
| iPad simulator | The Xcode build compiled, installed and displayed the native Amazon sign-in screen on an iPad Pro 11-inch simulator. |
| Physical iPad binary | Xcode compiled and linked the unsigned arm64 iPadOS build. |
| Apple HTTPS adapter | A live macOS test with the same URLSession adapter and a signed-in Luna account fetched 100 catalog entries across 12 shelves. |
| macOS regression | All eight CTest suites passed after the Apple media code was shared. |
| iPad Pro connection | Xcode paired the iPad Pro with Developer Mode enabled and recognized it as an iPadOS 26.6.1 destination. |
| Development signature | Xcode used an automatically managed development profile for `app.lunacore.ipados`. The signed build passed `codesign --verify --strict`. |
| Physical iPad installation | CoreDevice installed an early LunaCore build and confirmed it in the iPad's app list. |
| Physical iPad launch | The developer opened LunaCore on the iPad Pro and confirmed that the Amazon sign-in screen appeared. |
| Amazon device code on iPad | The first build crashed while reading the HTTPS response. Xcode rebuilt the client with ARC enabled. Amazon returned HTTP 200 after reinstalling, and the developer confirmed that LunaCore displayed a code. |
| Amazon sign-in and catalog on iPad | Amazon accepted the device registration. LunaCore retrieved 99 catalog entries across 12 shelves, and the developer confirmed that the catalog appeared on the physical iPad. |
| Initial iPad streaming test | Sonic responded to the controller. The developer reported stuttering video and an audio cutout. The app counted 5,502 presented frames, 7,280 recycled audio buffers, and 24 input changes. |
| macOS audio recovery | The updated shared Audio Queue resumed processing after an injected 300 ms pause. It recycled 36 buffers with decoded audio after resumption and dropped zero packets when the test submitted Opus packets 20 ms apart. |
| Optimized iPad build before the display change | The app presented 3,523 frames in 68.6 seconds (51.4 fps) and decoded 4,085 frames with hardware VideoToolbox. |
| iPad Sonic test with display on decode | The developer confirmed smooth video and continuous sound. In 72.1 seconds, the app presented 4,273 of 4,274 decoded frames (59.3 fps), recorded 515 input changes, and measured 17 ms of transport RTT at the end of playback. |

The final test used hardware VideoToolbox and the connected controller. The audio queue recorded 45 ten-millisecond buffers that needed some silence and 23 incoming audio packets that exceeded available buffer capacity. The developer heard no interruption in that test. Stability over longer sessions remains unmeasured.

### Catalog and streaming follow-up

The iPad shows the initial shelves while the engine explores linked collections. Search combines local matches with the Luna search results page. Catalog requests stop being scheduled when a game opens.

The NXNow notes describe short decode queues, burst handling and packet recovery. The iPad player decodes synchronously on its own worker and holds up to ten compressed units through a burst. It requests a keyframe if it must discard a backlog. The stream log includes frame gaps over 50 ms, waiting for keyframes, and non-silent decoded audio packets.

The stream uses the LunaNX 3.1 720p60 display request. If video is absent after opening the control channel, LunaCore resends the request up to three times. The Apple transport uses the compiler byte-order macros for RTP and RTCP headers. The old RTP layout misread the H.264 payload type as 112. The canonical packet now reads as RTP version 2, payload type 96, with its marker bit set.

Closing a game with × asks Luna to end that session or cancel that pending launch. The request uses the identifier returned for the current game. The app also reports the service's response when a profile is already playing or a title requires an offer or save slot.

| Check | Result |
| --- | --- |
| Live Luna catalog using the macOS engine | 52 distinct titles from initial shelves and 50 additional titles from 63 linked pages. |
| Live Luna search | Found Alan Wake 2, Kingdom Come: Deliverance II, and seven Fortnite entries. |
| Live launch data | Luna returned a launch action for Alan Wake 2 and Kingdom Come: Deliverance II. The Fortnite product page returned an offer action for this account. |
| Live game switch in the macOS engine | Kingdom Come: Deliverance II reached 461 decoded frames. Luna accepted the explicit close, then Alan Wake 2 started and reached 771 decoded frames. |
| Live audio in the macOS engine | Kingdom Come's two startup samples produced 676 and 725 silent decoded packets. Alan Wake 2's last test produced 443 non-silent packets out of 764 decoded. |
| macOS build and tests | The native macOS client built successfully and all eight CTest suites passed, including search cancellation, launch-action fallback, and current-session closure fixtures. |
| Expanded catalog on the physical iPad | LunaCore displayed 102 distinct games, including 47 found by exploring 66 linked pages. |
| First iPad test after the catalog change | Kingdom Come produced audio and showed 423 frames. The image went black during the session even though 3,445 video units reached the decoder input. Alan Wake 2 produced audio and reached the no-image timeout with zero assembled video units. |
| VideoToolbox recovery test on the Mac | A 180-frame synthetic H.264 stream intentionally lost a frame. The decoder skipped 34 dependent frames, restarted on the next keyframe, and decoded all 145 remaining eligible frames in hardware with zero decode errors. |
| iPad decoder recovery build | Alan Wake 2 still timed out before the first picture. The app decoded audio and closed the abandoned Luna session. This test preceded the corrected RTP layout and display request. |
| RTP and RTCP header regression | All nine macOS CTest suites passed, including the canonical RTP and RTCP packet test. The same RTP fixture also compiled for iPadOS arm64. |
| iPad transport update | The user confirmed that the black screen was resolved. Two sessions presented 810 and 3,630 frames, with no decoder errors and active VideoToolbox hardware decoding. The longest measured frame gaps were 922 ms and 1,001 ms. |
| V0.3 sign-in screen | The iPhone and iPad app with the redesigned sign-in screen built for iOS 17 arm64 with Xcode. It has not been tried on a device or in a simulator yet. |
| Shared library screen | In the iOS 26.5 simulator, the sign-in, library, search keyboard and settings screens fit an iPhone 13 Pro on its side and an iPad Air 11-inch, landscape and portrait. |
