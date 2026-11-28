// SPDX-License-Identifier: Apache-2.0
// Who may restart, shut down or start machines (machine_policy.cpp): full
// mode only. Safe from any task (profiles' snapshot). action: "restart",
// "shutdown", "start", or null to ask whether any is allowed; on a refusal,
// why gets the reason.
#pragma once

#include <stddef.h>

bool machine_action_allowed(const char *target, const char *action, char *why, size_t capacity);
