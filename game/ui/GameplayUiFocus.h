#pragma once

#include <cstdint>

namespace OpenYAMM::Game::GameplayUiFocus
{
// A focusable rectangle of the screen that is showing, in render pixels.
struct Target
{
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

enum class Direction
{
    Up,
    Down,
    Left,
    Right
};

// The render size, needed to tell a panel's row from its backdrop.
void setScreenSize(float width, float height);

// One call per frame, before the input of the frame is read: drops the rectangles no screen claimed lately, and
// every rectangle at all when another screen came up (the controls behind it are not walkable or clickable).
void beginFrame(int screenToken);

// Every control a pointer can hover reports its rectangle as it is drawn or hit-tested. The lists of a screen
// are not laid out twice: the rectangle comes from the code that already knows it (a row, a button, an item slot).
void noteTarget(float x, float y, float width, float height);

// Same rectangle, but the screen knows it is a real command (a topic row, a stock row, a button, an item slot).
// When a screen reports any of these, the pad walks only them; hover-only labels are never focusable.
void noteInteractiveTarget(float x, float y, float width, float height);

// A label that is drawn but never clicked (a speaker's name, a shop's title) can still be hover-tested while the
// pad's pointer sits on it. Without this the focus parks on a caption instead of the row the player means to
// choose. Exclusions last for the current frame only.
void excludeRect(float x, float y, float width, float height);

// Moves the focus to the next control towards direction, in reading order for the gaps. Returns true when it moved.
bool move(Direction direction);

// Drops the focus on the control nearest to a point, so the first D-pad press starts where the pointer left it.
bool focusNear(float x, float y);

// Enters a screen from the side a press points at: the first control of the list rather than the one nearest the
// pointer. A press that finds nothing focused should land on what the player is looking at, not skip an entry by
// jumping somewhere and stepping once more.
bool focusEntry(Direction direction, float pointerX, float pointerY);

size_t targetCount();

bool clearFocus();

bool hasFocus();

bool focusCenter(float &x, float &y);

bool focusRect(Target &rect);
} // namespace OpenYAMM::Game::GameplayUiFocus
