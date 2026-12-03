#include "game/app/GameInputSystem.h"

#include "game/app/MobileJoystickDirection.h"
#include "game/ui/GameplayUiFocus.h"

#include <SDL3/SDL.h>

#if defined(__ANDROID__)
#include <jni.h>
#include <SDL3/SDL_system.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace OpenYAMM::Game
{
namespace
{
#if defined(__ANDROID__)
// The engine draws no pointer of its own and Android only paints a system cursor for a real mouse,
// so the gamepad's pointer and the ring around the control its focus is on are painted by the activity
// (GamepadCursorView). Positions are handed over in render pixels together with the render size, which
// the view scales to its layout.
void publishGamepadCursor(float x, float y, float renderWidth, float renderHeight, bool visible, float focusX,
                          float focusY, float focusWidth, float focusHeight, bool focusVisible)
{
    static jclass activityClass = nullptr;
    static jmethodID method = nullptr;

    JNIEnv *pEnvironment = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());

    if (pEnvironment == nullptr)
    {
        return;
    }

    if (method == nullptr)
    {
        jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());

        if (activity == nullptr)
        {
            return;
        }

        jclass localClass = pEnvironment->GetObjectClass(activity);

        if (localClass != nullptr)
        {
            activityClass = static_cast<jclass>(pEnvironment->NewGlobalRef(localClass));
            pEnvironment->DeleteLocalRef(localClass);

            if (activityClass != nullptr)
            {
                method = pEnvironment->GetStaticMethodID(activityClass, "updateGamepadCursor", "(FFFFZFFFFZ)V");
            }
        }

        pEnvironment->DeleteLocalRef(activity);

        if (method == nullptr)
        {
            return;
        }
    }

    pEnvironment->CallStaticVoidMethod(activityClass, method, static_cast<jfloat>(x), static_cast<jfloat>(y),
                                       static_cast<jfloat>(renderWidth), static_cast<jfloat>(renderHeight),
                                       static_cast<jboolean>(visible), static_cast<jfloat>(focusX),
                                       static_cast<jfloat>(focusY), static_cast<jfloat>(focusWidth),
                                       static_cast<jfloat>(focusHeight), static_cast<jboolean>(focusVisible));

    if (pEnvironment->ExceptionCheck())
    {
        pEnvironment->ExceptionClear();
    }
}
#endif

constexpr float MobileLogicalHeight = 480.0f;
constexpr float MobileMovementZoneX = 0.0f;
constexpr float MobileMovementZoneY = 160.0f;
constexpr float MobileMovementZoneWidth = 300.0f;
constexpr float MobileMovementZoneHeight = 320.0f;
constexpr float MobileCameraZoneX = 300.0f;
constexpr float MobileJoystickRadius = 64.0f;
constexpr float MobileJoystickDeadZone = 10.0f;
constexpr float MobileJoystickFullSpeedRadius = MobileJoystickRadius * 0.7f;
constexpr float MobileGameplayTapMaxNormalizedDistanceSquared = 0.000225f;
constexpr float MobileDebugConsoleGestureTopEdgeNormalized = 0.055f;
constexpr float MobileDebugConsoleGestureMinDragNormalized = 0.14f;
constexpr float MobileDebugConsoleGestureMaxHorizontalNormalized = 0.09f;
constexpr uint64_t MobileLongPressInspectNanoseconds = 400'000'000ULL;

GameplayButtonInputState buildButtonState(bool held, bool previousHeld)
{
    GameplayButtonInputState state = {};
    state.held = held;
    state.pressed = held && !previousHeld;
    state.released = !held && previousHeld;
    return state;
}

float mobileLogicalScale(int screenHeight)
{
    return screenHeight > 0 ? static_cast<float>(screenHeight) / MobileLogicalHeight : 1.0f;
}

bool pointInsideRect(float x, float y, float rectX, float rectY, float rectWidth, float rectHeight)
{
    return x >= rectX && y >= rectY && x <= rectX + rectWidth && y <= rectY + rectHeight;
}

void suppressButtonWhileHeld(bool physicalHeld, bool &logicalHeld, bool &suppressUntilReleased)
{
    if (!suppressUntilReleased)
    {
        return;
    }

    if (physicalHeld)
    {
        logicalHeld = false;
        return;
    }

    suppressUntilReleased = false;
}

} // namespace

void GameInputSystem::handleSdlEvent(const SDL_Event &event)
{
    if (isGamepadSdlEvent(event))
    {
        m_gamepadInput.handleSdlEvent(event);
        return;
    }

#if defined(__ANDROID__)
    // A finger on the screen takes the pointer back from the pad.
    if (event.type == SDL_EVENT_FINGER_DOWN || event.type == SDL_EVENT_FINGER_MOTION)
    {
        m_gamepadCursorVisibleUntilNanoseconds = 0;
    }
#endif

#if !defined(__ANDROID__) && !defined(OPENYAMM_IOS)
    if ((event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP)
        && event.button.button >= SDL_BUTTON_LEFT && event.button.button <= SDL_BUTTON_RIGHT)
    {
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
        {
            m_lastMouseButtonDownNanoseconds = event.button.timestamp;
        }

        m_pendingMouseButtonEvents[event.button.button - SDL_BUTTON_LEFT].push_back(event.button);
        return;
    }

    if (event.type == SDL_EVENT_MOUSE_MOTION)
    {
        m_pendingRelativeMouseX += event.motion.xrel;
        m_pendingRelativeMouseY += event.motion.yrel;
    }
#endif

    if (event.type == SDL_EVENT_TEXT_INPUT)
    {
        if (event.text.text != nullptr)
        {
            m_pendingTextInput.append(event.text.text, std::strlen(event.text.text));
        }

        return;
    }

    if (event.type == SDL_EVENT_KEY_DOWN
        && !event.key.repeat
        && event.key.scancode > SDL_SCANCODE_UNKNOWN
        && event.key.scancode < SDL_SCANCODE_COUNT)
    {
        uint16_t &pressCount = m_pendingKeyboardPressCounts[event.key.scancode];

        if (pressCount < std::numeric_limits<uint16_t>::max())
        {
            ++pressCount;
        }
    }

#if defined(__ANDROID__) || defined(OPENYAMM_IOS)
    if (event.type == SDL_EVENT_MOUSE_MOTION && event.motion.which != SDL_TOUCH_MOUSEID)
    {
        m_mobilePointerPosition.reset();
    }

    const auto findTouch =
        [this](SDL_FingerID fingerId) -> MobileTouchPoint *
        {
            for (MobileTouchPoint &touch : m_mobileTouches)
            {
                if (touch.active && touch.fingerId == fingerId)
                {
                    return &touch;
                }
            }

            return nullptr;
        };

    if (event.type == SDL_EVENT_FINGER_DOWN)
    {
        MobileTouchPoint *pTouch = findTouch(event.tfinger.fingerID);

        if (pTouch == nullptr)
        {
            for (MobileTouchPoint &candidate : m_mobileTouches)
            {
                if (!candidate.active)
                {
                    pTouch = &candidate;
                    break;
                }
            }
        }

        if (pTouch == nullptr)
        {
            return;
        }

        *pTouch = {};
        pTouch->active = true;
        pTouch->fingerId = event.tfinger.fingerID;
        pTouch->startX = event.tfinger.x;
        pTouch->startY = event.tfinger.y;
        pTouch->startTimestampNanoseconds = event.tfinger.timestamp;
        pTouch->x = event.tfinger.x;
        pTouch->y = event.tfinger.y;
        pTouch->debugConsoleGestureCandidate =
            event.tfinger.y >= 0.0f && event.tfinger.y <= MobileDebugConsoleGestureTopEdgeNormalized;
        return;
    }

    if (event.type == SDL_EVENT_FINGER_MOTION)
    {
        MobileTouchPoint *pTouch = findTouch(event.tfinger.fingerID);

        if (pTouch == nullptr)
        {
            return;
        }

        pTouch->deltaX += event.tfinger.x - pTouch->x;
        pTouch->deltaY += event.tfinger.y - pTouch->y;
        pTouch->x = event.tfinger.x;
        pTouch->y = event.tfinger.y;

        const float touchDragX = pTouch->x - pTouch->startX;
        const float touchDragY = pTouch->y - pTouch->startY;
        pTouch->dragThresholdExceeded =
            pTouch->dragThresholdExceeded
            || touchDragX * touchDragX + touchDragY * touchDragY
                > MobileGameplayTapMaxNormalizedDistanceSquared;

        if (pTouch->debugConsoleGestureCandidate && !pTouch->debugConsoleGestureTriggered)
        {
            const float dragX = event.tfinger.x - pTouch->startX;
            const float dragY = event.tfinger.y - pTouch->startY;

            if (dragY >= MobileDebugConsoleGestureMinDragNormalized
                && std::abs(dragX) <= MobileDebugConsoleGestureMaxHorizontalNormalized)
            {
                pTouch->role = MobileTouchRole::DebugConsoleGesture;
                pTouch->debugConsoleGestureTriggered = true;
                pTouch->dragThresholdExceeded = false;
                m_mobilePendingHudTap = false;
                m_mobilePendingHudRelease = false;
                m_mobilePendingCameraTap = false;
                m_mobileJumpDoubleTapGesture.cancel();
                m_mobileDebugConsoleToggleRequested = true;
            }
        }

        return;
    }

    if (event.type == SDL_EVENT_FINGER_UP || event.type == SDL_EVENT_FINGER_CANCELED)
    {
        MobileTouchPoint *pTouch = findTouch(event.tfinger.fingerID);

        if (pTouch != nullptr)
        {
            const bool completedHudDrag =
                event.type == SDL_EVENT_FINGER_UP
                && pTouch->dragThresholdExceeded
                && (pTouch->role == MobileTouchRole::Hud || pTouch->role == MobileTouchRole::None);

            if (completedHudDrag)
            {
                m_mobilePendingHudDragRelease = true;
                m_mobilePendingHudDragStartDelivered = pTouch->dragStartDelivered;
                m_mobilePendingHudDragStartX = pTouch->startX;
                m_mobilePendingHudDragStartY = pTouch->startY;
                m_mobilePendingHudDragReleaseX = event.tfinger.x;
                m_mobilePendingHudDragReleaseY = event.tfinger.y;
                m_mobilePendingHudRelease = false;
                m_mobilePendingHudTap = false;
            }
            else if (pTouch->role == MobileTouchRole::Hud
                && pTouch->longPressCandidate
                && event.type == SDL_EVENT_FINGER_UP)
            {
                // A short tap on a long-press screen clicks only now that it has been released.
                m_mobilePendingHudTap = true;
                m_mobilePendingHudTapStartX = pTouch->startX;
                m_mobilePendingHudTapStartY = pTouch->startY;
                m_mobilePendingHudTapX = event.tfinger.x;
                m_mobilePendingHudTapY = event.tfinger.y;
            }
            else if (pTouch->role == MobileTouchRole::Hud)
            {
                m_mobilePendingHudRelease = true;
                m_mobilePendingHudReleaseX = event.tfinger.x;
                m_mobilePendingHudReleaseY = event.tfinger.y;
            }
            else if (pTouch->role == MobileTouchRole::Camera)
            {
                const float deltaX = event.tfinger.x - pTouch->startX;
                const float deltaY = event.tfinger.y - pTouch->startY;
                const float distanceSquared = deltaX * deltaX + deltaY * deltaY;

                if (event.type == SDL_EVENT_FINGER_UP
                    && !pTouch->dragThresholdExceeded
                    && distanceSquared <= MobileGameplayTapMaxNormalizedDistanceSquared)
                {
                    m_mobilePendingCameraTap = true;
                    m_mobilePendingCameraTapTimestampNanoseconds = event.tfinger.timestamp;
                    m_mobilePendingCameraTapX = event.tfinger.x;
                    m_mobilePendingCameraTapY = event.tfinger.y;
                }
            }
            else if (pTouch->role == MobileTouchRole::None)
            {
                m_mobilePendingHudTap = true;
                m_mobilePendingHudTapStartX = pTouch->startX;
                m_mobilePendingHudTapStartY = pTouch->startY;
                m_mobilePendingHudTapX = event.tfinger.x;
                m_mobilePendingHudTapY = event.tfinger.y;
            }

            *pTouch = {};
        }
    }
#else
    (void)event;
#endif
}

bool GameInputSystem::consumeMobileDebugConsoleToggleRequested()
{
    const bool requested = m_mobileDebugConsoleToggleRequested;
    m_mobileDebugConsoleToggleRequested = false;
    return requested;
}

void GameInputSystem::updateFromEngineInput(
    int screenWidth,
    int screenHeight,
    float mouseWheelDelta,
    const GameSettings &settings,
    bool blockGameplayInput,
    bool mobileGameplayTouchControlsEnabled,
    bool mobileJumpGestureEnabled,
    bool mobileFlightControlsEnabled,
    bool mobileInspectControlEnabled,
    bool mobileLongPressInspectEnabled,
    std::span<const GameplayTouchControl> touchControls)
{
    m_frame = {};
    m_frame.turboMovementEnabled = settings.turboMovementEnabled;
    m_frame.screenWidth = screenWidth;
    m_frame.screenHeight = screenHeight;
    // The pad's focus list is refreshed by the screens that draw themselves; a frame's worth of rectangles is
    // enough for the presses of the next one.
    GameplayUiFocus::setScreenSize(static_cast<float>(screenWidth), static_cast<float>(screenHeight));
    GameplayUiFocus::beginFrame(m_hudScreenState);
    m_mobilePointerFromTouch = false;
    m_frame.mouseWheelDelta = blockGameplayInput ? 0.0f : mouseWheelDelta;
    m_frame.textInput = blockGameplayInput ? std::string() : std::move(m_pendingTextInput);
    m_pendingTextInput.clear();

    if (!blockGameplayInput)
    {
        m_frame.keyboardPressCounts = m_pendingKeyboardPressCounts;
    }

    m_pendingKeyboardPressCounts.fill(0);

    int keyboardStateCount = 0;
    const bool *pKeyboardState = SDL_GetKeyboardState(&keyboardStateCount);

    if (pKeyboardState != nullptr)
    {
        // A key held while gameplay input was blocked (the debug console, the chat line) stays ignored until it is
        // released: the Enter that ran a console command which closed the console must not toggle turn-based combat.
        for (int scancode = 0; scancode < keyboardStateCount && scancode < SDL_SCANCODE_COUNT; ++scancode)
        {
            const bool physicallyHeld = pKeyboardState[scancode];

            if (blockGameplayInput)
            {
                m_suppressKeyUntilReleased[scancode] = physicallyHeld;
            }
            else if (!physicallyHeld)
            {
                m_suppressKeyUntilReleased[scancode] = false;
            }

            m_frame.keyboardHeld[scancode] = physicallyHeld && !m_suppressKeyUntilReleased[scancode];
        }
    }

    float pointerX = 0.0f;
    float pointerY = 0.0f;
    const SDL_MouseButtonFlags mouseButtons = SDL_GetMouseState(&pointerX, &pointerY);
    m_frame.pointerX = pointerX;
    m_frame.pointerY = pointerY;

    const bool physicalLeftMouseButtonHeld = (mouseButtons & SDL_BUTTON_LMASK) != 0;
    const bool physicalRightMouseButtonHeld = (mouseButtons & SDL_BUTTON_RMASK) != 0;
    const bool physicalMiddleMouseButtonHeld = (mouseButtons & SDL_BUTTON_MMASK) != 0;
    bool leftMouseButtonHeld = !blockGameplayInput && physicalLeftMouseButtonHeld;
    bool rightMouseButtonHeld = !blockGameplayInput && physicalRightMouseButtonHeld;
    bool middleMouseButtonHeld = !blockGameplayInput && physicalMiddleMouseButtonHeld;

    // The click guard after a window opened (guardClicksAfterWindowOpened): a press while it lasts, held or queued,
    // is dropped with its release.
    if (m_clickGuardUntilNanoseconds != 0)
    {
        const uint64_t now = SDL_GetTicksNS();
        const std::array<bool, 3> physicalHeld = {
            physicalLeftMouseButtonHeld, physicalMiddleMouseButtonHeld, physicalRightMouseButtonHeld};
        const std::array<bool *, 3> suppress = {&m_suppressLeftMouseButtonUntilReleased,
            &m_suppressMiddleMouseButtonUntilReleased, &m_suppressRightMouseButtonUntilReleased};

        for (size_t button = 0; button < suppress.size(); ++button)
        {
            const std::deque<SDL_MouseButtonEvent> &events = m_pendingMouseButtonEvents[button];
            const bool pressedInGuard = (physicalHeld[button] && now < m_clickGuardUntilNanoseconds)
                || std::any_of(events.begin(), events.end(),
                    [this](const SDL_MouseButtonEvent &event)
                    {
                        return event.type == SDL_EVENT_MOUSE_BUTTON_DOWN
                            && event.timestamp < m_clickGuardUntilNanoseconds;
                    });

            if (pressedInGuard)
            {
                *suppress[button] = true;
            }
        }

        if (now >= m_clickGuardUntilNanoseconds)
        {
            m_clickGuardUntilNanoseconds = 0;
        }
    }

#if defined(__ANDROID__) || defined(OPENYAMM_IOS)
    if (m_mobilePointerPosition)
    {
        m_frame.pointerX = (*m_mobilePointerPosition)[0] * static_cast<float>(screenWidth);
        m_frame.pointerY = (*m_mobilePointerPosition)[1] * static_cast<float>(screenHeight);
    }
#endif

#if !defined(__ANDROID__) && !defined(OPENYAMM_IOS)
    // A quick click, such as a trackpad tap, can press and release between two frames, and the polled state then
    // misses it. Apply queued button events one per frame at their own positions: the UI derives clicks and drags
    // from the held state of consecutive frames.
    const auto applyPendingMouseButton =
        [this, blockGameplayInput](size_t buttonIndex, bool suppressed, bool &held)
        {
            std::deque<SDL_MouseButtonEvent> &events = m_pendingMouseButtonEvents[buttonIndex];

            if (blockGameplayInput || suppressed)
            {
                events.clear();
                return;
            }

            if (!events.empty())
            {
                const SDL_MouseButtonEvent event = events.front();
                events.pop_front();
                held = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                m_frame.pointerX = event.x;
                m_frame.pointerY = event.y;
            }
        };

    applyPendingMouseButton(0, m_suppressLeftMouseButtonUntilReleased, leftMouseButtonHeld);
    applyPendingMouseButton(1, m_suppressMiddleMouseButtonUntilReleased, middleMouseButtonHeld);
    applyPendingMouseButton(2, m_suppressRightMouseButtonUntilReleased, rightMouseButtonHeld);

    SDL_Window *pMouseLookWindow = SDL_GetMouseFocus();

    if (pMouseLookWindow == nullptr)
    {
        pMouseLookWindow = SDL_GetKeyboardFocus();
    }

    if (settings.controlScheme == ControlScheme::Modern
        && pMouseLookWindow != nullptr
        && SDL_GetWindowRelativeMouseMode(pMouseLookWindow)
        && screenWidth > 0
        && screenHeight > 0)
    {
        m_frame.pointerX = static_cast<float>(screenWidth) * 0.5f;
        m_frame.pointerY = static_cast<float>(screenHeight) * 0.5f;
    }
#endif

#if defined(__ANDROID__) || defined(OPENYAMM_IOS)
    m_frame.relativeMouseX = 0.0f;
    m_frame.relativeMouseY = 0.0f;
#else
    const float relativeMouseX = m_pendingRelativeMouseX;
    const float relativeMouseY = m_pendingRelativeMouseY;
    m_pendingRelativeMouseX = 0.0f;
    m_pendingRelativeMouseY = 0.0f;
    const float mouseSensitivityScale = static_cast<float>(std::clamp(settings.mouseSensitivity, 0, 100)) / 100.0f;
    m_frame.relativeMouseX = blockGameplayInput ? 0.0f : relativeMouseX * mouseSensitivityScale;
    m_frame.relativeMouseY = blockGameplayInput ? 0.0f
        : (settings.invertMouseY ? -relativeMouseY : relativeMouseY) * mouseSensitivityScale;
#endif

    suppressButtonWhileHeld(
        physicalLeftMouseButtonHeld,
        leftMouseButtonHeld,
        m_suppressLeftMouseButtonUntilReleased);
    suppressButtonWhileHeld(
        physicalRightMouseButtonHeld,
        rightMouseButtonHeld,
        m_suppressRightMouseButtonUntilReleased);
    suppressButtonWhileHeld(
        physicalMiddleMouseButtonHeld,
        middleMouseButtonHeld,
        m_suppressMiddleMouseButtonUntilReleased);

    std::array<bool, KeyboardActionCount> actionHeld = {};

    for (const KeyboardBindingDefinition &definition : keyboardBindingDefinitions())
    {
        const InputBinding binding = settings.keyboard.binding(definition.action);
        bool held = false;

        if (binding.kind == InputBindingKind::Keyboard)
        {
            held =
                binding.scancode > SDL_SCANCODE_UNKNOWN
                && binding.scancode < SDL_SCANCODE_COUNT
                && m_frame.keyboardHeld[binding.scancode];
        }
        else if (binding.kind == InputBindingKind::MouseButton)
        {
            if (binding.mouseButton == SDL_BUTTON_LEFT)
            {
                held = leftMouseButtonHeld;
            }
            else if (binding.mouseButton == SDL_BUTTON_RIGHT)
            {
                held = rightMouseButtonHeld;
            }
            else if (binding.mouseButton == SDL_BUTTON_MIDDLE)
            {
                held = middleMouseButtonHeld;
            }
            else
            {
                held = !blockGameplayInput && mouseButtonHeldInFlags(mouseButtons, binding.mouseButton);
            }
        }
        else if (binding.kind == InputBindingKind::MouseWheelUp)
        {
            held = m_frame.mouseWheelDelta > 0.0f;
        }
        else if (binding.kind == InputBindingKind::MouseWheelDown)
        {
            held = m_frame.mouseWheelDelta < 0.0f;
        }

        actionHeld[keyboardActionIndex(definition.action)] = held;
    }

#if defined(__ANDROID__) || defined(OPENYAMM_IOS)
    const bool useMobileGameplayTouchControls = mobileGameplayTouchControlsEnabled && !blockGameplayInput;
    const bool useMobileJumpGesture = useMobileGameplayTouchControls && mobileJumpGestureEnabled;
    const auto setMobileActionHeld =
        [&settings, &actionHeld, this](KeyboardAction action)
        {
            actionHeld[keyboardActionIndex(action)] = true;

            const SDL_Scancode scancode = settings.keyboard.keyboardBinding(action);
            if (scancode > SDL_SCANCODE_UNKNOWN && scancode < SDL_SCANCODE_COUNT)
            {
                m_frame.keyboardHeld[scancode] = true;
            }
        };
    for (MobileTouchPoint &touch : m_mobileTouches)
    {
        if (!mobileFlightControlsEnabled
            && (touch.role == MobileTouchRole::FlyUp || touch.role == MobileTouchRole::FlyDown))
        {
            touch.role = MobileTouchRole::None;
            touch.startX = touch.x;
            touch.startY = touch.y;
            touch.deltaX = 0.0f;
            touch.deltaY = 0.0f;
        }

    }

    const float touchScale = mobileLogicalScale(screenHeight);
    const auto touchLogicalX =
        [screenWidth, touchScale](float normalizedX) -> float
        {
            return touchScale > 0.0f ? normalizedX * static_cast<float>(screenWidth) / touchScale : 0.0f;
        };
    const auto touchLogicalY =
        [screenHeight, touchScale](float normalizedY) -> float
        {
            return touchScale > 0.0f ? normalizedY * static_cast<float>(screenHeight) / touchScale : 0.0f;
        };
    // Drawing and touch capture use the same resolved YAML rectangles, including runtime party width.
    const auto controlAt = [touchControls, touchScale](float logicalX, float logicalY, GameplayTouchRole role)
    {
        return std::any_of(touchControls.begin(), touchControls.end(), [&](const GameplayTouchControl &control)
        {
            return control.role == role && control.contains(logicalX * touchScale, logicalY * touchScale);
        });
    };
    const auto touchStartsInHudZone =
        [&controlAt, &touchLogicalX, &touchLogicalY](float normalizedX, float normalizedY)
        {
            return controlAt(touchLogicalX(normalizedX), touchLogicalY(normalizedY), GameplayTouchRole::Hud);
        };
    const auto mobileInspectButtonAt = [&controlAt](float logicalX, float logicalY)
    {
        return controlAt(logicalX, logicalY, GameplayTouchRole::Inspect);
    };
    const auto mobileFlightControlAt =
        [&controlAt, mobileFlightControlsEnabled](float logicalX, float logicalY) -> MobileTouchRole
        {
            if (mobileFlightControlsEnabled)
            {
                if (controlAt(logicalX, logicalY, GameplayTouchRole::FlyUp))
                {
                    return MobileTouchRole::FlyUp;
                }
                if (controlAt(logicalX, logicalY, GameplayTouchRole::FlyDown))
                {
                    return MobileTouchRole::FlyDown;
                }
            }
            return MobileTouchRole::None;
        };

    bool inspectModifierHeld = false;
    bool longPressInspectHeld = false;
    const uint64_t nowNanoseconds = SDL_GetTicksNS();

    for (MobileTouchPoint &touch : m_mobileTouches)
    {
        if (!touch.active)
        {
            continue;
        }

        // A still finger held on an inspectable overlay becomes the right button at that finger.
        if (!blockGameplayInput
            && mobileLongPressInspectEnabled
            && touch.role == MobileTouchRole::Hud
            && touch.longPressCandidate
            && !touch.dragThresholdExceeded
            && nowNanoseconds >= touch.startTimestampNanoseconds
            && nowNanoseconds - touch.startTimestampNanoseconds >= MobileLongPressInspectNanoseconds)
        {
            touch.role = MobileTouchRole::LongPressInspect;
        }

        if (touch.role == MobileTouchRole::LongPressInspect)
        {
            longPressInspectHeld = true;
        }

        if (!blockGameplayInput
            && mobileInspectControlEnabled
            && touch.role == MobileTouchRole::None
            && mobileInspectButtonAt(touchLogicalX(touch.startX), touchLogicalY(touch.startY)))
        {
            touch.role = MobileTouchRole::InspectModifier;
        }

        if (!blockGameplayInput
            && mobileInspectControlEnabled
            && touch.role == MobileTouchRole::InspectModifier)
        {
            inspectModifierHeld = true;
        }
    }

    if (inspectModifierHeld)
    {
        for (MobileTouchPoint &touch : m_mobileTouches)
        {
            if (touch.active
                && touch.role != MobileTouchRole::InspectModifier
                && touch.role != MobileTouchRole::DebugConsoleGesture)
            {
                touch.role = MobileTouchRole::InspectTarget;
            }
        }

        m_mobilePendingHudTap = false;
        m_mobilePendingHudRelease = false;
        m_mobilePendingHudDragRelease = false;
        m_mobilePendingCameraTap = false;
        m_mobileJumpDoubleTapGesture.cancel();
    }

    bool hasMovementTouch = false;
    bool hasCameraTouch = false;

    for (const MobileTouchPoint &touch : m_mobileTouches)
    {
        if (touch.active && touch.role == MobileTouchRole::Movement)
        {
            hasMovementTouch = true;
        }
        else if (touch.active && touch.role == MobileTouchRole::Camera)
        {
            hasCameraTouch = true;
        }
    }

    for (MobileTouchPoint &touch : m_mobileTouches)
    {
        if (!touch.active || touch.role != MobileTouchRole::None)
        {
            continue;
        }

        const float startLogicalX = touchLogicalX(touch.startX);
        const float startLogicalY = touchLogicalY(touch.startY);
        const bool startsInMovementZone = pointInsideRect(
            startLogicalX,
            startLogicalY,
            MobileMovementZoneX,
            MobileMovementZoneY,
            MobileMovementZoneWidth,
            MobileMovementZoneHeight);
        const bool startsInHudZone = touchStartsInHudZone(touch.startX, touch.startY);
        const bool startsInCameraZone = startLogicalX >= MobileCameraZoneX;
        const MobileTouchRole flightControl = mobileFlightControlAt(startLogicalX, startLogicalY);

        if (!useMobileGameplayTouchControls)
        {
            touch.role = MobileTouchRole::Hud;
            touch.longPressCandidate = mobileLongPressInspectEnabled && !blockGameplayInput;
        }
        else if (flightControl != MobileTouchRole::None)
        {
            touch.role = flightControl;
        }
        else if (startsInHudZone)
        {
            touch.role = MobileTouchRole::Hud;
        }
        else if (startsInMovementZone && !hasMovementTouch)
        {
            touch.role = MobileTouchRole::Movement;
            hasMovementTouch = true;
        }
        else if (startsInCameraZone && !hasCameraTouch)
        {
            touch.role = MobileTouchRole::Camera;
            hasCameraTouch = true;
        }
        else
        {
            touch.role = MobileTouchRole::Hud;
        }

    }

    bool hasNonHudMobileTouch = false;
    bool hasHudTouch = false;
    bool hasDeferredHudTouch = false;
    bool hasInspectTargetTouch = false;
    float hudTouchX = 0.0f;
    float hudTouchY = 0.0f;
    float deferredHudTouchX = 0.0f;
    float deferredHudTouchY = 0.0f;
    float inspectTargetX = 0.0f;
    float inspectTargetY = 0.0f;

    for (MobileTouchPoint &touch : m_mobileTouches)
    {
        if (!touch.active)
        {
            continue;
        }

        if (touch.role == MobileTouchRole::FlyUp || touch.role == MobileTouchRole::FlyDown)
        {
            hasNonHudMobileTouch = true;

            if (useMobileGameplayTouchControls && mobileFlightControlsEnabled)
            {
                setMobileActionHeld(
                    touch.role == MobileTouchRole::FlyUp ? KeyboardAction::FlyUp : KeyboardAction::FlyDown);
            }
        }
        else if (touch.role == MobileTouchRole::Movement)
        {
            hasNonHudMobileTouch = true;
            const float startX = touch.startX * static_cast<float>(screenWidth);
            const float startY = touch.startY * static_cast<float>(screenHeight);
            const float deltaLogicalX = touchLogicalX(touch.x) - touchLogicalX(touch.startX);
            const float deltaLogicalY = touchLogicalY(touch.y) - touchLogicalY(touch.startY);
            const float distance = std::sqrt(deltaLogicalX * deltaLogicalX + deltaLogicalY * deltaLogicalY);
            const float clampedDistance = std::min(distance, MobileJoystickRadius);
            float clampedLogicalX = 0.0f;
            float clampedLogicalY = 0.0f;

            if (distance > 0.001f)
            {
                clampedLogicalX = deltaLogicalX * clampedDistance / distance;
                clampedLogicalY = deltaLogicalY * clampedDistance / distance;
            }

            m_frame.mobileJoystickActive = true;
            m_frame.mobileJoystickBaseX = startX;
            m_frame.mobileJoystickBaseY = startY;
            m_frame.mobileJoystickKnobX = startX + clampedLogicalX * touchScale;
            m_frame.mobileJoystickKnobY = startY + clampedLogicalY * touchScale;
            m_frame.movementSpeedScale = mobileJoystickMovementSpeedScale(
                deltaLogicalX,
                deltaLogicalY,
                MobileJoystickDeadZone,
                MobileJoystickFullSpeedRadius);

            const MobileJoystickDirection joystickDirection = quantizeMobileJoystickDirection(
                deltaLogicalX,
                deltaLogicalY,
                MobileJoystickDeadZone);

            switch (joystickDirection)
            {
                case MobileJoystickDirection::North:
                    setMobileActionHeld(KeyboardAction::Forward);
                    break;
                case MobileJoystickDirection::NorthEast:
                    setMobileActionHeld(KeyboardAction::Forward);
                    setMobileActionHeld(KeyboardAction::Right);
                    break;
                case MobileJoystickDirection::East:
                    setMobileActionHeld(KeyboardAction::Right);
                    break;
                case MobileJoystickDirection::SouthEast:
                    setMobileActionHeld(KeyboardAction::Backward);
                    setMobileActionHeld(KeyboardAction::Right);
                    break;
                case MobileJoystickDirection::South:
                    setMobileActionHeld(KeyboardAction::Backward);
                    break;
                case MobileJoystickDirection::SouthWest:
                    setMobileActionHeld(KeyboardAction::Backward);
                    setMobileActionHeld(KeyboardAction::Left);
                    break;
                case MobileJoystickDirection::West:
                    setMobileActionHeld(KeyboardAction::Left);
                    break;
                case MobileJoystickDirection::NorthWest:
                    setMobileActionHeld(KeyboardAction::Forward);
                    setMobileActionHeld(KeyboardAction::Left);
                    break;
                case MobileJoystickDirection::Neutral:
                    break;
            }
        }
        else if (touch.role == MobileTouchRole::Camera)
        {
            hasNonHudMobileTouch = true;
            m_frame.relativeMouseX += touch.deltaX * static_cast<float>(screenWidth);
            m_frame.relativeMouseY += touch.deltaY * static_cast<float>(screenHeight);

            if (touch.dragThresholdExceeded)
            {
                m_mobileJumpDoubleTapGesture.cancel();
            }
        }
        else if (touch.role == MobileTouchRole::InspectModifier)
        {
            hasNonHudMobileTouch = true;
        }
        else if ((touch.role == MobileTouchRole::InspectTarget || touch.role == MobileTouchRole::LongPressInspect)
            && !hasInspectTargetTouch)
        {
            hasNonHudMobileTouch = true;
            hasInspectTargetTouch = true;
            inspectTargetX = touch.x * static_cast<float>(screenWidth);
            inspectTargetY = touch.y * static_cast<float>(screenHeight);
        }
        else if (touch.role == MobileTouchRole::Hud
            && touch.longPressCandidate
            && !touch.dragThresholdExceeded
            && !hasHudTouch
            && !hasDeferredHudTouch)
        {
            // Undecided between a tap (clicks on release) and a long press (inspects); only the pointer follows.
            hasDeferredHudTouch = true;
            deferredHudTouchX = touch.x * static_cast<float>(screenWidth);
            deferredHudTouchY = touch.y * static_cast<float>(screenHeight);
        }
        else if (touch.role == MobileTouchRole::Hud && !hasHudTouch)
        {
            hasHudTouch = true;
            // A deferred press reaches the item under the finger's start when its drag begins.
            const bool pressAtStart = touch.longPressCandidate && !touch.dragStartDelivered;
            hudTouchX = (pressAtStart ? touch.startX : touch.x) * static_cast<float>(screenWidth);
            hudTouchY = (pressAtStart ? touch.startY : touch.y) * static_cast<float>(screenHeight);

            if (touch.dragThresholdExceeded)
            {
                m_frame.mobileTouchDragActive = true;
                m_frame.mobileTouchDragStartX = touch.startX * static_cast<float>(screenWidth);
                m_frame.mobileTouchDragStartY = touch.startY * static_cast<float>(screenHeight);

                if (!touch.dragStartDelivered)
                {
                    m_frame.mobileTouchDragStarted = true;
                    touch.dragStartDelivered = true;
                }
            }
        }
        else if (touch.role == MobileTouchRole::DebugConsoleGesture)
        {
            hasNonHudMobileTouch = true;
        }

        touch.deltaX = 0.0f;
        touch.deltaY = 0.0f;
    }

    const bool pendingHudDragIsUiGesture =
        m_mobilePendingHudDragRelease
        && (!useMobileGameplayTouchControls
            || touchStartsInHudZone(m_mobilePendingHudDragStartX, m_mobilePendingHudDragStartY));
    const bool hasMobilePointerInput = inspectModifierHeld || longPressInspectHeld || hasHudTouch
        || hasDeferredHudTouch || pendingHudDragIsUiGesture || m_mobilePendingHudTap || m_mobilePendingHudRelease;

    if (inspectModifierHeld || longPressInspectHeld)
    {
        if (hasInspectTargetTouch)
        {
            m_frame.pointerX = inspectTargetX;
            m_frame.pointerY = inspectTargetY;
        }

        leftMouseButtonHeld = false;
        rightMouseButtonHeld = true;
    }
    else if (pendingHudDragIsUiGesture)
    {
        m_frame.mobileTouchDragStartX = m_mobilePendingHudDragStartX * static_cast<float>(screenWidth);
        m_frame.mobileTouchDragStartY = m_mobilePendingHudDragStartY * static_cast<float>(screenHeight);
        if (!m_mobilePendingHudDragStartDelivered)
        {
            // Deliver the pickup before the drop even when the whole gesture fits between frames.
            m_frame.pointerX = m_frame.mobileTouchDragStartX;
            m_frame.pointerY = m_frame.mobileTouchDragStartY;
            m_frame.mobileTouchDragStarted = true;
            m_frame.mobileTouchDragActive = true;
            leftMouseButtonHeld = true;
            m_mobilePendingHudDragStartDelivered = true;
        }
        else
        {
            m_frame.pointerX = m_mobilePendingHudDragReleaseX * static_cast<float>(screenWidth);
            m_frame.pointerY = m_mobilePendingHudDragReleaseY * static_cast<float>(screenHeight);
            m_frame.mobileTouchDragReleased = true;
            leftMouseButtonHeld = false;
            m_mobilePendingHudDragRelease = false;
        }
    }
    else if (m_mobilePendingHudDragRelease)
    {
        m_mobilePendingHudDragRelease = false;
    }
    else if (hasHudTouch)
    {
        m_frame.pointerX = hudTouchX;
        m_frame.pointerY = hudTouchY;
        leftMouseButtonHeld = true;
        m_mobilePendingHudRelease = false;
    }
    else if (m_mobilePendingHudTap)
    {
        if (!useMobileGameplayTouchControls
            || touchStartsInHudZone(m_mobilePendingHudTapStartX, m_mobilePendingHudTapStartY))
        {
            m_frame.pointerX = m_mobilePendingHudTapX * static_cast<float>(screenWidth);
            m_frame.pointerY = m_mobilePendingHudTapY * static_cast<float>(screenHeight);
            leftMouseButtonHeld = true;
            m_mobilePendingHudRelease = true;
            m_mobilePendingHudReleaseX = m_mobilePendingHudTapX;
            m_mobilePendingHudReleaseY = m_mobilePendingHudTapY;
        }

        m_mobilePendingHudTap = false;
    }
    else if (m_mobilePendingHudRelease)
    {
        m_frame.pointerX = m_mobilePendingHudReleaseX * static_cast<float>(screenWidth);
        m_frame.pointerY = m_mobilePendingHudReleaseY * static_cast<float>(screenHeight);
        leftMouseButtonHeld = false;
        m_mobilePendingHudRelease = false;
    }
    else if (hasDeferredHudTouch)
    {
        m_frame.pointerX = deferredHudTouchX;
        m_frame.pointerY = deferredHudTouchY;
        leftMouseButtonHeld = false;
    }
    else if (m_mobilePendingCameraTap)
    {
        if (useMobileJumpGesture)
        {
            const float logicalX = touchLogicalX(m_mobilePendingCameraTapX);
            const float logicalY = touchLogicalY(m_mobilePendingCameraTapY);

            if (m_mobileJumpDoubleTapGesture.registerCameraTap(
                    m_mobilePendingCameraTapTimestampNanoseconds,
                    logicalX,
                    logicalY))
            {
                setMobileActionHeld(KeyboardAction::Jump);
            }
        }

        m_mobilePendingCameraTap = false;
    }

    if (!useMobileJumpGesture)
    {
        m_mobilePendingCameraTap = false;
        m_mobileJumpDoubleTapGesture.cancel();
    }

    if (hasNonHudMobileTouch && !hasHudTouch)
    {
        leftMouseButtonHeld = false;
    }

    if (hasMobilePointerInput && screenWidth > 0 && screenHeight > 0)
    {
        m_mobilePointerPosition = std::array<float, 2>{
            m_frame.pointerX / static_cast<float>(screenWidth),
            m_frame.pointerY / static_cast<float>(screenHeight)};
        m_mobilePointerFromTouch = true;
    }
#else
    static_cast<void>(mobileGameplayTouchControlsEnabled);
    static_cast<void>(mobileJumpGestureEnabled);
    static_cast<void>(mobileFlightControlsEnabled);
    static_cast<void>(mobileInspectControlEnabled);
    static_cast<void>(mobileLongPressInspectEnabled);
    static_cast<void>(touchControls);
#endif

    // Gamepad rides the same action and mouse-look paths as the keyboard and mouse.
    const uint64_t gamepadFrameTickNanoseconds = SDL_GetTicksNS();
    float gamepadDeltaSeconds = 1.0f / 60.0f;

    if (m_lastGamepadFrameTickNanoseconds != 0 && gamepadFrameTickNanoseconds > m_lastGamepadFrameTickNanoseconds)
    {
        gamepadDeltaSeconds = std::min(
            static_cast<float>(gamepadFrameTickNanoseconds - m_lastGamepadFrameTickNanoseconds) / 1000000000.0f,
            0.1f);

#if defined(__ANDROID__)
        // A frame this long was waiting on something rather than drawing: the log tells a stall from a wait.
        if (gamepadFrameTickNanoseconds - m_lastGamepadFrameTickNanoseconds > 250000000ULL)
        {
            SDL_Log("[PADDBG] frame stall %llu ms",
                static_cast<unsigned long long>(
                    (gamepadFrameTickNanoseconds - m_lastGamepadFrameTickNanoseconds) / 1000000ULL));
        }
#endif
    }

    m_lastGamepadFrameTickNanoseconds = gamepadFrameTickNanoseconds;

    if (!blockGameplayInput)
    {
        SDL_Window *pGamepadWindow = SDL_GetMouseFocus();

        if (pGamepadWindow == nullptr)
        {
            pGamepadWindow = SDL_GetKeyboardFocus();
        }

        // The cursor is free whenever gameplay mouse-look is not capturing it (desktop) or the HUD
        // is showing something other than plain gameplay (Android). Then the pad drives the pointer.
#if defined(__ANDROID__)
        const bool gamepadCursorMode = !mobileGameplayTouchControlsEnabled;
#else
        const bool gamepadCursorMode =
            pGamepadWindow == nullptr || !SDL_GetWindowRelativeMouseMode(pGamepadWindow);
#endif

        // A press that is still down when the screen changes has already been spent on the screen that saw it
        // go down. Select is mapped to Back and long-press Back opens the System layer: without this, the same
        // held press is read again as Inventory in the page that just opened and closes it in the same breath.
        const GamepadState &gamepadStateNow = m_gamepadInput.state();

        if (m_gamepadCursorWasActive && !gamepadCursorMode)
        {
            for (size_t index = 0; index < GamepadButtonCount; ++index)
            {
                if (gamepadStateNow.buttons[index])
                {
                    m_gamepadSpentInPlay[index] = true;
                }
            }
        }
        else if (!m_gamepadCursorWasActive && gamepadCursorMode)
        {
            for (size_t index = 0; index < GamepadButtonCount; ++index)
            {
                if (gamepadStateNow.buttons[index])
                {
                    m_gamepadSpentInCursor[index] = true;
                }
            }
        }

        m_gamepadCursorWasActive = gamepadCursorMode;

        const GamepadFrameResult gamepad = mapGamepadFrame(m_gamepadInput.state(), settings.gamepad, gamepadDeltaSeconds,
                                                          gamepadCursorMode,
                                                          gamepadCursorMode ? &m_gamepadSpentInCursor
                                                                            : &m_gamepadSpentInPlay,
                                                          &m_gamepadModifierState);

        // A tap is emitted on release, so the "spent" flag must survive that release frame: the mapper uses it
        // to drop a tap that had already been consumed by the screen which closed. Clearing it before mapping
        // would let the same press fire once more as a keypress.
        for (size_t index = 0; index < GamepadButtonCount; ++index)
        {
            if (!gamepadStateNow.buttons[index])
            {
                m_gamepadSpentInPlay[index] = false;
                m_gamepadSpentInCursor[index] = false;
            }
        }

        // The command wheel is the pad's route to every keyboard action. While it is up the pad is a menu: the
        // D-pad walks the list, A fires the highlighted action, B or Start dismiss. Nothing else reaches gameplay.
        m_frame.gamepadCommandWheelActive = gamepad.commandWheelOpen;
        m_frame.gamepadCommandWheelSelection = m_gamepadCommandWheelSelection;

        if (gamepad.commandWheelOpen)
        {
            const int actionCount = static_cast<int>(KeyboardActionCount);
            const int step = (gamepad.navigateUp ? -1 : 0) + (gamepad.navigateDown ? 1 : 0);

            if (step != m_gamepadWheelStep)
            {
                m_gamepadWheelStep = step;

                if (step != 0)
                {
                    m_gamepadCommandWheelSelection =
                        (m_gamepadCommandWheelSelection + step + actionCount) % actionCount;
                    m_gamepadWheelNextRepeatNanoseconds = gamepadFrameTickNanoseconds
                        + static_cast<uint64_t>(
                            std::max(settings.gamepad.cursorRepeatDelaySeconds, 0.0f) * 1.0e9f);
                }
            }
            else if (step != 0 && gamepadFrameTickNanoseconds >= m_gamepadWheelNextRepeatNanoseconds)
            {
                m_gamepadCommandWheelSelection = (m_gamepadCommandWheelSelection + step + actionCount) % actionCount;
                m_gamepadWheelNextRepeatNanoseconds = gamepadFrameTickNanoseconds
                    + static_cast<uint64_t>(
                        std::max(settings.gamepad.cursorRepeatIntervalSeconds, 0.01f) * 1.0e9f);
            }

            if (gamepad.cursorLeftHeld && !m_gamepadPreviousWheelAccept)
            {
                actionHeld[keyboardActionIndex(static_cast<KeyboardAction>(m_gamepadCommandWheelSelection))] = true;
                m_gamepadModifierState.commandWheelOpen = false;
                m_gamepadWheelStep = 0;
            }
            m_gamepadPreviousWheelAccept = gamepad.cursorLeftHeld;

            if (gamepad.escapeHeld && !m_gamepadPreviousWheelDismiss)
            {
                m_gamepadModifierState.commandWheelOpen = false;
                m_gamepadWheelStep = 0;
            }
            m_gamepadPreviousWheelDismiss = gamepad.escapeHeld;
        }
        else
        {
            m_gamepadPreviousWheelAccept = false;
            m_gamepadPreviousWheelDismiss = false;
            m_gamepadWheelStep = 0;
        }

        {
            // A press that changes the screen belongs to the screen that saw it go down. Waiting for the next
            // frame to notice the screen has changed is one frame too late: by then the same held press has
            // already been read on the new screen as its own key - Back closing the page it just opened, B
            // swinging a sword or turning combat turn-based the moment the conversation it backed out of ends.
            // So the press that was spent is latched the frame it is spent, and stays quiet until it is let go.
            for (const GamepadButtonDefinition &definition : gamepadButtonDefinitions())
            {
                const size_t index = gamepadButtonIndex(definition.button);

                if (!gamepadStateNow.buttons[index])
                {
                    continue;
                }

                // A tap/hold candidate has not emitted anything yet. It must not be marked spent on keydown,
                // or the tap it is waiting to emit on keyup would be swallowed by its own spent flag.
                if (m_gamepadModifierState.pendingTap[index])
                {
                    continue;
                }

                const KeyboardAction action = settings.gamepad.action(definition.button, gamepad.activeLayer);
                bool spent = action == GamepadMenuAction
                    || (gamepad.activeLayer == GamepadLayer::Function
                        && definition.button == GamepadButton::RightShoulder)
                    || (gamepad.activeLayer == GamepadLayer::System && definition.button == GamepadButton::Back);

                if (!spent && gamepadCursorMode
                    && (definition.button == GamepadButton::East || definition.button == GamepadButton::Back))
                {
                    spent = true;
                }

                // Anything but walking opens a screen or closes one; walking is merely held.
                if (!spent && action != GamepadUnboundAction && action != KeyboardAction::Forward
                    && action != KeyboardAction::Backward && action != KeyboardAction::Left
                    && action != KeyboardAction::Right && gamepad.actionHeld[keyboardActionIndex(action)])
                {
                    spent = true;
                }

                if (spent)
                {
                    m_gamepadSpentInPlay[index] = true;
                    m_gamepadSpentInCursor[index] = true;
                }
            }
        }

        if (gamepadCursorMode)
        {
            // A D-pad press moves the focus one control and repeats while held, like a console's list: the pads of
            // a screen (a conversation's topics, a shop's rows, the slots of the character page) are not a grid the
            // pad can count, so the screen itself reports what it has put on it and the focus walks that.
            //
            // The right stick is not a second D-pad. It is the mouse: it moves the pointer wherever the player
            // aims it and leaves the choice of what is under it to the screen's own hover, which is what a
            // player reaching for something out of the focus order expects.
            int stepMask = (gamepad.navigateUp ? 1 : 0) | (gamepad.navigateDown ? 2 : 0)
                | (gamepad.navigateLeft ? 4 : 0) | (gamepad.navigateRight ? 8 : 0);

            bool applyStep = false;

            if (stepMask != 0)
            {
                if (stepMask != m_gamepadCursorStepMask)
                {
                    applyStep = true;
                    m_gamepadCursorNextRepeatNanoseconds = gamepadFrameTickNanoseconds
                        + static_cast<uint64_t>(std::max(settings.gamepad.cursorRepeatDelaySeconds, 0.0f) * 1.0e9f);
                }
                else if (gamepadFrameTickNanoseconds >= m_gamepadCursorNextRepeatNanoseconds)
                {
                    applyStep = true;
                    m_gamepadCursorNextRepeatNanoseconds = gamepadFrameTickNanoseconds
                        + static_cast<uint64_t>(
                            std::max(settings.gamepad.cursorRepeatIntervalSeconds, 0.01f) * 1.0e9f);
                }
            }

            m_gamepadCursorStepMask = stepMask;

#if defined(__ANDROID__) || defined(OPENYAMM_IOS)
            // No real mouse here, so the engine owns the pointer: it starts in the middle of the screen (a corner
            // is never over a panel), and a finger that moves it takes it over.
            if (m_mobilePointerFromTouch)
            {
                m_gamepadCursorX = m_frame.pointerX;
                m_gamepadCursorY = m_frame.pointerY;
                m_gamepadCursorPlaced = true;
                GameplayUiFocus::clearFocus();
            }
            else if (!m_gamepadCursorPlaced)
            {
                m_gamepadCursorX = screenWidth > 0 ? static_cast<float>(screenWidth) * 0.5f : 0.0f;
                m_gamepadCursorY = screenHeight > 0 ? static_cast<float>(screenHeight) * 0.5f : 0.0f;
                m_gamepadCursorPlaced = true;
            }
#else
            // A desktop's mouse stays the pointer of record: the pad only borrows it while it is navigating.
            m_gamepadCursorX = m_frame.pointerX;
            m_gamepadCursorY = m_frame.pointerY;
#endif

            const bool stickMoved = gamepad.cursorDeltaX != 0.0f || gamepad.cursorDeltaY != 0.0f;

            // Taking the stick is taking the mouse: the pointer goes where it is aimed, and the focus ring - which
            // marks the control the D-pad last walked to - is no longer what the player is pointing at.
            if (stickMoved)
            {
                GameplayUiFocus::clearFocus();
            }

            if (applyStep && m_menuScreenActive)
            {
                // A menu screen keeps its own keyboard focus list (MenuDesignScreen). The arrows are that list's
                // input, and Return is what presses the focused control.
                static constexpr SDL_Scancode MenuStepKeys[] = {SDL_SCANCODE_UP, SDL_SCANCODE_DOWN,
                                                               SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT};

                for (int bit = 0; bit < 4; ++bit)
                {
                    if ((stepMask & (1 << bit)) == 0)
                    {
                        continue;
                    }

                    m_frame.keyboardHeld[MenuStepKeys[bit]] = true;
                    ++m_frame.keyboardPressCounts[MenuStepKeys[bit]];
                }
            }
            else if (applyStep && screenWidth > 0 && screenHeight > 0)
            {
                // Nothing focused yet: the press enters the screen, it does not enter it and walk one more step.
                // Doing both made the first press land two entries away from where the player was looking.
                if (!GameplayUiFocus::hasFocus())
                {
                    const GameplayUiFocus::Direction entry = (stepMask & 1) != 0   ? GameplayUiFocus::Direction::Up
                        : (stepMask & 2) != 0                                      ? GameplayUiFocus::Direction::Down
                        : (stepMask & 4) != 0                                      ? GameplayUiFocus::Direction::Left
                                                                                   : GameplayUiFocus::Direction::Right;

                    if (!GameplayUiFocus::focusEntry(entry, m_gamepadCursorX, m_gamepadCursorY))
                    {
                        // The screen's controls have not been drawn yet this frame. The press is held for a moment
                        // instead of dropped, so opening a panel and pressing down in the same breath still lands.
                        m_gamepadPendingFocusStepMask = stepMask;
                        m_gamepadPendingFocusStepUntil =
                            gamepadFrameTickNanoseconds + 500000000ULL;
                    }
                }
                else
                {
                    if ((stepMask & 1) != 0)
                    {
                        GameplayUiFocus::move(GameplayUiFocus::Direction::Up);
                    }

                    if ((stepMask & 2) != 0)
                    {
                        GameplayUiFocus::move(GameplayUiFocus::Direction::Down);
                    }

                    if ((stepMask & 4) != 0)
                    {
                        GameplayUiFocus::move(GameplayUiFocus::Direction::Left);
                    }

                    if ((stepMask & 8) != 0)
                    {
                        GameplayUiFocus::move(GameplayUiFocus::Direction::Right);
                    }
                }
            }

            if (m_gamepadPendingFocusStepMask != 0 && gamepadFrameTickNanoseconds < m_gamepadPendingFocusStepUntil
                && screenWidth > 0 && screenHeight > 0 && GameplayUiFocus::targetCount() > 0)
            {
                const int pending = m_gamepadPendingFocusStepMask;
                m_gamepadPendingFocusStepMask = 0;

                const GameplayUiFocus::Direction entry = (pending & 1) != 0   ? GameplayUiFocus::Direction::Up
                    : (pending & 2) != 0                                      ? GameplayUiFocus::Direction::Down
                    : (pending & 4) != 0                                      ? GameplayUiFocus::Direction::Left
                                                                              : GameplayUiFocus::Direction::Right;
                GameplayUiFocus::focusEntry(entry, m_gamepadCursorX, m_gamepadCursorY);
            }

            GameplayUiFocus::Target focusTarget = {};
            const bool hasFocus = GameplayUiFocus::focusRect(focusTarget);

            if (screenWidth > 0 && screenHeight > 0 && hasFocus)
            {
                // The pointer sits on the middle of the focused control, so the screen's own hover test lights it
                // up and an A press clicks it: one hit-test path, the one the mouse already uses.
                m_gamepadCursorX = focusTarget.x + focusTarget.width * 0.5f;
                m_gamepadCursorY = focusTarget.y + focusTarget.height * 0.5f;
            }
            else if (stickMoved && screenWidth > 0 && screenHeight > 0)
            {
                m_gamepadCursorX = std::clamp(m_gamepadCursorX + gamepad.cursorDeltaX, 0.0f,
                                              static_cast<float>(screenWidth - 1));
                m_gamepadCursorY = std::clamp(m_gamepadCursorY + gamepad.cursorDeltaY, 0.0f,
                                              static_cast<float>(screenHeight - 1));
            }

            if (screenWidth > 0 && screenHeight > 0)
            {
                m_frame.pointerX = m_gamepadCursorX;
                m_frame.pointerY = m_gamepadCursorY;

                if (pGamepadWindow != nullptr)
                {
                    SDL_WarpMouseInWindow(pGamepadWindow, m_gamepadCursorX, m_gamepadCursorY);
                }
            }

            {
                // DEBUG-PAD-CLICK
                static bool dbgLmb = false;
                static int dbgFocus = -1;

                if (leftMouseButtonHeld != dbgLmb || (hasFocus ? 1 : 0) != dbgFocus)
                {
                    SDL_Log("[PADDBG] lmb=%d focus=%d rect=%.0f,%.0f,%.0fx%.0f ptr=%.0f,%.0f physical=%d",
                            static_cast<int>(leftMouseButtonHeld), static_cast<int>(hasFocus), focusTarget.x,
                            focusTarget.y, focusTarget.width, focusTarget.height, m_frame.pointerX, m_frame.pointerY,
                            static_cast<int>(physicalLeftMouseButtonHeld));
                    dbgLmb = leftMouseButtonHeld;
                    dbgFocus = hasFocus ? 1 : 0;
                }
            }

            if (m_menuScreenActive)
            {
                // A menu screen's controls answer Return, not a click, so the pad's A is handed over as one and the
                // left button stays quiet: otherwise the button under the pointer and the focused button could both
                // act on a single press.
                if (gamepad.cursorLeftHeld)
                {
                    m_frame.keyboardHeld[SDL_SCANCODE_RETURN] = true;

                    if (!m_previousMenuAcceptHeld)
                    {
                        ++m_frame.keyboardPressCounts[SDL_SCANCODE_RETURN];
                    }
                }

                m_previousMenuAcceptHeld = gamepad.cursorLeftHeld;
            }
            else
            {
                // A click is a press and a release, and screens that answer on the release - a shop's row, a bag's
                // slot - waited for the player to let go, which read as the pad being slow. The pad's A is handed
                // over as a tap: down for a couple of frames, then up, so the screen answers while the thumb is
                // still on the button. Holding it does not repeat the click; the next one needs a fresh press.
                if (gamepad.cursorLeftHeld && !m_gamepadPreviousCursorLeft)
                {
                    m_gamepadClickPulseFrames = 2;
                }

                if (m_gamepadClickPulseFrames > 0)
                {
                    leftMouseButtonHeld = true;
                    --m_gamepadClickPulseFrames;
                }

                m_gamepadPreviousCursorLeft = gamepad.cursorLeftHeld;
            }

            rightMouseButtonHeld = rightMouseButtonHeld || gamepad.cursorRightHeld;

#if defined(__ANDROID__)
            // Android paints no system cursor for a gamepad, so the activity draws the pointer the pad
            // moves. It shows while the pad is in use and steps aside when a finger takes over.
            const GamepadState &gamepadState = m_gamepadInput.state();
            const bool gamepadActive =
                std::fabs(gamepadState.leftX) > 0.2f || std::fabs(gamepadState.leftY) > 0.2f
                || std::fabs(gamepadState.rightX) > 0.2f || std::fabs(gamepadState.rightY) > 0.2f
                || std::any_of(gamepadState.buttons.begin(), gamepadState.buttons.end(),
                               [](bool pressed)
                               {
                                   return pressed;
                               });

            if (gamepadActive)
            {
                m_gamepadCursorVisibleUntilNanoseconds = gamepadFrameTickNanoseconds + 4000000000ULL;
            }

            const bool showGamepadCursor = screenWidth > 0 && screenHeight > 0 && !m_mobilePointerFromTouch
                && gamepadFrameTickNanoseconds < m_gamepadCursorVisibleUntilNanoseconds;

            if (showGamepadCursor || m_gamepadCursorPublished != showGamepadCursor)
            {
                publishGamepadCursor(m_frame.pointerX, m_frame.pointerY, static_cast<float>(screenWidth),
                                     static_cast<float>(screenHeight), showGamepadCursor, focusTarget.x,
                                     focusTarget.y, focusTarget.width, focusTarget.height,
                                     showGamepadCursor && hasFocus);
                m_gamepadCursorPublished = showGamepadCursor;
            }
#endif
        }
#if defined(__ANDROID__)
        else if (m_gamepadCursorPublished)
        {
            publishGamepadCursor(0.0f, 0.0f, 1.0f, 1.0f, false, 0.0f, 0.0f, 0.0f, 0.0f, false);
            m_gamepadCursorPublished = false;
        }
#endif

        if (!gamepadCursorMode)
        {
            // The next screen the pad drives starts with the pointer in the middle again.
            m_gamepadCursorPlaced = false;
            m_gamepadCursorStepMask = 0;
        }

        // Dismissing the wheel with B must not also open the pause menu behind it. Keep the latch held until
        // the button is let go, the same way a screen change spends the press that caused it.
        const bool wheelDismissed = gamepad.commandWheelOpen && gamepad.escapeHeld;

        if (gamepad.escapeHeld && !wheelDismissed)
        {
            m_frame.keyboardHeld[SDL_SCANCODE_ESCAPE] = true;

            if (!m_previousGamepadEscapeHeld)
            {
                ++m_frame.keyboardPressCounts[SDL_SCANCODE_ESCAPE];
            }
        }

        m_previousGamepadEscapeHeld = gamepad.escapeHeld || wheelDismissed;

        for (const KeyboardBindingDefinition &definition : keyboardBindingDefinitions())
        {
            const size_t actionIndex = keyboardActionIndex(definition.action);

            if (!gamepad.actionHeld[actionIndex])
            {
                continue;
            }

            actionHeld[actionIndex] = true;

            const SDL_Scancode scancode = settings.keyboard.keyboardBinding(definition.action);
            if (scancode > SDL_SCANCODE_UNKNOWN && scancode < SDL_SCANCODE_COUNT)
            {
                m_frame.keyboardHeld[scancode] = true;
            }
        }

        m_frame.relativeMouseX += gamepad.lookDeltaX;
        m_frame.relativeMouseY += gamepad.lookDeltaY;
    }

    m_frame.leftMouseButton = buildButtonState(leftMouseButtonHeld, m_previousLeftMouseButtonHeld);
    m_frame.rightMouseButton = buildButtonState(rightMouseButtonHeld, m_previousRightMouseButtonHeld);
    m_frame.middleMouseButton = buildButtonState(middleMouseButtonHeld, m_previousMiddleMouseButtonHeld);

    for (size_t actionIndex = 0; actionIndex < actionHeld.size(); ++actionIndex)
    {
        m_frame.actions[actionIndex] = buildButtonState(actionHeld[actionIndex], m_previousActionHeld[actionIndex]);
        const InputBindingKind kind = settings.keyboard.bindings[actionIndex].kind;
        if (kind == InputBindingKind::MouseWheelUp || kind == InputBindingKind::MouseWheelDown)
        {
            m_frame.actions[actionIndex].pressed = actionHeld[actionIndex];
        }
    }

    m_previousKeyboardHeld = m_frame.keyboardHeld;
    m_previousActionHeld = actionHeld;
    m_previousLeftMouseButtonHeld = leftMouseButtonHeld;
    m_previousRightMouseButtonHeld = rightMouseButtonHeld;
    m_previousMiddleMouseButtonHeld = middleMouseButtonHeld;
}

const GameplayInputFrame &GameInputSystem::frame() const
{
    return m_frame;
}

GameplayInputFrame &GameInputSystem::frame()
{
    return m_frame;
}

void GameInputSystem::resetRelativeMouseMotion()
{
    m_pendingRelativeMouseX = 0.0f;
    m_pendingRelativeMouseY = 0.0f;
    m_frame.relativeMouseX = 0.0f;
    m_frame.relativeMouseY = 0.0f;
}

void GameInputSystem::suppressMouseButtonsUntilReleased()
{
    m_suppressLeftMouseButtonUntilReleased = true;
    m_suppressRightMouseButtonUntilReleased = true;
    m_suppressMiddleMouseButtonUntilReleased = true;
    m_previousLeftMouseButtonHeld = false;
    m_previousRightMouseButtonHeld = false;
    m_previousMiddleMouseButtonHeld = false;
}

void GameInputSystem::setHudScreenState(int state)
{
    m_hudScreenState = state;
}

void GameInputSystem::setMenuScreenActive(bool active)
{
    if (m_menuScreenActive == active)
    {
        return;
    }

    m_menuScreenActive = active;
    m_previousMenuAcceptHeld = false;
    // The menu screen has its own focus list; a ring left over from the HUD behind it means nothing there.
    GameplayUiFocus::clearFocus();
}

void GameInputSystem::guardClicksAfterWindowOpened()
{
    const uint64_t now = SDL_GetTicksNS();
    const bool buttonHeld = SDL_GetMouseState(nullptr, nullptr) != 0;
    const bool recentClick = m_lastMouseButtonDownNanoseconds != 0
        && now - std::min(now, m_lastMouseButtonDownNanoseconds) <= ClickOpenedWindowNanoseconds;

    if (!buttonHeld && !recentClick)
    {
        return;
    }

    suppressMouseButtonsUntilReleased();
    m_clickGuardUntilNanoseconds = now + WindowClickGuardNanoseconds;
}
} // namespace OpenYAMM::Game
