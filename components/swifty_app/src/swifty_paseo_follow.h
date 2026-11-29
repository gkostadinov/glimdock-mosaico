// SPDX-License-Identifier: Apache-2.0
// Following a Paseo agent's work (swifty_paseo.cpp): after Swifty gives an
// agent a task, or when the person asks it to, a task of its own reads the
// agent's state and newest steps every few seconds and shows them on a card
// in the chat (swifty_ui.cpp). When the agent's turn ends (finished, failed,
// or waiting for the person), Swifty is handed its latest activity and tells
// the person the result, in the chat where it was asked (a new chat or
// another one shows none of it; the result waits for that chat). One agent is
// followed at a time, for at most half an hour. The follow belongs to the profile that asked: it goes on while the
// board is locked or someone else is signed in, showing them nothing, and its
// result waits for that profile to sign in again (swifty_ui.cpp). It stops if
// that profile is deleted or may no longer use Paseo.
#pragma once

#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

namespace swifty {

struct PaseoProgress {
    std::string name;                // the agent's title, or short id
    std::string state;               // "working", "finished", "needs you: a permission", ...
    int seconds = 0;                 // since following began
    std::vector<std::string> steps;  // its newest steps, oldest first (swifty_paseo_proto.h)
    bool working = false;            // its turn is still under way
    unsigned run = 0;                // which follow this is: a new one replaces the card
    uint8_t owner = 0;               // the profile that asked (profiles.h): only it sees any of this
    std::string chat;                // the chat it was asked in (agent_current_chat): only there it shows
};

struct PaseoFollowEvents {
    // Both run on the follower's task: post to the LVGL task from them.
    std::function<void(const PaseoProgress &)> progress;
    // The end: report is for Swifty's model (the agent's latest activity and
    // what to tell the person); empty when the person stopped following.
    std::function<void(const PaseoProgress &, const std::string &report)> ended;
};

// The screen's handlers, set once by the UI.
void paseo_follow_events(const PaseoFollowEvents &events);
// Follows agent_id (named name) from now, instead of any other.
void paseo_follow(const std::string &agent_id, const std::string &name);
// Stops following (the person tapped Stop, or someone else signed in).
void paseo_follow_stop();

}  // namespace swifty
