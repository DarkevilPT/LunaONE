// SPDX-License-Identifier: GPL-3.0-only
// The library screen shared with the other platforms (ui::LibraryScene),
// drawn by SceneView.java. The game it opens is played by nativePlay.
#pragma once

#include "luna/luna_client.hpp"

namespace lunaone::android
{
// The account and the game of the library's last « Jouer », until the game
// has ended; false when there is none.
bool SceneGame(const lunanx::luna::LunaClient*& client, lunanx::luna::Game& game);
}
