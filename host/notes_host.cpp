// SPDX-License-Identifier: Apache-2.0
// The preview has no microphone, Swifty or NAS: the Notes screens draw
// made-up notes, and preview_main.cpp plays a dictation through them.
#include <time.h>

#include <map>
#include <string>
#include <vector>

#include "../components/notes_app/src/notes_ui.h"
#include "notes_app.h"
#include "swifty_md.h"

namespace {
using namespace notes;

struct Fixture {
    const char *title;
    int hours_ago;
    const char *body;
    const char *original;
};

// Everyday notes anyone might dictate; nothing of a real home or person.
const Fixture FIXTURES[] = {
    {
        "Bike service checklist", 3,
        "Before the long ride on Sunday:\n\n- Pump the tyres to 4 bar.\n- Oil the chain and check it for stiff links.\n"
        "- The rear brake squeaks: clean the rim and the pads.\n- Charge both lights.",
        "before the long ride on sunday pump the tyres to four bar oil the chain and check it for stiff links "
        "the rear brake squeaks clean the rim and the pads and charge both lights"
    },
    {
        "Book club picks", 27,
        "Three ideas for next month: a short novel everyone can finish in two weeks, a memoir about sailing, and the "
        "sci-fi one with the generation ship.\n\nAsk the group to vote by Friday.",
        "three ideas for next month a short novel everyone can finish in two weeks a memoir about sailing and the "
        "sci fi one with the generation ship ask the group to vote by friday"
    },
    {
        "Kitchen shelf measurements", 70,
        "The alcove is 82 cm wide and 31 cm deep. Two shelves at 40 and 75 cm from the worktop.\n\n"
        "Oak boards, 18 mm thick; brackets rated for 20 kg each.",
        "the alcove is eighty two centimetres wide and thirty one deep two shelves at forty and seventy five from "
        "the worktop oak boards eighteen millimetres thick brackets rated for twenty kilos each"
    },
    {
        "Weekend trip ideas", 120,
        "Train to the coast on Saturday morning, lunch at the harbour, and the cliff walk if the weather holds.\n\n"
        "Back on the 18:40, or stay over if the guest house has a room.",
        "train to the coast on saturday morning lunch at the harbour and the cliff walk if the weather holds back "
        "on the six forty or stay over if the guest house has a room"
    },
    {"Gift ideas", 400, "A field guide to birds, a good thermos, warm gloves.", ""},
};

std::vector<Entry> entries;
std::map<std::string, std::string> texts;  // file -> Markdown
bool filled = false;

void fill()
{
    if (filled) {
        return;
    }
    filled = true;
    const time_t now = time(nullptr);
    for (const Fixture &f : FIXTURES) {
        const time_t at = now - f.hours_ago * 3600;
        struct tm when;
        localtime_r(&at, &when);
        Doc doc = make(f.title, f.body, f.original, when);
        if (!*f.original) {
            doc.meta.clear();  // written on a phone: no dictation
            doc.original.clear();
        }
        Entry e;
        e.title = f.title;
        e.file = *f.original ? file_name(when, f.title) : std::string(f.title) + ".md";
        e.when = int64_t(at);
        e.size = compose(doc).size();
        texts[e.file] = compose(doc);
        entries.push_back(e);
    }
    sort_newest(entries);
}
}  // namespace

// The preview's scripted dictation ends: Swifty's made-up tidy-up is saved.
void notes_host_save(const std::string &title, const std::string &tidied, const std::string &raw)
{
    fill();
    const time_t now = time(nullptr);
    struct tm when;
    localtime_r(&now, &when);
    const std::string md = compose(make(title, tidied, raw, when));
    Entry e;
    e.title = title;
    e.file = file_name(when, title);
    e.when = int64_t(now);
    e.size = md.size();
    texts[e.file] = md;
    entries.insert(entries.begin(), e);
    ui_saved(e, md, "");
}

void notes_host_empty(bool empty)
{
    fill();
    ui_listed(empty ? std::vector<Entry>() : entries, "");
}

namespace notes {
std::string app_place()
{
    return "Swifty/Notes on the NAS";
}

bool app_can_edit()
{
    return true;
}

void app_list()
{
    fill();
    ui_listed(entries, "");
}

void app_open(const Entry &e)
{
    fill();
    ui_opened(e, texts[e.file], "");
}

bool app_dictate_start(std::string *)
{
    return true;
}

void app_dictate_finish(const std::string &) {}
void app_dictate_cancel() {}
void app_retry() {}
void app_discard() {}
void app_rename(const Entry &, const std::string &) {}
void app_delete(const Entry &) {}
void app_haptic() {}

void ui_markdown(lv_obj_t *parent, const std::string &text, int width)
{
    swifty::md_render(parent, text, width, swifty::ImageLoader());
}
}  // namespace notes

extern "C" void notes_app_init(const notes_hooks_t *) {}

extern "C" void notes_app_open(lv_obj_t *screen)
{
    notes::ui_build(screen, nullptr);
    notes::ui_set_active(true);
}

extern "C" void notes_app_set_active(bool active)
{
    notes::ui_set_active(active);
}
