// SPDX-License-Identifier: Apache-2.0
// The Games app's picker: its games by index (0 Ember Crypt .. 8 Echo Court).
#pragma once

#include <memory>

#include "games_engine.h"

namespace games {
std::unique_ptr<Game> make_game(int index);
}
