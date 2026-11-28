// SPDX-License-Identifier: Apache-2.0
// The one place a machine action (restart, shut down or start a machine
// through the collector's machine control) is allowed or refused, as
// shortcuts_policy.cpp is for shortcuts. Glimdock asks before it shows its
// power buttons (target and action null) and again just before it sends;
// Swifty's restart_machine asks the same. The collector then checks this
// board's key, its allow-list and its own extra confirmation.
//
// Only full mode may: an elevated profile signed in, the "Restart or power
// machines" capability ticked, and Glimdock fully open to it. Without profiles
// the board has no full mode, so it offers no machine actions at all.
#include "machine_policy.h"

#include <string.h>

#include "launcher_apps.h"
#include "profiles.h"

namespace {
bool refuse(char *why, size_t capacity, const char *text)
{
    if (why && capacity) {
        strlcpy(why, text, capacity);
    }
    return false;
}
}  // namespace

bool machine_action_allowed(const char *target, const char *action, char *why, size_t capacity)
{
    (void)target;  // every allowed machine is the collector's choice
    if (action && strcmp(action, "restart") && strcmp(action, "shutdown") && strcmp(action, "start")) {
        return refuse(why, capacity, "That is not a machine action");
    }
    if (!profiles_configured()) {
        return refuse(why, capacity, "Machine actions need full mode: set up profiles with a face and a PIN");
    }
    if (!profiles_elevated()) {
        return refuse(why, capacity, "Machine actions need full mode: sign in to it first");
    }
    if (!profiles_can(PROFILE_CAP_MACHINE_ACTIONS)) {
        return refuse(why, capacity, "Restarting machines is not allowed for this profile");
    }
    if (profiles_app_access(ShellApp::Glimdock) != PROFILE_ACCESS_FULL) {
        return refuse(why, capacity, "Glimdock is read-only for this profile");
    }
    return true;
}
