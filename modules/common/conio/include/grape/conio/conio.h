//=================================================================================================
// Copyright (C) 2018 GRAPE Contributors
//=================================================================================================

#pragma once

namespace grape::conio {

/// @return true if input is waiting on the terminal console, without blocking. Use getch() to read
/// it. In the default line-buffered mode, input is only waiting once Enter is pressed.
auto kbhit() -> bool;

/// @return Code for the next keypress from the terminal console, unbuffered and unechoed. Blocks
/// until a key is pressed.
auto getch() -> int;

}  // namespace grape::conio
