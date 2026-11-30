// SPDX-License-Identifier: Apache-2.0
// The Games app's games, by their index in the picker (games_picker.h).
#include "games_picker.h"

namespace games {

std::unique_ptr<Game> make_crypt();
std::unique_ptr<Game> make_starbore();
std::unique_ptr<Game> make_skyglide();
std::unique_ptr<Game> make_jellystorm();
std::unique_ptr<Game> make_pinball();
std::unique_ptr<Game> make_rally();
std::unique_ptr<Game> make_tiltway();
std::unique_ptr<Game> make_siege();
std::unique_ptr<Game> make_echo();
std::unique_ptr<Game> make_ridgeback();

std::unique_ptr<Game> make_game(int index)
{
    switch (index) {
    case 0:
        return make_crypt();
    case 1:
        return make_starbore();
    case 2:
        return make_skyglide();
    case 3:
        return make_jellystorm();
    case 4:
        return make_pinball();
    case 5:
        return make_rally();
    case 6:
        return make_tiltway();
    case 7:
        return make_siege();
    case 9:
        return make_ridgeback();
    default:
        return make_echo();
    }
}

}  // namespace games
