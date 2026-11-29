// SPDX-License-Identifier: Apache-2.0
// Host tests for the Notes app's pure parts (notes_model.h): titles, file
// names, the Markdown layout, the folder's listing and Swifty's reply. Build
// and run:
//   cmake -S components/notes_app/test -B build-host/notes-unit && cmake --build build-host/notes-unit
//   build-host/notes-unit/notes-test (host/render.py builds build-host/notes-test too)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <string>
#include <vector>

#include "notes_model.h"

namespace {
int failures = 0, checks = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        ++checks;                                                                \
        if (!(cond)) {                                                           \
            ++failures;                                                          \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                        \
    } while (0)
#define CHECK_EQ(a, b)                                                                               \
    do {                                                                                             \
        ++checks;                                                                                    \
        const std::string got_ = (a), want_ = (b);                                                   \
        if (got_ != want_) {                                                                         \
            ++failures;                                                                              \
            fprintf(stderr, "%s:%d: got \"%s\", want \"%s\"\n", __FILE__, __LINE__, got_.c_str(), want_.c_str()); \
        }                                                                                            \
    } while (0)

using namespace notes;

struct tm at(int y, int mo, int d, int h, int mi)
{
    struct tm t = {};
    t.tm_year = y - 1900;
    t.tm_mon = mo - 1;
    t.tm_mday = d;
    t.tm_hour = h;
    t.tm_min = mi;
    t.tm_isdst = -1;
    mktime(&t);  // fills the weekday
    return t;
}

void titles()
{
    CHECK_EQ(clean_title("Shopping list"), "Shopping list");
    CHECK_EQ(clean_title("  # Plan: Q1/Q2 \"draft\"?  "), "Plan - Q1-Q2 draft");
    CHECK_EQ(clean_title("Meeting:Bob"), "Meeting - Bob");
    CHECK_EQ(clean_title("Line one\nline two"), "Line one");
    CHECK_EQ(clean_title("a\tb   c"), "a b c");
    CHECK_EQ(clean_title("...hidden."), "hidden");
    CHECK_EQ(clean_title("<>*?\""), "Note");
    CHECK_EQ(clean_title(""), "Note");
    CHECK_EQ(clean_title("**Bold title**"), "Bold title");
    // Cut at TITLE_MAX bytes, at a word, never inside a UTF-8 character.
    const std::string long_title = "A very long title that goes on and on about the garden and the shed";
    const std::string cut = clean_title(long_title);
    CHECK(cut.size() <= TITLE_MAX);
    CHECK_EQ(cut, "A very long title that goes on and on about the");
    std::string umlauts;
    for (int i = 0; i < 40; ++i) {
        umlauts += "\xC3\xBC";  // ü, two bytes
    }
    const std::string u = clean_title(umlauts);
    CHECK(u.size() <= TITLE_MAX && u.size() % 2 == 0);
    CHECK_EQ(clean_folder("Ann"), "Ann");
    CHECK_EQ(clean_folder("A/B"), "A-B");
    CHECK_EQ(clean_folder("  "), "");
    CHECK_EQ(clean_folder("???"), "");
}

void file_names()
{
    const struct tm t = at(2026, 11, 29, 1, 30);
    CHECK_EQ(file_name(t, "Shopping list"), "2026-11-29 0130 Shopping list.md");
    CHECK_EQ(file_name(t, "Shopping list", 2), "2026-11-29 0130 Shopping list 2.md");
    CHECK_EQ(file_name(t, "a/b: c"), "2026-11-29 0130 a-b - c.md");
    std::string title;
    struct tm when;
    CHECK(parse_file_name("2026-11-29 0130 Shopping list.md", &title, &when));
    CHECK_EQ(title, "Shopping list");
    CHECK(when.tm_year == 126 && when.tm_mon == 10 && when.tm_mday == 29 && when.tm_hour == 1 && when.tm_min == 30);
    CHECK(parse_file_name("Groceries.txt", &title, &when));
    CHECK_EQ(title, "Groceries");
    CHECK(when.tm_year == 0);
    CHECK(parse_file_name("2026-13-01 0130 Odd.md", &title, &when));  // not a date: the whole name is the title
    CHECK_EQ(title, "2026-13-01 0130 Odd");
    CHECK(parse_file_name("ideas.MD", &title, &when));
    CHECK(!parse_file_name("photo.jpg", &title, &when));
    CHECK(!parse_file_name(".hidden.md", &title, &when));
    CHECK(!parse_file_name("2026-11-29 0130 x.md.part", &title, &when));
    CHECK(!parse_file_name(std::string(130, 'a') + ".md", &title, &when));
    CHECK_EQ(fallback_title(t), "Dictation 29 Nov");
    CHECK_EQ(dictated_line(t), "Dictated 29 Nov 2026, 01:30");
}

void listing()
{
    const struct tm t = at(2026, 11, 29, 9, 5);
    const int64_t named = int64_t(mktime(const_cast<struct tm *>(&t)));
    std::vector<Listed> l = {
        {"2026-11-29 0905 Morning.md", false, 120, 1},          // dated by its name
        {"From the phone.md", false, 40, named + 3600},          // by its mtime: newest
        {"Old.txt", false, 10, named - 86400 * 30},
        {"Archive", true, 0, named + 99999},                     // a folder
        {"scan.pdf", false, 1000, named + 99999},                // not text
        {"2026-11-29 0905 Half.md.part", false, 5, named},       // a write under way
    };
    std::vector<Entry> e = notes_from(l, false);
    CHECK(e.size() == 3);
    if (e.size() == 3) {
        CHECK_EQ(e[0].title, "From the phone");
        CHECK_EQ(e[1].title, "Morning");
        CHECK(e[1].when == named);
        CHECK_EQ(e[2].title, "Old");
        CHECK(!e[0].local);
    }
    const int64_t now = named + 3600;
    CHECK_EQ(when_text(named, now), "Today, 09:05");
    CHECK_EQ(when_text(named - 86400, now), "Yesterday, 09:05");
    CHECK_EQ(when_text(named - 86400 * 3, now), "Thu 26 Nov");
    CHECK_EQ(when_text(named - 86400 * 30, now), "30 Oct");
    CHECK_EQ(when_text(named - 86400 * 400, now), "25 Oct 2025");
    CHECK_EQ(when_text(0, now), "");
}

void markdown()
{
    const struct tm t = at(2026, 11, 29, 1, 30);
    Doc d = make("Garden plan", "Plant the tulips in March.\n\n\n\nBuy compost.", "plant the tulips in march buy compost", t);
    const std::string md = compose(d);
    CHECK_EQ(md,
             "# Garden plan\n\n_Dictated 29 Nov 2026, 01:30_\n\nPlant the tulips in March.\n\nBuy compost.\n\n---\n\n"
             "## Original dictation\n\nplant the tulips in march buy compost\n");
    Doc back = parse(md);
    CHECK_EQ(back.title, "Garden plan");
    CHECK_EQ(back.meta, "Dictated 29 Nov 2026, 01:30");
    CHECK_EQ(back.body, "Plant the tulips in March.\n\nBuy compost.");
    CHECK_EQ(back.original, "plant the tulips in march buy compost");
    CHECK_EQ(compose(back), md);  // a round trip changes nothing

    // Swifty gave nothing: the words as heard are the note.
    Doc raw = make("", "", "  just the words  ", t);
    CHECK_EQ(raw.title, "Note");
    CHECK_EQ(raw.body, "just the words");

    // More dictation.
    append(back, "Water them weekly.", "water them weekly", at(2026, 11, 30, 8, 0));
    CHECK_EQ(back.body, "Plant the tulips in March.\n\nBuy compost.\n\nWater them weekly.");
    CHECK_EQ(back.original, "plant the tulips in march buy compost\n\n_Added 30 Nov, 08:00_\n\nwater them weekly");
    Doc again = parse(compose(back));
    CHECK_EQ(again.original, back.original);
    CHECK_EQ(again.body, back.body);

    // A note written elsewhere: no heading, no original.
    Doc other = parse("Milk\nEggs\r\n\r\nBread\n");
    CHECK_EQ(other.title, "");
    CHECK_EQ(other.body, "Milk\nEggs\n\nBread");
    CHECK_EQ(other.original, "");
    retitle(other, "Groceries");
    append(other, "Butter.", "butter", t);
    CHECK_EQ(compose(other), "# Groceries\n\nMilk\nEggs\n\nBread\n\nButter.\n\n---\n\n## Original dictation\n\nbutter\n");

    // The last "Original dictation" heading counts (the text may quote one).
    Doc q = parse("# T\n\nSee ## Original dictation below\n\n## original dictation:\n\nwords\n");
    CHECK_EQ(q.body, "See ## Original dictation below");
    CHECK_EQ(q.original, "words");
}

void tidy_replies()
{
    std::string title, text;
    CHECK(parse_tidy("{\"title\": \"Garden plan\", \"text\": \"Plant tulips.\\n\\nBuy compost.\"}", &title, &text));
    CHECK_EQ(title, "Garden plan");
    CHECK_EQ(text, "Plant tulips.\n\nBuy compost.");
    CHECK(parse_tidy("```json\n{\"title\":\"A\",\"text\":\"B.\"}\n```", &title, &text));
    CHECK_EQ(title, "A");
    CHECK_EQ(text, "B.");
    CHECK(parse_tidy("Here you go: {\"title\":\"A\",\"body\":\"C.\"} Hope it helps", &title, &text));
    CHECK_EQ(text, "C.");
    CHECK(parse_tidy("Title: Weekend\n\nCall mum on Saturday.", &title, &text));
    CHECK_EQ(title, "Weekend");
    CHECK_EQ(text, "Call mum on Saturday.");
    CHECK(parse_tidy("Just a tidied sentence.", &title, &text));
    CHECK_EQ(title, "");
    CHECK_EQ(text, "Just a tidied sentence.");
    CHECK(!parse_tidy("   ", &title, &text));
    CHECK(!parse_tidy("{\"title\": \"Cut\", \"text\": \"The reply ran out of tok", &title, &text));
    CHECK(!parse_tidy("{\"title\":\"Only a title\",\"text\":\"\"}", &title, &text) || !text.empty());
    CHECK_EQ(tidy_whitespace("a  \r\nb\n\n\n\nc  "), "a\nb\n\nc");
    const std::string p = tidy_prompt(false, "");
    CHECK(p.find("title") != std::string::npos && p.find("JSON") != std::string::npos);
    CHECK(tidy_prompt(true, "Garden plan").find("\"Garden plan\"") != std::string::npos);
}
}  // namespace

int main()
{
    setenv("TZ", "UTC", 1);
    tzset();
    titles();
    file_names();
    listing();
    markdown();
    tidy_replies();
    printf("notes model: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
