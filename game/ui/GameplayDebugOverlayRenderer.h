#pragma once

namespace OpenYAMM::Game
{
class GameplayScreenRuntime;

class GameplayDebugOverlayRenderer
{
public:
    static void renderEventDialogPanel(GameplayScreenRuntime &context, int width, int height);
    // Catch-all pad UI: lists every KeyboardAction so the 16-button pad can reach the whole keyboard binding table.
    static void renderGamepadCommandWheel(GameplayScreenRuntime &context, int width, int height);
};
} // namespace OpenYAMM::Game
