#include "game/ui/GameplayDebugOverlayRenderer.h"

#include "game/events/EventDialogContent.h"
#include "game/app/KeyboardBindings.h"
#include "game/gameplay/GameplayInputFrame.h"
#include "game/gameplay/GameplayScreenRuntime.h"
#include "game/ui/GameplayUiSkin.h"

#include <bgfx/bgfx.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace OpenYAMM::Game
{
namespace
{
constexpr int DebugTextCellWidthPixels = 8;
constexpr int DebugTextCellHeightPixels = 16;

void renderCenteredDebugTextLine(int textColumns, int row, uint8_t color, const std::string &text)
{
    const int column = std::max(0, (textColumns - static_cast<int>(text.size())) / 2);
    bgfx::dbgTextPrintf(static_cast<uint16_t>(column), static_cast<uint16_t>(row), color, "%s", text.c_str());
}

// bgfx's dbgText is only visible when BGFX_DEBUG_TEXT is set, which this build never does. The pad's command
// wheel must be playable, so it is drawn with the same HUD primitives as the rest of the game instead.
void fillWheelRect(GameplayScreenRuntime &context, float x, float y, float width, float height, uint32_t colorAbgr)
{
    char name[40] = {};
    std::snprintf(name, sizeof(name), "__padwheel_%08x__", colorAbgr);
    const std::optional<GameplayHudTextureHandle> texture =
        context.gameplayUiRuntime().ensureSolidHudTextureLoaded(name, colorAbgr);

    if (texture && width > 0.0f && height > 0.0f)
    {
        context.submitHudTexturedQuad(*texture, x, y, width, height);
    }
}

void drawWheelText(GameplayScreenRuntime &context, float x, float y, float width, float height,
    uint32_t colorAbgr, const std::string &text, UiLayoutManager::TextAlignX alignX)
{
    if (text.empty())
    {
        return;
    }

    GameplayScreenRuntime::HudLayoutElement layout = {};
    layout.fontName = GameplayUiSkin::CombatFontName;
    layout.textColorAbgr = colorAbgr;
    layout.textAlignX = alignX;
    layout.textAlignY = UiLayoutManager::TextAlignY::Top;
    layout.textScale = 1.0f;

    const GameplayResolvedHudLayoutElement rect = {x, y, width, height, 1.0f};
    context.renderLayoutLabel(layout, rect, text, false);
}

} // namespace

void GameplayDebugOverlayRenderer::renderEventDialogPanel(GameplayScreenRuntime &context, int width, int height)
{
    if (!context.activeEventDialog().isActive || width <= 0 || height <= 0)
    {
        return;
    }

    const EventDialogContent &dialog = context.activeEventDialog();
    const int textColumns = std::max(80, width / DebugTextCellWidthPixels);
    const int textRows = std::max(25, height / DebugTextCellHeightPixels);
    int row = std::max(8, textRows / 4);

    renderCenteredDebugTextLine(textColumns, row++, 0x1f, dialog.title);

    const bool hasActions = !dialog.actions.empty();
    const std::string closeHint = hasActions
        ? "Up/Down select  Enter/Space accept  Esc close"
        : "Enter/Space/Esc close";
    renderCenteredDebugTextLine(textColumns, row++, 0x0f, closeHint);
    row += 1;

    const size_t maxVisibleLines = hasActions ? 8u : 12u;
    const size_t visibleCount = std::min(dialog.lines.size(), maxVisibleLines);

    for (size_t lineIndex = 0; lineIndex < visibleCount; ++lineIndex)
    {
        renderCenteredDebugTextLine(textColumns, row++, 0x0f, dialog.lines[lineIndex]);
    }

    if (!hasActions)
    {
        return;
    }

    row += 1;

    for (size_t actionIndex = 0; actionIndex < dialog.actions.size(); ++actionIndex)
    {
        const EventDialogAction &action = dialog.actions[actionIndex];
        const bool isSelected = actionIndex == context.eventDialogSelectionIndex();
        std::string line = isSelected ? "> " : "  ";
        line += action.label;

        if (!action.enabled)
        {
            line += " [unavailable]";
        }

        const uint8_t color = !action.enabled ? 0x08 : (isSelected ? 0x2f : 0x0f);
        renderCenteredDebugTextLine(textColumns, row++, color, line);
    }
}

void GameplayDebugOverlayRenderer::renderGamepadCommandWheel(GameplayScreenRuntime &context, int width, int height)
{
    const GameplayInputFrame *pInput = context.currentGameplayInputFrame();

    if (pInput == nullptr || !pInput->gamepadCommandWheelActive || width <= 0 || height <= 0)
    {
        return;
    }

    constexpr uint32_t PanelFill = 0xe0080b10u;
    constexpr uint32_t PanelBorder = 0xffd8b06au;
    constexpr uint32_t TitleColor = 0xffffffffu;
    constexpr uint32_t HintColor = 0xffa5b5aeu;
    constexpr uint32_t RowColor = 0xffe0e0e0u;
    constexpr uint32_t SelectedRowColor = 0xffffffffu;
    constexpr uint32_t SelectedRowFill = 0x403c6f9au;

    const float scale = std::max(1.0f, static_cast<float>(height) / 480.0f);
    const float fontHeight = static_cast<float>(std::max(1, context.hudFontHeight(GameplayUiSkin::CombatFontName)));
    const float rowHeight = (fontHeight + 4.0f) * scale;
    const float padding = 8.0f * scale;
    const float border = 2.0f * scale;

    constexpr int HalfWindow = 5;
    const int rowCount = HalfWindow * 2 + 1;
    const float panelWidth = 340.0f * scale;
    const float panelHeight = rowHeight * static_cast<float>(rowCount + 3) + padding * 2.0f;
    const float panelX = (static_cast<float>(width) - panelWidth) * 0.5f;
    const float panelY = (static_cast<float>(height) - panelHeight) * 0.5f;

    fillWheelRect(context, panelX, panelY, panelWidth, panelHeight, PanelFill);
    fillWheelRect(context, panelX, panelY, panelWidth, border, PanelBorder);
    fillWheelRect(context, panelX, panelY + panelHeight - border, panelWidth, border, PanelBorder);
    fillWheelRect(context, panelX, panelY + border, border, panelHeight - border * 2.0f, PanelBorder);
    fillWheelRect(context, panelX + panelWidth - border, panelY + border, border,
                  panelHeight - border * 2.0f, PanelBorder);

    float textY = panelY + padding;
    drawWheelText(context, panelX + padding, textY, panelWidth - padding * 2.0f, rowHeight,
                  TitleColor, "Gamepad commands", UiLayoutManager::TextAlignX::Center);
    textY += rowHeight;
    drawWheelText(context, panelX + padding, textY, panelWidth - padding * 2.0f, rowHeight,
                  HintColor, "D-pad: select   A: run   B: close", UiLayoutManager::TextAlignX::Center);
    textY += rowHeight;

    const int actionCount = static_cast<int>(KeyboardActionCount);
    const int selection = std::clamp(pInput->gamepadCommandWheelSelection, 0, actionCount - 1);
    // Keep the window full at both ends of the list instead of leaving blank rows above the first action.
    const int firstVisible = std::clamp(selection - HalfWindow, 0, std::max(0, actionCount - rowCount));

    for (int offset = 0; offset < rowCount; ++offset)
    {
        const int index = firstVisible + offset;
        const float rowY = textY + static_cast<float>(offset) * rowHeight;

        if (index < 0 || index >= actionCount)
        {
            continue;
        }

        const KeyboardAction action = static_cast<KeyboardAction>(index);
        const std::string label(keyboardBindingDefinition(action).label);
        std::string line = index == selection ? "> " : "  ";
        line += std::to_string(index + 1) + ". " + label;

        if (index == selection)
        {
            fillWheelRect(context, panelX + border, rowY, panelWidth - border * 2.0f, rowHeight, SelectedRowFill);
        }

        drawWheelText(context, panelX + padding, rowY, panelWidth - padding * 2.0f, rowHeight,
                      index == selection ? SelectedRowColor : RowColor, line, UiLayoutManager::TextAlignX::Left);
    }
}
} // namespace OpenYAMM::Game
