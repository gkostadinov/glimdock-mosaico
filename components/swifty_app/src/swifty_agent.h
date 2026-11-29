// SPDX-License-Identifier: Apache-2.0
// Swifty's agent: an OpenAI-compatible /chat/completions loop (streamed),
// with tools for the board (camera, photos on screen, Swifty Home status,
// time) and camera photos sent to the model as images. One request at a
// time, on its own task; events arrive on that task, not the LVGL one.
#pragma once

#include <time.h>

#include <stdint.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "swifty_figure.h"

namespace swifty {

using Jpeg = std::shared_ptr<std::vector<uint8_t>>;

struct AgentEvents {
    std::function<void(const std::string &text)> text;         // the reply so far (replace-only)
    std::function<void(const std::string &what)> tool;         // a tool started, in words
    std::function<void(int photo)> show_photo;                 // put a camera photo in the chat
    std::function<void()> camera;                              // start the camera app and its photo list (waits)
    std::function<void(const std::string &text, Shot mood, bool failed)> done;
};

void agent_start();
// Sends a message with optional photos; false while a reply is running.
bool agent_send(const std::string &text, const std::vector<Jpeg> &photos, bool spoken, const AgentEvents &events);
// Swifty's own note for the model (a followed Paseo agent's result, swifty_paseo_follow.h):
// answered like the person's words, but never joined with them.
bool agent_report(const std::string &text, const AgentEvents &events);
void agent_stop();
void agent_reset();  // a new conversation (a reply under way is not kept), its kept copy forgotten
// Each profile's chats are kept in Swifty's folder on the NAS (Chats/, a folder
// a profile, one file a chat, without photos; never Guest's), so the chat under
// way is there again when that person signs in or the board restarts, and
// older ones can be opened from the Chats screen; only ever that person's.
// agent_switch: another person signed in (the shell's task): their chat
// replaces the last one (loaded in the background). agent_kept_begin: the same
// for the profile signed in when Swifty first opens. agent_kept_take_loaded:
// true once after a load or an open finished (the chat draws it).
// agent_kept_forget_gone: deletes the chats of profiles that are gone.
void agent_switch();
void agent_kept_begin();
bool agent_kept_pending();
bool agent_kept_take_loaded();
void agent_kept_forget_gone();
// The Chats screen. agent_chats_kept: the person signed in has chats kept (not
// Guest). The list arrives on the keeper's task, newest first (empty without a
// NAS share); open and delete work in the background, an open shows through
// agent_kept_take_loaded. Deleting the open chat starts a new one.
struct ChatInfo {
    std::string id, title;
    time_t updated = 0;
    bool current = false;
};
bool agent_chats_kept();
void agent_chats_list(std::function<void(const std::vector<ChatInfo> &)> done);
void agent_chat_open(const std::string &id);
void agent_chat_delete(const std::string &id);
// The chat under way: its id (given when it starts, so a follow can belong to
// it), and whether it went quiet long enough (3 minutes) that opening Swifty
// starts a new one.
std::string agent_current_chat();
bool agent_chat_stale();
// What the chat shows of the conversation: the person's words and Swifty's replies.
struct Said {
    bool mine;
    std::string text;
};
std::vector<Said> agent_transcript();
bool agent_busy();
bool agent_developer();  // developer mode now (swifty_policy_t)

}  // namespace swifty
