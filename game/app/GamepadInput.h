#pragma once

#include "game/app/KeyboardBindings.h"

#include <SDL3/SDL.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace OpenYAMM::Game
{
enum class GamepadButton : uint8_t
{
    South = 0,
    East,
    West,
    North,
    LeftShoulder,
    RightShoulder,
    LeftTrigger,
    RightTrigger,
    Start,
    Back,
    LeftStick,
    RightStick,
    DpadUp,
    DpadDown,
    DpadLeft,
    DpadRight,
    Count
};

constexpr size_t GamepadButtonCount = static_cast<size_t>(GamepadButton::Count);

// The pad has 16 buttons but the game has 80+ keyboard actions. A button can therefore mean more than one action:
// Base is what a plain press has always meant, Function is reached by holding RB, System by holding Select/Back
// (the OS "back" button on the Thor). The command wheel (see GamepadCommandWheel) is the final catch-all so every
// action has a reachable path. A modifier's Base action is a keypress: it is emitted on release only when the
// button was let go before the hold threshold, so a hold can never fire the tap it was meant to replace.
enum class GamepadLayer : uint8_t
{
    Base = 0,
    Function,
    System,
    Count
};

// Sentinel for a button that drives no action.
constexpr KeyboardAction GamepadUnboundAction = KeyboardAction::Count;

// Sentinel for a button that acts as the Escape key: opens the game menu in gameplay, closes screens otherwise.
constexpr KeyboardAction GamepadMenuAction = static_cast<KeyboardAction>(KeyboardActionCount + 1);

// Full deflection of the right stick looks this many mouse pixels per second at sensitivity 1.0.
constexpr float GamepadLookPixelsPerSecond = 900.0f;

// Full deflection of the right stick moves the emulated cursor this many pixels per second at sensitivity 1.0.
constexpr float GamepadCursorPixelsPerSecond = 1100.0f;

// Trigger axes count as pressed above this fraction of full travel.
constexpr float GamepadTriggerPressThreshold = 0.5f;

struct GamepadButtonDefinition
{
    GamepadButton button = GamepadButton::South;
    std::string_view iniKey;
    std::string_view label;
    KeyboardAction defaultAction = GamepadUnboundAction;
};

size_t gamepadButtonIndex(GamepadButton button);
const std::array<GamepadButtonDefinition, GamepadButtonCount> &gamepadButtonDefinitions();
std::array<KeyboardAction, GamepadButtonCount> createDefaultGamepadActions();
std::array<KeyboardAction, GamepadButtonCount> createDefaultFunctionActions();
std::array<KeyboardAction, GamepadButtonCount> createDefaultSystemActions();

// Action names are the [input] ini keys ("attack", "cast_ready", ...), "menu" (Escape) or "none".
KeyboardAction parseGamepadActionName(const std::string &name);
std::string gamepadActionName(KeyboardAction action);

struct GamepadSettings
{
    bool enabled = true;
    float deadzone = 0.25f;
    // Full deflection of the right stick in play. The menu pointer has its own scale: a menu canvas is far
    // smaller than the world, so one value for both leaves either the look or the pointer unusable.
    float lookSensitivity = 1.0f;
    // Full deflection of the right stick while the pad drifts the pointer freely (a screen's corner no control
    // reports); the D-pad does not use it, since a press lands on a control rather than moving by pixels.
    float cursorSensitivity = 1.0f;
    // Seconds a D-pad press is held before it repeats, then the seconds between repeats.
    float cursorRepeatDelaySeconds = 0.35f;
    float cursorRepeatIntervalSeconds = 0.09f;
    bool invertLookY = false;
    std::array<KeyboardAction, GamepadButtonCount> actions = createDefaultGamepadActions();
    std::array<KeyboardAction, GamepadButtonCount> functionActions = createDefaultFunctionActions();
    std::array<KeyboardAction, GamepadButtonCount> systemActions = createDefaultSystemActions();
    // A modifier pressed for less than this still fires its Base action; holding it opens the layer instead.
    // The modifiers are RB for Function and Select/Back for System.
    float modifierHoldSeconds = 0.18f;
    // Short L3+R3 is QuickRef (R3's Base action); holding opens the command wheel instead.
    bool commandWheelEnabled = true;
    // L3+R3 held this long toggles the wheel that reaches every keyboard action.
    float commandWheelHoldSeconds = 0.4f;

    KeyboardAction action(GamepadButton button) const
    {
        return actions[gamepadButtonIndex(button)];
    }

    void setAction(GamepadButton button, KeyboardAction action)
    {
        actions[gamepadButtonIndex(button)] = action;
    }

    const std::array<KeyboardAction, GamepadButtonCount> &layerActions(GamepadLayer layer) const
    {
        return layer == GamepadLayer::Function ? functionActions
            : layer == GamepadLayer::System   ? systemActions
                                              : actions;
    }

    KeyboardAction action(GamepadButton button, GamepadLayer layer) const
    {
        return layerActions(layer)[gamepadButtonIndex(button)];
    }

    void setAction(GamepadButton button, GamepadLayer layer, KeyboardAction value)
    {
        if (layer == GamepadLayer::Function)
        {
            functionActions[gamepadButtonIndex(button)] = value;
        }
        else if (layer == GamepadLayer::System)
        {
            systemActions[gamepadButtonIndex(button)] = value;
        }
        else
        {
            actions[gamepadButtonIndex(button)] = value;
        }
    }
};

// Snapshot of the most recent pad state. Axes are -1..1 with SDL's convention (positive Y is down).
struct GamepadState
{
    bool connected = false;
    std::array<bool, GamepadButtonCount> buttons = {};
    float leftX = 0.0f;
    float leftY = 0.0f;
    float rightX = 0.0f;
    float rightY = 0.0f;
};

struct GamepadFrameResult
{
    std::array<bool, KeyboardActionCount> actionHeld = {};
    float lookDeltaX = 0.0f;
    float lookDeltaY = 0.0f;
    bool movementActive = false;
    // Cursor mode only: right stick drives the pointer, A/B click, Back acts as Escape.
    float cursorDeltaX = 0.0f;
    float cursorDeltaY = 0.0f;
    bool cursorLeftHeld = false;
    bool cursorRightHeld = false;
    // Cursor mode only: the D-pad moves the focus between the controls the screen reports, instead of walking the
    // party. These are held flags; the input system turns them into one move per press and repeats them.
    bool navigateLeft = false;
    bool navigateRight = false;
    bool navigateUp = false;
    bool navigateDown = false;
    // Escape is held by a button bound to the menu action, or by Back while in cursor mode.
    bool escapeHeld = false;
    // Which action table produced actionHeld this frame, and whether the command wheel is showing.
    GamepadLayer activeLayer = GamepadLayer::Base;
    bool commandWheelOpen = false;
};

// State the pure mapper needs between frames to tell a tap from a hold. The input system owns one instance and
// hands it to mapGamepadFrame; a nullptr keeps the old pure behaviour for the tests.
struct GamepadModifierState
{
    std::array<bool, GamepadButtonCount> previousButtons = {};
    std::array<float, GamepadButtonCount> heldSeconds = {};
    // A press of a modifier is parked here until we know whether it was a tap or a hold. On a tap the Base
    // action is emitted on release; on a hold the entry is dropped when the layer/wheel opens.
    std::array<bool, GamepadButtonCount> pendingTap = {};
    GamepadLayer layer = GamepadLayer::Base;
    bool commandWheelOpen = false;
    bool commandWheelLatch = false;
};

// Pure mapping from pad state to gameplay actions and look motion for one frame.
// In cursor mode (a menu, inventory, dialog or any screen with a free cursor is open) the D-pad walks the focus
// between the screen's controls, A clicks the focused one, B and Back send Escape, the right stick drifts the
// pointer freely, and the sticks stop walking the party. The L3+R3 command wheel still works here; while it is
// open it takes over D-pad/A/B so it cannot fight the screen's own focus navigation.
// Buttons listed here are held down but already spent: they closed a screen, and the play behind it must not
// take the same press as an action until the button comes up.
GamepadFrameResult mapGamepadFrame(
    const GamepadState &state,
    const GamepadSettings &settings,
    float deltaSeconds,
    bool cursorMode = false,
    const std::array<bool, GamepadButtonCount> *pBlockedButtons = nullptr,
    GamepadModifierState *pModifierState = nullptr);

bool isGamepadSdlEvent(const SDL_Event &event);

// Owns opened SDL gamepads and folds their events into a single GamepadState.
class GamepadInput
{
public:
    GamepadInput() = default;
    ~GamepadInput();
    GamepadInput(const GamepadInput &) = delete;
    GamepadInput &operator=(const GamepadInput &) = delete;

    void handleSdlEvent(const SDL_Event &event);
    const GamepadState &state() const;

private:
    void openGamepad(SDL_JoystickID id);
    void closeGamepad(SDL_JoystickID id);
    void closeAll();

    std::vector<std::pair<SDL_JoystickID, SDL_Gamepad *>> m_gamepads;
    GamepadState m_state = {};
};
} // namespace OpenYAMM::Game
