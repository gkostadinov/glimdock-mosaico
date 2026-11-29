// SPDX-License-Identifier: Apache-2.0
#include "notes_model.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include <algorithm>

#include "ArduinoJson.h"

namespace notes {
namespace {

const char *const MONTHS[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
const char *const DAYS[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

bool space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

std::string trim(const std::string &s)
{
    size_t a = 0, b = s.size();
    while (a < b && space(s[a])) {
        ++a;
    }
    while (b > a && space(s[b - 1])) {
        --b;
    }
    return s.substr(a, b - a);
}

bool ends_with(const std::string &s, const char *end)
{
    const size_t n = strlen(end);
    return s.size() >= n && strcasecmp(s.c_str() + s.size() - n, end) == 0;
}

bool starts_with(const std::string &s, const char *start)
{
    return s.compare(0, strlen(start), start) == 0;
}

// Cut to at most max bytes, between UTF-8 characters, at a space when one is
// in the last third.
std::string cut(const std::string &s, size_t max)
{
    if (s.size() <= max) {
        return s;
    }
    size_t end = max;
    while (end > 0 && (uint8_t(s[end]) & 0xC0) == 0x80) {
        --end;  // inside a character
    }
    const size_t gap = s.rfind(' ', end);
    if (gap != std::string::npos && gap > max * 2 / 3) {
        end = gap;
    }
    return s.substr(0, end);
}

int digits(const std::string &s, size_t at, size_t n)
{
    int v = 0;
    for (size_t i = at; i < at + n; ++i) {
        if (i >= s.size() || !isdigit(uint8_t(s[i]))) {
            return -1;
        }
        v = v * 10 + (s[i] - '0');
    }
    return v;
}

std::vector<std::string> lines_of(const std::string &text)
{
    std::vector<std::string> out;
    size_t start = 0;
    for (;;) {
        const size_t nl = text.find('\n', start);
        std::string line = text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        out.push_back(line);
        if (nl == std::string::npos) {
            break;
        }
        start = nl + 1;
    }
    return out;
}

std::string join_lines(const std::vector<std::string> &lines, size_t from, size_t to)
{
    std::string out;
    for (size_t i = from; i < to && i < lines.size(); ++i) {
        out += lines[i];
        if (i + 1 < to) {
            out += '\n';
        }
    }
    return out;
}

// "## Original dictation" (any level of heading, any case, a colon allowed).
bool original_heading(const std::string &line)
{
    std::string t = trim(line);
    if (t.empty() || t[0] != '#') {
        return false;
    }
    t.erase(0, t.find_first_not_of('#'));
    t = trim(t);
    if (!t.empty() && t.back() == ':') {
        t.pop_back();
    }
    return strcasecmp(t.c_str(), ORIGINAL_HEADING) == 0;
}

bool rule(const std::string &line)
{
    const std::string t = trim(line);
    return t.size() >= 3 && t.find_first_not_of(t[0]) == std::string::npos && (t[0] == '-' || t[0] == '*' || t[0] == '_');
}

std::string strip_fences(const std::string &text)
{
    std::string t = trim(text);
    if (starts_with(t, "```")) {
        const size_t nl = t.find('\n');
        t = nl == std::string::npos ? "" : t.substr(nl + 1);
        const size_t close = t.rfind("```");
        if (close != std::string::npos) {
            t.erase(close);
        }
    }
    return trim(t);
}

}  // namespace

std::string clean_title(const std::string &title)
{
    std::string line = title;
    const size_t nl = line.find_first_of("\r\n");
    if (nl != std::string::npos) {
        line.erase(nl);
    }
    std::string out;
    for (char c : line) {
        const uint8_t u = uint8_t(c);
        if (u < 0x20 || c == 0x7F) {
            c = ' ';
        } else if (c == ':') {
            // "Meeting: Bob" -> "Meeting - Bob"
            while (!out.empty() && out.back() == ' ') {
                out.pop_back();
            }
            out += " -";
            c = ' ';
        } else if (c == '/' || c == '\\' || c == '|') {
            c = '-';
        } else if (strchr("*?\"<>", c)) {
            continue;
        }
        if (c == ' ' && (out.empty() || out.back() == ' ')) {
            continue;
        }
        out += c;
    }
    // Markdown marks and quotes in front, dots and dashes and spaces at either end.
    size_t a = 0;
    while (a < out.size() && strchr("#>-_`'. ", out[a])) {
        ++a;
    }
    out.erase(0, a);
    out = cut(out, TITLE_MAX);
    while (!out.empty() && strchr(" .-_", out.back())) {
        out.pop_back();
    }
    return out.empty() ? "Note" : out;
}

std::string clean_folder(const std::string &name)
{
    const std::string t = clean_title(name);
    return trim(name).empty() || (t == "Note" && trim(name) != "Note") ? "" : t;
}

std::string file_name(const struct tm &when, const std::string &title, int copy)
{
    char head[32];
    snprintf(head, sizeof(head), "%04d-%02d-%02d %02d%02d ", (when.tm_year + 1900) % 10000, (when.tm_mon + 1) % 100,
             when.tm_mday % 100, when.tm_hour % 100, when.tm_min % 100);
    std::string name = head + clean_title(title);
    if (copy > 1) {
        name += " " + std::to_string(copy);
    }
    return name + ".md";
}

bool parse_file_name(const std::string &name, std::string *title, struct tm *when)
{
    memset(when, 0, sizeof(*when));
    if (name.empty() || name[0] == '.' || name.size() > NAME_MAX_BYTES || ends_with(name, ".part")) {
        return false;
    }
    std::string base;
    if (ends_with(name, ".md")) {
        base = name.substr(0, name.size() - 3);
    } else if (ends_with(name, ".txt")) {
        base = name.substr(0, name.size() - 4);
    } else {
        return false;
    }
    // "YYYY-MM-DD HHMM title"
    const int y = digits(base, 0, 4), mo = digits(base, 5, 2), d = digits(base, 8, 2), hm = digits(base, 11, 4);
    if (base.size() > 16 && y >= 1970 && base[4] == '-' && mo >= 1 && mo <= 12 && base[7] == '-' && d >= 1 && d <= 31 &&
            base[10] == ' ' && hm >= 0 && hm / 100 < 24 && hm % 100 < 60 && base[15] == ' ') {
        when->tm_year = y - 1900;
        when->tm_mon = mo - 1;
        when->tm_mday = d;
        when->tm_hour = hm / 100;
        when->tm_min = hm % 100;
        when->tm_isdst = -1;
        base.erase(0, 16);
    }
    *title = trim(base).empty() ? "Note" : trim(base);
    return true;
}

std::string fallback_title(const struct tm &when)
{
    char t[32];
    snprintf(t, sizeof(t), "Dictation %d %s", when.tm_mday, MONTHS[(when.tm_mon % 12 + 12) % 12]);
    return t;
}

std::string dictated_line(const struct tm &when)
{
    char t[48];
    snprintf(t, sizeof(t), "Dictated %d %s %d, %02d:%02d", when.tm_mday, MONTHS[(when.tm_mon % 12 + 12) % 12],
             when.tm_year + 1900, when.tm_hour, when.tm_min);
    return t;
}

std::vector<Entry> notes_from(const std::vector<Listed> &listing, bool local)
{
    std::vector<Entry> out;
    for (const Listed &l : listing) {
        if (l.dir) {
            continue;
        }
        Entry e;
        struct tm when;
        if (!parse_file_name(l.name, &e.title, &when)) {
            continue;
        }
        e.file = l.name;
        e.size = l.size;
        e.local = local;
        e.when = when.tm_year ? int64_t(mktime(&when)) : l.mtime;
        out.push_back(e);
    }
    sort_newest(out);
    return out;
}

void sort_newest(std::vector<Entry> &entries)
{
    std::stable_sort(entries.begin(), entries.end(), [](const Entry & a, const Entry & b) {
        if (a.when != b.when) {
            return a.when > b.when;
        }
        return strcasecmp(a.file.c_str(), b.file.c_str()) > 0;
    });
}

std::string when_text(int64_t when, int64_t now)
{
    if (when <= 0) {
        return "";
    }
    const time_t w = time_t(when), n = time_t(now);
    struct tm a, b;
    localtime_r(&w, &a);
    localtime_r(&n, &b);
    char t[40];
    const bool same_year = a.tm_year == b.tm_year;
    // Calendar days between them: both days' noons (clear of daylight-saving shifts).
    struct tm na = a, nb = b;
    na.tm_hour = nb.tm_hour = 12;
    na.tm_min = nb.tm_min = na.tm_sec = nb.tm_sec = 0;
    na.tm_isdst = nb.tm_isdst = -1;
    const double gap = difftime(mktime(&nb), mktime(&na)) / 86400.0;
    const int days = int(gap < 0 ? gap - 0.5 : gap + 0.5);
    if (days == 0) {
        snprintf(t, sizeof(t), "Today, %02d:%02d", a.tm_hour, a.tm_min);
    } else if (days == 1) {
        snprintf(t, sizeof(t), "Yesterday, %02d:%02d", a.tm_hour, a.tm_min);
    } else if (days > 1 && days < 7) {
        snprintf(t, sizeof(t), "%s %d %s", DAYS[a.tm_wday % 7], a.tm_mday, MONTHS[a.tm_mon % 12]);
    } else if (same_year) {
        snprintf(t, sizeof(t), "%d %s", a.tm_mday, MONTHS[a.tm_mon % 12]);
    } else {
        snprintf(t, sizeof(t), "%d %s %d", a.tm_mday, MONTHS[a.tm_mon % 12], a.tm_year + 1900);
    }
    return t;
}

Doc parse(const std::string &markdown)
{
    Doc doc;
    const std::vector<std::string> lines = lines_of(markdown);
    size_t i = 0;
    while (i < lines.size() && trim(lines[i]).empty()) {
        ++i;
    }
    if (i < lines.size() && starts_with(trim(lines[i]), "# ")) {
        doc.title = trim(trim(lines[i]).substr(2));
        ++i;
        while (i < lines.size() && trim(lines[i]).empty()) {
            ++i;
        }
        const std::string m = i < lines.size() ? trim(lines[i]) : "";
        if (m.size() > 2 && ((m.front() == '_' && m.back() == '_') || (m.front() == '*' && m.back() == '*')) &&
                m.find('\n') == std::string::npos && m.size() < 120) {
            doc.meta = m.substr(1, m.size() - 2);
            ++i;
        }
    }
    size_t heading = lines.size();
    for (size_t k = i; k < lines.size(); ++k)
        if (original_heading(lines[k])) {
            heading = k;  // the last one: a note may quote the words in its text
        }
    size_t body_end = heading;
    while (body_end > i && trim(lines[body_end - 1]).empty()) {
        --body_end;
    }
    if (heading < lines.size() && body_end > i && rule(lines[body_end - 1])) {
        --body_end;  // the rule above the heading
    }
    doc.body = tidy_whitespace(join_lines(lines, i, body_end));
    if (heading < lines.size()) {
        doc.original = tidy_whitespace(join_lines(lines, heading + 1, lines.size()));
    }
    return doc;
}

std::string compose(const Doc &doc)
{
    std::string out;
    if (!doc.title.empty()) {
        out += "# " + doc.title + "\n\n";
    }
    if (!doc.meta.empty()) {
        out += "_" + doc.meta + "_\n\n";
    }
    if (!doc.body.empty()) {
        out += doc.body + "\n";
    }
    if (!doc.original.empty()) {
        out += std::string(doc.body.empty() ? "" : "\n") + "---\n\n## " + ORIGINAL_HEADING + "\n\n" + doc.original + "\n";
    }
    return out;
}

Doc make(const std::string &title, const std::string &tidied, const std::string &raw, const struct tm &when)
{
    Doc doc;
    doc.title = clean_title(title);
    doc.meta = dictated_line(when);
    const std::string r = tidy_whitespace(raw), t = tidy_whitespace(tidied);
    doc.body = t.empty() ? r : t;
    doc.original = r;
    return doc;
}

void append(Doc &doc, const std::string &tidied, const std::string &raw, const struct tm &when)
{
    const std::string r = tidy_whitespace(raw), t = tidy_whitespace(tidied);
    const std::string add = t.empty() ? r : t;
    if (!add.empty()) {
        doc.body = doc.body.empty() ? add : doc.body + "\n\n" + add;
    }
    if (!r.empty()) {
        char at[40];
        snprintf(at, sizeof(at), "_Added %d %s, %02d:%02d_", when.tm_mday, MONTHS[(when.tm_mon % 12 + 12) % 12], when.tm_hour,
                 when.tm_min);
        doc.original = doc.original.empty() ? r : doc.original + "\n\n" + at + "\n\n" + r;
    }
}

void retitle(Doc &doc, const std::string &title)
{
    doc.title = clean_title(title);
}

bool parse_tidy(const std::string &reply, std::string *title, std::string *text)
{
    title->clear();
    text->clear();
    const std::string t = strip_fences(reply);
    const size_t open = t.find('{'), close = t.rfind('}');
    if (open != std::string::npos && close != std::string::npos && close > open) {
        JsonDocument doc;
        if (deserializeJson(doc, t.c_str() + open, close - open + 1) == DeserializationError::Ok && doc.is<JsonObject>()) {
            const char *tt = doc["title"] | "";
            const char *body = doc["text"] | (doc["body"] | (doc["note"] | ""));
            *title = trim(tt);
            *text = tidy_whitespace(body);
            if (!text->empty()) {
                return true;
            }
        }
    }
    if (!t.empty() && t[0] == '{') {
        return false;  // JSON cut short (the model ran out of tokens): not a note
    }
    // "Title: ..." then the text.
    std::string rest = t;
    if (!strncasecmp(rest.c_str(), "title:", 6)) {
        const size_t nl = rest.find('\n');
        *title = trim(rest.substr(6, nl == std::string::npos ? std::string::npos : nl - 6));
        rest = nl == std::string::npos ? "" : rest.substr(nl + 1);
        if (!strncasecmp(trim(rest).c_str(), "text:", 5)) {
            rest = trim(rest).substr(5);
        }
    }
    *text = tidy_whitespace(rest);
    return !text->empty();
}

std::string tidy_whitespace(const std::string &text)
{
    std::string out;
    out.reserve(text.size());
    int breaks = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (c == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                continue;
            }
            c = '\n';
        }
        if (c == '\n') {
            while (!out.empty() && (out.back() == ' ' || out.back() == '\t')) {
                out.pop_back();
            }
            if (++breaks > 2) {
                continue;
            }
        } else {
            breaks = 0;
        }
        out += c;
    }
    return trim(out);
}

std::string tidy_prompt(bool adding, const std::string &title)
{
    std::string p =
        "You tidy up a dictated note. The text comes from speech recognition: words may be misheard, "
        "punctuation is missing and there are no paragraphs.\n"
        "- Fix words that were clearly misheard, from the context. Add punctuation and capitals. Split it into "
        "short paragraphs; use a list only where the speaker clearly listed things.\n"
        "- Keep the speaker's words, meaning, language and tone. Drop only filler words (um, uh) and false starts. "
        "Do not summarise, shorten, add anything, answer questions in it or comment on it.\n";
    if (adding) {
        p += "- These words go on from the note titled \"" + title + "\": tidy only them; the title stays.\n";
    } else {
        p += "- Give it a short title, two to six words, that says what the note is about, in the note's language.\n";
    }
    p += "Reply with JSON only, no code fences: {\"title\": \"...\", \"text\": \"...\"}. "
         "In text, separate paragraphs with a blank line (\\n\\n); Markdown lists are fine.";
    return p;
}

}  // namespace notes
