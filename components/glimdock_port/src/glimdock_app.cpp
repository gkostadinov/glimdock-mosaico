// SPDX-License-Identifier: Apache-2.0
// Glimdock as one application of the ESP-Mosaico shell: the Mosaico UI
// (glim_ui.cpp) over the desk firmware's data layer (network.cpp).
#include "glimdock_app.h"

#include <string.h>

#include "Preferences.h"
#include "glim_ui.h"
#include "machine_control.h"
#include "pairing_policy.h"
#include "mbedtls/platform_util.h"

void glimdock_summary_mark_started();

namespace {
char platform_ssid[33];
char platform_password[65];
bool started = false;
}  // namespace

const char *homelabPlatformSsid()
{
    return platform_ssid;
}
const char *homelabPlatformPassword()
{
    return platform_password;
}

extern "C" void glimdock_app_set_platform_wifi(const char *ssid, const char *password)
{
    strlcpy(platform_ssid, ssid ? ssid : "", sizeof(platform_ssid));
    mbedtls_platform_zeroize(platform_password, sizeof(platform_password));
    strlcpy(platform_password, password ? password : "", sizeof(platform_password));
}

extern "C" void glimdock_app_start(lv_obj_t *screen)
{
    if (started) {
        return;
    }
    started = true;
    glim_ui_start(screen);
    glimdock_summary_mark_started();
}

extern "C" bool glimdock_app_started(void)
{
    return started;
}

extern "C" void glimdock_app_open(lv_obj_t *screen)
{
    glimdock_app_start(screen);
    glim_ui_set_active(true);
}

extern "C" void glimdock_app_select(int page)
{
    glim_ui_select(page);
}

extern "C" void glimdock_app_set_active(bool value)
{
    glim_ui_set_active(value && started);
}

extern "C" void glimdock_app_note_touch(bool) {}

extern "C" void glimdock_app_set_access(bool read_only, bool collector_changes)
{
    glim_ui_set_access(read_only, collector_changes);
}
extern "C" void glimdock_app_set_machine_policy(glimdock_machine_policy_t policy)
{
    glim_ui_set_machine_policy(policy);
}
extern "C" void glimdock_app_machines(char *out, size_t capacity)
{
    if (!started) {
        strlcpy(out, "Glimdock is not running.", capacity);
        return;
    }
    glim_ui_machines(out, capacity);
}
extern "C" const char *glimdock_app_ask_machine(const char *machine, const char *action)
{
    return started ? glim_ui_ask_machine(machine ? machine : "", action ? action : "") : "Glimdock is not running";
}

namespace {
String saved(Preferences &p, const char *key)
{
    return p.isKey(key) ? p.getString(key, "") : String();
}
void wipe(String &s)
{
    if (s.length()) {
        mbedtls_platform_zeroize(const_cast<char *>(s.c_str()), s.length());
    }
    s = "";
}
}  // namespace

extern "C" const char *glimdock_app_store_connection(const glimdock_connection_t *c)
{
    if (!c) {
        return "no settings";
    }
    Preferences p;
    if (!p.begin("homelab", false)) {
        return "storage unavailable";
    }
    String ssid = saved(p, "ssid"), password = saved(p, "password"), endpoint = saved(p, "endpoint"), token = saved(p, "token"),
           setup = saved(p, "setup"), ca = saved(p, "ca");
    const String old_ssid = ssid;
    if (c->ssid) {
        ssid = c->ssid;
    }
    if (ssid.isEmpty()) {
        ssid = platform_ssid;    // Vibe Mode's network
    }
    if (c->password) {
        password = c->password;
    } else if (ssid != old_ssid) {
        password = ssid == platform_ssid ? String(platform_password) : String();
    }
    if (c->endpoint) {
        endpoint = c->endpoint;
    }
    if (c->token) {
        token = c->token;
    }
    if (c->setup_token) {
        setup = c->setup_token;
    }
    if (c->ca) {
        ca = c->ca;
    }
    ssid.trim(), endpoint.trim(), token.trim(), setup.trim();
    const glimdock::PairingSettings check{ssid.c_str(), password.c_str(), endpoint.c_str(), token.c_str(), setup.c_str(), ca.c_str()};
    const char *error = nullptr;
    if (ssid.isEmpty()) {
        error = "no Wi-Fi network: set glimdock.ssid or Wi-Fi in Vibe Mode";
    } else if (!glimdock::collectorEndpointValid(endpoint.c_str())) {
        error = "glimdock.endpoint must be an http:// or https:// collector URL";
    } else if (token.isEmpty()) {
        error = "glimdock.token (the display token) is required";
    } else if (endpoint.startsWith("https://") && ca.indexOf("-----BEGIN CERTIFICATE-----") < 0) {
        error = "an https:// endpoint needs glimdock.ca";
    } else if (!glimdock::pairingSettingsValid(check)) {
        error = "the Glimdock settings are out of range (lengths or line breaks)";
    }
    if (!error) {
        // As saveSettings: everything else first, the network last, so a
        // half-written set is never loaded.
        p.putString("password", password);
        p.putString("endpoint", endpoint);
        p.putString("token", token);
        p.putString("setup", setup);
        p.putString("ca", ca);
        p.putString("ssid", ssid);
        if (p.getString("ssid", "") != ssid || p.getString("token", "") != token || p.getString("endpoint", "") != endpoint) {
            error = "storage write failed";
        }
    }
    p.end();
    wipe(password), wipe(token), wipe(setup);
    return error;
}

extern "C" void glimdock_app_connection_info(glimdock_connection_info_t *out)
{
    memset(out, 0, sizeof(*out));
    Preferences p;
    if (!p.begin("homelab", true)) {
        return;
    }
    strlcpy(out->ssid, saved(p, "ssid").c_str(), sizeof(out->ssid));
    strlcpy(out->endpoint, saved(p, "endpoint").c_str(), sizeof(out->endpoint));
    out->password = p.isKey("password") && !p.getString("password", "").isEmpty();
    out->token = p.isKey("token") && !p.getString("token", "").isEmpty();
    out->setup_token = p.isKey("setup") && !p.getString("setup", "").isEmpty();
    out->ca = p.isKey("ca") && !p.getString("ca", "").isEmpty();
    strlcpy(out->control_device, saved(p, "ctl_dev").c_str(), sizeof(out->control_device));
    out->control_key = p.isKey("ctl_key") && control::validKeyHex(p.getString("ctl_key", "").c_str());
    p.end();
}
extern "C" const char *glimdock_app_store_control(const char *device, const char *key)
{
    const bool forget = (!device || !*device) && (!key || !*key);
    if (!forget && !control::validDevice(device)) {
        return "glimdock.control_device must be 1-32 lowercase letters, digits, '.', '_' or '-'";
    }
    if (!forget && !control::validKeyHex(key)) {
        return "glimdock.control_key must be the 64 hex digits of the collector's device key";
    }
    Preferences p;
    if (!p.begin("homelab", false)) {
        return "storage unavailable";
    }
    const char *error = nullptr;
    if (forget) {
        p.remove("ctl_key");
        p.remove("ctl_dev");
    } else {
        p.putString("ctl_dev", device);
        p.putString("ctl_key", key);
        String check = p.getString("ctl_key", "");
        if (p.getString("ctl_dev", "") != device || check != key) {
            error = "storage write failed";
        }
        wipe(check);
    }
    p.end();
    requestControlTargets();  // the list for the new identity (or none)
    return error;
}
