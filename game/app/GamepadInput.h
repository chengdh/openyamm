#pragma once

#include "game/app/KeyboardBindings.h"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace OpenYAMM::Game
{
// An Xbox-style gamepad (OY gamepad patch). Its controls press the PC controls: a keyboard action (the action's key
// from settings.ini, so the gamepad does what that key does, rebinding included), a raw key, a mouse button or the
// mouse wheel. Three tables, all in gamepad.ini next to settings.ini (written with the defaults on the first start):
//   [play]    walking about, the mouse in relative mode (the modern controls' mouse look): the right stick turns the
//             view as the mouse does;
//   [cursor]  anything with a free cursor (menus, the inventory, shops, dialogs, the classic controls, the free cursor):
//             the right stick moves the cursor; a control without a [cursor] entry keeps its [play] one;
//   [layer]   while the layer button (Back by default) is held; a tap of the layer button alone does its own entry.
class GamepadInput
{
public:
    enum class Control : uint8_t
    {
        A = 0,
        B,
        X,
        Y,
        LeftShoulder,
        RightShoulder,
        LeftTrigger,
        RightTrigger,
        Back,
        Start,
        LeftStickClick,
        RightStickClick,
        DpadUp,
        DpadDown,
        DpadLeft,
        DpadRight,
        LeftStickUp,
        LeftStickDown,
        LeftStickLeft,
        LeftStickRight,
        Count
    };

    static constexpr size_t ControlCount = static_cast<size_t>(Control::Count);

    // Called for every SDL event; reacts to gamepad events only.
    void handleSdlEvent(const SDL_Event &event);

    // Start of a frame, before the mouse is read: opens the gamepad subsystem on first use, takes the keyboard
    // bindings, reconciles the controls with the polled state, repeats held wheel controls, and turns the view or moves
    // the cursor with the right stick. Look motion is added to the pending relative mouse motion, so the mouse
    // sensitivity and the inverted mouse setting apply to it as to the mouse.
    void beginFrame(const std::array<InputBinding, KeyboardActionCount> &bindings,
        float &pendingRelativeMouseX,
        float &pendingRelativeMouseY);

    // After the frame took its input: a control pressed and released within one frame is released now, so the frame
    // saw it held.
    void endFrame();

    // Mobile builds only: SDL's relative mouse mode is never on there (the touch controls steer the camera instead),
    // so the [play] / [cursor] split cannot come from SDL_GetWindowRelativeMouseMode(). The host reports whether a
    // screen with a free cursor is up: a HUD panel, a full-screen menu, a dialog. False means normal play.
    void setUiPanelOpen(bool open);

    // Mobile builds: the window the cursor moves in, in pixels, set once a frame before beginFrame.
    void setViewport(int width, int height);
    // Mobile builds: the free cursor's position in the window. SDL has no system cursor to move on Android and no
    // pointer icon to show for it, so the host draws this one itself. False until the stick has moved it.
    bool cursorPosition(float &x, float &y) const;
    // Puts the cursor where the player last put it by another means (a finger on a HUD panel), so the stick picks
    // up from there instead of jumping back to the middle of the screen.
    void setCursorPosition(float x, float y);

    bool keyHeld(SDL_Scancode scancode) const;
    // An action held directly by a pad button whose keyboard key is unbound (quest_book, battle_orders, ...), as the
    // upstream gamepad does. GameInputSystem merges it into the frame's action states.
    bool actionHeld(KeyboardAction action) const;
    // The D-pad directions pressed since the last frame ended: bit 0 up, 1 down, 2 left, 3 right. Screens use them for
    // moving between buttons and tabs, whatever the controls are bound to.
    uint8_t dpadPressedMask() const;
    // 0 left, 1 middle, 2 right.
    bool mouseButtonHeld(size_t buttonIndex) const;

    // Shakes every connected pad (a hit the player took or landed). `strength` is 0-1, scaled by the gamepad.ini
    // rumble_strength option; `durationSeconds` is how long it runs. A no-op while the pad subsystem is off, rumble is
    // off in gamepad.ini, or no pad is connected.
    void rumble(float strength, float durationSeconds);

    // The GamepadInput the game is using now, for a hit any subsystem can ask to shake the pad for (gamepadRumble);
    // null until a pad subsystem has been started.
    static GamepadInput *activeInstance();

    // Whether the pad subsystem is on and at least one pad is connected: the host draws the key hint line only then.
    bool isConnected() const;
    // The name of the control the [play] table binds to `action` (its gamepad.ini key, "X" for attack by default),
    // or an empty string when no control maps to it. A hint line such as "X Attack" reads the walkabout mapping, the
    // one a new pad player wants, whatever screen is up; rebinding the action in settings.ini does not change the
    // control, only what it presses.
    std::string boundControlLabel(KeyboardAction action) const;
    // gamepad.ini [options] hints: whether the host may draw the key hint line.
    bool hintsEnabled() const;

private:
    enum class TargetKind : uint8_t
    {
        None = 0,
        Action,
        Key,
        MouseLeft,
        MouseMiddle,
        MouseRight,
        WheelUp,
        WheelDown,
        // Held: the right stick moves the cursor (and the view) slowly, for small buttons and items.
        SlowCursor,
        // Explicitly nothing: in [cursor], a control that must not fall back to its [play] entry.
        Nothing
    };

    struct Target
    {
        TargetKind kind = TargetKind::None;
        KeyboardAction action = KeyboardAction::Forward;
        SDL_Scancode scancode = SDL_SCANCODE_UNKNOWN;
    };

    // What a press resolved to, kept until its release so a mode change in between releases the same thing.
    struct Resolved
    {
        TargetKind kind = TargetKind::None;
        KeyboardAction action = KeyboardAction::Forward;
        SDL_Scancode scancode = SDL_SCANCODE_UNKNOWN;
    };

    struct ControlState
    {
        bool down = false;
        bool pressedThisFrame = false;
        bool releaseDeferred = false;
        // The layer button: held without another press yet, so its release is a tap.
        bool layerPending = false;
        uint64_t repeatAtNanoseconds = 0;
        Resolved resolved = {};
    };

    struct OpenGamepad
    {
        SDL_JoystickID id = 0;
        SDL_Gamepad *pGamepad = nullptr;
    };

    enum class Table : uint8_t
    {
        Play = 0,
        Cursor,
        Layer
    };

    void ensureInitialized();
    void setDefaults();
    void loadConfig();
    bool parseTarget(const std::string &value, Target &target) const;
    void openGamepad(SDL_JoystickID id);
    void closeGamepad(SDL_JoystickID id);
    void releaseAll();
    void setControl(Control control, bool down);
    void press(Control control, const Resolved &resolved);
    Resolved resolveTarget(const Target &target) const;
    Resolved resolve(Control control) const;
    void apply(const Resolved &resolved, bool down);
    void pushKeyEvent(SDL_Scancode scancode, bool down) const;
    void pushWheelEvent(float delta) const;
    bool polledControlDown(Control control) const;
    void updateAnalogControl(Control control, float value);
    // Re-bind controls that are still physically held when the [play]/[cursor] mode flips: press() resolves a target
    // once at press time, so without this a hold crossing the mode change keeps pressing the old mode's target and
    // the new mode's control looks dead.
    void reconcileModeChange();
    bool slowCursorHeld() const;
    bool cursorModeNow() const;
    static SDL_Window *focusWindow();

    std::array<Target, ControlCount> &table(Table which);

    bool m_initialized = false;
    bool m_enabled = true;
    // See setUiPanelOpen: the mobile stand-in for SDL's relative mouse mode.
    bool m_uiPanelOpen = false;
    // The resolved [play]/[cursor] mode of the previous frame, to re-resolve held controls when it flips.
    bool m_previousCursorMode = false;
    std::array<Target, ControlCount> m_playTargets = {};
    std::array<Target, ControlCount> m_cursorTargets = {};
    std::array<Target, ControlCount> m_layerTargets = {};
    Control m_layerButton = Control::Back;
    bool m_layerEnabled = true;
    std::array<ControlState, ControlCount> m_controls = {};
    std::array<InputBinding, KeyboardActionCount> m_bindings = createDefaultKeyboardBindings();
    std::array<uint8_t, SDL_SCANCODE_COUNT> m_keyHeldCounts = {};
    // An action held directly by a pad button with no keyboard key (see actionHeld).
    std::array<uint8_t, KeyboardActionCount> m_actionHeldCounts = {};
    // The key's pushed press event has come back through the event queue (see keyHeld).
    std::array<bool, SDL_SCANCODE_COUNT> m_keyEventDown = {};
    // A press and its release came back in the same frame (a tap of the layer button): held for that frame still.
    std::array<bool, SDL_SCANCODE_COUNT> m_keyEventDownThisFrame = {};
    std::array<bool, SDL_SCANCODE_COUNT> m_keyEventClearAtEnd = {};
    std::array<uint8_t, 3> m_mouseHeldCounts = {};
    std::vector<OpenGamepad> m_gamepads;
    float m_stickDeadzone = 0.20f;
    float m_moveThreshold = 0.45f;
    float m_triggerThreshold = 0.40f;
    // Mouse-look pixels per second at full deflection (the mouse sensitivity setting scales it further).
    float m_lookSpeed = 900.0f;
    // Cursor speed at full deflection, in window heights per second.
    float m_cursorSpeed = 1.1f;
    float m_slowFactor = 0.3f;
    // Whether a hit shakes the pad (gamepad.ini [options] rumble), and the fraction of the requested strength it uses.
    bool m_rumbleEnabled = true;
    float m_rumbleStrength = 0.4f;
    // gamepad.ini [options] hints: whether the host draws the key hint line on a connected pad.
    bool m_hintsEnabled = true;
    float m_cursorRemainderX = 0.0f;
    float m_cursorRemainderY = 0.0f;
    // Mobile builds: the free cursor kept in window pixels (see setViewport / cursorPosition).
    int m_viewportWidth = 0;
    int m_viewportHeight = 0;
    float m_cursorPixelX = 0.0f;
    float m_cursorPixelY = 0.0f;
    bool m_cursorPixelValid = false;
    uint64_t m_lastFrameNanoseconds = 0;
    uint64_t m_nextStickLogNanoseconds = 0;
    // The GamepadInput started first, for gamepadRumble (activeInstance).
    static GamepadInput *s_activeInstance;
};

// A hit any subsystem (the party taking damage, a combat hit landing) can ask the pad to shake for, without a handle
// to the input system: a no-op with no gamepad in use.
void gamepadRumble(float strength, float durationSeconds);
} // namespace OpenYAMM::Game
