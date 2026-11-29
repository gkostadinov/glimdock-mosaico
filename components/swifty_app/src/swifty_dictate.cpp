// SPDX-License-Identifier: Apache-2.0
// Swifty's speech recognition and Markdown for other apps (the Notes app):
// swifty_app.h's swifty_app_dictate_* and swifty_app_markdown.
#include "swifty_app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <mutex>
#include <string>

#include "swifty_asr.h"
#include "swifty_config.h"
#include "swifty_md.h"

namespace {
// The listener of the dictation under way: the recogniser's events call it on
// its own tasks, so it is copied under a lock.
std::mutex lock;
swifty_words_fn words_cb = nullptr;
swifty_level_fn level_cb = nullptr;
void *user_data = nullptr;
}  // namespace

extern "C" bool swifty_app_speech_ready(void)
{
    return swifty::config().asr_ready();
}

extern "C" bool swifty_app_model_ready(void)
{
    return swifty::config().llm_ready();
}

extern "C" bool swifty_app_dictate_start(swifty_words_fn words, swifty_level_fn level, void *user)
{
    if (!swifty::config().asr_ready() || swifty::asr_active()) {
        return false;
    }
    {
        std::lock_guard<std::mutex> g(lock);
        words_cb = words;
        level_cb = level;
        user_data = user;
    }
    swifty::AsrEvents ev;
    ev.partial = [](const std::string & text) {
        swifty_words_fn fn;
        void *u;
        {
            std::lock_guard<std::mutex> g(lock);
            fn = words_cb, u = user_data;
        }
        if (fn) {
            fn(text.c_str(), u);
        }
    };
    ev.level = [](float l) {
        swifty_level_fn fn;
        void *u;
        {
            std::lock_guard<std::mutex> g(lock);
            fn = level_cb, u = user_data;
        }
        if (fn) {
            fn(l, u);
        }
    };
    if (!swifty::asr_start(ev)) {
        std::lock_guard<std::mutex> g(lock);
        words_cb = nullptr, level_cb = nullptr, user_data = nullptr;
        return false;
    }
    return true;
}

extern "C" char *swifty_app_dictate_finish(char *error, size_t capacity)
{
    std::string why;
    const std::string text = swifty::asr_finish(&why);
    {
        std::lock_guard<std::mutex> g(lock);
        words_cb = nullptr, level_cb = nullptr, user_data = nullptr;
    }
    if (error && capacity) {
        snprintf(error, capacity, "%s", why.c_str());
    }
    if (text.empty()) {
        return nullptr;
    }
    char *out = static_cast<char *>(malloc(text.size() + 1));
    if (out) {
        memcpy(out, text.c_str(), text.size() + 1);
    } else if (error && capacity) {
        snprintf(error, capacity, "Out of memory.");
    }
    return out;
}

extern "C" void swifty_app_dictate_cancel(void)
{
    {
        std::lock_guard<std::mutex> g(lock);
        words_cb = nullptr, level_cb = nullptr, user_data = nullptr;
    }
    swifty::asr_cancel();
}

extern "C" bool swifty_app_dictating(void)
{
    return swifty::asr_active();
}

extern "C" void swifty_app_markdown(lv_obj_t *parent, const char *text, int width)
{
    swifty::md_render(parent, text ? text : "", width, swifty::ImageLoader());
}
