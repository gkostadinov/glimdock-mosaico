// SPDX-License-Identifier: Apache-2.0
// Following a Paseo agent's work (swifty_paseo.cpp): after Swifty gives an
// agent a task, or when the person asks it to, a task of its own reads the
// agent's state and newest steps every few seconds and shows them on a card
// in the chat (swifty_ui.cpp). When the agent's turn ends (finished, failed,
// or waiting for the person), Swifty is handed its latest activity and tells
// the person the result. One agent is followed at a time, for at most half an
// hour, and never across a change of person (swifty_app_new_conversation).
#pragma once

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
