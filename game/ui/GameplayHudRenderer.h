#pragma once

namespace OpenYAMM::Game
{
class GameplayScreenRuntime;

class GameplayHudRenderer
{
public:
    static void renderGameplayHud(GameplayScreenRuntime &context, int width, int height);
    // Mobile builds: the free cursor the gamepad's right stick moves over a panel. The device has no pointer icon to
    // show for it, so the game draws one, on top of everything else the HUD lays down.
    static void renderGamepadCursor(GameplayScreenRuntime &context, int width, int height);
};
} // namespace OpenYAMM::Game
