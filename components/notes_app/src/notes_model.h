// SPDX-License-Identifier: Apache-2.0
// The Notes app's pure parts, tested on the host (test/test_notes_model.cpp):
// titles and file names, a note's Markdown, the folder's listing, and
// Swifty's tidied reply. No LVGL, no ESP-IDF.
//
// A note is a Markdown file named "YYYY-MM-DD HHMM <title>.md":
//
//   # <title>
//
//   _Dictated 29 Nov 2026, 01:30_
//
//   <the tidied text>
//
//   ---
//
//   ## Original dictation
//
//   <what the speech recogniser heard>
//
// Any other .md or .txt file in the folder is a note too (written on a
// computer or a phone): its title is its first "# " heading, else its name.
#pragma once

#include <stdint.h>
#include <time.h>

#include <string>
#include <vector>

namespace notes {

constexpr size_t TITLE_MAX = 48;              // bytes of a title in a file name
constexpr size_t NAME_MAX_BYTES = 120;        // a listed file's name, longer ones are skipped
constexpr const char *ORIGINAL_HEADING = "Original dictation";

// A title fit for a file name and a heading: one line, no / \ : * ? " < > |,
// no Markdown marks in front, spaces collapsed, at most TITLE_MAX bytes (cut
// between UTF-8 characters and words where it can). "Note" when nothing is left.
std::string clean_title(const std::string &title);
// A profile's name as a folder name: clean_title's rules, "" when nothing is left.
std::string clean_folder(const std::string &name);
// "2026-11-29 0130 Shopping list.md", the title cleaned. copy > 1 adds " 2" etc.
std::string file_name(const struct tm &when, const std::string &title, int copy = 1);
// The parts of a file name: the title (without the date and extension) and,
// for the app's own names, when it was dictated (else when->tm_year is 0).
// False for files that are not notes (not .md or .txt, hidden, ".part").
bool parse_file_name(const std::string &name, std::string *title, struct tm *when);
// A title for the dictation when Swifty gave none: "Dictation 29 Nov".
std::string fallback_title(const struct tm &when);
// "Dictated 29 Nov 2026, 01:30".
std::string dictated_line(const struct tm &when);

// One note in the folder.
struct Entry {
    std::string file;      // its name in the folder
    std::string title;
    int64_t when = 0;      // dictated (from the name) or last changed, seconds since 1970
    uint64_t size = 0;
    bool local = false;    // kept on the board (the NAS was not there)
};
// A folder listing (name, size, mtime) into notes, newest first. Folders,
// hidden and partial files and non-text files are left out.
struct Listed {
    std::string name;
    bool dir = false;
    uint64_t size = 0;
    int64_t mtime = 0;
};
std::vector<Entry> notes_from(const std::vector<Listed> &listing, bool local);
void sort_newest(std::vector<Entry> &entries);
// "Today, 01:30", "Yesterday, 18:02", "Mon 23 Nov", "3 Oct 2025" against now.
std::string when_text(int64_t when, int64_t now);

// A note's text in its parts.
struct Doc {
    std::string title;     // the first "# " heading ("" when there is none)
    std::string meta;      // the "_Dictated ..._" line under it, without the underscores
    std::string body;      // the note itself
    std::string original;  // under "## Original dictation" ("" when there is none)
};
Doc parse(const std::string &markdown);
std::string compose(const Doc &doc);
// A new note from Swifty's text (or the raw words when it gave none).
Doc make(const std::string &title, const std::string &tidied, const std::string &raw, const struct tm &when);
// More dictation added to a note: the tidied words to its body, the raw ones
// to its original dictation (a dated line between).
void append(Doc &doc, const std::string &tidied, const std::string &raw, const struct tm &when);
// A new title for the note (its heading made when it had none).
void retitle(Doc &doc, const std::string &title);

// Swifty's tidied note: {"title": "...", "text": "..."} (inside code fences or
// prose too), or "Title: ..." then the text, or just the text. False when
// there is no text.
bool parse_tidy(const std::string &reply, std::string *title, std::string *text);
// Line ends made \n, spaces at line ends dropped, three or more line breaks
// made two, trimmed.
std::string tidy_whitespace(const std::string &text);
// The instructions Swifty's model gets for a dictation (adding: the note's
// title, the new words go on from it).
std::string tidy_prompt(bool adding, const std::string &title);

}  // namespace notes
