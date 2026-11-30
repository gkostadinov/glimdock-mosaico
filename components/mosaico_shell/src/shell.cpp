// SPDX-License-Identifier: Apache-2.0
// ESP-Mosaico shell. Owns the display and input, starts Wi-Fi from Vibe Mode
// shared information, shows the launcher and hosts Glimdock and Home, each on
// its own LVGL screen inside the round-cornered panel's visible area.
#include "mosaico_shell.h"

#include <math.h>
#include <atomic>
#include <memory>
#include <string>
#include <string.h>
#include <time.h>

#include "ArduinoJson.h"
#include "Preferences.h"
#include "WiFi.h"
#include "always_on.h"
#include "app_config.h"
#include "boot_stage.h"
#include "camera_app.h"
#include "face_id.h"
#include "files_app.h"
#include "games_app.h"
#include "notes_app.h"
#include "tools_app.h"
#include "vpn_app.h"
#include "usb_webcam.h"
#include "swifty_app.h"
#include "bsp/esp_mosaico.h"
#include "display_clock.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_iris.h"
#include "mbedtls/ssl.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "driver/i2c_master.h"
#include "glimdock_app.h"
#include "haptics.h"
#include "home_app.h"
#include "iot_button.h"
#include "launcher_apps.h"
#include "launcher_ui.h"
#include "mbedtls/platform_util.h"
#include "mui.h"
#include "src/misc/lv_event_private.h"  // an object's event filters: is it a button?
#include "orientation.h"
#include "frame_sync.h"
#include "perf.h"
#include "profiles.h"
#include "machine_policy.h"
#include "profiles_glue.h"
#include "profiles_ui.h"
#include "sdkconfig.h"
#include "shell_internal.h"
#include "time_zone.h"
#include "reminders.h"
#include "shortcuts.h"
#include "board_wifi.h"
#include "wifi_settings.h"
#include "web_settings.h"
#include "weather.h"
#include "tusb.h"

namespace {
const char *TAG = "shell";
constexpr int PANEL = 480;
constexpr int DEFAULT_RADIUS = 80, MAX_RADIUS = 160;
constexpr const char *PREFS = "mshell";

struct {
    int radius = DEFAULT_RADIUS, brightness = 80;
    ShellApp current = ShellApp::Launcher;
    lv_obj_t *launcher = nullptr, *glim_screen = nullptr, *camera_screen = nullptr, *swifty_screen = nullptr,
              *files_screen = nullptr, *tools_screen = nullptr, *gallery_screen = nullptr, *vpn_screen = nullptr,
               *games_screen = nullptr, *notes_screen = nullptr;
    lv_obj_t *home_screen = nullptr, *home_frame = nullptr;
    lv_obj_t *home_note = nullptr;  // "Read-only for this profile" over Home
    lv_indev_read_cb_t touch_read = nullptr;
    esp_lcd_touch_handle_t touch = nullptr;
    bool touch_pressed = false;
    bool lit = false;  // a brightness for a moment holds the panel (screen light, screen flash)
} shell;

lv_obj_t *app_screen(lv_obj_t **frame, int x, int y, int w, int h, uint32_t bg)
{
    lv_obj_t *screen = lv_obj_create(nullptr);
    lv_obj_remove_style_all(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *f = lv_obj_create(screen);
    lv_obj_remove_style_all(f);
    lv_obj_set_pos(f, x, y);
    lv_obj_set_size(f, w, h);
    lv_obj_remove_flag(f, lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
    lv_obj_set_style_bg_color(f, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(f, LV_OPA_COVER, 0);
    *frame = f;
    return screen;
}

// The AMOLED redesign: Glimdock starts in its dark (AMOLED) theme once; the
// person can still choose Light or Auto in Glimdock's settings afterwards.
void adopt_amoled_once()
{
    Preferences shell_prefs;
    if (!shell_prefs.begin(PREFS, false)) {
        return;
    }
    if (!shell_prefs.getBool("amoled", false)) {
        Preferences display;
        if (display.begin("display", false)) {
            display.putBool("light", false);
            display.putUChar("themeMode", 1);  // THEME_DARK
            display.end();
        }
        shell_prefs.putBool("amoled", true);
    }
    shell_prefs.end();
}

void load_prefs()
{
    Preferences p;
    if (p.begin(PREFS, true)) {
        shell.radius = std::clamp<int>(p.getUChar("radius", DEFAULT_RADIUS), 0, MAX_RADIUS);
        shell.current = ShellApp(p.getUChar("app", uint8_t(ShellApp::Launcher)) % SHELL_APPS);
        shell.brightness = std::clamp<int>(p.getUChar("bright", 80), 5, 100);
        p.end();
    }
}

void save_app(ShellApp app)
{
    Preferences p;
    if (p.begin(PREFS, false)) {
        if (p.getUChar("app", 255) != uint8_t(app)) {
            p.putUChar("app", uint8_t(app));
        }
        p.end();
    }
}

// ESP-Iris's restart also resets the S31's digital peripherals (a plain
// esp_restart leaves the USB engine running into the next boot: no USB after it).
void restart_board()
{
    esp_iris_mark_planned_restart();
    esp_iris_restart_now();
    esp_restart();  // only if Iris's restart was already taken
}

void save_radius(int radius)
{
    Preferences p;
    if (p.begin(PREFS, false)) {
        p.putUChar("radius", uint8_t(std::clamp(radius, 0, MAX_RADIUS)));
        p.end();
    }
    restart_board();  // every application lays out from the radius at start-up
}

void set_brightness(int percent, bool save)
{
    shell.brightness = std::clamp(percent, 5, 100);
    if (!always_on_resting()) {  // else it applies when the board wakes
        frame_sync_brightness(shell.brightness);
    }
    if (!save) {
        return;
    }
    Preferences p;
    if (p.begin(PREFS, false)) {
        p.putUChar("bright", uint8_t(shell.brightness));
        p.end();
    }
}

void start_apps();

// A brightness change for a moment (screen light, screen flash); -1 restores
// the person's setting. It is a panel command on the frames' SPI link, sent
// between frames.
void panel_brightness(int percent)
{
    shell.lit = percent >= 0;
    frame_sync_brightness(percent < 0 ? shell.brightness : std::clamp(percent, 5, 100));
}

void start_wifi()
{
    // The network chosen in Settings > Wi-Fi, else Vibe Mode's (board_wifi.h).
    board_wifi_start();
    // Clocks in the launcher, Glimdock and Home need time before any app is
    // configured; SNTP waits for the network itself.
    configTime(0, 0, "pool.ntp.org", "time.google.com");
    time_zone_start();  // automatic: looked up once the network is up
}

// A real control: it (or the parent its clicks bubble to) acts on a click,
// a long press or a value change. Scroll areas and plain cards do not, and
// keyboard keys tick on their own (USER_1).
bool is_control(lv_obj_t *o)
{
    for (int depth = 0; o && depth < 4; ++depth) {
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_USER_1)) {
            return false;
        }
        const uint32_t n = lv_obj_get_event_count(o);
        for (uint32_t i = 0; i < n; ++i) {
            const lv_event_dsc_t *e = lv_obj_get_event_dsc(o, i);
            const uint32_t f = e ? (e->filter & ~uint32_t(LV_EVENT_PREPROCESS)) : 0;
            if (f == LV_EVENT_CLICKED || f == LV_EVENT_SHORT_CLICKED || f == LV_EVENT_SINGLE_CLICKED ||
                    f == LV_EVENT_VALUE_CHANGED || f == LV_EVENT_LONG_PRESSED) {
                return true;
            }
        }
        if (!lv_obj_has_flag(o, LV_OBJ_FLAG_EVENT_BUBBLE)) {
            return false;
        }
        o = lv_obj_get_parent(o);
    }
    return false;
}

// RPC 48: a scripted touch, to test gestures (a pinch takes two fingers)
// without a finger on the glass. Keyframes of 11 bytes, little endian: the
// time from the start in ms (u16), the fingers down (0 to 2), then two points
// (x, y: i16). Between keyframes with the same fingers the points move in a
// straight line. The panel is ignored until the last keyframe.
struct TouchKey {
    int ms, n;
    lv_point_t p[2];
};
struct {
    TouchKey keys[32];
    int count = 0;
    std::atomic<bool> pending{false}, running{false};
    int64_t start = 0;
    lv_point_t last = {};
} script;

esp_err_t touch_script_rpc(const esp_iris_rpc_request_t *request, uint8_t *, size_t, size_t *size, void *)
{
    *size = 0;
    const size_t n = request->payload_size / 11;
    if (!n || n > std::size(script.keys) || request->payload_size % 11) {
        return ESP_ERR_INVALID_ARG;
    }
    if (script.pending || script.running) {
        return ESP_ERR_INVALID_STATE;
    }
    const auto u16 = [](const uint8_t *b) {
        return int(b[0] | b[1] << 8);
    };
    for (size_t i = 0; i < n; ++i) {
        const uint8_t *b = request->payload + i * 11;
        TouchKey &k = script.keys[i];
        k.ms = u16(b), k.n = std::min<int>(b[2], 2);
        for (int f = 0; f < 2; ++f) {
            k.p[f] = {int16_t(u16(b + 3 + f * 4)), int16_t(u16(b + 5 + f * 4))};
        }
    }
    script.count = int(n);
    script.pending = true;  // the touch read starts it
    return ESP_OK;
}

// Replaces what the panel read with the script's fingers at this moment.
void play_touch_script(lv_indev_data_t *data)
{
    if (script.pending) {
        script.pending = false;
        script.running = true;
        script.start = esp_timer_get_time();
    }
    const int ms = int((esp_timer_get_time() - script.start) / 1000);
    int k = 0;
    while (k + 1 < script.count && script.keys[k + 1].ms <= ms) {
        ++k;
    }
    const TouchKey &a = script.keys[k];
    lv_point_t p[2] = {a.p[0], a.p[1]};
    if (k + 1 < script.count && script.keys[k + 1].n == a.n) {
        const TouchKey &b = script.keys[k + 1];
        const float t = float(ms - a.ms) / float(std::max(1, b.ms - a.ms));
        for (int f = 0; f < 2; ++f) {
            p[f] = {int32_t(lroundf(a.p[f].x + (b.p[f].x - a.p[f].x) * t)), int32_t(lroundf(a.p[f].y + (b.p[f].y - a.p[f].y) * t))};
        }
    }
    if (k + 1 >= script.count) {
        script.running = false;  // the last keyframe: back to the panel
    }
    if (a.n) {
        script.last = p[0];
    }
    data->point = script.last;
    data->state = a.n ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    mui::note_touches(a.n, p);
}

void touch_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    shell.touch_read(indev, data);
    // Every finger, for pinch: the adapter passes LVGL the first only, and
    // reading the touch's last report again does not consume it.
    if (shell.touch) {
        esp_lcd_touch_point_data_t t[2] = {};
        uint8_t n = 0;
        lv_point_t p[2];
        if (esp_lcd_touch_get_data(shell.touch, t, &n, 2) != ESP_OK || data->state != LV_INDEV_STATE_PRESSED) {
            n = 0;
        }
        for (int i = 0; i < n; ++i) {
            p[i] = {int32_t(t[i].x), int32_t(t[i].y)};
        }
        mui::note_touches(n, p);
    }
    if (script.pending || script.running) {
        play_touch_script(data);
    }
    // A touch on the always-on clock wakes the board and goes no further,
    // until the finger is lifted (it would land on the app as a tap).
    if (always_on_touch(data->state == LV_INDEV_STATE_PRESSED)) {
        data->state = LV_INDEV_STATE_RELEASED;
        mui::note_touches(0, nullptr);
    }
    const bool pressed = data->state == LV_INDEV_STATE_PRESSED;
    if (pressed != shell.touch_pressed) {
        shell.touch_pressed = pressed;
        if (shell.current == ShellApp::Glimdock) {
            glimdock_app_note_touch(pressed);
        }
    }
}

// The fuel gauge (BQ27220), read-only: StateOfCharge (0x2C, %) and Current
// (0x0C, mA, positive while charging). Not bsp_battery_init(): that rewrites
// the gauge's profile, which Vibe Mode keeps its own of (see board_mosaico.cpp).
struct {
    int pct = -1;
    bool charging = false;
    int64_t next = 0;
    i2c_master_dev_handle_t dev = nullptr;
    bool failed = false;
} battery;

void read_battery()
{
    const int64_t now = esp_timer_get_time();
    if (battery.failed || now < battery.next) {
        return;
    }
    battery.next = now + 10 * 1000000LL;
    if (!battery.dev) {
        i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
        i2c_device_config_t device = {};
        device.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        device.device_address = BSP_BATTERY_I2C_ADDR;
        device.scl_speed_hz = 100000;
        if (!bus || i2c_master_bus_add_device(bus, &device, &battery.dev) != ESP_OK) {
            battery.failed = true;
            return;
        }
    }
    auto word = [](uint8_t command, int *out) {
        uint8_t v[2] = {};
        if (i2c_master_transmit_receive(battery.dev, &command, 1, v, 2, 50) != ESP_OK) {
            return false;
        }
        *out = int16_t(v[0] | v[1] << 8);
        return true;
    };
    int soc = 0, current = 0;
    if (word(0x2C, &soc) && soc >= 0 && soc <= 100) {
        battery.pct = soc;
    }
    if (word(0x0C, &current)) {
        battery.charging = current > 15;
    }
}

// The clocks' time now (Glimdock's clock zone); false until it is set.
bool clock_now(tm &local)
{
    uint8_t zone = 0;
    Preferences p;
    if (p.begin("display", true)) {
        zone = p.getUChar("clockZone", 0) % DISPLAY_CLOCK_ZONE_COUNT;
        p.end();
    }
    return displayClockTm(time(nullptr), zone, local);
}

void refresh_launcher(lv_timer_t *)
{
    if (shell.current != ShellApp::Launcher || always_on_showing()) {
        return;
    }
    tm local{};
    char clock[8] = "--:--", date[24] = "", ip[24] = "", ssid[40] = "", versions[48];
    if (clock_now(local)) {
        static const char *const days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
        static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                             "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
                                            };
        snprintf(clock, sizeof(clock), "%02d:%02d", local.tm_hour, local.tm_min);
        snprintf(date, sizeof(date), "%s %d %s", days[local.tm_wday % 7], local.tm_mday, months[local.tm_mon % 12]);
    }
    const BoardWifiStatus net = board_wifi_status();
    const bool connected = net.connected;
    const bool configured = !net.ssid.empty();
    strlcpy(ssid, net.ssid.c_str(), sizeof(ssid));
    if (connected) {
        strlcpy(ip, WiFi.localIP().toString().c_str(), sizeof(ip));
    }
    snprintf(versions, sizeof(versions), "Firmware %s", esp_app_get_description()->version);
    glimdock_summary_t glim;
    glimdock_app_summary(&glim);
    home_summary_t home;
    home_app_summary(&home);
    camera_summary_t camera;
    camera_app_summary(&camera);
    swifty_summary_t swifty;
    swifty_app_summary(&swifty);
    files_summary_t files;
    files_app_summary(&files);
    // The widgets show nothing of an app the profile signed in may not see.
    if (profiles_app_access(ShellApp::Glimdock) == PROFILE_ACCESS_HIDDEN) {
        glim = glimdock_summary_t{};
        glim.cpu = glim.memory = NAN;
        strlcpy(glim.status, "Homelab monitor", sizeof(glim.status));
    }
    if (profiles_app_access(ShellApp::Home) == PROFILE_ACCESS_HIDDEN) {
        home = home_summary_t{};
        strlcpy(home.title, "Swifty Home", sizeof(home.title));
    }
    if (profiles_app_access(ShellApp::Swifty) == PROFILE_ACCESS_HIDDEN) {
        swifty = swifty_summary_t{};
    }
    read_battery();
    char zone_text[64];
    time_zone_text(zone_text, sizeof(zone_text));
    WebSettingsInfo web;
    web_settings_info(&web);
    vpn_summary_t vpn;
    vpn_app_summary(&vpn);
    const LauncherVpn vpn_badge = !vpn.on                      ? LauncherVpn::Off
                                  : vpn.state == VPN_CONNECTED ? LauncherVpn::Connected
                                  : vpn.state == VPN_CONNECTING || vpn.state == VPN_WAITING ? LauncherVpn::Connecting
                                  : LauncherVpn::Trouble;
    launcher_ui_update({clock, date, connected, configured, ssid, ip, versions, battery.pct, battery.charging, zone_text, camera_app_auto_facing(),
                        web.running, web.url, web.code, web.note, always_on_timeout(), vpn_badge},
                       glim, home, camera, swifty, files);
}

void go_launcher_async(void *)
{
    // The profiles' screens are over any app: Back there first.
    if (profiles_ui_back()) {
        return;
    }
    // On the launcher the AI key is Back: it closes what is open on it (Wi-Fi,
    // the shortcuts' editor, a sheet, Settings) one level at a time.
    if (shell.current == ShellApp::Launcher && (wifi_settings_back() || shortcuts_editor_back() || launcher_ui_back())) {
        return;
    }
    shell_show(ShellApp::Launcher);
}

// ESP-Iris RPC 0x4744/30: open an app (payload: 0 launcher, 1 Glimdock, 2 Home,
// 3 Camera, ... 12 Games, 13 Notes), for development and testing from the Mac.
void open_async(void *app)
{
    shell_show(ShellApp(uintptr_t(app)));
}
esp_err_t open_rpc(const esp_iris_rpc_request_t *request, uint8_t *, size_t, size_t *size, void *)
{
    *size = 0;
    if (request->payload_size < 1 || request->payload[0] >= SHELL_APPS) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!bsp_display_lock(1000)) {
        return ESP_ERR_TIMEOUT;
    }
    // Tools may name its tab too (a second byte: 0 torch, 1 level, 2 compass;
    // the old 3 calculator, 4 Interaction and 5 webcam tabs open those apps),
    // and Glimdock its page (0 Systems, 1 Clock, ... 10 Agents).
    ShellApp app = ShellApp(request->payload[0]);
    if (request->payload_size >= 2 && app == ShellApp::Tools) {
        const uint8_t tab = request->payload[1];
        tools_app_select(tab);
        app = tab == TOOLS_CALCULATOR ? ShellApp::Calculator : tab == TOOLS_INTERACTION ? ShellApp::Interaction
              : tab == TOOLS_WEBCAM ? ShellApp::Webcam : app;
    }
    if (request->payload_size >= 2 && app == ShellApp::Glimdock) {
        glimdock_app_select(request->payload[1]);
    }
    // Games: a game's title screen (0 Ember Crypt, 1 Starbore, 2 Skyglide; 255 the picker).
    if (request->payload_size >= 2 && app == ShellApp::Games) {
        games_app_select(request->payload[1] == 255 ? -1 : request->payload[1]);
    }
    lv_async_call(open_async, reinterpret_cast<void *>(uintptr_t(app)));
    bsp_display_unlock();
    return ESP_OK;
}

// The press that woke the board from the always-on clock: its click does nothing more.
std::atomic<bool> ai_woke{false};

void ai_key_clicked(void *, void *)
{
    haptics_pulse(HapticPulse::Key);
    if (ai_woke.exchange(false)) {
        return;
    }
    if (bsp_display_lock(1000)) {
        lv_async_call(go_launcher_async, nullptr);
        bsp_display_unlock();
    }
}

// ---- board configuration: Glimdock and Home sections ----------------------------------
// tools/mosaico-config.py loads one file for Swifty, Glimdock and Home;
// Swifty's config RPC hands these sections over.
const char *glimdock_apply(const char *json, size_t length)
{
    JsonDocument doc;
    if (deserializeJson(doc, json, length) || !doc.is<JsonObject>()) {
        return "expected an object";
    }
    static const char *const KEYS[] = {"ssid", "password", "endpoint", "token", "setup_token", "ca", "control_device", "control_key"};
    bool connection = false;
    for (JsonPair kv : doc.as<JsonObject>()) {
        bool known = false;
        for (const char *k : KEYS) {
            known |= !strcmp(k, kv.key().c_str());
        }
        if (!known) {
            return "unknown key (use ssid, password, endpoint, token, setup_token, ca, control_device, control_key)";
        }
        if (!kv.value().is<const char *>()) {
            return "values must be strings";
        }
        connection |= strncmp(kv.key().c_str(), "control_", 8) != 0;
    }
    auto field = [&](const char *key) {
        return doc[key].is<const char *>() ? doc[key].as<const char *>() : nullptr;
    };
    // Machine control's identity (the collector's control file) applies at once.
    if (field("control_device") || field("control_key")) {
        if (!field("control_device") || !field("control_key")) {
            return "set control_device and control_key together (both empty to forget them)";
        }
        if (const char *error = glimdock_app_store_control(field("control_device"), field("control_key"))) {
            return error;
        }
    }
    if (!connection) {
        return nullptr;
    }
    const glimdock_connection_t c = {field("ssid"), field("password"), field("endpoint"), field("token"), field("setup_token"), field("ca")};
    const char *error = glimdock_app_store_connection(&c);
    return error ? error : "restart";  // network.cpp reads its settings at start
}

void glimdock_status(char *out, size_t capacity)
{
    glimdock_connection_info_t info;
    glimdock_app_connection_info(&info);
    JsonDocument doc;
    doc["ssid"] = info.ssid;
    doc["endpoint"] = info.endpoint;
    doc["password"] = info.password;
    doc["token"] = info.token;
    doc["setup_token"] = info.setup_token;
    doc["ca"] = info.ca;
    doc["control_device"] = info.control_device;
    doc["control_key"] = info.control_key;
    serializeJson(doc, out, capacity);
}

struct PairRequest {
    char hub[160], code[24];
};
std::atomic<PairRequest *> pending_pair{nullptr};

void pair_async(void *arg)
{
    auto *r = static_cast<PairRequest *>(arg);
    home_app_pair(r->hub, r->code);
    mbedtls_platform_zeroize(r, sizeof(*r));
    delete r;
}

const char *home_apply(const char *json, size_t length)
{
    JsonDocument doc;
    if (deserializeJson(doc, json, length) || !doc.is<JsonObject>()) {
        return "expected an object";
    }
    for (JsonPair kv : doc.as<JsonObject>())
        if (strcmp(kv.key().c_str(), "hub") && strcmp(kv.key().c_str(), "pairing_code")) {
            return "unknown key (use hub, pairing_code)";
        }
    const char *hub = doc["hub"] | "", *code = doc["pairing_code"] | "";
    if (!*hub || !*code) {
        return "hub and pairing_code are both needed (make a code in Swifty Home: Displays, Pair)";
    }
    auto *r = new PairRequest{};
    strlcpy(r->hub, hub, sizeof(r->hub));
    strlcpy(r->code, code, sizeof(r->code));
    // Handed to the LVGL task through a slot, without the display lock (an
    // ESP-Iris handler could not always get it).
    ESP_LOGI(TAG, "Home pairing queued");
    if (PairRequest *old = pending_pair.exchange(r)) {
        mbedtls_platform_zeroize(old, sizeof(*old));
        delete old;
    }
    return nullptr;  // pairing runs on; the tool follows it in the status
}

void home_status(char *out, size_t capacity)
{
    home_pairing_info_t info;
    home_app_pairing_info(&info);
    JsonDocument doc;
    doc["paired"] = info.paired;
    doc["hub"] = info.hub;
    doc["name"] = info.name;
    doc["pairing"] = info.note;
    serializeJson(doc, out, capacity);
}

// Held: open Swifty and listen until released.
std::atomic<bool> ai_holding{false};
void swifty_listen_async(void *on)
{
    // In Notes the key dictates a note (or more for the open one).
    if (shell.current == ShellApp::Notes && notes_app_talk(on != nullptr)) {
        return;
    }
    if (on && profiles_app_access(ShellApp::Swifty) == PROFILE_ACCESS_HIDDEN) {
        profiles_ui_note("Swifty is not available for this profile");
        return;
    }
    if (on) {
        profiles_ui_leave_lock();  // held on the lock screen: talk as whoever is signed in (Guest)
        const int64_t t0 = esp_timer_get_time();
        if (shell.current != ShellApp::Swifty) {
            shell_show(ShellApp::Swifty);
        }
        const int64_t t1 = esp_timer_get_time();
        swifty_app_talk(true);
        ESP_LOGI(TAG, "AI key: Swifty shown in %lld ms, listening %lld ms later", (long long)((t1 - t0) / 1000),
                 (long long)((esp_timer_get_time() - t1) / 1000));
    } else {
        swifty_app_talk(false);
    }
}

void ai_key_double(void *, void *)
{
    ai_woke = false;
    haptics_pulse(HapticPulse::Key);
    if (bsp_display_lock(1000)) {
        lv_async_call(open_async, reinterpret_cast<void *>(uintptr_t(ShellApp::Swifty)));
        bsp_display_unlock();
    }
}

// The key is down: a click goes to the launcher, a hold talks. Start the
// speech connection now, so a hold finds it (nearly) ready. On the always-on
// clock (or dimmed) the press wakes the board at once (a hold still talks).
void ai_key_down(void *, void *)
{
    if (always_on_resting() && bsp_display_lock(1000)) {
        ai_woke = true;
        lv_async_call([](void *) {
            always_on_wake();
        }, nullptr);
        bsp_display_unlock();
    }
    if (shortcuts_camera_watching() && bsp_display_lock(1000)) {
        lv_async_call([](void *) {
            face_id_look_cancel();  // the camera's memory back before the speech connection's
        }, nullptr);
        bsp_display_unlock();
    }
    swifty_app_prewarm(true);
}

void ai_key_hold(void *, void *)
{
    ai_woke = false;
    haptics_pulse(HapticPulse::Key);
    ai_holding = true;
    if (bsp_display_lock(1000)) {
        lv_async_call(swifty_listen_async, reinterpret_cast<void *>(1));
        bsp_display_unlock();
    }
}

void ai_key_up(void *, void *)
{
    if (!ai_holding.exchange(false)) {
        return;
    }
    if (bsp_display_lock(1000)) {
        lv_async_call(swifty_listen_async, nullptr);
        bsp_display_unlock();
    }
}

void start_ai_key()
{
    button_handle_t buttons[BSP_BUTTON_NUM] = {};
    int count = 0;
    if (bsp_iot_button_create(buttons, &count, BSP_BUTTON_NUM) != ESP_OK || count < 1) {
        ESP_LOGW(TAG, "AI key unavailable; use the launcher tiles only");
        return;
    }
    // Click: the launcher (as before). Double click: Swifty. Hold: talk to Swifty.
    // The hold starts listening after 0.45 s (the button default, 1.5 s, felt
    // as if nothing happened).
    // Hold to talk: 300 ms tells a hold from a click (under ~200 ms) and starts
    // listening a third sooner than the 450 ms it was.
    iot_button_set_param(buttons[BSP_BUTTON_AI], BUTTON_LONG_PRESS_TIME_MS, reinterpret_cast<void *>(uintptr_t(300)));
    iot_button_register_cb(buttons[BSP_BUTTON_AI], BUTTON_SINGLE_CLICK, nullptr, ai_key_clicked, nullptr);
    iot_button_register_cb(buttons[BSP_BUTTON_AI], BUTTON_DOUBLE_CLICK, nullptr, ai_key_double, nullptr);
    iot_button_register_cb(buttons[BSP_BUTTON_AI], BUTTON_PRESS_DOWN, nullptr, ai_key_down, nullptr);
    iot_button_register_cb(buttons[BSP_BUTTON_AI], BUTTON_LONG_PRESS_START, nullptr, ai_key_hold, nullptr);
    iot_button_register_cb(buttons[BSP_BUTTON_AI], BUTTON_PRESS_UP, nullptr, ai_key_up, nullptr);
}
}  // namespace

const char *shell_app_name(ShellApp app)
{
    const char *key = app == ShellApp::Launcher ? "launcher" : launcher_app_key(app);
    return key ? key : "?";
}

// The camera apps and webcam mode: no speech connection kept meanwhile.
static bool camera_screen()
{
    return shell.current == ShellApp::Camera || shell.current == ShellApp::Gallery || usb_webcam_owns_usb();
}

// Swifty's speech connection kept ready, except where the camera needs the
// internal memory its task holds: the camera's screens, webcam mode, and while
// a camera shortcut watches (its looks; the AI key connects on its press then).
static bool speech_ready_wanted()
{
    return !camera_screen() && !shortcuts_camera_watching();
}

void shell_show(ShellApp app)
{
    // Every way in (a tile, RPC 30, Swifty, a shortcut, the last app at start)
    // comes here: an app the profile signed in may not see opens the launcher.
    if (app != ShellApp::Launcher && profiles_app_access(app) == PROFILE_ACCESS_HIDDEN) {
        ESP_LOGI(TAG, "%s is not for this profile", shell_app_name(app));
        profiles_ui_note("Not available for this profile");
        if (shell.current == ShellApp::Launcher) {
            return;
        }
        app = ShellApp::Launcher;
    }
    const ShellApp previous = shell.current;
    launcher_ui_calibration(false, shell.radius);
    if (app != ShellApp::Launcher) {
        wifi_settings_close();  // Settings > Wi-Fi belongs to the launcher
    }
    glimdock_app_set_active(false);
    home_app_set_active(false);
    camera_app_set_active(false);
    swifty_app_set_active(false);
    files_app_set_active(false);
    tools_app_set_active(false);
    gallery_app_set_active(false);
    vpn_app_set_active(false);
    games_app_set_active(false);
    notes_app_set_active(false);  // a dictation under way is saved
    shell.current = app;
    const int64_t t0 = esp_timer_get_time();
    save_app(app);
    const int64_t t1 = esp_timer_get_time();
    switch (app) {
    case ShellApp::Glimdock:
        lv_screen_load(shell.glim_screen);
        glimdock_app_open(shell.glim_screen);
        break;
    case ShellApp::Camera:
        lv_screen_load(shell.camera_screen);
        camera_app_open(shell.camera_screen);
        break;
    case ShellApp::Swifty:
        lv_screen_load(shell.swifty_screen);
        swifty_app_open(shell.swifty_screen);
        break;
    case ShellApp::Files:
        lv_screen_load(shell.files_screen);
        files_app_open(shell.files_screen);
        break;
    case ShellApp::Tools:
        lv_screen_load(shell.tools_screen);
        tools_app_open(shell.tools_screen);
        break;
    case ShellApp::Webcam:
    case ShellApp::Interaction:
    case ShellApp::Calculator:  // Tools' screen without its tabs
        lv_screen_load(shell.tools_screen);
        tools_app_open_tool(shell.tools_screen, app == ShellApp::Webcam ? TOOLS_WEBCAM
                            : app == ShellApp::Interaction ? TOOLS_INTERACTION : TOOLS_CALCULATOR);
        break;
    case ShellApp::Vpn:
        lv_screen_load(shell.vpn_screen);
        vpn_app_open(shell.vpn_screen);
        break;
    case ShellApp::Gallery:
        camera_app_start(shell.camera_screen);  // its photos: memory and the NAS list
        lv_screen_load(shell.gallery_screen);
        gallery_app_open(shell.gallery_screen);
        break;
    case ShellApp::Home:
        lv_screen_load(shell.home_screen);
        home_app_open(shell.home_frame);
        home_app_set_active(true);
        break;
    case ShellApp::Games:
        lv_screen_load(shell.games_screen);
        games_app_open(shell.games_screen);
        break;
    case ShellApp::Notes:
        lv_screen_load(shell.notes_screen);
        notes_app_open(shell.notes_screen);
        break;
    default:
        lv_screen_load(shell.launcher);
        refresh_launcher(nullptr);
        launcher_ui_entered(previous);
        break;
    }
    ESP_LOGI(TAG, "showing %s (saving it %lld ms, opening %lld ms)", shell_app_name(app), (long long)((t1 - t0) / 1000),
             (long long)((esp_timer_get_time() - t1) / 1000));
    swifty_app_prewarm(speech_ready_wanted());  // at once: a press right after leaving the camera finds it ready sooner
    always_on_wake();  // opened while the always-on clock was up (a tool, an RPC): shown at full light
}

namespace {
void log_memory(const char *what)
{
    ESP_LOGI(TAG, "%s; internal %u free, DMA %u (largest %u)", what,
             unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
             unsigned(heap_caps_get_free_size(MALLOC_CAP_DMA)), unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)));
}

// ---- Swifty's tools: what each app can tell and do ---------------------------------------------
namespace agent_tools {
// Runs f on the LVGL task (under its lock, from Swifty's task) and waits.
template <typename F> bool on_ui(F f, int timeout_ms = 3000)
{
    if (!bsp_display_lock(timeout_ms)) {
        return false;
    }
    f();
    bsp_display_unlock();
    return true;
}

JsonDocument args(const char *json)
{
    JsonDocument d;
    if (json && *json) {
        deserializeJson(d, json);
    }
    return d;
}

// The apps by name: "launcher" and the home screen's keys (launcher_apps.cpp).
std::string app_list()
{
    std::string names = "\"launcher\"";
    for (int i = 1; i < SHELL_APPS; ++i) {
        if (launcher_app_key(ShellApp(i))) {  // a value not taken yet has no key
            names += ",\"" + std::string(shell_app_name(ShellApp(i))) + "\"";
        }
    }
    return names;
}

// restart_machine: never acts by itself. It opens Glimdock's power sheet at
// its "are you sure" step; the person at the board taps to confirm (and once
// more for a protected machine). Offered in full mode only (profiles_glue.cpp).
void restart_machine(const char *a, char *out, size_t cap)
{
    const JsonDocument d = args(a);
    const std::string machine = d["machine"] | "", action = d["action"] | "restart";
    char why[96];
    if (!machine_action_allowed(nullptr, action == "list" ? nullptr : action.c_str(), why, sizeof(why))) {
        snprintf(out, cap, "%s.", why);
        return;
    }
    const bool list = machine.empty() || action == "list" || machine == "list";
    for (int attempt = 0; attempt < 3; ++attempt) {
        const char *error = "the screen is busy";
        bool loading = false;
        on_ui([&] {
            if (list) {
                glimdock_app_machines(out, cap);
                loading = !strncmp(out, "loading", 7);
                error = nullptr;
            } else {
                error = glimdock_app_ask_machine(machine.c_str(), action.c_str());
                loading = error && strstr(error, "loading");
                if (!error) {
                    lv_async_call(open_async, reinterpret_cast<void *>(uintptr_t(ShellApp::Glimdock)));
                }
            }
        });
        if (!loading) {
            if (!list) {
                if (error) {
                    snprintf(out, cap, "Not asked: %s.", error);
                } else {
                    snprintf(out, cap, "Glimdock now asks on the screen whether to %s %s. Nothing happens until the person "
                             "taps to confirm there; the result shows on the screen.", action.c_str(), machine.c_str());
                }
            }
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(1500));  // the collector's list, fetched by Glimdock
    }
    snprintf(out, cap, "The collector's machine list did not load. Machine control may not be set up for this board.");
}

void open_app(const char *a, char *out, size_t cap)
{
    const JsonDocument d = args(a);
    std::string name = d["app"] | "";
    const std::string tool = d["tool"] | "";
    // Tools' tabs; the calculator and the Interaction board were tabs once and
    // are apps of their own now.
    static const char *const TOOLS[] = {"torch", "level", "compass"};
    int tool_index = -1;
    for (int t = 0; t < 3; ++t)
        if (tool == TOOLS[t]) {
            tool_index = t;
        }
    if (name == "tools" && (tool == "calculator" || tool == "interact" || tool == "webcam")) {
        name = tool == "interact" ? "interaction" : tool;
    }
    for (int i = 0; i < SHELL_APPS; ++i)
        if (name == shell_app_name(ShellApp(i))) {
            if (profiles_app_access(i) == PROFILE_ACCESS_HIDDEN) {
                snprintf(out, cap, "%s is not available for the profile signed in.", name.c_str());
                return;
            }
            on_ui([i, tool_index] {
                if (i == int(ShellApp::Tools) && tool_index >= 0) tools_app_select(tool_index);
                lv_async_call(open_async, reinterpret_cast<void *>(uintptr_t(i)));
            });
            snprintf(out, cap, "Opened %s.", name.c_str());
            return;
        }
    snprintf(out, cap, "No app \"%s\". Apps: %s.", name.c_str(), app_list().c_str());
}

void device_status(const char *, char *out, size_t cap)
{
    char zone[64], clock_mode[40];
    time_zone_text(zone, sizeof(zone));
    const int idle = always_on_timeout();
    if (!idle) {
        strlcpy(clock_mode, "off", sizeof(clock_mode));
    } else {
        snprintf(clock_mode, sizeof(clock_mode), "after %d %s unused", idle < 60 ? idle : idle / 60, idle < 60 ? "s" : "min");
    }
    const bool wifi = WiFi.status() == WL_CONNECTED;
    camera_summary_t cam{};
    camera_app_summary(&cam);
    const int64_t up = esp_timer_get_time() / 1000000;
    snprintf(out, cap,
             "Board: ESP-Mosaico (ESP32-S31), firmware %s.\nBattery: %s%s.\nWi-Fi: %s%s%s (signal %d dBm).\n"
             "Screen brightness %d%%, haptics %s, auto-rotate %s, always-on clock %s.\nTime zone: %s.\nShowing: %s.\n"
             "Camera: %d photo(s)%s.\nMemory free: %u KB internal, %u KB PSRAM. Up %d h %d min.",
             esp_app_get_description()->version,
             battery.pct < 0 ? "unknown" : (std::to_string(battery.pct) + "%").c_str(), battery.charging ? ", charging" : "",
             wifi ? WiFi.SSID().c_str() : "not connected", wifi ? ", " : "", wifi ? WiFi.localIP().toString().c_str() : "",
             wifi ? int(WiFi.RSSI()) : 0, shell.brightness, haptics_enabled() ? "on" : "off",
             orientation_enabled() ? "on" : "off", clock_mode, zone, shell_app_name(shell.current), cam.photos,
             cam.present ? "" : ", no camera seen yet", unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), int(up / 3600), int(up / 60 % 60));
}

void set_brightness_tool(const char *a, char *out, size_t cap)
{
    const int pct = std::clamp(int(args(a)["percent"] | -1), -1, 100);
    if (pct < 0) {
        snprintf(out, cap, "Give percent, 5 to 100.");
        return;
    }
    on_ui([pct] { set_brightness(pct, true); });
    snprintf(out, cap, "Brightness %d%%.", shell.brightness);
}

void glimdock_tool(const char *a, char *out, size_t cap)
{
    std::string topic = args(a)["topic"] | "";
    if (topic == "all") {
        topic.clear();
    }
    glimdock_app_report(topic.c_str(), out, cap);
}

void home_state(const char *, char *out, size_t cap)
{
    if (!on_ui([&] { home_app_describe(out, cap); })) snprintf(out, cap, "The screen is busy; try again.");
}

void home_control(const char *a, char *out, size_t cap)
{
    const JsonDocument d = args(a);
    const std::string action = d["action"] | "", target = d["target"] | "";
    std::string value;
    if (d["value"].is<const char *>()) {
        value = d["value"].as<const char *>();
    } else if (!d["value"].isNull()) {
        value = std::to_string(d["value"].as<int>());
    }
    if (!on_ui([&] { home_app_command(action.c_str(), target.c_str(), value.c_str(), out, cap); }))
        snprintf(out, cap, "The screen is busy; try again.");
}

void flashlight(const char *a, char *out, size_t cap)
{
    const bool want = args(a)["on"] | true;
    bool ok = false;
    on_ui([&] {
        camera_app_start(shell.camera_screen);
        ok = camera_app_torch(want);
    });
    snprintf(out, cap, ok ? "Flashlight %s." : "The flashlight is not available (no camera module).", want ? "on" : "off");
}

void list_files(const char *a, char *out, size_t cap)
{
    const std::string path = args(a)["path"] | "";
    files_app_tool_list(path.c_str(), out, cap);
}

void read_file(const char *a, char *out, size_t cap)
{
    const std::string path = args(a)["path"] | "";
    files_app_tool_read(path.c_str(), out, cap);
}

void write_file(const char *a, char *out, size_t cap)
{
    JsonDocument d = args(a);
    const std::string path = d["path"] | "", text = d["text"] | "", mode = d["mode"] | "replace";
    files_app_tool_write(path.c_str(), text.c_str(), mode == "append", out, cap);
}

void delete_file(const char *a, char *out, size_t cap)
{
    const std::string path = args(a)["path"] | "";
    files_app_tool_delete(path.c_str(), out, cap);
}

void level(const char *, char *out, size_t cap)
{
    float x, y, z;
    if (!orientation_gravity(&x, &y, &z)) {
        snprintf(out, cap, "No motion sensor.");
        return;
    }
    const float g = sqrtf(x * x + y * y + z * z);
    if (g < 0.2f) {
        snprintf(out, cap, "No reading.");
        return;
    }
    // Tilt of the glass from flat, and the turn of the screen from upright.
    const float flat = acosf(std::clamp(fabsf(z) / g, 0.0f, 1.0f)) * 57.2958f;
    const float turn = atan2f(x, y) * 57.2958f;
    snprintf(out, cap, "The board is tilted %.1f degrees from lying flat; held up, it is turned %.1f degrees from upright.",
             double(flat), double(turn));
}

void time_zone_tool(const char *a, char *out, size_t cap)
{
    const std::string want = args(a)["zone"] | "";
    if (want == "automatic") {
        time_zone_set(-1);
    } else {
        int z = -1;
        for (int i = 0; i < time_zone_count(); ++i)
            if (!strcasecmp(want.c_str(), time_zone_name(i))) {
                z = i;
            }
        if (z < 0) {
            std::string names = "automatic";
            for (int i = 0; i < time_zone_count(); ++i) {
                names += std::string(", ") + time_zone_name(i);
            }
            snprintf(out, cap, "The clocks know: %s.", names.c_str());
            return;
        }
        time_zone_set(z);
    }
    char text[64];
    time_zone_text(text, sizeof(text));
    snprintf(out, cap, "Time zone: %s.", text);
}

// The Interaction sub-board (Tools): these wait on its worker, not the UI.
void board_state(const char *, char *out, size_t cap)
{
    tools_board_report(out, cap);
}

void board_lights(const char *a, char *out, size_t cap)
{
    const JsonDocument d = args(a);
    const std::string mode = d["mode"] | "", colour = d["colour"] | (d["color"] | "");
    tools_board_lights(mode.c_str(), colour.c_str(), out, cap);
}

void tv_remote(const char *a, char *out, size_t cap)
{
    const JsonDocument d = args(a);
    const std::string key = d["key"] | "";
    tools_board_ir(key.c_str(), d["address"] | -1, d["command"] | -1, out, cap);
}

// The VPN: its state, or switch it.
void vpn(const char *a, char *out, size_t cap)
{
    const JsonDocument d = args(a);
    const std::string action = d["action"] | "status";
    if ((action == "on" || action == "off") && !profiles_can(PROFILE_CAP_SETTINGS_NETWORK)) {
        snprintf(out, cap, "Switching the VPN is not allowed for the profile signed in.");
        return;
    }
    if (action == "on" || action == "off") {
        vpn_summary_t s;
        vpn_app_summary(&s);
        if (action == "on" && !s.configured) {
            snprintf(out, cap, "The VPN is not set up: a WireGuard configuration goes in Web settings first.");
            return;
        }
        vpn_app_connect(action == "on");
        snprintf(out, cap, "VPN switched %s (it takes a few seconds to connect). ", action.c_str());
        const size_t n = strlen(out);
        vpn_app_report(out + n, cap - n);
        return;
    }
    vpn_app_report(out, cap);
}

void register_all()
{
    const std::string open_schema = R"({"type":"object","properties":{"app":{"type":"string","enum":[)" + app_list() +
                                    R"(],"description":"launcher is the home screen; interaction is the Interaction board"},"tool":{"type":"string","enum":["torch","level","compass"],"description":"for tools: which tool"}},"required":["app"]})";
    swifty_app_add_tool("open_app", "Show one of the board's apps on the screen.", open_schema.c_str(), open_app);
    swifty_app_add_tool("device_status",
                        "The board itself: battery and charging, Wi-Fi, brightness, time zone, the app shown, photos, memory, uptime.",
                        R"({"type":"object","properties":{},"required":[]})", device_status);
    swifty_app_add_tool("set_brightness", "Set the screen brightness.",
                        R"({"type":"object","properties":{"percent":{"type":"integer","minimum":5,"maximum":100}},"required":["percent"]})",
                        set_brightness_tool);
    swifty_app_add_tool("glimdock",
                        "The homelab (Glimdock): systems and their health, CPU, memory, temperatures, guests, storage, disks, "
                        "alerts, the 3D printer, and Kordlet agent sessions and cards (what needs the person).",
                        R"({"type":"object","properties":{"topic":{"type":"string","enum":["all","fleet","system","agents"],"description":"fleet: every system; system: the one shown in detail; agents: Kordlet."}},"required":[]})",
                        glimdock_tool);
    swifty_app_add_tool("home_state", "Every room's lights (on, brightness), the speaker, TV, plugs and air conditioning, from Swifty Home.",
                        R"({"type":"object","properties":{},"required":[]})", home_state);
    swifty_app_add_tool("home_control",
                        "Control the home. Actions: lights_on, lights_off, brightness (value 0-100), color (value: warm, cool, red, "
                        "orange, yellow, green, blue, purple, pink or a hue), scene (value: Movie, Evening, Lights off), volume "
                        "(value 0-100), play, pause, mute, unmute, tv_on, tv_off, plug_on, plug_off. Target: a room, a light or a "
                        "plug by name, or all (lights).",
                        R"({"type":"object","properties":{"action":{"type":"string"},"target":{"type":"string"},"value":{"type":"string"}},"required":["action"]})",
                        home_control);
    swifty_app_add_tool("vpn",
                        "The board's VPN (WireGuard): its state (connected or not, the tunnel address, last handshake, "
                        "traffic), or switch it on or off. While on, all of the board's internet traffic goes through it.",
                        R"({"type":"object","properties":{"action":{"type":"string","enum":["status","on","off"]}},"required":[]})",
                        vpn);
    swifty_app_add_tool("flashlight", "Turn the camera module's light on or off.",
                        R"({"type":"object","properties":{"on":{"type":"boolean"}},"required":["on"]})", flashlight);
    swifty_app_add_tool("list_files",
                        "List a folder on the NAS shares or the board (Files). Empty path: the places. Paths start with a place, "
                        "e.g. Media/Videos or Photos. Swifty is your own folder (notes, lists, schedules).",
                        R"({"type":"object","properties":{"path":{"type":"string"}},"required":[]})", list_files);
    swifty_app_add_tool("read_file", "Read a text file from the NAS shares or the board (its start, a few KB).",
                        R"({"type":"object","properties":{"path":{"type":"string"}},"required":["path"]})", read_file);
    swifty_app_add_tool("write_file",
                        "Write a text file in your own folder, Swifty, on the NAS (the only place you can write): notes, "
                        "lists, plans, schedules, in Markdown unless named otherwise. mode replace (default) writes the "
                        "whole file, so read_file it first when it exists; append adds to its end (a list, a log). The "
                        "person sees it in Files, Swifty.",
                        R"({"type":"object","properties":{"path":{"type":"string","description":"Inside your folder, e.g. notes.md or lists/shopping.md"},)"
                        R"("text":{"type":"string"},"mode":{"type":"string","enum":["replace","append"]}},"required":["path","text"]})",
                        write_file);
    swifty_app_add_tool("delete_file", "Delete a file, or an empty folder, in your Swifty folder. Ask first.",
                        R"({"type":"object","properties":{"path":{"type":"string"}},"required":["path"]})", delete_file);
    swifty_app_add_tool("level", "How the board is tilted (the Tools app's level).", R"({"type":"object","properties":{},"required":[]})",
                        level);
    swifty_app_add_tool("interaction_board",
                        "The Interaction sub-board (plugs into either side): its two buttons, PIR motion (and when it was last "
                        "seen), the light level, and its LED lights' mode.",
                        R"({"type":"object","properties":{},"required":[]})", board_state);
    swifty_app_add_tool("board_lights",
                        "Set the Interaction board's six LED lights: off, react (buttons and motion in colour), rainbow, night "
                        "(warm light for 30 s on motion in the dark) or colour (a fixed colour).",
                        R"({"type":"object","properties":{"mode":{"type":"string","enum":["off","react","rainbow","night","colour"]},"colour":{"type":"string","description":"a name (red, orange, yellow, green, cyan, blue, purple, pink, white, warm) or #RRGGBB"}},"required":[]})",
                        board_lights);
    swifty_app_add_tool("tv_remote",
                        "Press a key on the LG TV with the Interaction board's infrared LED (the board must face the TV). Or "
                        "send any NEC code with address and command.",
                        R"({"type":"object","properties":{"key":{"type":"string","enum":["power","volume_up","volume_down","mute","input","ok","up","down","left","right","back","home","channel_up","channel_down"]},"address":{"type":"integer"},"command":{"type":"integer"}},"required":[]})",
                        tv_remote);
    swifty_app_add_tool("restart_machine",
                        "Restart, shut down or start a homelab machine (a Proxmox VM, container or node that the Glimdock "
                        "collector allows this board). It never acts by itself: it opens Glimdock's confirmation on the "
                        "screen, and only the person's tap there does it. Leave machine empty to list the machines.",
                        R"({"type":"object","properties":{"machine":{"type":"string","description":"the machine's name; empty lists them"},"action":{"type":"string","enum":["restart","shutdown","start"]}},"required":[]})",
                        restart_machine);
    swifty_app_add_tool("set_time_zone", "Set the clocks' time zone, or automatic (from the network's location).",
                        R"({"type":"object","properties":{"zone":{"type":"string","description":"automatic, UTC, Sofia, London, Berlin, New York, Los Angeles or Tokyo"}},"required":["zone"]})",
                        time_zone_tool);
}
}  // namespace agent_tools

// What webcam mode did to the rest of the board (RPC 45, read once ESP-Iris is
// back): the longest gaps in the LVGL loop (taps shorter than a gap can be
// missed) and CPU per task, every 10 s.
namespace webcam_diag {
struct {
    int64_t since = 0, last = 0, worst = 0, worst_at = 0;  // us
    int over100 = 0, over300 = 0;
    char cpu[3][200] = {};  // the latest three windows, oldest first
    int64_t cpu_at[3] = {};
} D;

void reset()
{
    char unused[8];
    camera_app_webcam_stats(unused, sizeof(unused), true);
    D.since = esp_timer_get_time();
    D.last = D.worst = D.worst_at = 0;
    D.over100 = D.over300 = 0;
    for (int i = 0; i < 3; ++i) {
        D.cpu[i][0] = 0, D.cpu_at[i] = 0;
    }
}

void cpu_window()  // the health task
{
    for (int i = 0; i < 2; ++i) {
        memcpy(D.cpu[i], D.cpu[i + 1], sizeof(D.cpu[i]));
        D.cpu_at[i] = D.cpu_at[i + 1];
    }
    perf_cpu_window(D.cpu[2], sizeof(D.cpu[2]));
    D.cpu_at[2] = esp_timer_get_time() - D.since;
}

esp_err_t rpc(const esp_iris_rpc_request_t *, uint8_t *out, size_t cap, size_t *size, void *)
{
    char *o = reinterpret_cast<char *>(out);
    int n = snprintf(o, cap, "LVGL loop: worst gap %lld ms at %lld s, gaps over 100 ms %d, over 300 ms %d; CPU %% of a core:",
                     (long long)(D.worst / 1000), (long long)(D.worst_at / 1000000), D.over100, D.over300);
    for (int i = 0; i < 3 && n > 0 && size_t(n) < cap; ++i)
        if (D.cpu[i][0]) {
            n += snprintf(o + n, cap - n, " [to %llds] %s;", (long long)(D.cpu_at[i] / 1000000), D.cpu[i]);
        }
    if (n > 0 && size_t(n) + 8 < cap) {
        n += snprintf(o + n, cap - n, " camera: ");
        if (n > 0 && size_t(n) < cap) {
            camera_app_webcam_stats(o + n, cap - n, false);
        }
        n = int(strnlen(o, cap));
    }
    *size = n < 0 ? 0 : std::min(cap, size_t(n));
    return ESP_OK;
}
}  // namespace webcam_diag

// Every 10 s: whether the host still has the USB link, memory, and the camera
// (USB dropped during long camera sessions; ESP-Iris's TCP link carries
// this log when USB is gone).
void health_task(void *)
{
    bool was_mounted = true;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        // Webcam mode: the port is the camera's TinyUSB (or between owners),
        // and a reconnect would restart the computer's setup of the camera.
        static bool webcam_was = false;
        if (usb_webcam_owns_usb()) {
            if (!webcam_was) {
                perf_cpu_window(nullptr, 0);    // the first window starts now
            } else {
                webcam_diag::cpu_window();
            }
            webcam_was = true;
            was_mounted = true;
            continue;
        }
        webcam_was = false;
        camera_summary_t cam = {};
        camera_app_summary(&cam);
        const bool mounted = tud_mounted();
        ESP_LOGI("health", "uptime %llds | usb %s%s | internal %u (largest %u) DMA %u (largest %u) PSRAM %u | camera %s",
                 (long long)(esp_timer_get_time() / 1000000), mounted ? "mounted" : "NOT mounted",
                 tud_suspended() ? ", suspended" : "", unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                 unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
                 unsigned(heap_caps_get_free_size(MALLOC_CAP_DMA)),
                 unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)),
                 unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)), cam.streaming ? "streaming" : "off");
        if (was_mounted && !mounted) {
            ESP_LOGW("health", "USB link lost");
        }
        was_mounted = mounted;
        // Not configured by the host 10 s after boot (and every 30 s after):
        // after a software restart the pull-up can stay on through boot, so the
        // host never sees the board leave and come back, and gives up on the
        // port (no USB until Vibe Mode). A soft disconnect makes it enumerate
        // afresh; with no cable it changes nothing, and a working link is left.
        static int unmounted = 0;
        if (mounted) {
            unmounted = 0;
        } else if (unmounted++ % 3 == 0) {
            ESP_LOGW("health", "USB not configured by the host: reconnecting");
            tud_disconnect();
            vTaskDelay(pdMS_TO_TICKS(600));
            tud_connect();
        }
    }
}

void start_apps()
{
    xTaskCreatePinnedToCoreWithCaps(health_task, "health", 3072, nullptr, 1, nullptr, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    boot_stage("start Glimdock");
    glimdock_app_start(shell.glim_screen);
    ESP_LOGI(TAG, "Glimdock started; internal heap %u free",
             unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
    boot_stage("start Home");
    home_app_start(shell.home_frame);
    boot_stage("apps running");
    log_memory("Home started");
    // Display SPI transfers need 7.5 KB DMA blocks: report the first minute.
    lv_timer_t *watch = lv_timer_create([](lv_timer_t *) {
        log_memory("running");
    }, 15000, nullptr);
    lv_timer_set_repeat_count(watch, 4);
}
}  // namespace

// LVGL draws into one 48-line buffer in internal DMA memory. The adapter's
// default buffers are in PSRAM, so the SPI driver copied every 7.5 KB chunk
// into internal DMA memory and kept up to ten copies (~77 KB) queued; with
// both apps running that ran out and the display stalled. One buffer rather
// than two of 24 lines: sending a strip takes ~1 ms, while every strip costs
// LVGL a walk of the whole screen, so fewer, taller strips scroll faster in
// the same 46 KB. Lines are a multiple of 8, the QSPI rounding unit.
void use_internal_draw_buffers(lv_display_t *display)
{
    constexpr size_t LINES = 48, BYTES = PANEL * LINES * 2;
    void *buffer = heap_caps_aligned_alloc(64, BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!buffer) {
        ESP_LOGW(TAG, "no internal DMA draw buffer; keeping the adapter's");
        return;
    }
    lv_display_set_buffers(display, buffer, nullptr, BYTES, LV_DISPLAY_RENDER_MODE_PARTIAL);
}

// 3 s after boot: if the host has not configured USB, reconnect once (the
// health task keeps checking every 30 s after). After a software restart the
// host often never saw the board leave (4 of 6 restarts on the board).
// ESP-IDF's esp_crt_bundle_detach() also clears the one global bundle pointer,
// so an HTTPS connection closing while another verifies its certificate made
// that one fail as untrusted ("the speech host's certificate was rejected",
// often: the speech handshake takes seconds). Linked with
// --wrap=esp_crt_bundle_detach (CMakeLists): undo only this connection's setup.
extern "C" void __wrap_esp_crt_bundle_detach(mbedtls_ssl_config *conf)
{
    if (!conf) {
        return;
    }
    mbedtls_ssl_conf_verify(conf, nullptr, nullptr);
#if defined(CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_CROSS_SIGNED_VERIFY)
    mbedtls_ssl_conf_ca_cb(conf, nullptr, nullptr);
#else
    mbedtls_ssl_conf_ca_chain(conf, nullptr, nullptr);
#endif
}

// USB webcam mode (the Webcam app): ESP-Iris steps aside and the USB port is
// a camera until it is switched off (a restart also ends it).
namespace webcam_mode {
std::atomic<int> switching{-1};  // -1 idle; else the switch under way (1 on, 0 off)
// Test sessions (RPC 43): make 720p frames with no computer watching, and an
// optional fixed rotation (-1: the accelerometer's).
std::atomic<bool> bench{false};
std::atomic<int> bench_rotation{-1};

// The camera asks every frame: the size the computer chose (none while it has
// no stream open) and up from the accelerometer, auto-rotate on or off.
void view(int *width, int *height, int *rotation)
{
    if (!usb_webcam_streaming() && !bench) {
        *width = *height = 0;
        return;
    }
    usb_webcam_format(width, height);
    *rotation = bench_rotation >= 0 ? bench_rotation.load() : orientation_board_rotation();
}

void worker(void *arg)
{
    if (arg) {
        vTaskDelay(pdMS_TO_TICKS(500));  // let a reply over ESP-Iris go out first
        swifty_app_prewarm(false);  // the webcam needs the internal memory its task holds
        if (usb_webcam_start() == ESP_OK) {
            camera_app_set_frame_sink(usb_webcam_push, view);
        }
    } else {
        camera_app_set_frame_sink(nullptr, nullptr);
        usb_webcam_stop();
        // A test session's settings end with it (a fixed rotation outlived the
        // test and stopped the next sessions following the accelerometer).
        bench = false;
        bench_rotation = -1;
        camera_app_webcam_yuv(false);
    }
    switching = -1;
    vTaskDelete(nullptr);
}

void set(bool on);

// Every 20 ms on the LVGL task while the webcam is on: the gaps in the LVGL
// loop, and the way out when the cable is pulled (or the computer sleeps):
// the bus stays suspended, so after 4 s the webcam goes and ESP-Iris is back.
void watch(lv_timer_t *)
{
    const int64_t now = esp_timer_get_time();
    auto &D = webcam_diag::D;
    if (!usb_webcam_active()) {
        D.last = 0;
        return;
    }
    if (D.last) {
        const int64_t gap = now - D.last;
        if (gap > D.worst) {
            D.worst = gap, D.worst_at = now - D.since;
        }
        if (gap > 100000) {
            ++D.over100;
        }
        if (gap > 300000) {
            ++D.over300;
        }
    }
    D.last = now;
    static int64_t suspended_since = 0;
    if (!tud_suspended()) {
        suspended_since = 0;
    } else if (!suspended_since) {
        suspended_since = now;
    } else if (now - suspended_since > 4000000 && switching == -1) {
        ESP_LOGW(TAG, "webcam: USB suspended for 4 s (unplugged?); turning it off");
        suspended_since = 0;
        set(false);
    }
}

void set(bool on)  // the LVGL task
{
    if (switching != -1 || on == usb_webcam_active()) {
        return;
    }
    if (on) {
        static lv_timer_t *watcher = lv_timer_create(watch, 20, nullptr);
        (void)watcher;
        webcam_diag::reset();
        camera_app_start(shell.camera_screen);
    }
    switching = on;
    // A plain stack: stopping ESP-Iris may touch flash.
    xTaskCreatePinnedToCore(worker, "webcam-switch", 4096, on ? reinterpret_cast<void *>(1) : nullptr, 3, nullptr, 0);
}

// Test hook (RPC 43, payload: seconds): on, then off again by itself, since
// nothing can reach the board over USB or Wi-Fi while it is a webcam.
esp_timer_handle_t off_timer = nullptr;
esp_err_t test_rpc(const esp_iris_rpc_request_t *request, uint8_t *, size_t, size_t *size, void *)
{
    *size = 0;
    // Payload: seconds; then 1 to make frames with no computer watching; then a
    // rotation / 90 + 1 to fix it (0: the accelerometer's).
    const int seconds = request->payload_size ? request->payload[0] : 60;
    bench = request->payload_size >= 2 && request->payload[1] == 1;
    bench_rotation = request->payload_size >= 3 && request->payload[2] ? (request->payload[2] - 1) * 90 : -1;
    camera_app_webcam_yuv(request->payload_size >= 4 && request->payload[3] == 2);  // then 2: YUV420 to the encoder
    if (!off_timer) {
        esp_timer_create_args_t args = {};
        args.callback = [](void *) {
            if (!bsp_display_lock(1000)) {
                return;
            }
            lv_async_call([](void *) {
                set(false);
            }, nullptr);
            bsp_display_unlock();
        };
        args.name = "webcam-off";
        if (esp_timer_create(&args, &off_timer) != ESP_OK) {
            return ESP_FAIL;
        }
    }
    esp_timer_stop(off_timer);
    if (seconds <= 0) {
        set(false);
        return ESP_OK;
    }
    if (!bsp_display_lock(1000)) {
        return ESP_ERR_TIMEOUT;
    }
    lv_async_call([](void *) {
        set(true);
    }, nullptr);
    bsp_display_unlock();
    esp_timer_start_once(off_timer, uint64_t(seconds) * 1000000ULL);
    return ESP_OK;
}

bool status(char *text, size_t cap)
{
    const int s = switching;
    if (s >= 0) {
        strlcpy(text, s ? "Turning on\xE2\x80\xA6" : "Turning off\xE2\x80\xA6", cap);
        return s == 1;
    }
    if (!usb_webcam_active()) {
        strlcpy(text, "Tap the camera to start", cap);  // "Off" is above it already
        return false;
    }
    if (!usb_webcam_streaming()) {
        strlcpy(text, "On \xC2\xB7 choose \"ESP-Mosaico Camera\" on the computer", cap);
    } else {
        int w = 0, h = 0;
        usb_webcam_format(&w, &h);
        snprintf(text, cap, "Streaming %dx%d to the computer \xC2\xB7 %d fps", w, h, usb_webcam_fps());
    }
    return true;
}
}  // namespace webcam_mode

void usb_kick(void *)
{
    vTaskDelay(pdMS_TO_TICKS(3000));
    if (!tud_mounted()) {
        ESP_LOGW("health", "USB not configured after boot: reconnecting");
        tud_disconnect();
        vTaskDelay(pdMS_TO_TICKS(600));
        tud_connect();
    }
    vTaskDelete(nullptr);
}

// ---- the home screen's layout, one a profile ----------------------------------------------
// Whoever is signed in (Guest too) has their own home screen: "lay<id>" in
// the shell's preferences. One without its own starts from the board's
// layout from before profiles ("layout"), which is also the only one while
// profiles are off.
static uint8_t layout_profile = 0xFD;  // whose layout the launcher shows

static void layout_key(uint8_t id, char *key, size_t size)
{
    if (profiles_configured()) {
        snprintf(key, size, "lay%u", unsigned(id));
    } else {
        snprintf(key, size, "layout");
    }
}

static void load_layout(uint8_t id, char *out, size_t size)
{
    char key[16];
    layout_key(id, key, sizeof(key));
    out[0] = 0;
    Preferences p;
    if (p.begin(PREFS, true)) {
        if (!p.getString(key, out, size) && strcmp(key, "layout") != 0 && !p.getString("layout", out, size)) {
            out[0] = 0;
        }
        p.end();
    }
}

// ---- profiles: what the shell does when someone else signs in -----------------------------
// After any change of who is signed in or of what they may do (profiles_glue.cpp).
static void apply_profile()
{
    static uint8_t applied = 0xFD;  // nobody yet
    // A lock keeps the app its profile was in: the same profile back reopens it
    // (the default one may have had it closed).
    static uint8_t locked_by = 0xFD;
    static ShellApp locked_app = ShellApp::Launcher;
    const uint8_t now = profiles_current(), before = applied;
    const bool someone_else = now != applied;
    applied = now;
    ShellApp resume = ShellApp::Launcher;
    if (someone_else && profiles_configured()) {
        profiles_settings_t s{};
        profiles_get_settings(&s);
        if (now == s.default_id && before != s.default_id && before != 0xFD) {
            locked_by = before;
            locked_app = shell.current;
        } else if (now == locked_by) {
            resume = locked_app;
            locked_by = 0xFD;
        } else if (now != s.default_id) {
            locked_by = 0xFD;  // someone else: the last one's app is theirs
        }
    }
    {
        // Home: the profile's own Swifty Home pairing (Guest and no profiles: the board's).
        profile_t who{};
        const bool someone = profiles_configured() && now != PROFILE_GUEST && profiles_get(now, &who);
        char label[48];
        snprintf(label, sizeof(label), "Mosaico \xC2\xB7 %s", someone ? who.name : "");
        home_app_set_profile(someone ? int(now) : -1, someone ? label : "Mosaico");
    }
    if (now != layout_profile) {
        // Their own home screen (set_layout saves it under their key: the same text).
        static char layout[1024];
        load_layout(now, layout, sizeof(layout));
        layout_profile = now;
        launcher_ui_set_layout(layout);
    }
    launcher_ui_set_app_filter(profiles_key_visible);  // its icons and widgets
    glimdock_app_set_access(profiles_app_access(ShellApp::Glimdock) == PROFILE_ACCESS_READ,
                            profiles_can(PROFILE_CAP_GLIMDOCK_ACTIONS));
    const bool home_read = profiles_app_access(ShellApp::Home) == PROFILE_ACCESS_READ;
    home_app_set_read_only(home_read);
    if (shell.home_note) {
        mui::set_hidden(shell.home_note, !home_read);
    }
    if (someone_else) {
        // Another person: not the last one's chat, nor their web session or notes.
        swifty_app_new_conversation();
        notes_app_profile_changed();
        WebSettingsInfo web;
        web_settings_info(&web);
        if (web.running) {
            web_settings_stop("Turned off: another profile signed in");
        }
    }
    if (!profiles_can(PROFILE_CAP_SETTINGS_NETWORK)) {
        wifi_settings_close();
    }
    for (int i = 0; i < 4 && !profiles_can(PROFILE_CAP_SHORTCUTS_EDIT) && shortcuts_editor_back(); ++i) {
    }
    if (shell.current != ShellApp::Launcher && profiles_app_access(shell.current) == PROFILE_ACCESS_HIDDEN) {
        shell_show(ShellApp::Launcher);
    }
    if (resume != ShellApp::Launcher && shell.current == ShellApp::Launcher &&
            profiles_app_access(resume) != PROFILE_ACCESS_HIDDEN) {
        ESP_LOGI(TAG, "signed in again: back to %s", shell_app_name(resume));
        shell_show(resume);
    }
    refresh_launcher(nullptr);
}

// The profile's badge in the status bar (left of the battery, which
// launcher_ui.cpp puts as far out as the corner's curve allows at its height)
// and at the top right of Settings, mirroring its back button.
static void decorate_launcher(lv_obj_t *status, lv_obj_t *settings)
{
    const int r = shell.radius;
    int inset = 0;
    if (r > 14) {
        const float d = float(r - 14);
        inset = int(ceilf(float(r) - sqrtf(float(r * r) - d * d)));
    }
    const int edge = std::max(20, inset + 10);
    profiles_ui_badge(status, PANEL - edge - 33 - 36, 8, 26);
    profiles_ui_badge(settings, PANEL - 56 - 44, 14, 44, true);
}

// The always-on display (always_on.cpp): what keeps the screen up, the app
// that pauses under the clock, and the panel's light.
namespace aod {
bool busy()
{
    if (webcam_mode::switching != -1 || shell.current == ShellApp::Camera || shell.lit || ai_holding ||
            reminders_showing() || games_app_playing() || notes_app_busy()) {
        return true;
    }
    swifty_summary_t s;
    swifty_app_summary(&s);
    return s.listening || s.busy;
}

// Only apps that resume where they were: Tools keeps a torch on and the
// Gallery its photo (they draw nothing while the clock is up anyway).
void pause(bool paused)
{
    profiles_ui_resting(paused);  // the profiles' pages are on the top layer, over the clock
    switch (shell.current) {
    case ShellApp::Launcher:
        if (!paused) {
            refresh_launcher(nullptr);  // it skipped its refreshes meanwhile
        }
        break;
    case ShellApp::Glimdock:
        glimdock_app_set_active(!paused);  // no page rebuilt for new data; the network keeps polling
        break;
    case ShellApp::Home:
        if (paused) {
            home_app_set_active(false);  // the hub is not polled
        } else {
            home_app_open(shell.home_frame);  // and asked again at once
        }
        break;
    case ShellApp::Swifty:
        swifty_app_set_active(!paused);  // the bird stops rendering
        break;
    case ShellApp::Files:
        files_app_set_active(!paused);
        break;
    case ShellApp::Games:
        games_app_set_active(!paused);  // a title screen's game stops playing itself
        break;
    case ShellApp::Notes:
        notes_app_set_active(!paused);
        break;
    default:
        break;
    }
}

// The panel's light for the dimmed stage and the clock (-1: the person's).
void light(int percent)
{
    frame_sync_brightness(percent < 0 ? shell.brightness : std::clamp(percent, 1, 100));  // between frames
}

int brightness()
{
    return shell.brightness;
}

// Webcam mode: nobody looks at the screen, so it dims, but the webcam's
// page stays (the clock would hide that it is on).
bool no_clock()
{
    return usb_webcam_owns_usb();
}

void info(AlwaysOnInfo *out)
{
    out->timed = clock_now(out->local);
    read_battery();
    out->battery = battery.pct;
    out->charging = battery.charging;
}
}  // namespace aod

extern "C" esp_err_t mosaico_shell_start(void)
{
    xTaskCreatePinnedToCore(usb_kick, "usb_kick", 2560, nullptr, 1, nullptr, 0);  // ends itself: a plain stack
    boot_stage("prefs");
    load_prefs();
    adopt_amoled_once();
    // Who is signed in, before any app or the launcher reads it (with no
    // profiles set up: the one owner, everything as before).
    profiles_init();
    boot_stage("display start");
    // Glimdock's loop() and the TrueType rasterizer run on the LVGL task; the
    // adapter's default 8 KB stack overflowed (CPU lockup resets). Every app
    // opened peaks at ~6.5 KB (RPC 16); 32 KB kept 26 KB of internal RAM idle.
    bsp_display_config_t display_config = BSP_DISPLAY_DEFAULT_CONFIG();
    display_config.task_stack_size = 20 * 1024;
    display_config.buffer_height = 8;  // replaced by use_internal_draw_buffers
    // TE sync waits for a fresh panel refresh before every flush; with strip
    // buffers a full screen then took ~20 refreshes and painted top to bottom.
    display_config.tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_DEFAULT;
    lv_display_t *display = bsp_display_start_with_config(&display_config);
    if (!display) {
        ESP_LOGE(TAG, "display unavailable");
        return ESP_FAIL;
    }
    // Brightness is a panel command on the same SPI link as frames: send it
    // with the display lock held so it never overlaps a flush (an overlap
    // corrupted the SPI driver's in-flight count and hung start-up).
    boot_stage("brightness");
    if (bsp_display_lock(-1)) {
        bsp_display_brightness_set(shell.brightness);
        bsp_display_unlock();
    }
    boot_stage("haptics");
    haptics_init();
    mui::keyboard_set_haptic([] { haptics_pulse(HapticPulse::Key); });
    boot_stage("wifi");
    start_wifi();
    boot_stage("display lock");
    if (!bsp_display_lock(-1)) {
        return ESP_ERR_TIMEOUT;
    }
    boot_stage("draw buffers");
    if (!frame_sync_start(display)) {
        use_internal_draw_buffers(display);
    }
    perf_start(display);
    boot_stage("screens");
    // Camera: a full-panel viewfinder.
    shell.camera_screen = lv_obj_create(nullptr);
    lv_obj_remove_style_all(shell.camera_screen);
    lv_obj_set_style_bg_color(shell.camera_screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(shell.camera_screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(shell.camera_screen, LV_OBJ_FLAG_SCROLLABLE);
    // Swifty: a full-panel chat with its 3D figure.
    shell.swifty_screen = lv_obj_create(nullptr);
    lv_obj_remove_style_all(shell.swifty_screen);
    lv_obj_set_style_bg_color(shell.swifty_screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(shell.swifty_screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(shell.swifty_screen, LV_OBJ_FLAG_SCROLLABLE);
    {
        swifty_hooks_t hooks = {};
        hooks.exit = [] { shell_show(ShellApp::Launcher); };
        hooks.camera_ready = [] { camera_app_start(shell.camera_screen); };
        hooks.pick_photo = [] {
            shell_show(ShellApp::Camera);  // first: leaving an app clears a pending pick
            camera_app_pick([](int index) {
                shell_show(ShellApp::Swifty);
                swifty_app_attach_photo(index);
            });
        };
        swifty_app_init(&hooks);
        // Face ID borrows the camera's frames (profiles sign in with it).
        face_id_init([] { camera_app_start(shell.camera_screen); });
        swifty_app_config_section("glimdock", glimdock_apply, glimdock_status);
        swifty_app_config_section("home", home_apply, home_status);
        swifty_app_config_section("files", files_app_config_apply, files_app_config_status);
        swifty_app_config_section("display", always_on_config_apply, always_on_config_status);
        swifty_app_config_section("vpn", vpn_app_config_apply, vpn_app_config_status);
        swifty_app_config_section("weather", weather_config_apply, weather_config_status);
        agent_tools::register_all();
        // Only the tools the person signed in may use, and their limits in
        // Swifty's prompt (profiles_glue.cpp); developer mode in full mode.
        static const swifty_policy_t policy = {profiles_tool_allowed, profiles_describe, [] {
                return profiles_can(PROFILE_CAP_SWIFTY_ADVANCED);
            }
        };
        swifty_app_set_policy(&policy);
        // Glimdock's power buttons: full mode only (machine_policy.cpp).
        glimdock_app_set_machine_policy(machine_action_allowed);
        reminders_start();
    }
    // Files, Tools, the Gallery, Games and Notes: plain black full-panel screens.
    for (lv_obj_t **scr : {
                &shell.files_screen, &shell.tools_screen, &shell.gallery_screen, &shell.vpn_screen, &shell.games_screen,
                &shell.notes_screen
            }) {
        *scr = lv_obj_create(nullptr);
        lv_obj_remove_style_all(*scr);
        lv_obj_set_style_bg_color(*scr, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(*scr, LV_OPA_COVER, 0);
        lv_obj_remove_flag(*scr, LV_OBJ_FLAG_SCROLLABLE);
    }
    {
        files_hooks_t fh = {};
        fh.exit = [] { shell_show(ShellApp::Launcher); };
        files_app_init(&fh);
        tools_hooks_t th = {};
        th.exit = [] { shell_show(ShellApp::Launcher); };
        th.torch = [](bool on) {
            camera_app_start(shell.camera_screen);
            return camera_app_torch(on);
        };
        th.gravity = orientation_gravity;
        th.to_ui = orientation_to_ui;
        th.haptic = [] { haptics_pulse(HapticPulse::Tap); };
        th.brightness = panel_brightness;
        th.webcam = webcam_mode::set;
        th.webcam_status = webcam_mode::status;
        tools_app_init(&th);
        vpn_hooks_t vh = {};
        vh.exit = [] { shell_show(ShellApp::Launcher); };
        vh.haptic = [] { haptics_pulse(HapticPulse::Tap); };
        vpn_app_init(&vh);
        // Games: the IMU as a controller, sounds through Glimdock's speaker
        // worker, the Interaction sub-board's buttons and lights.
        games_hooks_t gh = {};
        gh.exit = [] { shell_show(ShellApp::Launcher); };
        gh.motion = [](games_motion_t * m) {
            return orientation_motion(m->gravity, m->rate, &m->yaw, &m->gyro);
        };
        gh.hold = orientation_game_mode;
        gh.haptic = [](bool strong) {
            haptics_pulse(strong ? HapticPulse::Key : HapticPulse::Tap);
        };
        gh.sound = [](games_sound_t sound) {
            glimdock_app_play_game_sound(int(sound));
        };
        gh.engine = [](float revs, float load, float whine, float slip) {
            glimdock_app_game_engine(revs, load, whine, slip);
        };
        gh.ambient = [](float wind, float rain, float birds, float crickets) {
            glimdock_app_game_ambient(wind, rain, birds, crickets);
        };
        gh.board_link = tools_board_game;
        gh.board_buttons = tools_board_buttons;
        gh.board_flash = tools_board_flash;
        games_app_init(&gh);
        // Notes: each profile's own folder in Swifty's, and its rights.
        notes_hooks_t nh = {};
        nh.exit = [] { shell_show(ShellApp::Launcher); };
        nh.folder = [](char *out, size_t capacity) {
            out[0] = 0;
            profile_t who;
            if (profiles_configured() && profiles_get(profiles_current(), &who)) {
                strlcpy(out, who.name, capacity);
            }
        };
        nh.can_edit = [] { return profiles_app_access(ShellApp::Notes) == PROFILE_ACCESS_FULL; };
        nh.swifty_allowed = [] { return profiles_app_access(ShellApp::Swifty) != PROFILE_ACCESS_HIDDEN; };
        nh.haptic = [] { haptics_pulse(HapticPulse::Tap); };
        notes_app_init(&nh);
        camera_app_set_brightness_hook(panel_brightness);
        gallery_app_set_exit([] { shell_show(ShellApp::Launcher); });
        // The viewfinder's thumbnail opens the Gallery on the newest photo.
        camera_app_set_gallery_hook([] {
            gallery_app_show(-1);
            shell_show(ShellApp::Gallery);
        });
    }
    // Glimdock lays itself out over the whole panel (glim_ui.cpp).
    shell.glim_screen = lv_obj_create(nullptr);
    lv_obj_remove_style_all(shell.glim_screen);
    lv_obj_set_style_bg_color(shell.glim_screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(shell.glim_screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(shell.glim_screen, LV_OBJ_FLAG_SCROLLABLE);
    // Home: nearly the whole panel. Its pages keep their top row and side
    // padding clear of the corner curves; scrolling content passes them.
    const int home_x = int(lroundf(shell.radius * 0.15f)), home_y = int(lroundf(shell.radius * 0.1f));
    shell.home_screen =
        app_screen(&shell.home_frame, home_x, home_y, PANEL - 2 * home_x, PANEL - 2 * home_y, 0x000000);
    shell.home_note = profiles_ui_ribbon(shell.home_screen, "Read-only for this profile");
    int widgets[2] = {-1, -1};  // firmware 1.2's two widget kinds: migrated into the layout once
    char layout[1024] = "";     // the home screen's pages (launcher_layout.h's text)
    {
        Preferences p;
        if (p.begin(PREFS, true)) {
            widgets[0] = p.getUChar("w0", 255) == 255 ? -1 : p.getUChar("w0", 0);
            widgets[1] = p.getUChar("w1", 255) == 255 ? -1 : p.getUChar("w1", 0);
            p.end();
        }
        load_layout(profiles_current(), layout, sizeof(layout));  // whoever is signed in at start-up
        layout_profile = profiles_current();
    }
    // Their apps before the build: built with every app showing, a page that
    // has room only because the profile hides some (Guest) overflowed, moved
    // its last icons on, and saved that over their layout at every start.
    launcher_ui_set_app_filter(profiles_key_visible);
    weather_start();  // its cached forecast for the widgets' first draw
    shell.launcher = launcher_ui_build({shell_show, save_radius, set_brightness, haptics_set_enabled, orientation_set_enabled,
                                        [](int left, int right)
    {
        Preferences p;
        if (p.begin(PREFS, false)) {
            p.putUChar("w0", uint8_t(left));
            p.putUChar("w1", uint8_t(right));
            p.end();
        }
    },
    [](int step)
    {
        time_zone_step(step);
        refresh_launcher(nullptr);  // the new choice and clock at once
    },
    camera_app_set_auto_facing,
    [](bool on)
    {
        // Web settings edit the board's URLs and keys: Wi-Fi and VPN rights.
        if (on && !profiles_can(PROFILE_CAP_SETTINGS_NETWORK)) {
            profiles_ui_note("Not available for this profile");
        } else if (on) {
            web_settings_start();
        } else {
            web_settings_stop("");
        }
        refresh_launcher(nullptr);  // the address and code, or why not, at once
    },
    always_on_set_timeout,
    [](const char *text)
    {
        // On the LVGL task: a drop, a hide, a reset; the signed-in profile's.
        char key[16];
        layout_key(profiles_current(), key, sizeof(key));
        Preferences p;
        if (p.begin(PREFS, false)) {
            p.putString(key, text);
            p.end();
        }
        ESP_LOGI(TAG, "home screen (%s): %s", key, text);
    },
    [] { haptics_pulse(HapticPulse::Tap); },
    []
    {
        if (profiles_can(PROFILE_CAP_SHORTCUTS_EDIT)) {
            shortcuts_editor_open();
        } else {
            profiles_ui_note("Editing shortcuts is not allowed for this profile");
        }
    },
    []
    {
        if (profiles_can(PROFILE_CAP_SETTINGS_NETWORK)) {
            wifi_settings_open();
        } else {
            profiles_ui_note("Wi-Fi settings are not allowed for this profile");
        }
    },
    decorate_launcher},
    shell.radius, shell.brightness, haptics_enabled(), orientation_enabled(),
         swifty_app_portrait(168), widgets[0], widgets[1], layout);
    home_app_set_exit_handler([] { shell_show(ShellApp::Launcher); });
    // Profiles: the lock screen, RPC 54 · 60/61, the auto-lock and Swifty's
    // policy; apply_profile once now for the profile the board starts on.
    profiles_glue_start(apply_profile);
    launcher_ui_set_app_filter(profiles_key_visible);
    apply_profile();
    web_settings_set_restart(restart_board);  // a save that applies after a restart
    always_on_start({aod::busy, aod::pause, aod::light, aod::brightness, aod::info, aod::no_clock});
    {
        ShortcutHooks sh = {};
        sh.home_start = [] {
            if (shell.home_frame) {
                home_app_start(shell.home_frame);
            }
        };
        sh.open_app = [](const char *app, const char *tool) {
            static const char *const TOOL_NAMES[] = {"torch", "level", "compass"};
            if (!strcmp(app, "shortcuts")) {  // the editor, over whatever is shown
                lv_async_call([](void *) {
                    shortcuts_editor_open();
                }, nullptr);
                return true;
            }
            for (int i = 0; i < SHELL_APPS; ++i)
                if (!strcmp(app, shell_app_name(ShellApp(i)))) {
                    for (int t = 0; t < 3 && i == int(ShellApp::Tools) && tool && *tool; ++t)
                        if (!strcmp(tool, TOOL_NAMES[t])) {
                            tools_app_select(t);
                        }
                    lv_async_call(open_async, reinterpret_cast<void *>(uintptr_t(i)));
                    return true;
                }
            return false;
        };
        sh.brightness = [](int percent) {
            set_brightness(percent, true);
        };
        sh.flashlight = [](bool on) {
            camera_app_start(shell.camera_screen);
            return camera_app_torch(on);
        };
        sh.battery = [](bool * charging) {
            read_battery();
            *charging = battery.charging;
            return battery.pct;
        };
        sh.camera_ready = [] {
            camera_app_start(shell.camera_screen);
        };
        sh.camera_quiet = [] {
            // Swifty keeps its speech connection (TLS) up while shown; the
            // Camera and the webcam have the camera anyway.
            return shell.current == ShellApp::Swifty || shell.current == ShellApp::Camera ||
            shell.current == ShellApp::Webcam;
        };
        shortcuts_start(sh);
    }
    lv_indev_t *touch = bsp_display_get_input_dev();
    if (touch) {
        shell.touch_read = lv_indev_get_read_cb(touch);
        if (bsp_touch_new(bsp_display_get_rotation(), &shell.touch) != ESP_OK) {  // the one the BSP made
            shell.touch = nullptr;
        }
        lv_indev_set_read_cb(touch, touch_read);
        // A pulse when a tap is a click on a control (LVGL sends no click for a
        // scroll), or a long press that does something: not for every touch.
        lv_indev_add_event_cb(touch, [](lv_event_t *e) {
            if (is_control(static_cast<lv_obj_t *>(lv_event_get_param(e)))) {
                haptics_pulse(HapticPulse::Tap);
            }
        }, LV_EVENT_CLICKED, nullptr);
        // A finger wobbles more than LVGL's 10 px (under 1 mm on this dense
        // panel) during a tap; past that the tap became a scroll and was lost,
        // which made Home's room tabs hard to hit.
        lv_indev_set_scroll_limit(touch, 20);
    }
    lv_timer_create(refresh_launcher, 1000, nullptr);
    lv_timer_create([](lv_timer_t *) {
        board_wifi_poll();  // joins from Settings, saving, another known network
    }, 250, nullptr);
    // A speech connection kept ready on every screen, so a press of the AI key
    // starts recognising at once (a new one takes ~1.3 s: the server's
    // certificate chain is verified in software and it does not resume
    // sessions). Let go in the camera apps and webcam mode, which need the
    // internal memory its task holds. shell_show switches it at once too.
    lv_timer_create([](lv_timer_t *) {
        swifty_app_prewarm(speech_ready_wanted());
    }, 20000, nullptr);
    lv_timer_create([](lv_timer_t *) {
        if (PairRequest *r = pending_pair.exchange(nullptr)) {
            ESP_LOGI(TAG, "pairing with Swifty Home at %s", r->hub);
            pair_async(r);
        }
    }, 200, nullptr);
    // Start on the launcher. Once the firmware has accepted itself
    // (ESP_MOSAICO_APP_ACCEPT_DELAY_MS) start both apps in the background, so
    // the launcher pages show live summaries, and reopen the last app: an app
    // fault during start-up then reboots this firmware instead of rolling back
    // to Vibe Mode.
    // Never the camera: a fault while it starts would then repeat on every
    // boot (a camera crash became a reboot loop).
    static ShellApp resume;
    resume = shell.current == ShellApp::Camera || shell.current == ShellApp::Tools || shell.current == ShellApp::Webcam ||
             shell.current == ShellApp::Interaction ? ShellApp::Launcher : shell.current;
    shell_show(ShellApp::Launcher);
    lv_timer_t *later = lv_timer_create([](lv_timer_t *t) {
        lv_timer_delete(t);
        start_apps();
        // Quietly not an app the profile the board starts on may not see.
        if (resume != ShellApp::Launcher && profiles_app_access(resume) != PROFILE_ACCESS_HIDDEN) {
            ESP_LOGI(TAG, "resuming the last app");
            shell_show(resume);
        }
    }, CONFIG_ESP_MOSAICO_APP_ACCEPT_DELAY_MS + 2500, nullptr);
    (void)later;
    boot_stage("unlock");
    bsp_display_unlock();
    boot_stage("ai key");
    start_ai_key();
    boot_stage("orientation");
    orientation_start();
    boot_stage("screenshot");
    esp_iris_rpc_register(0x4744, 30, open_rpc, nullptr);
    esp_iris_rpc_register(0x4744, 43, webcam_mode::test_rpc, nullptr);
    esp_iris_rpc_register(0x4744, 48, touch_script_rpc, nullptr);
    // 47: as the AI key, for timing the voice start from anywhere. Payload 1:
    // past its hold time (opens Swifty when needed, talks); 0: released; 2: a
    // real press (key down, the hold 300 ms later); 3: as a touch (activity;
    // wakes the always-on clock); 4: a click (key down, the click 250 ms later).
    esp_iris_rpc_register(0x4744, 47, [](const esp_iris_rpc_request_t *request, uint8_t *, size_t, size_t *size, void *) {
        *size = 0;
        if (request->payload_size < 1) {
            return ESP_ERR_INVALID_ARG;
        }
        const uint8_t what = request->payload[0];
        if (what == 2 || what == 4) {
            ai_key_down(nullptr, nullptr);
        }
        if (what == 4) {
            vTaskDelay(pdMS_TO_TICKS(250));
            ai_key_clicked(nullptr, nullptr);
            return ESP_OK;
        }
        if (!bsp_display_lock(1000)) {
            return ESP_ERR_TIMEOUT;
        }
        if (what == 3) {
            lv_display_trigger_activity(nullptr);
            lv_async_call([](void *) {
                always_on_wake();
            }, nullptr);
        } else if (what == 2) {
            lv_timer_t *t = lv_timer_create([](lv_timer_t *) {
                swifty_listen_async(reinterpret_cast<void *>(1));
            }, 300, nullptr);
            lv_timer_set_repeat_count(t, 1);
        } else {
            lv_async_call(swifty_listen_async, what ? reinterpret_cast<void *>(1) : nullptr);
        }
        bsp_display_unlock();
        return ESP_OK;
    }, nullptr);
    // 49: the always-on display: its state; payload 01 shows the clock now, 02
    // dims, 00 wakes.
    esp_iris_rpc_register(0x4744, 49, [](const esp_iris_rpc_request_t *request, uint8_t *out, size_t cap, size_t *size, void *) {
        *size = 0;
        if (!bsp_display_lock(1000)) {
            return ESP_ERR_TIMEOUT;
        }
        if (request->payload_size >= 1 && request->payload[0] == 2) {
            lv_async_call([](void *) {
                always_on_dim();
            }, nullptr);
        } else if (request->payload_size >= 1 && request->payload[0]) {
            lv_async_call([](void *) {
                always_on_show();
            }, nullptr);
        } else if (request->payload_size >= 1) {
            lv_async_call([](void *) {
                always_on_wake();
            }, nullptr);
        }
        always_on_report(reinterpret_cast<char *>(out), cap);
        bsp_display_unlock();
        *size = strnlen(reinterpret_cast<char *>(out), cap);
        return ESP_OK;
    }, nullptr);
    // 53: the home screen: its page, editing and layout. Payload 00 resets the
    // layout, 01 then text sets it (launcher_layout.h's form), 02 / 03 start /
    // end editing, 04 shows the hidden apps. Changes run on the LVGL task (it
    // saves the layout): the reply is from before them.
    esp_iris_rpc_register(0x4744, 53, [](const esp_iris_rpc_request_t *request, uint8_t *out, size_t cap, size_t *size, void *) {
        *size = 0;
        if (!bsp_display_lock(1000)) {
            return ESP_ERR_TIMEOUT;
        }
        if (request->payload_size >= 1) {
            const uint8_t op = request->payload[0];
            auto *text = new std::string(op == 1 ? std::string(reinterpret_cast<const char *>(request->payload) + 1,
                                                               request->payload_size - 1) : std::string());
            text->insert(0, 1, char(op));
            lv_async_call([](void *arg) {
                std::unique_ptr<std::string> t(static_cast<std::string *>(arg));
                switch ((*t)[0]) {
                case 0: launcher_ui_set_layout(""); break;
                case 1: launcher_ui_set_layout(t->c_str() + 1); break;
                case 2: launcher_ui_edit(true); break;
                case 3: launcher_ui_edit(false); break;
                case 4: launcher_ui_hidden_apps(true); break;
                case 5: launcher_ui_show_page(6); break;  // Settings
                case 6: wifi_settings_open(); break;      // Settings > Wi-Fi
                default: break;
                }
            }, text);
        }
        *size = cap ? std::min(cap - 1, launcher_ui_layout(reinterpret_cast<char *>(out), cap)) : 0;
        bsp_display_unlock();
        return ESP_OK;
    }, nullptr);
    // 56: the board's Wi-Fi (board_wifi.h). Payload: 0 status, 1 scan, 2 join
    // (ssid NUL password; no password: the saved one), 3 forget (ssid). The
    // reply is JSON; it never carries a password.
    esp_iris_rpc_register(0x4744, 56, [](const esp_iris_rpc_request_t *request, uint8_t *out, size_t cap, size_t *size, void *) {
        *size = 0;
        const uint8_t op = request->payload_size ? request->payload[0] : 0;
        if (op > 3) {
            return ESP_ERR_INVALID_ARG;
        }
        if (op >= 2) {
            auto *args = new std::string(reinterpret_cast<const char *>(request->payload) + 1, request->payload_size - 1);
            args->insert(0, 1, char(op));
            lv_async_call([](void *arg) {
                std::unique_ptr<std::string> a(static_cast<std::string *>(arg));
                const char *ssid = a->c_str() + 1;
                const size_t n = strlen(ssid);
                if ((*a)[0] == 2) {
                    board_wifi_join(ssid, 1 + n + 1 < a->size() ? a->c_str() + 1 + n + 1 : nullptr);
                } else {
                    board_wifi_forget(ssid);
                }
                mbedtls_platform_zeroize(&(*a)[0], a->size());
            }, args);
            return ESP_OK;
        }
        if (!bsp_display_lock(1000)) {
            return ESP_ERR_TIMEOUT;
        }
        if (op == 1) {
            board_wifi_scan();
        }
        static const char *const JOIN[] = {"idle", "joining", "joined", "wrong_password", "not_found", "failed"};
        const BoardWifiStatus s = board_wifi_status();
        std::string joining;
        const BoardWifiJoin join = board_wifi_join_state(&joining);
        JsonDocument doc;
        doc["ssid"] = s.ssid;
        doc["connected"] = s.connected;
        doc["ip"] = s.ip;
        doc["rssi"] = s.rssi;
        doc["saved"] = s.saved;
        doc["vibe"] = s.vibe;
        doc["fallback"] = s.fallback;
        doc["join"] = JOIN[int(join)];
        doc["joining"] = joining;
        doc["scanning"] = board_wifi_scanning();
        JsonArray found = doc["networks"].to<JsonArray>();
        for (const BoardWifiNetwork &n : board_wifi_results()) {
            JsonObject o = found.add<JsonObject>();
            o["ssid"] = n.ssid;
            o["rssi"] = n.rssi;
            o["secure"] = n.secure;
            o["saved"] = n.saved;
        }
        bsp_display_unlock();
        *size = serializeJson(doc, reinterpret_cast<char *>(out), cap);
        return ESP_OK;
    }, nullptr);
    // 45: the LVGL loop and CPU per task during the last webcam session.
    esp_iris_rpc_register(0x4744, 45, webcam_diag::rpc, nullptr);
    // 46: the last webcam JPEG, payload a 32-bit offset (little-endian); 0 bytes at its end.
    esp_iris_rpc_register(0x4744, 46, [](const esp_iris_rpc_request_t *request, uint8_t *out, size_t cap, size_t *size, void *) {
        uint32_t offset = 0;
        if (request->payload_size >= 4) {
            memcpy(&offset, request->payload, 4);
        }
        *size = usb_webcam_last_frame(offset, out, std::min<size_t>(cap, 960));
        return ESP_OK;
    }, nullptr);
    // 44: what the last webcam session saw (read once ESP-Iris is back).
    esp_iris_rpc_register(0x4744, 44, [](const esp_iris_rpc_request_t *, uint8_t *out, size_t cap, size_t *size, void *) {
        usb_webcam_report(reinterpret_cast<char *>(out), cap);
        *size = strnlen(reinterpret_cast<char *>(out), cap);
        return ESP_OK;
    }, nullptr);
    shell_screenshot_register();
    ESP_LOGI(TAG, "ready; corner radius %d px", shell.radius);
    return ESP_OK;
}
