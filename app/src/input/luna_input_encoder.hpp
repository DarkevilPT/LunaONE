// LunaNX-Origin: KazaR-RooT | urn:uuid:57e9877e-564c-4275-ae2a-a70f276bfbed | unit=b74696eb64e565800f79
// Project origin: https://github.com/kazar-root/LunaNX (third-party notices remain applicable).

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace lunanx::input
{

// Masque de boutons XInput (manette Xbox 360 / One) : c'est exactement le champ « boutons »
// des messages manette de Luna (capture navigateur : A = 0x1000, X = 0x4000…).
enum XInputButton : std::uint16_t
{
    kDpadUp = 0x0001,
    kDpadDown = 0x0002,
    kDpadLeft = 0x0004,
    kDpadRight = 0x0008,
    kStart = 0x0010,
    kBack = 0x0020,
    kLeftThumb = 0x0040,
    kRightThumb = 0x0080,
    kLeftShoulder = 0x0100,
    kRightShoulder = 0x0200,
    kGuide = 0x0400,
    kA = 0x1000,
    kB = 0x2000,
    kX = 0x4000,
    kY = 0x8000,
};

struct GamepadState
{
    std::uint16_t buttons = 0;
    std::uint8_t left_trigger = 0;
    std::uint8_t right_trigger = 0;
    std::int16_t left_x = 0;
    std::int16_t left_y = 0;   // positif = haut (convention XInput)
    std::int16_t right_x = 0;
    std::int16_t right_y = 0;

    bool operator==(const GamepadState& other) const
    {
        return buttons == other.buttons && left_trigger == other.left_trigger &&
               right_trigger == other.right_trigger && left_x == other.left_x &&
               left_y == other.left_y && right_x == other.right_x && right_y == other.right_y;
    }
    bool operator!=(const GamepadState& other) const { return !(*this == other); }
};

// Controller settings. Luna expects the Xbox layout (A at the bottom, B on the
// right, X on the left, Y at the top); the swaps suit controllers labelled
// the other way round, such as Nintendo's.
struct ControllerOptions
{
    bool swap_ab = false;
    bool swap_xy = false;
    bool invert_left_y = false;
    // The D-pad pushes the left stick instead, for handhelds without sticks.
    bool dpad_as_left_stick = false;
    // How far the sticks reach, in percent: 25 % to 200 %, held at the edge.
    int stick_percent = 100;
};

// LunaONE's own screens and keyboards follow the letters printed on the pad:
// on one labelled B A Y X (Nintendo's, an Anbernic's), the button marked A
// confirms and the one marked Y opens the settings, with no setting. The
// swaps still turn them round for such a pad taken for an Xbox one; in a game
// they apply as set.
constexpr ControllerOptions MenuButtons(bool nintendo_labels, bool swap_ab, bool swap_xy)
{
    ControllerOptions options;
    options.swap_ab = nintendo_labels || swap_ab;
    options.swap_xy = nintendo_labels || swap_xy;
    return options;
}

constexpr GamepadState ApplyControllerOptions(GamepadState state, ControllerOptions options)
{
    const auto swap = [&state](std::uint16_t first, std::uint16_t second) {
        const bool has_first = (state.buttons & first) != 0;
        const bool has_second = (state.buttons & second) != 0;
        state.buttons = static_cast<std::uint16_t>((state.buttons & ~(first | second)) |
                                                   (has_first ? second : 0) | (has_second ? first : 0));
    };
    if (options.swap_ab) swap(kA, kB);
    if (options.swap_xy) swap(kX, kY);
    if (options.invert_left_y)
        state.left_y = static_cast<std::int16_t>(state.left_y == -32768 ? 32767 : -state.left_y);
    if (options.stick_percent != 100)
    {
        const auto scale = [percent = options.stick_percent](std::int16_t value) {
            const long scaled = static_cast<long>(value) * percent / 100;
            return static_cast<std::int16_t>(scaled > 32767 ? 32767 : scaled < -32768 ? -32768 : scaled);
        };
        state.left_x = scale(state.left_x);
        state.left_y = scale(state.left_y);
        state.right_x = scale(state.right_x);
        state.right_y = scale(state.right_y);
    }
    if (options.dpad_as_left_stick)
    {
        const int x = ((state.buttons & kDpadRight) ? 1 : 0) - ((state.buttons & kDpadLeft) ? 1 : 0);
        const int y = ((state.buttons & kDpadUp) ? 1 : 0) - ((state.buttons & kDpadDown) ? 1 : 0);
        state.buttons = static_cast<std::uint16_t>(state.buttons & ~(kDpadUp | kDpadDown | kDpadLeft | kDpadRight));
        // Pushed all the way, diagonals as far as straight lines, unless the
        // stick itself is pushed further.
        const auto stick_x = static_cast<std::int16_t>(x * (y ? 23170 : 32767));
        const auto stick_y = static_cast<std::int16_t>(y * (x ? 23170 : 32767));
        const auto length = [](long a, long b) { return a * a + b * b; };
        if ((x || y) && length(stick_x, stick_y) >= length(state.left_x, state.left_y))
        {
            state.left_x = stick_x;
            state.left_y = stick_y;
        }
    }
    return state;
}

// The buttons pressed, as LunaONE's own screens read them: by the letters on
// the pad (MenuButtons), A confirming and B going back.
constexpr std::uint16_t MenuPressed(std::uint16_t buttons, ControllerOptions menu)
{
    GamepadState state;
    state.buttons = buttons;
    ControllerOptions swaps;
    swaps.swap_ab = menu.swap_ab;
    swaps.swap_xy = menu.swap_xy;
    return ApplyControllerOptions(state, swaps).buttons;
}

// Messages du data channel « inputChannel » (protobuf, relevé sur le client web) :
//   champ 104 = état manette { 2: séquence, 3: boutons XInput, 4/5: gâchettes,
//                              6/7: stick gauche X/Y, 8/9: stick droit X/Y,
//                              12: { 1: horodatage ms, 3: 4, 8: horodatage ms } }
//   Les axes vont de 0 à 65534 (32767 au repos), Y croissant vers le haut comme XInput.
//   champ 36 = message vide envoyé une fois à l'ouverture du canal.
// À confirmer : échelle des gâchettes (non capturées).
// Keyboard and mouse, as the Luna web client sends them (proto.dcv.input
// ClientMessage on the inputChannel):
//   100/101 = key down/up { 1: key as a browser's KeyboardEvent.key ("a",
//             "A", "Enter", "ArrowUp", "Shift"…), 2: location, 8: timing }
//   50/51   = mouse button press/release { 1: button, 8: timing }
//   35      = pointer motion { 3/4: relative x/y in pixels, 5/6: position in
//             percent of the picture, 8: timing }
//   60      = wheel { 1: axis (0 x, 1 y), 2: value, 120 per notch, positive
//             down or right, 8: timing }
//   36      = acknowledgement of a pointer mode the server asked to confirm
enum class KeyLocation : std::uint8_t { Standard = 0, Left = 1, Right = 2, Numpad = 3 };

// Buttons as the web client numbers them.
enum MouseButton : std::uint8_t
{
    kMouseLeft = 1,
    kMouseMiddle = 2,
    kMouseRight = 3,
    kMouseBack = 4,
    kMouseForward = 5,
};

constexpr int kWheelNotch = 120;

class LunaInputEncoder
{
  public:
    std::vector<std::uint8_t> EncodeGamepad(const GamepadState& state);
    static std::vector<std::uint8_t> EncodeInputReady();
    static std::vector<std::uint8_t> EncodeKey(const std::string& key, KeyLocation location, bool down);
    static std::vector<std::uint8_t> EncodeMouseButton(int button, bool down);
    static std::vector<std::uint8_t> EncodeMouseMotion(int dx, int dy, double x_percent, double y_percent);
    // axis 0 = horizontal, 1 = vertical.
    static std::vector<std::uint8_t> EncodeMouseWheel(int axis, int value);
    static std::vector<std::uint8_t> EncodePointerModeAck();
    // Asks the server again for a pointer image it named but never sent
    // (ClientMessage field 40, PointerRequireCursorImages, in ARGB).
    static std::vector<std::uint8_t> EncodeCursorImageRequest(std::uint64_t id);

    // Canaux créés par le client, dans l'ordre des identifiants SCTP 1 et 3.
    static const std::string& InputChannelLabel();
    static const std::string& ClientMessageChannelLabel();
    // Valeurs « requestedChannels » de la demande de session.
    static const std::vector<std::string>& RequestedChannels();

  private:
    std::uint32_t sequence_ = 0;
};

// The server's pointer mode (inputChannel ServerMessage field 35): in relative
// mode the game wants a captured mouse that only reports movements, as
// first-person games do; otherwise the cursor stays visible.
struct PointerMode
{
    bool relative = false;
    bool request_ack = false;
};
// Messages from the server start with a 16-byte header, as on the client
// message channel. False when `data` holds no pointer mode.
bool ParsePointerMode(const std::uint8_t* data, std::size_t size, PointerMode& out);

// The game's mouse pointer, which Luna does not draw in the picture: the
// server sends its image (ServerMessage field 40, PointerCursors) and the
// client shows it as the cursor while the mouse is free, as Luna's web client
// does with a CSS cursor.
struct CursorImage
{
    std::uint64_t id = 0;
    int width = 0, height = 0;
    int hotspot_x = 0, hotspot_y = 0;
    // Width × height pixels, R G B A, not premultiplied.
    std::vector<std::uint8_t> rgba;
    // Every pixel transparent: the game shows no pointer there.
    bool transparent = true;
};
struct PointerCursors
{
    // The pointer to show now; its image comes along the first time.
    std::uint64_t current_id = 0;
    std::optional<CursorImage> image;
    // Images the client may forget (field 41), or all of them (field 42).
    std::vector<std::uint64_t> forget;
    bool forget_all = false;
};
// The image follows the message, padded to 8 bytes, its length in bytes 12–15
// of the header, in A R G B order. False when `data` holds no pointer image,
// pointer change or forgotten image.
bool ParsePointerCursors(const std::uint8_t* data, std::size_t size, PointerCursors& out);

// Conversion d'un axe Borealis [-1, 1] vers l'échelle XInput.
std::int16_t AxisToXInput(float value);

// Horloge murale en millisecondes (horodatage des messages Luna).
std::uint64_t WallClockMilliseconds();

} // namespace lunanx::input
