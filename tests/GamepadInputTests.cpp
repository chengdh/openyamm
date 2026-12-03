#include "doctest/doctest.h"

#include "game/app/GamepadInput.h"
#include "game/app/GameSettings.h"

#include <filesystem>
#include <fstream>

using namespace OpenYAMM::Game;

namespace
{
GamepadState connectedState()
{
    GamepadState state = {};
    state.connected = true;
    return state;
}
} // namespace

TEST_CASE("gamepad mapping ignores a disconnected pad")
{
    GamepadState state = {};
    state.leftY = -1.0f;
    state.buttons[gamepadButtonIndex(GamepadButton::South)] = true;

    const GamepadFrameResult result = mapGamepadFrame(state, GamepadSettings{}, 1.0f / 60.0f);

    CHECK_FALSE(result.actionHeld[keyboardActionIndex(KeyboardAction::Forward)]);
    CHECK_FALSE(result.actionHeld[keyboardActionIndex(KeyboardAction::Trigger)]);
    CHECK(result.lookDeltaX == 0.0f);
}

TEST_CASE("gamepad mapping ignores a disabled pad")
{
    GamepadState state = connectedState();
    state.leftY = -1.0f;
    GamepadSettings settings = {};
    settings.enabled = false;

    const GamepadFrameResult result = mapGamepadFrame(state, settings, 1.0f / 60.0f);

    CHECK_FALSE(result.actionHeld[keyboardActionIndex(KeyboardAction::Forward)]);
}

TEST_CASE("left stick inside the deadzone does not move")
{
    GamepadState state = connectedState();
    state.leftX = 0.1f;
    state.leftY = -0.1f;

    const GamepadFrameResult result = mapGamepadFrame(state, GamepadSettings{}, 1.0f / 60.0f);

    CHECK_FALSE(result.actionHeld[keyboardActionIndex(KeyboardAction::Forward)]);
    CHECK_FALSE(result.actionHeld[keyboardActionIndex(KeyboardAction::Right)]);
    CHECK_FALSE(result.movementActive);
}

TEST_CASE("left stick maps to forward backward left and right")
{
    GamepadSettings settings = {};

    GamepadState state = connectedState();
    state.leftY = -0.9f;
    GamepadFrameResult result = mapGamepadFrame(state, settings, 1.0f / 60.0f);
    CHECK(result.actionHeld[keyboardActionIndex(KeyboardAction::Forward)]);
    CHECK_FALSE(result.actionHeld[keyboardActionIndex(KeyboardAction::Backward)]);
    CHECK(result.movementActive);

    state = connectedState();
    state.leftY = 0.9f;
    result = mapGamepadFrame(state, settings, 1.0f / 60.0f);
    CHECK(result.actionHeld[keyboardActionIndex(KeyboardAction::Backward)]);

    state = connectedState();
    state.leftX = -0.9f;
    result = mapGamepadFrame(state, settings, 1.0f / 60.0f);
    CHECK(result.actionHeld[keyboardActionIndex(KeyboardAction::Left)]);
    CHECK_FALSE(result.actionHeld[keyboardActionIndex(KeyboardAction::Right)]);

    state = connectedState();
    state.leftX = 0.9f;
    result = mapGamepadFrame(state, settings, 1.0f / 60.0f);
    CHECK(result.actionHeld[keyboardActionIndex(KeyboardAction::Right)]);
}

TEST_CASE("diagonal left stick holds two movement actions")
{
    GamepadState state = connectedState();
    state.leftX = 0.7f;
    state.leftY = -0.7f;

    const GamepadFrameResult result = mapGamepadFrame(state, GamepadSettings{}, 1.0f / 60.0f);

    CHECK(result.actionHeld[keyboardActionIndex(KeyboardAction::Forward)]);
    CHECK(result.actionHeld[keyboardActionIndex(KeyboardAction::Right)]);
}

TEST_CASE("dpad defaults to movement")
{
    GamepadState state = connectedState();
    state.buttons[gamepadButtonIndex(GamepadButton::DpadUp)] = true;
    state.buttons[gamepadButtonIndex(GamepadButton::DpadLeft)] = true;

    const GamepadFrameResult result = mapGamepadFrame(state, GamepadSettings{}, 1.0f / 60.0f);

    CHECK(result.actionHeld[keyboardActionIndex(KeyboardAction::Forward)]);
    CHECK(result.actionHeld[keyboardActionIndex(KeyboardAction::Left)]);
    CHECK(result.movementActive);
}

TEST_CASE("right stick produces look motion scaled by time and sensitivity")
{
    GamepadSettings settings = {};
    settings.lookSensitivity = 1.0f;

    GamepadState state = connectedState();
    state.rightX = 1.0f;
    const GamepadFrameResult full = mapGamepadFrame(state, settings, 0.5f);
    CHECK(full.lookDeltaX == doctest::Approx(GamepadLookPixelsPerSecond * 0.5f));
    CHECK(full.lookDeltaY == 0.0f);

    const GamepadFrameResult half = mapGamepadFrame(state, settings, 0.25f);
    CHECK(half.lookDeltaX == doctest::Approx(full.lookDeltaX * 0.5f));

    settings.lookSensitivity = 2.0f;
    const GamepadFrameResult fast = mapGamepadFrame(state, settings, 0.5f);
    CHECK(fast.lookDeltaX == doctest::Approx(full.lookDeltaX * 2.0f));
}

TEST_CASE("right stick inside the deadzone does not look and deadzone edge is rescaled to zero")
{
    GamepadSettings settings = {};
    settings.deadzone = 0.25f;

    GamepadState state = connectedState();
    state.rightX = 0.2f;
    CHECK(mapGamepadFrame(state, settings, 1.0f).lookDeltaX == 0.0f);

    state.rightX = 0.25f;
    CHECK(mapGamepadFrame(state, settings, 1.0f).lookDeltaX == doctest::Approx(0.0f));

    state.rightX = 0.625f;
    CHECK(mapGamepadFrame(state, settings, 1.0f).lookDeltaX == doctest::Approx(GamepadLookPixelsPerSecond * 0.5f));
}

TEST_CASE("right stick vertical look follows the invert setting")
{
    GamepadSettings settings = {};
    GamepadState state = connectedState();
    state.rightY = 1.0f;

    CHECK(mapGamepadFrame(state, settings, 1.0f).lookDeltaY > 0.0f);

    settings.invertLookY = true;
    CHECK(mapGamepadFrame(state, settings, 1.0f).lookDeltaY < 0.0f);
}

TEST_CASE("buttons map to their bound actions and unbound buttons do nothing")
{
    GamepadSettings settings = {};
    settings.setAction(GamepadButton::South, KeyboardAction::Trigger);
    settings.setAction(GamepadButton::East, GamepadUnboundAction);

    GamepadState state = connectedState();
    state.buttons[gamepadButtonIndex(GamepadButton::South)] = true;
    state.buttons[gamepadButtonIndex(GamepadButton::East)] = true;

    const GamepadFrameResult result = mapGamepadFrame(state, settings, 1.0f / 60.0f);

    CHECK(result.actionHeld[keyboardActionIndex(KeyboardAction::Trigger)]);
    int heldCount = 0;
    for (bool held : result.actionHeld)
    {
        heldCount += held ? 1 : 0;
    }
    CHECK(heldCount == 1);
}

TEST_CASE("default layout binds the documented actions")
{
    const GamepadSettings settings = {};

    CHECK(settings.action(GamepadButton::RightTrigger) == KeyboardAction::Attack);
    CHECK(settings.action(GamepadButton::LeftTrigger) == KeyboardAction::Jump);
    CHECK(settings.action(GamepadButton::South) == KeyboardAction::Trigger);
    CHECK(settings.action(GamepadButton::East) == KeyboardAction::Combat);
    CHECK(settings.action(GamepadButton::West) == KeyboardAction::Use);
    CHECK(settings.action(GamepadButton::North) == KeyboardAction::Cast);
    CHECK(settings.action(GamepadButton::LeftShoulder) == KeyboardAction::CastReady);
    CHECK(settings.action(GamepadButton::RightShoulder) == KeyboardAction::CharCycle);
    CHECK(settings.action(GamepadButton::Start) == GamepadMenuAction);
    CHECK(settings.action(GamepadButton::Back) == KeyboardAction::Inventory);
    CHECK(settings.action(GamepadButton::LeftStick) == KeyboardAction::AlwaysRun);
    CHECK(settings.action(GamepadButton::RightStick) == KeyboardAction::QuickRef);
}

TEST_CASE("gamepad action names round trip and accept none")
{
    CHECK(parseGamepadActionName("attack") == KeyboardAction::Attack);
    CHECK(parseGamepadActionName("Cast Ready") == KeyboardAction::CastReady);
    CHECK(parseGamepadActionName("cast_ready") == KeyboardAction::CastReady);
    CHECK(parseGamepadActionName("none") == GamepadUnboundAction);
    CHECK(parseGamepadActionName("") == GamepadUnboundAction);
    CHECK(parseGamepadActionName("bogus") == GamepadUnboundAction);
    CHECK(gamepadActionName(KeyboardAction::CastReady) == "cast_ready");
    CHECK(gamepadActionName(GamepadUnboundAction) == "none");
    CHECK(parseGamepadActionName("menu") == GamepadMenuAction);
    CHECK(parseGamepadActionName("escape") == GamepadMenuAction);
    CHECK(gamepadActionName(GamepadMenuAction) == "menu");
}

TEST_CASE("start opens the menu as escape in gameplay and back only closes in cursor mode")
{
    GamepadState state = connectedState();
    state.buttons[gamepadButtonIndex(GamepadButton::Start)] = true;
    CHECK(mapGamepadFrame(state, GamepadSettings{}, 1.0f / 60.0f, false).escapeHeld);
    CHECK(mapGamepadFrame(state, GamepadSettings{}, 1.0f / 60.0f, true).escapeHeld);

    state = connectedState();
    state.buttons[gamepadButtonIndex(GamepadButton::Back)] = true;
    const GamepadFrameResult gameplay = mapGamepadFrame(state, GamepadSettings{}, 1.0f / 60.0f, false);
    CHECK_FALSE(gameplay.escapeHeld);
    CHECK(gameplay.actionHeld[keyboardActionIndex(KeyboardAction::Inventory)]);
    CHECK(mapGamepadFrame(state, GamepadSettings{}, 1.0f / 60.0f, true).escapeHeld);
}

TEST_CASE("gamepad settings load from and save to the ini gamepad section")
{
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "openyamm_gamepad_settings_test.ini";

    {
        std::ofstream output(path);
        output << "[gamepad]\n"
               << "enabled=false\n"
               << "deadzone=0.4\n"
               << "look_sensitivity=1.5\n"
               << "invert_look_y=true\n"
               << "a=attack\n"
               << "rt=none\n"
               << "dpad_up=look_up\n";
    }

    std::string error;
    const std::optional<GameSettings> loaded = loadGameSettings(path, error);
    REQUIRE(loaded.has_value());
    CHECK_FALSE(loaded->gamepad.enabled);
    CHECK(loaded->gamepad.deadzone == doctest::Approx(0.4f));
    CHECK(loaded->gamepad.lookSensitivity == doctest::Approx(1.5f));
    CHECK(loaded->gamepad.invertLookY);
    CHECK(loaded->gamepad.action(GamepadButton::South) == KeyboardAction::Attack);
    CHECK(loaded->gamepad.action(GamepadButton::RightTrigger) == GamepadUnboundAction);
    CHECK(loaded->gamepad.action(GamepadButton::DpadUp) == KeyboardAction::LookUp);
    CHECK(loaded->gamepad.action(GamepadButton::East) == KeyboardAction::Combat);

    REQUIRE(saveGameSettings(path, *loaded, error));
    const std::optional<GameSettings> reloaded = loadGameSettings(path, error);
    REQUIRE(reloaded.has_value());
    CHECK_FALSE(reloaded->gamepad.enabled);
    CHECK(reloaded->gamepad.deadzone == doctest::Approx(0.4f));
    CHECK(reloaded->gamepad.action(GamepadButton::South) == KeyboardAction::Attack);
    CHECK(reloaded->gamepad.action(GamepadButton::RightTrigger) == GamepadUnboundAction);
    CHECK(reloaded->gamepad.action(GamepadButton::DpadUp) == KeyboardAction::LookUp);

    std::filesystem::remove(path);
}

TEST_CASE("gamepad input tracks SDL button and axis events")
{
    GamepadInput input;

    SDL_Event buttonDown = {};
    buttonDown.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    buttonDown.gbutton.which = 7;
    buttonDown.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
    buttonDown.gbutton.down = true;
    input.handleSdlEvent(buttonDown);
    CHECK(input.state().buttons[gamepadButtonIndex(GamepadButton::South)]);

    SDL_Event buttonUp = buttonDown;
    buttonUp.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
    buttonUp.gbutton.down = false;
    input.handleSdlEvent(buttonUp);
    CHECK_FALSE(input.state().buttons[gamepadButtonIndex(GamepadButton::South)]);

    SDL_Event axis = {};
    axis.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    axis.gaxis.which = 7;
    axis.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTY;
    axis.gaxis.value = -32768;
    input.handleSdlEvent(axis);
    CHECK(input.state().leftY == doctest::Approx(-1.0f));

    axis.gaxis.axis = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    axis.gaxis.value = 32767;
    input.handleSdlEvent(axis);
    CHECK(input.state().buttons[gamepadButtonIndex(GamepadButton::RightTrigger)]);

    axis.gaxis.value = 0;
    input.handleSdlEvent(axis);
    CHECK_FALSE(input.state().buttons[gamepadButtonIndex(GamepadButton::RightTrigger)]);
}

TEST_CASE("cursor mode diverts the right stick to pointer motion instead of look")
{
    GamepadSettings settings = {};
    GamepadState state = connectedState();
    state.rightX = 1.0f;
    state.rightY = -1.0f;

    const GamepadFrameResult cursor = mapGamepadFrame(state, settings, 0.5f, true);
    CHECK(cursor.lookDeltaX == 0.0f);
    CHECK(cursor.lookDeltaY == 0.0f);
    CHECK(cursor.cursorDeltaX == doctest::Approx(GamepadCursorPixelsPerSecond * 0.5f));
    CHECK(cursor.cursorDeltaY == doctest::Approx(-GamepadCursorPixelsPerSecond * 0.5f));

    settings.invertLookY = true;
    const GamepadFrameResult inverted = mapGamepadFrame(state, settings, 0.5f, true);
    CHECK(inverted.cursorDeltaY == doctest::Approx(cursor.cursorDeltaY));

    const GamepadFrameResult gameplay = mapGamepadFrame(state, settings, 0.5f, false);
    CHECK(gameplay.cursorDeltaX == 0.0f);
    CHECK(gameplay.lookDeltaX != 0.0f);
}

TEST_CASE("cursor mode turns A B and Back into clicks and escape without firing their actions")
{
    GamepadState state = connectedState();
    state.buttons[gamepadButtonIndex(GamepadButton::South)] = true;
    state.buttons[gamepadButtonIndex(GamepadButton::East)] = true;
    state.buttons[gamepadButtonIndex(GamepadButton::Back)] = true;
    state.buttons[gamepadButtonIndex(GamepadButton::North)] = true;

    const GamepadFrameResult cursor = mapGamepadFrame(state, GamepadSettings{}, 1.0f / 60.0f, true);
    CHECK(cursor.cursorLeftHeld);
    CHECK(cursor.cursorRightHeld);
    CHECK(cursor.escapeHeld);
    CHECK_FALSE(cursor.actionHeld[keyboardActionIndex(KeyboardAction::Trigger)]);
    CHECK_FALSE(cursor.actionHeld[keyboardActionIndex(KeyboardAction::Combat)]);
    CHECK_FALSE(cursor.actionHeld[keyboardActionIndex(KeyboardAction::Inventory)]);
    CHECK(cursor.actionHeld[keyboardActionIndex(KeyboardAction::Cast)]);

    const GamepadFrameResult gameplay = mapGamepadFrame(state, GamepadSettings{}, 1.0f / 60.0f, false);
    CHECK_FALSE(gameplay.cursorLeftHeld);
    CHECK(gameplay.actionHeld[keyboardActionIndex(KeyboardAction::Trigger)]);
    CHECK(gameplay.actionHeld[keyboardActionIndex(KeyboardAction::Combat)]);
}

TEST_CASE("cursor mode steps the pointer with the D-pad and stops the sticks walking")
{
    GamepadState state = connectedState();
    state.leftX = 1.0f;
    state.leftY = -1.0f;
    state.buttons[gamepadButtonIndex(GamepadButton::DpadDown)] = true;
    state.buttons[gamepadButtonIndex(GamepadButton::DpadRight)] = true;

    const GamepadFrameResult cursor = mapGamepadFrame(state, GamepadSettings{}, 1.0f / 60.0f, true);
    CHECK(cursor.navigateDown);
    CHECK(cursor.navigateRight);
    CHECK_FALSE(cursor.navigateUp);
    CHECK_FALSE(cursor.navigateLeft);
    // The D-pad no longer walks: the party stays where the conversation found it.
    CHECK_FALSE(cursor.actionHeld[keyboardActionIndex(KeyboardAction::Forward)]);
    CHECK_FALSE(cursor.actionHeld[keyboardActionIndex(KeyboardAction::Backward)]);
    CHECK_FALSE(cursor.actionHeld[keyboardActionIndex(KeyboardAction::Left)]);
    CHECK_FALSE(cursor.actionHeld[keyboardActionIndex(KeyboardAction::Right)]);
    CHECK_FALSE(cursor.movementActive);
    // The pointer does not move on its own from the sticks in cursor mode.
    CHECK(cursor.cursorDeltaX == 0.0f);
    CHECK(cursor.cursorDeltaY == 0.0f);

    const GamepadFrameResult gameplay = mapGamepadFrame(state, GamepadSettings{}, 1.0f / 60.0f, false);
    CHECK_FALSE(gameplay.navigateDown);
    CHECK(gameplay.actionHeld[keyboardActionIndex(KeyboardAction::Forward)]);
    CHECK(gameplay.actionHeld[keyboardActionIndex(KeyboardAction::Right)]);
}

TEST_CASE("the menu pointer has its own sensitivity")
{
    GamepadState state = connectedState();
    state.rightX = 1.0f;

    GamepadSettings settings = {};
    settings.lookSensitivity = 1.0f;
    settings.cursorSensitivity = 0.5f;

    const GamepadFrameResult cursor = mapGamepadFrame(state, settings, 0.25f, true);
    CHECK(cursor.cursorDeltaX == doctest::Approx(GamepadCursorPixelsPerSecond * 0.5f * 0.25f));

    settings.cursorSensitivity = 2.0f;
    const GamepadFrameResult faster = mapGamepadFrame(state, settings, 0.25f, true);
    CHECK(faster.cursorDeltaX == doctest::Approx(GamepadCursorPixelsPerSecond * 2.0f * 0.25f));
    // Looking around is untouched by the cursor scale.
    const GamepadFrameResult gameplay = mapGamepadFrame(state, settings, 0.25f, false);
    CHECK(gameplay.lookDeltaX == doctest::Approx(GamepadLookPixelsPerSecond * 1.0f * 0.25f));
}

TEST_CASE("a shoulder tap emits its base action on release but a hold opens its layer")
{
    GamepadSettings settings = {};
    GamepadState state = connectedState();
    GamepadModifierState modifier = {};
    const float dt = 1.0f / 60.0f;
    const size_t rightShoulder = gamepadButtonIndex(GamepadButton::RightShoulder);

    state.buttons[rightShoulder] = true;
    GamepadFrameResult frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    CHECK(frame.activeLayer == GamepadLayer::Base);
    // A modifier's Base action is a keypress: it is not emitted while the thumb is still deciding.
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::CharCycle)]);

    state.buttons[rightShoulder] = false;
    frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    CHECK(frame.actionHeld[keyboardActionIndex(KeyboardAction::CharCycle)]);

    state = connectedState();
    state.buttons[rightShoulder] = true;

    for (int i = 0; i < 20; ++i)
    {
        frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    }

    CHECK(frame.activeLayer == GamepadLayer::Function);
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::CharCycle)]);

    state.buttons[rightShoulder] = false;
    frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    CHECK(frame.activeLayer == GamepadLayer::Base);
    // The hold was consumed by the layer; releasing must not replay the tap.
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::CharCycle)]);
}

TEST_CASE("the function layer reaches the map and the quick spells")
{
    GamepadSettings settings = {};
    GamepadState state = connectedState();
    GamepadModifierState modifier = {};
    const float dt = 1.0f / 60.0f;
    const size_t rightShoulder = gamepadButtonIndex(GamepadButton::RightShoulder);

    state.buttons[rightShoulder] = true;

    for (int i = 0; i < 20; ++i)
    {
        mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    }

    state.buttons[gamepadButtonIndex(GamepadButton::North)] = true;
    const GamepadFrameResult frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    CHECK(frame.actionHeld[keyboardActionIndex(KeyboardAction::MapBook)]);
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::Cast)]);

    CHECK(settings.action(GamepadButton::South, GamepadLayer::Function) == KeyboardAction::QuickSpell1);
    CHECK(settings.action(GamepadButton::East, GamepadLayer::Function) == KeyboardAction::QuickSpell2);
    CHECK(settings.action(GamepadButton::West, GamepadLayer::Function) == KeyboardAction::QuickSpell3);
    CHECK(settings.action(GamepadButton::LeftShoulder, GamepadLayer::Function) == KeyboardAction::QuickSpell4);
}

TEST_CASE("a Select tap is Inventory but a hold opens the System layer")
{
    GamepadSettings settings = {};
    GamepadModifierState modifier = {};
    const float dt = 1.0f / 60.0f;
    const size_t back = gamepadButtonIndex(GamepadButton::Back);

    GamepadState state = connectedState();
    state.buttons[back] = true;
    GamepadFrameResult frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    CHECK_FALSE(frame.escapeHeld);
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::Inventory)]);

    state.buttons[back] = false;
    frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    CHECK(frame.actionHeld[keyboardActionIndex(KeyboardAction::Inventory)]);

    state = connectedState();
    state.buttons[back] = true;

    for (int i = 0; i < 20; ++i)
    {
        frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    }

    CHECK(frame.activeLayer == GamepadLayer::System);
    CHECK_FALSE(frame.escapeHeld);
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::Inventory)]);
    CHECK(settings.action(GamepadButton::South, GamepadLayer::System) == KeyboardAction::QuickSave);
    CHECK(settings.action(GamepadButton::East, GamepadLayer::System) == KeyboardAction::QuickLoad);
    // The modifier is unbound in its own layer, so holding Select cannot replay Inventory or open History.
    CHECK(settings.action(GamepadButton::Back, GamepadLayer::System) == GamepadUnboundAction);

    state.buttons[back] = false;
    frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::Inventory)]);

    // In cursor mode a short Select is still Escape, but a long Select reaches the same System layer.
    GamepadModifierState cursorModifier = {};
    state = connectedState();
    state.buttons[back] = true;
    frame = mapGamepadFrame(state, settings, dt, true, nullptr, &cursorModifier);
    CHECK_FALSE(frame.escapeHeld);
    state.buttons[back] = false;
    frame = mapGamepadFrame(state, settings, dt, true, nullptr, &cursorModifier);
    CHECK(frame.escapeHeld);

    cursorModifier = {};
    state = connectedState();
    state.buttons[back] = true;

    for (int i = 0; i < 20; ++i)
    {
        frame = mapGamepadFrame(state, settings, dt, true, nullptr, &cursorModifier);
    }

    CHECK(frame.activeLayer == GamepadLayer::System);
    CHECK_FALSE(frame.escapeHeld);
}

TEST_CASE("Start is a keypress menu button when tap/hold tracking is active")
{
    GamepadSettings settings = {};
    GamepadState state = connectedState();
    GamepadModifierState modifier = {};
    const float dt = 1.0f / 60.0f;
    const size_t start = gamepadButtonIndex(GamepadButton::Start);

    state.buttons[start] = true;
    CHECK_FALSE(mapGamepadFrame(state, settings, dt, false, nullptr, &modifier).escapeHeld);

    state.buttons[start] = false;
    CHECK(mapGamepadFrame(state, settings, dt, false, nullptr, &modifier).escapeHeld);
}

TEST_CASE("holding L3+R3 opens the wheel and never fires the chord's base actions")
{
    GamepadSettings settings = {};
    GamepadState state = connectedState();
    GamepadModifierState modifier = {};
    const float dt = 1.0f / 60.0f;
    const size_t l3 = gamepadButtonIndex(GamepadButton::LeftStick);
    const size_t r3 = gamepadButtonIndex(GamepadButton::RightStick);

    state.buttons[l3] = true;
    state.buttons[r3] = true;

    GamepadFrameResult frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    CHECK_FALSE(frame.commandWheelOpen);
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::AlwaysRun)]);
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::QuickRef)]);

    for (int i = 0; i < 30; ++i)
    {
        frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    }

    CHECK(frame.commandWheelOpen);
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::AlwaysRun)]);
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::QuickRef)]);

    state.buttons[gamepadButtonIndex(GamepadButton::DpadDown)] = true;
    state.buttons[gamepadButtonIndex(GamepadButton::South)] = true;
    frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    CHECK(frame.navigateDown);
    CHECK(frame.cursorLeftHeld);
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::Trigger)]);

    state.buttons[l3] = false;
    state.buttons[r3] = false;
    frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    CHECK(frame.commandWheelOpen);
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::QuickRef)]);

    // A second full hold toggles it back off.
    state.buttons[l3] = true;
    state.buttons[r3] = true;
    state.buttons[gamepadButtonIndex(GamepadButton::DpadDown)] = false;
    state.buttons[gamepadButtonIndex(GamepadButton::South)] = false;
    for (int i = 0; i < 30; ++i)
    {
        frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    }
    CHECK_FALSE(frame.commandWheelOpen);
}

TEST_CASE("a short L3+R3 chord is QuickRef on release, not the command wheel")
{
    GamepadSettings settings = {};
    GamepadState state = connectedState();
    GamepadModifierState modifier = {};
    const float dt = 1.0f / 60.0f;
    const size_t l3 = gamepadButtonIndex(GamepadButton::LeftStick);
    const size_t r3 = gamepadButtonIndex(GamepadButton::RightStick);

    state.buttons[l3] = true;
    state.buttons[r3] = true;
    GamepadFrameResult frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);
    CHECK_FALSE(frame.commandWheelOpen);
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::QuickRef)]);

    state.buttons[l3] = false;
    state.buttons[r3] = false;
    frame = mapGamepadFrame(state, settings, dt, false, nullptr, &modifier);

    CHECK_FALSE(frame.commandWheelOpen);
    CHECK(frame.actionHeld[keyboardActionIndex(KeyboardAction::QuickRef)]);
    // The short chord must not toggle AlwaysRun as well.
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::AlwaysRun)]);
}

TEST_CASE("the command wheel also opens in cursor mode without opening an action layer")
{
    GamepadSettings settings = {};
    GamepadState state = connectedState();
    GamepadModifierState modifier = {};
    const float dt = 1.0f / 60.0f;
    state.buttons[gamepadButtonIndex(GamepadButton::LeftStick)] = true;
    state.buttons[gamepadButtonIndex(GamepadButton::RightStick)] = true;

    GamepadFrameResult frame;
    for (int i = 0; i < 30; ++i)
    {
        frame = mapGamepadFrame(state, settings, dt, true, nullptr, &modifier);
    }

    CHECK(frame.commandWheelOpen);
    CHECK(frame.activeLayer == GamepadLayer::Base);
    CHECK_FALSE(frame.actionHeld[keyboardActionIndex(KeyboardAction::QuickRef)]);
}

TEST_CASE("cursor mode never opens an action layer")
{
    GamepadSettings settings = {};
    GamepadState state = connectedState();
    GamepadModifierState modifier = {};
    const size_t rightShoulder = gamepadButtonIndex(GamepadButton::RightShoulder);

    state.buttons[rightShoulder] = true;

    for (int i = 0; i < 40; ++i)
    {
        mapGamepadFrame(state, settings, 1.0f / 60.0f, true, nullptr, &modifier);
    }

    const GamepadFrameResult frame = mapGamepadFrame(state, settings, 1.0f / 60.0f, true, nullptr, &modifier);
    CHECK(frame.activeLayer == GamepadLayer::Base);
    CHECK_FALSE(modifier.commandWheelOpen);
}

TEST_CASE("the command wheel enumerates every keyboard action")
{
    // The wheel addresses actions by their enum index, so its index space must be exactly 0..Count-1.
    for (size_t index = 0; index < KeyboardActionCount; ++index)
    {
        CHECK(keyboardActionIndex(static_cast<KeyboardAction>(index)) == index);
    }

    GamepadSettings settings = {};
    CHECK(settings.commandWheelEnabled);
}
