#pragma once

#include "game/app/GamepadInput.h"
#include "game/app/GameSettings.h"
#include "game/app/MobileJumpDoubleTapGesture.h"
#include "game/gameplay/GameplayInputFrame.h"
#include "game/gameplay/GameplayTouchControl.h"

#include <array>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <string>

namespace OpenYAMM::Game
{
class GameInputSystem
{
public:
    void handleSdlEvent(const SDL_Event &event);

    void updateFromEngineInput(
        int screenWidth,
        int screenHeight,
        float mouseWheelDelta,
        const GameSettings &settings,
        bool blockGameplayInput = false,
        bool mobileGameplayTouchControlsEnabled = true,
        bool mobileJumpGestureEnabled = true,
        bool mobileFlightControlsEnabled = false,
        bool mobileInspectControlEnabled = true,
        bool mobileLongPressInspectEnabled = false,
        std::span<const GameplayTouchControl> touchControls = {});

    const GameplayInputFrame &frame() const;
    GameplayInputFrame &frame();
    bool consumeMobileDebugConsoleToggleRequested();
    void resetRelativeMouseMotion();
    void suppressMouseButtonsUntilReleased();
    // A window opened from play under a mouse click (a pedestal, an NPC, a house, a chest): the button that opened it
    // counts only once released, and a press in the next WindowClickGuardNanoseconds is dropped with its release, so
    // the second click of a quick double click does not land in the new window. Keys are never held back, and a
    // window opened with no click in the last ClickOpenedWindowNanoseconds is not guarded.
    void guardClicksAfterWindowOpened();

    // The screen the gameplay HUD is showing, as GameplayHudScreenState. The pad's focus belongs to one screen:
    // when another one opens, the controls of the first must not be walked or clicked behind it.
    void setHudScreenState(int state);

    // A menu screen (the pause menu, its settings pages) is on top. Such a screen keeps its own keyboard focus
    // list rather than the gameplay HUD's rectangles, so the pad hands it arrows and Return instead of a pointer.
    void setMenuScreenActive(bool active);

    static constexpr uint64_t WindowClickGuardNanoseconds = 250'000'000ULL;
    static constexpr uint64_t ClickOpenedWindowNanoseconds = 500'000'000ULL;

private:
    enum class MobileTouchRole
    {
        None,
        Movement,
        Camera,
        FlyUp,
        FlyDown,
        InspectModifier,
        InspectTarget,
        LongPressInspect,
        Hud,
        DebugConsoleGesture
    };

    struct MobileTouchPoint
    {
        bool active = false;
        SDL_FingerID fingerId = 0;
        MobileTouchRole role = MobileTouchRole::None;
        float startX = 0.0f;
        float startY = 0.0f;
        uint64_t startTimestampNanoseconds = 0;
        float x = 0.0f;
        float y = 0.0f;
        float deltaX = 0.0f;
        float deltaY = 0.0f;
        bool dragThresholdExceeded = false;
        bool dragStartDelivered = false;
        bool longPressCandidate = false;
        bool debugConsoleGestureCandidate = false;
        bool debugConsoleGestureTriggered = false;
    };

    GameplayInputFrame m_frame = {};
    GamepadInput m_gamepadInput;
    uint64_t m_lastGamepadFrameTickNanoseconds = 0;
    uint64_t m_gamepadCursorVisibleUntilNanoseconds = 0;
    uint64_t m_gamepadCursorNextRepeatNanoseconds = 0;
    bool m_gamepadCursorPublished = false;
    bool m_previousGamepadEscapeHeld = false;
    // Where the pad left the pointer. Android has no mouse to ask, and SDL_WarpMouseInWindow cannot be trusted to
    // report it back (SDL_PerformWarpMouseInWindow returns early without a window), so the engine keeps the
    // pointer itself and hands it to the frame every frame.
    float m_gamepadCursorX = 0.0f;
    float m_gamepadCursorY = 0.0f;
    bool m_gamepadCursorPlaced = false;
    int m_gamepadCursorStepMask = 0;
    // A press that arrived before the screen had drawn its controls: kept for a moment so it is not lost.
    int m_gamepadPendingFocusStepMask = 0;
    uint64_t m_gamepadPendingFocusStepUntil = 0;
    // The pad's A is a tap, not a held button: two frames down, then up.
    int m_gamepadClickPulseFrames = 0;
    bool m_gamepadPreviousCursorLeft = false;
    int m_hudScreenState = 0;
    bool m_menuScreenActive = false;
    // The pad's A press while a menu screen is up becomes Return; it must press once, not once a frame.
    bool m_previousMenuAcceptHeld = false;
    // Buttons held across a screen change: they stay spent until released. A press that opened a screen must not
    // also act inside it, and a press that closed one must not act in the play behind it. Two lists because the
    // same press is diverted differently on either side of the change.
    std::array<bool, GamepadButtonCount> m_gamepadSpentInPlay = {};
    std::array<bool, GamepadButtonCount> m_gamepadSpentInCursor = {};
    bool m_gamepadCursorWasActive = false;
    // Tap/hold tracking for the RB and Start action layers and the L3+R3 command wheel.
    GamepadModifierState m_gamepadModifierState;
    int m_gamepadCommandWheelSelection = 0;
    bool m_gamepadPreviousWheelAccept = false;
    bool m_gamepadPreviousWheelDismiss = false;
    int m_gamepadWheelStep = 0;
    uint64_t m_gamepadWheelNextRepeatNanoseconds = 0;
    // A finger on the screen moves the pointer too; it wins over the pad for that frame.
    bool m_mobilePointerFromTouch = false;
    std::optional<std::array<float, 2>> m_mobilePointerPosition;
    std::string m_pendingTextInput;
    std::array<uint16_t, SDL_SCANCODE_COUNT> m_pendingKeyboardPressCounts = {};
    std::array<bool, SDL_SCANCODE_COUNT> m_previousKeyboardHeld = {};
    // Keys held while gameplay input was blocked, ignored until released.
    std::array<bool, SDL_SCANCODE_COUNT> m_suppressKeyUntilReleased = {};
    // Left, middle and right button events not yet applied to a frame.
    std::array<std::deque<SDL_MouseButtonEvent>, 3> m_pendingMouseButtonEvents = {};
    // Mouse motion not yet applied to a frame, summed from motion events. SDL's own relative state also counts the
    // pointer position a compositor reports after a warp it did not make (Wayland), which turned the camera.
    float m_pendingRelativeMouseX = 0.0f;
    float m_pendingRelativeMouseY = 0.0f;
    std::array<bool, KeyboardActionCount> m_previousActionHeld = {};
    std::array<MobileTouchPoint, 8> m_mobileTouches = {};
    bool m_mobilePendingHudTap = false;
    float m_mobilePendingHudTapStartX = 0.0f;
    float m_mobilePendingHudTapStartY = 0.0f;
    float m_mobilePendingHudTapX = 0.0f;
    float m_mobilePendingHudTapY = 0.0f;
    bool m_mobilePendingHudRelease = false;
    float m_mobilePendingHudReleaseX = 0.0f;
    float m_mobilePendingHudReleaseY = 0.0f;
    bool m_mobilePendingHudDragRelease = false;
    bool m_mobilePendingHudDragStartDelivered = false;
    float m_mobilePendingHudDragStartX = 0.0f;
    float m_mobilePendingHudDragStartY = 0.0f;
    float m_mobilePendingHudDragReleaseX = 0.0f;
    float m_mobilePendingHudDragReleaseY = 0.0f;
    bool m_mobilePendingCameraTap = false;
    uint64_t m_mobilePendingCameraTapTimestampNanoseconds = 0;
    float m_mobilePendingCameraTapX = 0.0f;
    float m_mobilePendingCameraTapY = 0.0f;
    MobileJumpDoubleTapGesture m_mobileJumpDoubleTapGesture;
    bool m_mobileDebugConsoleToggleRequested = false;
    bool m_previousLeftMouseButtonHeld = false;
    bool m_previousRightMouseButtonHeld = false;
    bool m_previousMiddleMouseButtonHeld = false;
    bool m_suppressLeftMouseButtonUntilReleased = false;
    bool m_suppressRightMouseButtonUntilReleased = false;
    bool m_suppressMiddleMouseButtonUntilReleased = false;
    // The last mouse button press (SDL ticks), and the end of the click guard (0 when none).
    uint64_t m_lastMouseButtonDownNanoseconds = 0;
    uint64_t m_clickGuardUntilNanoseconds = 0;
};
} // namespace OpenYAMM::Game
