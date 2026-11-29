// SPDX-License-Identifier: Apache-2.0
// The Notes app on the board: dictation through Swifty's speech recogniser,
// the tidy-up by Swifty's model, and the notes kept in Swifty's folder on the
// NAS (files_swifty_*), or on the board's storage without one. A worker task
// does the blocking work, one job at a time; the screens (notes_ui.cpp) get
// its answers through ui_post.
#include "notes_app.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>

#include "ArduinoJson.h"
#include "board_mic.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "files_app.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "iris_ext.h"
#include "mosaico_storage.h"
#include "notes_ui.h"
#include "swifty_app.h"

namespace notes {
namespace {
const char *TAG = "notes";
constexpr uint8_t RPC_NOTES = 65;   // RPC 54, sub-command 65 (iris_ext.h)
constexpr int MAX_LISTED = 400;     // files read from a folder
constexpr uint32_t TIDY_TIMEOUT_MS = 150000;
constexpr const char *ROOT = "Notes";

notes_hooks_t hooks = {};

// ---- the worker ------------------------------------------------------------------------------
std::mutex queue_lock;
std::deque<std::function<void()>> queue;
SemaphoreHandle_t queued = nullptr;
std::atomic<int> pending_jobs{0};

void run(std::function<void()> job)
{
    {
        std::lock_guard<std::mutex> g(queue_lock);
        queue.push_back(std::move(job));
    }
    ++pending_jobs;
    xSemaphoreGive(queued);
}

void worker(void *)
{
    for (;;) {
        xSemaphoreTake(queued, portMAX_DELAY);
        std::function<void()> job;
        {
            std::lock_guard<std::mutex> g(queue_lock);
            if (queue.empty()) {
                continue;
            }
            job = std::move(queue.front());
            queue.pop_front();
        }
        job();
        --pending_jobs;
    }
}

// ---- where the notes are ---------------------------------------------------------------------
// "Notes", or "Notes/<profile>" for whoever is signed in.
std::string folder()
{
    char name[48] = "";
    if (hooks.folder) {
        hooks.folder(name, sizeof(name));
    }
    const std::string f = clean_folder(name);
    return f.empty() ? ROOT : std::string(ROOT) + "/" + f;
}

bool nas()
{
    return files_swifty_ready();
}

bool local_ready()
{
    return mosaico_storage_ready() && mosaico_storage_writable();
}

std::string local_dir(const std::string &rel)
{
    return std::string(MOSAICO_STORAGE_DIR) + "/" + rel;
}

void make_local_dirs(const std::string &path)
{
    for (size_t slash = strlen(MOSAICO_STORAGE_ROOT) + 1;; ++slash) {
        slash = path.find('/', slash);
        mkdir(path.substr(0, slash).c_str(), 0755);  // fails harmlessly when it is there
        if (slash == std::string::npos) {
            break;
        }
    }
}

bool local_list(const std::string &dir, std::vector<Listed> &out)
{
    DIR *d = opendir(dir.c_str());
    if (!d) {
        return false;
    }
    while (dirent *e = readdir(d)) {
        if (e->d_name[0] == '.') {
            continue;
        }
        Listed l;
        l.name = e->d_name;
        struct stat st;
        if (stat((dir + "/" + l.name).c_str(), &st) == 0) {
            l.dir = S_ISDIR(st.st_mode);
            l.size = uint64_t(st.st_size);
            l.mtime = int64_t(st.st_mtime);
        }
        out.push_back(l);
    }
    closedir(d);
    return true;
}

bool local_read(const std::string &path, std::string &out, std::string *error)
{
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) {
        *error = "The note cannot be opened.";
        return false;
    }
    out.clear();
    char buf[1024];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && out.size() < 256 * 1024) {
        out.append(buf, n);
    }
    fclose(f);
    return true;
}

bool local_exists(const std::string &path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

bool local_write(const std::string &path, const std::string &text, std::string *error)
{
    const std::string part = path + ".part";
    FILE *f = fopen(part.c_str(), "wb");
    if (!f) {
        *error = "The board's storage cannot be written.";
        return false;
    }
    const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    if (fclose(f) != 0 || !ok) {
        unlink(part.c_str());
        *error = "Writing to the board's storage failed.";
        return false;
    }
    unlink(path.c_str());
    if (rename(part.c_str(), path.c_str()) != 0) {
        *error = "The note could not be put in place on the board.";
        return false;
    }
    return true;
}

// A note's text from where it is.
bool read_note(const Entry &e, const std::string &rel, std::string &text, std::string *error)
{
    if (e.local) {
        return local_read(local_dir(rel) + "/" + e.file, text, error);
    }
    char why[160] = "";
    size_t size = 0;
    char *data = files_swifty_read((rel + "/" + e.file).c_str(), &size, why, sizeof(why));
    if (!data) {
        *error = why;
        return false;
    }
    text.assign(data, size);
    heap_caps_free(data);
    return true;
}

// Writes a note. A new one (exclusive) gets a free name: " 2", " 3"... after the title.
bool write_note(bool local, const std::string &rel, const struct tm &when, const std::string &title, bool exclusive,
                std::string &file, const std::string &text, std::string *error)
{
    char why[160] = "";
    for (int copy = 1; copy < 50; ++copy) {
        if (exclusive) {
            file = file_name(when, title, copy);
        }
        if (local) {
            make_local_dirs(local_dir(rel));
            const std::string path = local_dir(rel) + "/" + file;
            if (exclusive && local_exists(path)) {
                continue;
            }
            return local_write(path, text, error);
        }
        const std::string path = rel + "/" + file;
        if (exclusive && files_swifty_exists(path.c_str())) {
            continue;
        }
        if (files_swifty_write(path.c_str(), text.data(), text.size(), exclusive, why, sizeof(why))) {
            return true;
        }
        *error = why;
        return false;
    }
    *error = "Too many notes of that name.";
    return false;
}

// ---- what RPC 54 · 65 shows ------------------------------------------------------------------
std::mutex state_lock;
struct {
    std::vector<Entry> entries;  // the last listing
    std::string last_saved, last_error;
} state;

void remember_listing(const std::vector<Entry> &entries, const std::string &error)
{
    std::lock_guard<std::mutex> g(state_lock);
    state.entries = entries;
    state.last_error = error;
}

void remember_saved(const std::string &file, const std::string &error)
{
    std::lock_guard<std::mutex> g(state_lock);
    if (!file.empty()) {
        state.last_saved = file;
    }
    state.last_error = error;
}

// ---- listing ---------------------------------------------------------------------------------
Entry opened;  // the note last opened (worker task)

// Notes kept on the board while the NAS was away go over to it.
void move_local_notes(const std::string &rel, std::vector<Entry> &entries)
{
    for (Entry &e : entries) {
        if (!e.local) {
            continue;
        }
        std::string text, error, file = e.file;
        if (!local_read(local_dir(rel) + "/" + e.file, text, &error)) {
            continue;
        }
        struct tm when;
        std::string title;
        parse_file_name(e.file, &title, &when);
        const bool dated = when.tm_year != 0;
        bool ok = dated ? write_note(false, rel, when, title, true, file, text, &error)
                  : write_note(false, rel, when, title, false, file, text, &error);
        if (!ok) {
            ESP_LOGW(TAG, "moving %s to the NAS: %s", e.file.c_str(), error.c_str());
            return;  // the NAS went away again: next time
        }
        unlink((local_dir(rel) + "/" + e.file).c_str());
        ESP_LOGI(TAG, "moved %s from the board to the NAS as %s", e.file.c_str(), file.c_str());
        e.file = file;
        e.local = false;
    }
}

void list_job()
{
    const std::string rel = folder();
    std::vector<Entry> entries;
    std::string error;
    bool nas_ok = false;
    if (nas()) {
        auto *buf = static_cast<files_entry_t *>(heap_caps_malloc(sizeof(files_entry_t) * MAX_LISTED, MALLOC_CAP_SPIRAM));
        char why[160] = "";
        const int n = buf ? files_swifty_list(rel.c_str(), buf, MAX_LISTED, why, sizeof(why)) : -1;
        if (n >= 0) {
            std::vector<Listed> listing;
            for (int i = 0; i < n; ++i) {
                listing.push_back({buf[i].name, buf[i].dir, buf[i].size, int64_t(buf[i].mtime)});
            }
            entries = notes_from(listing, false);
            nas_ok = true;
        } else {
            error = std::string("The NAS did not answer") + (why[0] ? ": " : ".") + why;
        }
        heap_caps_free(buf);
    }
    if (mosaico_storage_ready()) {
        std::vector<Listed> listing;
        if (local_list(local_dir(rel), listing)) {
            std::vector<Entry> mine = notes_from(listing, true);
            if (nas_ok && !mine.empty() && local_ready()) {
                move_local_notes(rel, mine);
            }
            entries.insert(entries.end(), mine.begin(), mine.end());
        }
    }
    sort_newest(entries);
    ESP_LOGI(TAG, "%s: %u note(s)%s%s", rel.c_str(), unsigned(entries.size()), error.empty() ? "" : "; ", error.c_str());
    remember_listing(entries, error);
    ui_post([entries, error] { ui_listed(entries, error); });
}

// ---- saving a dictation ----------------------------------------------------------------------
// The words of the last dictation until they are saved (worker task): kept
// for another try when saving failed.
std::atomic<bool> pending_words{false};  // for RPC 54 · 65's state
struct Pending {
    bool set = false;
    std::string raw, add_to;
    bool add_local = false;
    struct tm when = {};
    bool tidied = false;
    bool add_gone = false;  // the note to add to was not there: a new note instead
    std::string title, text, note;
} pending;

std::string short_reason(const std::string &why)
{
    std::string w = why.empty() ? "Swifty did not answer" : why;
    if (w.size() > 90) {
        w = w.substr(0, 87) + "...";
    }
    while (!w.empty() && (w.back() == '.' || w.back() == ' ')) {
        w.pop_back();
    }
    return w;
}

void tidy(Pending &p, const std::string &title)
{
    if (p.tidied) {
        return;
    }
    const bool adding = !p.add_to.empty();
    if (hooks.swifty_allowed && !hooks.swifty_allowed()) {
        p.note = "Saved as heard: Swifty isn't available for this profile.";
    } else if (!swifty_app_model_ready()) {
        p.note = "Saved as heard: Swifty's model isn't set up.";
    } else {
        ui_post([] { ui_stage("Swifty is tidying it up\xE2\x80\xA6"); });
        char why[200] = "";
        const int tokens = std::clamp(int(p.raw.size()) / 2 + 300, 400, 6000);
        char *answer = swifty_app_complete(tidy_prompt(adding, title).c_str(), p.raw.c_str(), tokens, TIDY_TIMEOUT_MS, why,
                                           sizeof(why));
        std::string t, text;
        if (answer && parse_tidy(answer, &t, &text)) {
            p.title = t;
            p.text = text;
            p.note.clear();
        } else {
            ESP_LOGW(TAG, "tidy-up failed: %s", answer ? "no text in the reply" : why);
            p.note = "Saved as heard: " + short_reason(answer ? "Swifty's reply had no text" : why) + ".";
        }
        free(answer);
    }
    p.tidied = true;
}

void save_pending()
{
    Pending &p = pending;
    if (!p.set) {
        return;
    }
    const std::string rel = folder();
    std::string error, file, md;
    Entry saved;
    std::string note;
    if (p.add_to.empty()) {
        tidy(p, "");
        const std::string title = p.title.empty() ? fallback_title(p.when) : p.title;
        md = compose(make(title, p.text, p.raw, p.when));
        ui_post([] { ui_stage("Saving\xE2\x80\xA6"); });
        bool local = !nas();
        if (local && !local_ready()) {
            ui_post([] { ui_failed("There is nowhere to keep notes: set up a NAS share (Web settings, Files).", true); });
            return;
        }
        bool ok = write_note(local, rel, p.when, title, true, file, md, &error);
        if (!ok && !local && local_ready()) {
            ESP_LOGW(TAG, "the NAS: %s; keeping the note on the board", error.c_str());
            local = true;
            ok = write_note(true, rel, p.when, title, true, file, md, &error);
            note = "Kept on the board: the NAS did not answer. It moves over when it does.";
        }
        if (!ok) {
            remember_saved("", error);
            ui_post([error] { ui_failed(error + " The words are kept: try again.", true); });
            return;
        }
        saved.file = file;
        saved.title = clean_title(title);
        saved.local = local;
        saved.when = int64_t(mktime(&p.when));
        saved.size = md.size();
    } else {
        Entry target;
        target.file = p.add_to;
        target.local = p.add_local;
        std::string old;
        if (!read_note(target, rel, old, &error)) {
            // Gone (deleted elsewhere, or another profile's note, open when the
            // person changed): the words make a note of their own rather than
            // failing every try. Only a note still there is worth waiting for.
            const bool there = target.local ? local_exists(local_dir(rel) + "/" + target.file)
                               : files_swifty_exists((rel + "/" + target.file).c_str());
            if (!there) {
                ESP_LOGW(TAG, "the note to add to is not in %s (%s): a new note instead", rel.c_str(), error.c_str());
                p.add_to.clear();
                p.add_local = false;
                p.add_gone = true;
                save_pending();
                return;
            }
            ui_post([error] { ui_failed(error + " The words are kept: try again.", true); });
            return;
        }
        Doc doc = parse(old);
        std::string title;
        struct tm named;
        parse_file_name(target.file, &title, &named);
        if (doc.title.empty()) {
            doc.title = title;
        }
        tidy(p, doc.title);
        append(doc, p.text, p.raw, p.when);
        md = compose(doc);
        ui_post([] { ui_stage("Saving\xE2\x80\xA6"); });
        file = target.file;
        if (!write_note(target.local, rel, p.when, doc.title, false, file, md, &error)) {
            ui_post([error] { ui_failed(error + " The words are kept: try again.", true); });
            return;
        }
        saved.file = file;
        saved.title = doc.title;
        saved.local = target.local;
        saved.when = named.tm_year ? int64_t(mktime(&named)) : int64_t(time(nullptr));
        saved.size = md.size();
    }
    if (note.empty()) {
        note = p.note;
    }
    if (p.add_gone) {
        note = "The note to add to wasn't there any more, so this is a new note." + (note.empty() ? "" : " " + note);
    }
    ESP_LOGI(TAG, "saved %s/%s (%u bytes)%s%s", saved.local ? "board" : "NAS", saved.file.c_str(), unsigned(md.size()),
             note.empty() ? "" : ": ", note.c_str());
    p = Pending();
    opened = saved;
    remember_saved(saved.file, "");
    ui_post([saved, md, note] { ui_saved(saved, md, note); });
}

void save_job()
{
    save_pending();
    pending_words = pending.set;  // kept: the save failed
}

// RPC 54 · 65's text, saved as if dictated (not over words still waiting):
// a new note, or added to add_to (a file in the folder on the NAS).
void text_job(const std::string &text, const std::string &add_to)
{
    if (pending.set) {
        return;
    }
    pending = Pending();
    pending.set = true;
    pending.raw = text;
    pending.add_to = add_to;
    const time_t now = time(nullptr);
    localtime_r(&now, &pending.when);
    save_job();
}

// What the recogniser hears, to the screen.
void on_words(const char *text, void *)
{
    ui_words(text ? text : "");
}

void on_level(float level, void *)
{
    ui_level(level);
}

// ---- RPC 54 · 65 (CONTRIBUTING.md) -------------------------------------------------------------

const char *screen_name(Screen s)
{
    switch (s) {
    case Screen::List:
        return "list";
    case Screen::View:
        return "view";
    case Screen::Listen:
        return "listen";
    case Screen::Work:
        return "work";
    case Screen::Rename:
        return "rename";
    case Screen::Confirm:
        return "confirm";
    }
    return "?";
}

// None: the state as JSON. Or JSON text: {"op":"list"} reads the folder again,
// {"op":"open","index":N}, {"op":"delete","index":N} (the Nth newest of the
// last listing), {"op":"start"} / {"op":"stop"} (as the AI key held and let
// go), {"op":"text","text":"...","add_to":"file.md"} (saves the text as if
// dictated, added to add_to if given: a test of the tidy-up and the NAS
// without the microphone), {"op":"retry"} and
// {"op":"discard"} (words kept after a failed save). The ESP-Iris task
// has a small stack: everything runs on the worker or the LVGL task.
esp_err_t rpc(const esp_iris_rpc_request_t *request, uint8_t *out, size_t capacity, size_t *size, void *)
{
    *size = 0;
    if (request->payload_size) {
        JsonDocument doc;
        if (deserializeJson(doc, reinterpret_cast<const char *>(request->payload), request->payload_size)) {
            *size = size_t(snprintf(reinterpret_cast<char *>(out), capacity, "{\"error\":\"bad JSON\"}"));
            return ESP_OK;
        }
        const std::string op = doc["op"] | "";
        if (op == "list") {
            run(list_job);
        } else if (op == "open") {
            const int index = doc["index"] | 0;
            ui_post([index] { ui_open_index(index); });
        } else if (op == "delete") {
            // A test note away again: the Nth newest of the last listing.
            const int index = doc["index"] | -1;
            Entry e;
            {
                std::lock_guard<std::mutex> g(state_lock);
                if (index < 0 || index >= int(state.entries.size())) {
                    *size = size_t(snprintf(reinterpret_cast<char *>(out), capacity, "{\"error\":\"no such note\"}"));
                    return ESP_OK;
                }
                e = state.entries[size_t(index)];
            }
            app_delete(e);
        } else if (op == "retry") {
            app_retry();
        } else if (op == "discard") {
            app_discard();
        } else if (op == "start" || op == "stop") {
            const bool on = op == "start";
            ui_post([on] { ui_talk(on); });
        } else if (op == "text") {
            const std::string text = doc["text"] | "";
            if (text.empty()) {
                *size = size_t(snprintf(reinterpret_cast<char *>(out), capacity, "{\"error\":\"no text\"}"));
                return ESP_OK;
            }
            const std::string add_to = doc["add_to"] | "";
            run([text, add_to] { text_job(text, add_to); });
        } else {
            *size = size_t(snprintf(reinterpret_cast<char *>(out), capacity, "{\"error\":\"unknown op\"}"));
            return ESP_OK;
        }
        *size = size_t(snprintf(reinterpret_cast<char *>(out), capacity, "{\"reply\":\"ok\"}"));
        return ESP_OK;
    }
    std::string json;
    {
        std::lock_guard<std::mutex> g(state_lock);
        JsonDocument doc;
        doc["screen"] = screen_name(ui_screen());
        doc["busy"] = ui_busy();
        doc["jobs"] = pending_jobs.load();
        doc["nas"] = nas();
        doc["local"] = local_ready();
        doc["count"] = state.entries.size();
        doc["waiting"] = pending_words.load();
        doc["saved"] = state.last_saved;
        doc["error"] = state.last_error;
        JsonArray notes = doc["notes"].to<JsonArray>();
        for (size_t i = 0; i < state.entries.size() && i < 5; ++i) {
            JsonObject n = notes.add<JsonObject>();
            n["file"] = state.entries[i].file;
            n["local"] = state.entries[i].local;
        }
        serializeJson(doc, json);
    }
    *size = std::min(capacity, json.size());
    memcpy(out, json.data(), *size);
    return ESP_OK;
}

}  // namespace

// ---- the screens' other jobs (worker task) ------------------------------------------------------
namespace {
void open_job(const Entry &e)
{
    const std::string rel = folder();
    std::string text, error;
    Entry got = e;
    if (read_note(e, rel, text, &error)) {
        const Doc doc = parse(text);
        if (!doc.title.empty()) {
            got.title = doc.title;
        }
        got.size = text.size();
    }
    opened = got;
    ui_post([got, text, error] { ui_opened(got, text, error); });
}

// The dictation ends: its words are tidied and saved.
void finish_job(const std::string &add_to)
{
    char why[160] = "";
    char *raw = swifty_app_dictate_finish(why, sizeof(why));
    if (!raw) {
        const std::string error = why[0] ? why : "I didn't catch anything.";
        ui_post([error] { ui_failed(error, false); });
        return;
    }
    pending = Pending();
    pending.set = true;
    pending.raw = raw;
    free(raw);
    pending.add_to = add_to;
    pending.add_local = !add_to.empty() && opened.file == add_to && opened.local;
    const time_t now = time(nullptr);
    localtime_r(&now, &pending.when);
    if (why[0]) {
        ESP_LOGW(TAG, "recognition: %s (keeping %u characters)", why, unsigned(pending.raw.size()));
    }
    save_job();
}

void discard_job()
{
    pending = Pending();
    pending_words = false;
}

bool remove_note(const Entry &e, const std::string &rel, std::string *error)
{
    if (e.local) {
        if (unlink((local_dir(rel) + "/" + e.file).c_str()) == 0) {
            return true;
        }
        *error = "The note could not be deleted from the board.";
        return false;
    }
    char why[160] = "";
    if (files_swifty_delete((rel + "/" + e.file).c_str(), why, sizeof(why))) {
        return true;
    }
    *error = why[0] ? why : "The note could not be deleted.";
    return false;
}

// A file name free for an undated title: "Title.md", "Title 2.md"...
std::string free_name(const Entry &e, const std::string &rel, const std::string &title)
{
    std::string file;
    for (int copy = 1; copy < 50; ++copy) {
        file = clean_title(title) + (copy > 1 ? " " + std::to_string(copy) : "") + ".md";
        const bool taken = e.local ? local_exists(local_dir(rel) + "/" + file) : files_swifty_exists((rel + "/" + file).c_str());
        if (!taken) {
            break;
        }
    }
    return file;
}

// A new title: in the note's heading and its file name (the date kept).
void rename_job(const Entry &e, const std::string &title)
{
    const std::string rel = folder();
    std::string text, error;
    if (!read_note(e, rel, text, &error)) {
        ui_post([error] { ui_failed(error, false); });
        return;
    }
    Doc doc = parse(text);
    retitle(doc, title);
    const std::string md = compose(doc);
    std::string old_title;
    struct tm named;
    parse_file_name(e.file, &old_title, &named);
    const bool dated = named.tm_year != 0;
    std::string file = dated ? file_name(named, doc.title) : clean_title(doc.title) + ".md";
    const bool same = file == e.file;
    if (!same && !dated) {
        file = free_name(e, rel, doc.title);
    }
    // A dated name finds its own free copy number (exclusive).
    if (!write_note(e.local, rel, named, doc.title, !same && dated, file, md, &error)) {
        ui_post([error] { ui_failed(error, false); });
        return;
    }
    std::string why;
    if (file != e.file && !remove_note(e, rel, &why)) {
        ESP_LOGW(TAG, "renamed, but the old %s stays: %s", e.file.c_str(), why.c_str());
    }
    Entry saved = e;
    saved.file = file;
    saved.title = doc.title;
    saved.size = md.size();
    opened = saved;
    ESP_LOGI(TAG, "renamed %s to %s", e.file.c_str(), file.c_str());
    ui_post([saved, md] { ui_saved(saved, md, ""); });
}

void delete_job(const Entry &e)
{
    std::string error;
    if (!remove_note(e, folder(), &error)) {
        ui_post([error] { ui_failed(error, false); });
        return;
    }
    ESP_LOGI(TAG, "deleted %s", e.file.c_str());
    ui_post([e] { ui_deleted(e); });
    list_job();
}
}  // namespace

// ---- the app, for the screens ----------------------------------------------------------------
std::string app_place()
{
    const std::string rel = folder();
    if (nas()) {
        return "Swifty/" + rel + " on the NAS";
    }
    if (local_ready()) {
        return rel + " on the board (no NAS share)";
    }
    return "No NAS share is set up";
}

bool app_can_edit()
{
    return !hooks.can_edit || hooks.can_edit();
}

void app_list()
{
    run(list_job);
}

void app_open(const Entry &e)
{
    run([e] { open_job(e); });
}

bool app_dictate_start(std::string *why)
{
    if (!swifty_app_speech_ready()) {
        *why = "Speech isn't set up yet: add a speech server in Settings, Web settings.";
        return false;
    }
    if (!nas() && !local_ready()) {
        *why = "There is nowhere to keep notes: set up a NAS share (Web settings, Files).";
        return false;
    }
    if (!swifty_app_dictate_start(on_words, on_level, nullptr)) {
        const char *owner = board_mic_owner();
        *why = owner && !strcmp(owner, "webcam") ? "The computer is using the microphone (webcam mode)."
               : "The microphone isn't available right now.";
        return false;
    }
    return true;
}

void app_dictate_finish(const std::string &add_to)
{
    run([add_to] { finish_job(add_to); });
}

void app_dictate_cancel()
{
    swifty_app_dictate_cancel();
}

void app_retry()
{
    run(save_job);
}

void app_discard()
{
    run(discard_job);
}

void app_rename(const Entry &e, const std::string &title)
{
    run([e, title] { rename_job(e, title); });
}

void app_delete(const Entry &e)
{
    run([e] { delete_job(e); });
}

void app_haptic()
{
    if (hooks.haptic) {
        hooks.haptic();
    }
}

void ui_markdown(lv_obj_t *parent, const std::string &text, int width)
{
    swifty_app_markdown(parent, text.c_str(), width);
}

}  // namespace notes

extern "C" void notes_app_init(const notes_hooks_t *h)
{
    if (h) {
        notes::hooks = *h;
    }
    if (!notes::queued) {
        notes::queued = xSemaphoreCreateCounting(64, 0);
        // Network and NAND I/O only (no NVS or SPI-flash access): the stack
        // can live in PSRAM. Swifty's model call and the SMB client need room.
        xTaskCreatePinnedToCoreWithCaps(notes::worker, "notes", 16 * 1024, nullptr, 3, nullptr, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        iris_ext_register(notes::RPC_NOTES, notes::rpc, nullptr);
    }
}

extern "C" void notes_app_open(lv_obj_t *screen)
{
    notes::ui_build(screen, notes::hooks.exit);
    notes::ui_set_active(true);
}

extern "C" void notes_app_set_active(bool active)
{
    notes::ui_set_active(active);
}

extern "C" bool notes_app_talk(bool pressed)
{
    return notes::ui_talk(pressed);
}

extern "C" bool notes_app_busy(void)
{
    return notes::ui_busy() || notes::pending_jobs.load() > 0;
}

extern "C" void notes_app_profile_changed(void)
{
    notes::ui_refresh();
}
