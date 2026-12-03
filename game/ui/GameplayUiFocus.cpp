#include "game/ui/GameplayUiFocus.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace OpenYAMM::Game::GameplayUiFocus
{
namespace
{
// A control smaller than this is a piece of one (a glyph, a divider) rather than something to land on.
constexpr float MinimumTargetSide = 9.0f;

// A control bigger than this share of the screen is a backdrop or a whole panel, not an item of it.
constexpr float MaximumTargetAreaShare = 0.45f;

// Rectangles survive this many frames without being claimed: one frame of slack for an input pass that runs
// before the screen draws itself.
constexpr uint32_t TargetLifetimeFrames = 2;

struct Entry
{
    Target target = {};
    uint32_t lastSeenFrame = 0;
    bool interactive = false;
};

std::vector<Entry> g_entries;
std::vector<Target> g_exclusions;
std::unordered_map<uint64_t, size_t> g_entryByKey;
uint32_t g_frame = 0;
int g_screenToken = 0;
float g_screenWidth = 0.0f;
float g_screenHeight = 0.0f;
bool g_hasFocus = false;
Target g_focus = {};

uint64_t targetKey(const Target &target)
{
    // Half-pixel resolution: the same control rounds to the same key across frames.
    const uint64_t x = static_cast<uint64_t>(static_cast<uint32_t>(std::lround(target.x * 2.0f)));
    const uint64_t y = static_cast<uint64_t>(static_cast<uint32_t>(std::lround(target.y * 2.0f)));
    const uint64_t w = static_cast<uint64_t>(static_cast<uint32_t>(std::lround(target.width * 2.0f)));
    const uint64_t h = static_cast<uint64_t>(static_cast<uint32_t>(std::lround(target.height * 2.0f)));
    return (x << 42) ^ (y << 28) ^ (w << 14) ^ h;
}

bool sameTarget(const Target &left, const Target &right)
{
    return std::fabs(left.x - right.x) <= 1.0f
        && std::fabs(left.y - right.y) <= 1.0f
        && std::fabs(left.width - right.width) <= 1.0f
        && std::fabs(left.height - right.height) <= 1.0f;
}

float centerX(const Target &target)
{
    return target.x + target.width * 0.5f;
}

float centerY(const Target &target)
{
    return target.y + target.height * 0.5f;
}

bool overlapsOnX(const Target &a, const Target &b)
{
    return a.x < b.x + b.width && a.x + a.width > b.x;
}

bool overlapsOnY(const Target &a, const Target &b)
{
    return a.y < b.y + b.height && a.y + a.height > b.y;
}

float overlapArea(const Target &a, const Target &b)
{
    const float width = std::max(0.0f, std::min(a.x + a.width, b.x + b.width) - std::max(a.x, b.x));
    const float height = std::max(0.0f, std::min(a.y + a.height, b.y + b.height) - std::max(a.y, b.y));
    return width * height;
}

void debugLogTargets(const char *what, Direction direction, float pointerX, float pointerY)
{
    static uint64_t lastLogTick = 0;
    const uint64_t now = SDL_GetTicks();

    if (now - lastLogTick < 600)
    {
        return;
    }

    lastLogTick = now;
    SDL_Log("[PADDBG] %s dir=%d ptr=%.0f,%.0f targets=%zu", what, static_cast<int>(direction), pointerX, pointerY,
        g_entries.size());

    for (size_t index = 0; index < g_entries.size() && index < 28; ++index)
    {
        const Target &target = g_entries[index].target;
        SDL_Log("[PADDBG]   [%zu]%c %.0f,%.0f %.0fx%.0f", index, g_entries[index].interactive ? 'I' : '-', target.x,
            target.y, target.width, target.height);
    }
}

bool isExcluded(const Target &target)
{
    const float area = std::max(1.0f, target.width * target.height);

    for (const Target &excluded : g_exclusions)
    {
        if (overlapArea(target, excluded) >= area * 0.5f)
        {
            return true;
        }
    }

    return false;
}

bool hasInteractiveTargets()
{
    return std::any_of(g_entries.begin(), g_entries.end(), [](const Entry &entry) { return entry.interactive; });
}

bool worthFocusing(const Target &target)
{
    if (!std::isfinite(target.x) || !std::isfinite(target.y) || !std::isfinite(target.width)
        || !std::isfinite(target.height))
    {
        return false;
    }

    if (target.width < MinimumTargetSide || target.height < MinimumTargetSide)
    {
        return false;
    }

    if (g_screenWidth > 0.0f && g_screenHeight > 0.0f)
    {
        const float screenArea = g_screenWidth * g_screenHeight;
        if (target.width * target.height > screenArea * MaximumTargetAreaShare)
        {
            return false;
        }

        // A row scrolled out of its list still reports a rectangle; the focus must not walk off the screen for it.
        const float left = std::max(target.x, 0.0f);
        const float top = std::max(target.y, 0.0f);
        const float right = std::min(target.x + target.width, g_screenWidth);
        const float bottom = std::min(target.y + target.height, g_screenHeight);
        const float visibleArea = std::max(0.0f, right - left) * std::max(0.0f, bottom - top);

        if (visibleArea < target.width * target.height * 0.4f)
        {
            return false;
        }
    }

    return true;
}

// A screen measures its controls every frame: a line wraps, a row scrolls, a panel opens above another. The
// focus is a control, not a rectangle, so it must be drawn where that control is this frame rather than where
// it was when the pad landed on it - otherwise the ring slides off the thing it marks.
void adoptLiveFocusRect()
{
    if (!g_hasFocus)
    {
        return;
    }

    const bool interactiveOnly = hasInteractiveTargets();

    for (const Entry &entry : g_entries)
    {
        if (isExcluded(entry.target) || (interactiveOnly && !entry.interactive))
        {
            continue;
        }

        if (sameTarget(entry.target, g_focus))
        {
            g_focus = entry.target;
            return;
        }
    }

    // The rectangle was re-measured: the same control still sits where the focus is, at a slightly other size
    // or a pixel or two over. Take the nearest one that is within a control's own reach of the old centre.
    const Entry *pBest = nullptr;
    float bestDistance = 0.0f;
    const float tolerance = std::max(8.0f, 0.4f * std::min(g_focus.width, g_focus.height));

    for (const Entry &entry : g_entries)
    {
        if (isExcluded(entry.target) || (interactiveOnly && !entry.interactive))
        {
            continue;
        }

        const float dx = centerX(entry.target) - centerX(g_focus);
        const float dy = centerY(entry.target) - centerY(g_focus);
        const float distance = std::sqrt(dx * dx + dy * dy);

        if (distance > tolerance || (pBest != nullptr && distance >= bestDistance))
        {
            continue;
        }

        pBest = &entry;
        bestDistance = distance;
    }

    if (pBest != nullptr)
    {
        g_focus = pBest->target;
    }
}
// The next control from `from` - the focus when the pad walks, the pointer when it steps in for the first time.
// `loose` drops the "roughly ahead" rule for a press that would otherwise land nowhere.
const Entry *stepFrom(const Target &from, Direction direction, bool loose)
{
    const float fromCenterX = centerX(from);
    const float fromCenterY = centerY(from);
    const bool interactiveOnly = hasInteractiveTargets();
    const Entry *pBest = nullptr;
    float bestCost = 0.0f;

    for (const Entry &entry : g_entries)
    {
        if (sameTarget(entry.target, from) || (interactiveOnly && !entry.interactive))
        {
            continue;
        }

        const float targetCenterX = centerX(entry.target);
        const float targetCenterY = centerY(entry.target);
        float along = 0.0f;
        float across = 0.0f;
        bool aligned = false;

        switch (direction)
        {
        case Direction::Up:
            along = fromCenterY - targetCenterY;
            across = std::fabs(targetCenterX - fromCenterX);
            aligned = overlapsOnX(entry.target, from);
            break;
        case Direction::Down:
            along = targetCenterY - fromCenterY;
            across = std::fabs(targetCenterX - fromCenterX);
            aligned = overlapsOnX(entry.target, from);
            break;
        case Direction::Left:
            along = fromCenterX - targetCenterX;
            across = std::fabs(targetCenterY - fromCenterY);
            aligned = overlapsOnY(entry.target, from);
            break;
        case Direction::Right:
            along = targetCenterX - fromCenterX;
            across = std::fabs(targetCenterY - fromCenterY);
            aligned = overlapsOnY(entry.target, from);
            break;
        }

        if (along <= 1.0f)
        {
            continue;
        }

        // A control off to the side is not the next one down: without this, pressing down in a column of items
        // walked all the way to a button in the far corner of the screen, which reads as the focus being lost
        // rather than moved. A control that shares the column may be any width; one that does not has to be
        // roughly ahead.
        const float reach = direction == Direction::Up || direction == Direction::Down ? from.width : from.height;

        if (!loose && !aligned && across > std::max(along * 1.5f, reach * 0.5f))
        {
            continue;
        }

        // A control in the same column (or row) wins over one that is only roughly in the direction.
        const float cost = along + across * (aligned ? 0.6f : 2.6f);

        if (pBest == nullptr || cost < bestCost)
        {
            pBest = &entry;
            bestCost = cost;
        }
    }

    return pBest;
}

// The first line of whatever the screen holds, the way a console puts its cursor on a list's first entry when it
// opens: the controls nearest the edge the direction comes from, the one closest to the pointer across.
const Entry *firstLine(Direction direction, float pointerX, float pointerY)
{
    const bool interactiveOnly = hasInteractiveTargets();

    const auto edgeOf = [direction](const Target &target)
    {
        switch (direction)
        {
        case Direction::Down:
            return target.y;
        case Direction::Up:
            return -(target.y + target.height);
        case Direction::Right:
            return target.x;
        case Direction::Left:
            return -(target.x + target.width);
        }
        return 0.0f;
    };

    const auto crossOf = [direction](const Target &target)
    {
        return direction == Direction::Up || direction == Direction::Down ? centerX(target) : centerY(target);
    };

    float edge = 0.0f;
    bool haveEdge = false;

    for (const Entry &entry : g_entries)
    {
        if (interactiveOnly && !entry.interactive)
        {
            continue;
        }

        const float value = edgeOf(entry.target);

        if (!haveEdge || value < edge)
        {
            edge = value;
            haveEdge = true;
        }
    }

    const float band = 24.0f;
    const float pointerCross = direction == Direction::Up || direction == Direction::Down ? pointerX : pointerY;
    const Entry *pBest = nullptr;
    float bestCross = 0.0f;

    for (const Entry &entry : g_entries)
    {
        if ((interactiveOnly && !entry.interactive) || edgeOf(entry.target) > edge + band)
        {
            continue;
        }

        const float cross = std::fabs(crossOf(entry.target) - pointerCross);

        if (pBest == nullptr || cross < bestCross)
        {
            pBest = &entry;
            bestCross = cross;
        }
    }

    return pBest;
}
} // namespace

void setScreenSize(float width, float height)
{
    g_screenWidth = std::max(width, 0.0f);
    g_screenHeight = std::max(height, 0.0f);
}

void beginFrame(int screenToken)
{
    ++g_frame;
    g_exclusions.clear();

    // A screen that opened on top of another still draws the one under it, and that one reports its controls
    // every frame. Land the focus on the screen the player is looking at only.
    if (screenToken != g_screenToken)
    {
        g_screenToken = screenToken;
        g_entries.clear();
        g_entryByKey.clear();
        g_hasFocus = false;
        return;
    }

    const size_t before = g_entries.size();
    g_entries.erase(
        std::remove_if(g_entries.begin(), g_entries.end(),
                       [](const Entry &entry) { return entry.lastSeenFrame + TargetLifetimeFrames < g_frame; }),
        g_entries.end());

    if (g_entries.size() == before)
    {
        adoptLiveFocusRect();
        return;
    }

    g_entryByKey.clear();
    for (size_t index = 0; index < g_entries.size(); ++index)
    {
        g_entryByKey[targetKey(g_entries[index].target)] = index;
    }

    // The screen changed and the control under the focus is gone: the next press starts from the pointer again.
    if (g_hasFocus)
    {
        const bool kept = std::any_of(g_entries.begin(), g_entries.end(), [](const Entry &entry) {
            return sameTarget(entry.target, g_focus);
        });

        if (!kept)
        {
            g_hasFocus = false;
        }
    }

    adoptLiveFocusRect();
}

static void registerTarget(float x, float y, float width, float height, bool interactive)
{
    const Target target = {x, y, width, height};

    if (!worthFocusing(target) || isExcluded(target))
    {
        return;
    }

    const uint64_t key = targetKey(target);
    const auto found = g_entryByKey.find(key);

    if (found != g_entryByKey.end() && found->second < g_entries.size())
    {
        g_entries[found->second].lastSeenFrame = g_frame;
        g_entries[found->second].interactive = g_entries[found->second].interactive || interactive;
        return;
    }

    // One control is often reported twice - a row and the text pressed inside it, an item and the cell it lies
    // in - and the pad would then step between two rectangles the eye reads as one thing. They are the same
    // control: keep the tighter rectangle, the one the art actually covers.
    const float targetArea = width * height;

    for (size_t index = 0; index < g_entries.size(); ++index)
    {
        const Target &existing = g_entries[index].target;

        const float overlapWidth =
            std::max(0.0f, std::min(existing.x + existing.width, target.x + target.width)
                               - std::max(existing.x, target.x));
        const float overlapHeight =
            std::max(0.0f, std::min(existing.y + existing.height, target.y + target.height)
                               - std::max(existing.y, target.y));
        const float overlap = overlapWidth * overlapHeight;
        const float existingArea = existing.width * existing.height;

        if (overlap <= 0.0f || overlap < std::min(existingArea, targetArea) * 0.7f)
        {
            continue;
        }

        g_entries[index].lastSeenFrame = g_frame;
        g_entries[index].interactive = g_entries[index].interactive || interactive;

        if (targetArea >= existingArea)
        {
            return;
        }

        g_entryByKey.erase(targetKey(existing));
        g_entries[index].target = target;
        g_entryByKey[key] = index;
        return;
    }

    g_entryByKey[key] = g_entries.size();
    Entry entry = {};
    entry.target = target;
    entry.lastSeenFrame = g_frame;
    entry.interactive = interactive;
    g_entries.push_back(entry);
}

void noteTarget(float x, float y, float width, float height)
{
    registerTarget(x, y, width, height, false);
}

void noteInteractiveTarget(float x, float y, float width, float height)
{
    registerTarget(x, y, width, height, true);
}

void excludeRect(float x, float y, float width, float height)
{
    const Target excluded = {x, y, width, height};

    if (!worthFocusing(excluded))
    {
        return;
    }

    g_exclusions.push_back(excluded);

    if (g_hasFocus && overlapArea(g_focus, excluded) >= std::max(1.0f, g_focus.width * g_focus.height) * 0.5f)
    {
        g_hasFocus = false;
    }

    // The caption is usually hover-tested - and therefore registered - a moment before this call. Drop it now,
    // not on the next frame, or the ring would spend a frame sitting on it every time the screen is redrawn.
    const size_t before = g_entries.size();
    g_entries.erase(
        std::remove_if(g_entries.begin(), g_entries.end(),
                       [&excluded](const Entry &entry)
                       {
                           return overlapArea(entry.target, excluded)
                               >= std::max(1.0f, entry.target.width * entry.target.height) * 0.5f;
                       }),
        g_entries.end());

    if (g_entries.size() == before)
    {
        return;
    }

    g_entryByKey.clear();
    for (size_t index = 0; index < g_entries.size(); ++index)
    {
        g_entryByKey[targetKey(g_entries[index].target)] = index;
    }
}

bool move(Direction direction)
{
    if (!g_hasFocus || g_entries.empty())
    {
        return false;
    }

    debugLogTargets("move", direction, centerX(g_focus), centerY(g_focus));

    const Entry *pBest = stepFrom(g_focus, direction, false);

    if (pBest == nullptr)
    {
        return false;
    }

    g_focus = pBest->target;
    g_hasFocus = true;
    return true;
}

bool focusEntry(Direction direction, float pointerX, float pointerY)
{
    if (g_entries.empty())
    {
        return false;
    }

    debugLogTargets("enter", direction, pointerX, pointerY);

    // The control the pointer already sits on is the one the press means. Starting from the top of the screen
    // instead put the first press on whatever sat highest - a party portrait above a conversation, a heading above
    // a list - so reaching a dialogue's replies took a second press before it landed on them at all.
    const Entry *pContaining = nullptr;
    float containingArea = 0.0f;
    const bool interactiveOnly = hasInteractiveTargets();

    for (const Entry &entry : g_entries)
    {
        if ((interactiveOnly && !entry.interactive)
            || pointerX < entry.target.x || pointerX >= entry.target.x + entry.target.width
            || pointerY < entry.target.y || pointerY >= entry.target.y + entry.target.height)
        {
            continue;
        }

        const float area = entry.target.width * entry.target.height;

        if (pContaining == nullptr || area < containingArea)
        {
            pContaining = &entry;
            containingArea = area;
        }
    }

    if (pContaining == nullptr)
    {
        // Nothing under the pointer: step into the nearest control that lies that way from it, so the press still
        // moves in the direction the thumb pushed rather than jumping to a corner of the screen.
        const Target origin = {pointerX, pointerY, 1.0f, 1.0f};
        // From a one-pixel pointer the "roughly ahead" test is misleading: a topic row a few dozen pixels away
        // is rejected as off to the side, while a button half a screen below passes and wins. Entering a screen
        // is about the nearest control the player was looking at, so use distance first and the column rule only
        // as a fallback.
        const Entry *pBest = stepFrom(origin, direction, true);

        if (pBest == nullptr)
        {
            pBest = stepFrom(origin, direction, false);
        }

        pContaining = pBest;
    }

    if (pContaining == nullptr)
    {
        // Nothing that way at all - the pointer was left below a list, or beside it: the press still starts the
        // list, from its first line, which is where a console puts the cursor when a screen opens.
        pContaining = firstLine(direction, pointerX, pointerY);
    }

    if (pContaining == nullptr)
    {
        return false;
    }

    g_focus = pContaining->target;
    g_hasFocus = true;
    return true;
}

bool focusNear(float x, float y)
{
    const Entry *pBest = nullptr;
    float bestCost = 0.0f;

    for (const Entry &entry : g_entries)
    {
        const float dx = centerX(entry.target) - x;
        const float dy = centerY(entry.target) - y;

        // Ties go to the smaller control: it is the one inside the other, and the pointer lands on it alone.
        const float cost = std::sqrt(dx * dx + dy * dy) + entry.target.width * entry.target.height * 1.0e-5f;

        if (pBest == nullptr || cost < bestCost)
        {
            pBest = &entry;
            bestCost = cost;
        }
    }

    if (pBest == nullptr)
    {
        return false;
    }

    g_focus = pBest->target;
    g_hasFocus = true;
    return true;
}

size_t targetCount()
{
    return g_entries.size();
}

bool clearFocus()
{
    const bool had = g_hasFocus;
    g_hasFocus = false;
    return had;
}

bool hasFocus()
{
    return g_hasFocus;
}

bool focusCenter(float &x, float &y)
{
    if (!g_hasFocus)
    {
        return false;
    }

    x = centerX(g_focus);
    y = centerY(g_focus);
    return true;
}

bool focusRect(Target &rect)
{
    if (!g_hasFocus)
    {
        return false;
    }

    rect = g_focus;
    return true;
}
} // namespace OpenYAMM::Game::GameplayUiFocus
