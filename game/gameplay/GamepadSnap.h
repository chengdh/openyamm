#pragma once

#include <SDL3/SDL.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace OpenYAMM::Game::GamepadSnap
{
// Where a snap puts the cursor. The desktop warps SDL's system cursor; mobile builds have none, so the host stores the
// position itself (GamepadInput::setCursorPosition) and the HUD draws it.
inline std::function<void(float, float)> &cursorMover()
{
    static std::function<void(float, float)> s_mover;
    return s_mover;
}

inline void setCursorMover(std::function<void(float, float)> mover)
{
    cursorMover() = std::move(mover);
}

// The gamepad D-pad snaps the cursor to the clickable things of an open screen. A screen's pointer hit test adds the
// rectangle of each thing it can click (window pixels, the pointer's space); handle() then moves the cursor to the
// nearest one in the pressed direction and forgets them.
struct Rect
{
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

inline std::vector<Rect> &rects()
{
    static std::vector<Rect> s_rects;
    return s_rects;
}

// A screen's horizontal rows (the journal's owner tabs, the item popup's quick slots): left and right walk these while
// the cursor is on one, so a row does not have to give up the directions a screen uses for something else.
inline std::vector<Rect> &rowRects()
{
    static std::vector<Rect> s_rowRects;
    return s_rowRects;
}

inline void clear()
{
    rects().clear();
    rowRects().clear();
}

inline void add(float x, float y, float width, float height)
{
    if (width > 0.0f && height > 0.0f && rects().size() < 512)
    {
        rects().push_back({x, y, width, height});
    }
}

inline void addRow(float x, float y, float width, float height)
{
    if (width > 0.0f && height > 0.0f && rowRects().size() < 512)
    {
        rowRects().push_back({x, y, width, height});
    }
}

// Moves the cursor to a point: the host's own cursor mover on mobile builds (the gamepad's self-drawn cursor,
// GamepadInput::setCursorPosition), SDL's system cursor otherwise. Everything a gamepad snap or a menu D-pad walk
// lands on goes through here, so a phone and a desktop put the cursor in the same place.
inline bool moveTo(float x, float y)
{
    if (cursorMover())
    {
        cursorMover()(x, y);
        return true;
    }

    SDL_Window *pWindow = SDL_GetKeyboardFocus();

    if (pWindow == nullptr)
    {
        pWindow = SDL_GetMouseFocus();
    }

    if (pWindow == nullptr)
    {
        return false;
    }

    SDL_WarpMouseInWindow(pWindow, x, y);
    return true;
}

namespace Detail
{
// mask: bit 0 up, 1 down, 2 left, 3 right (GameplayInputFrame::gamepadDpadPressed); only the directions in `allowed`
// move. `requireCursorOnRect` makes a direction do nothing unless the cursor already sits on one of the rectangles,
// which is what a row wants: elsewhere on the screen the same direction belongs to the screen. `band` widens that to
// "the cursor is level with the row": a stick rarely leaves the cursor inside a 26-pixel chip, and a row that ignores
// it feels broken, so the press lands on the chip nearest the cursor, preferring the one in the pressed direction.
inline bool handleList(std::vector<Rect> &pool, uint8_t mask, float pointerX, float pointerY, uint8_t allowed,
    bool requireCursorOnRect, float band = 0.0f)
{
    // A frame may offer the same rectangles to two channels (the popup: up and down to everything, left and right along
    // a row), so this reads the pool and leaves it for the next call; each screen clears it before it adds again.
    const std::vector<Rect> candidates = pool;
    mask = uint8_t(mask & allowed);

    if (mask == 0 || candidates.empty())
    {
        return false;
    }

    const auto centerX = [](const Rect &rect) { return rect.x + rect.width * 0.5f; };
    const auto centerY = [](const Rect &rect) { return rect.y + rect.height * 0.5f; };
    int current = -1;

    for (size_t index = 0; index < candidates.size(); ++index)
    {
        const Rect &rect = candidates[index];

        if (pointerX >= rect.x && pointerX < rect.x + rect.width && pointerY >= rect.y
            && pointerY < rect.y + rect.height)
        {
            current = int(index);
            break;
        }
    }

    if (requireCursorOnRect && current < 0)
    {
        if (band <= 0.0f)
        {
            return false;
        }

        int near = -1;
        int ahead = -1;
        float nearest = 0.0f;
        float nearestAhead = 0.0f;

        for (size_t index = 0; index < candidates.size(); ++index)
        {
            const Rect &rect = candidates[index];

            if (pointerY < rect.y - band || pointerY > rect.y + rect.height + band)
            {
                continue;
            }

            const float dx = centerX(rect) - pointerX;
            const float distance = std::fabs(dx);

            if (near < 0 || distance < nearest)
            {
                near = int(index);
                nearest = distance;
            }

            // In the pressed direction, if any chip is there.
            const bool aheadThisWay = (mask & 8) != 0 ? dx > 0.0f : (mask & 4) != 0 ? dx < 0.0f : true;

            if (aheadThisWay && (ahead < 0 || distance < nearestAhead))
            {
                ahead = int(index);
                nearestAhead = distance;
            }
        }

        const int entry = ahead >= 0 ? ahead : near;

        return entry >= 0 && GamepadSnap::moveTo(centerX(candidates[entry]), centerY(candidates[entry]));
    }

    int best = -1;
    float bestScore = 0.0f;
    int fallback = -1;
    float fallbackScore = 0.0f;

    for (size_t index = 0; index < candidates.size(); ++index)
    {
        if (int(index) == current)
        {
            continue;
        }

        const float fromX = current >= 0 ? centerX(candidates[current]) : pointerX;
        const float fromY = current >= 0 ? centerY(candidates[current]) : pointerY;
        const float dx = centerX(candidates[index]) - fromX;
        const float dy = centerY(candidates[index]) - fromY;
        float along = 0.0f;
        float across = 0.0f;

        if ((mask & 1) != 0)
        {
            along = -dy;
            across = dx;
        }
        else if ((mask & 2) != 0)
        {
            along = dy;
            across = dx;
        }
        else if ((mask & 4) != 0)
        {
            along = -dx;
            across = dy;
        }
        else
        {
            along = dx;
            across = dy;
        }

        if (along > 1.0f)
        {
            const float score = along + 2.0f * std::fabs(across);

            if (best < 0 || score < bestScore)
            {
                best = int(index);
                bestScore = score;
            }
        }
        else if (current < 0)
        {
            // Nothing under the cursor and nothing that way: the nearest one, whichever side it is on.
            const float score = dx * dx + dy * dy;

            if (fallback < 0 || score < fallbackScore)
            {
                fallback = int(index);
                fallbackScore = score;
            }
        }
    }

    if (best < 0)
    {
        best = fallback;
    }

    if (best < 0)
    {
        return false;
    }

    return GamepadSnap::moveTo(centerX(candidates[best]), centerY(candidates[best]));
}
} // namespace Detail

inline bool handle(uint8_t mask, float pointerX, float pointerY, uint8_t allowed = 15)
{
    return Detail::handleList(rects(), mask, pointerX, pointerY, allowed, false);
}

inline bool handleRow(uint8_t mask, float pointerX, float pointerY, uint8_t allowed = 15, float band = 0.0f)
{
    return Detail::handleList(rowRects(), mask, pointerX, pointerY, allowed, true, band);
}
} // namespace OpenYAMM::Game::GamepadSnap
