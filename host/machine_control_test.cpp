// SPDX-License-Identifier: Apache-2.0
// Host tests of Glimdock's machine control model (machine_control.h): the
// message the board signs (byte for byte what the collector verifies, see
// collector-rs/tests/control_contract.rs in Glimdock), ids and keys, and the
// targets answer. Built by host/CMakeLists.txt as machine-control-test, or:
//   c++ -std=c++17 -Ithird_party/glimdock/firmware/src -Imanaged_components/bblanchon__arduinojson/src \
//       -DARDUINOJSON_ENABLE_ARDUINO_STRING=0 host/machine_control_test.cpp -o build-host/machine-control-test
#include <stdio.h>
#include <string.h>

#include "machine_control.h"

namespace {
int failures = 0;
#define CHECK(x)                                                         \
    do {                                                                 \
        if (!(x)) {                                                      \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #x); \
            ++failures;                                                  \
        }                                                                \
    } while (0)

const char *CHALLENGE = "0123456789abcdef0123456789abcdef";  // pragma: allowlist secret (a made-up challenge)

void signing_message_matches_the_collector()
{
    char out[200];
    CHECK(control::signingMessage(out, sizeof(out), "desk", "a-vm-105", control::RESTART, CHALLENGE, false));
    CHECK(!strcmp(out, "glimdock-control/1\ndesk\na-vm-105\nrestart\n0123456789abcdef0123456789abcdef\n0"));
    CHECK(control::signingMessage(out, sizeof(out), "desk", "a-node", control::SHUTDOWN, CHALLENGE, true));
    CHECK(!strcmp(out, "glimdock-control/1\ndesk\na-node\nshutdown\n0123456789abcdef0123456789abcdef\n1"));
    // Anything that could change the message's shape is refused.
    CHECK(!control::signingMessage(out, sizeof(out), "Desk", "a-vm-105", control::RESTART, CHALLENGE, false));
    CHECK(!control::signingMessage(out, sizeof(out), "desk", "a\nb", control::RESTART, CHALLENGE, false));
    CHECK(!control::signingMessage(out, sizeof(out), "desk", "a-vm-105", 3, CHALLENGE, false));
    CHECK(!control::signingMessage(out, sizeof(out), "desk", "a-vm-105", control::START, "short", false));
    CHECK(!control::signingMessage(out, 20, "desk", "a-vm-105", control::START, CHALLENGE, false));
}

void ids_keys_and_actions()
{
    CHECK(control::validDevice("desk-1.a_b"));
    CHECK(!control::validDevice("-desk"));
    CHECK(!control::validDevice("Desk"));
    CHECK(!control::validDevice("this-device-name-is-far-too-long-x"));
    CHECK(control::validId("remote:pve-n1/x") == false);
    CHECK(control::validId("a-vm-105"));
    CHECK(control::validKeyHex("00112233445566778899aabbccddeeff00112233445566778899AABBCCDDEEFF"));
    CHECK(!control::validKeyHex("00112233"));
    CHECK(!control::validKeyHex("g0112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"));
    uint8_t key[32];
    CHECK(control::keyBytes("00112233445566778899aabbccddeeff00112233445566778899AABBCCDDEEFF", key));
    CHECK(key[0] == 0x00 && key[1] == 0x11 && key[15] == 0xff && key[31] == 0xff);
    char hex[65];
    control::hex(key, 32, hex);
    CHECK(!strcmp(hex, "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"));
    for (uint8_t a : {
                control::RESTART, control::SHUTDOWN, control::START
            }) {
        CHECK(control::actionBit(control::actionKey(a)) == a);
    }
    CHECK(control::actionBit("stop") == 0);
    CHECK(control::actionBit(nullptr) == 0);
}

const char *TARGETS = R"({"schema":"glimdock-control/1","device":"desk","challenge_ttl_s":60,"targets":[
  {"id":"b-vm-105","name":"Lab VM","system":"remote:pve-b","kind":"vm","vmid":105,"node":"pve-b","actions":["restart","shutdown","start"],"protected":false},
  {"id":"a-ct-110","name":"DNS","system":"remote:pve-a","kind":"lxc","vmid":110,"node":"pve-a","actions":["restart"],"protected":true},
  {"id":"a-node","name":"Node A","system":"remote:pve-a","kind":"node","vmid":null,"node":"pve-a","actions":["restart"],"protected":true}]})";

bool parse(const char *json, control::Model &m, const char *device = "desk")
{
    JsonDocument doc;
    return !deserializeJson(doc, json) && control::parseTargets(doc, m, device);
}

void targets_answer()
{
    static control::Model m;
    CHECK(parse(TARGETS, m));
    CHECK(m.valid && m.count == 3);
    const control::Target *vm = control::findGuest(m, "remote:pve-b", "vm", 105);
    CHECK(vm && !strcmp(vm->id, "b-vm-105") && vm->actions == (control::RESTART | control::SHUTDOWN | control::START));
    CHECK(vm && !vm->guarded);
    CHECK(!control::findGuest(m, "remote:pve-b", "lxc", 105));  // the type matters
    CHECK(!control::findGuest(m, "remote:pve-a", "vm", 105));   // and the system
    const control::Target *ct = control::findGuest(m, "remote:pve-a", "lxc", 110);
    CHECK(ct && ct->guarded && ct->actions == control::RESTART);
    const control::Target *node = control::findNode(m, "remote:pve-a");
    CHECK(node && node->guarded && node->vmid == 0);
    CHECK(!control::findNode(m, "remote:pve-b"));
    CHECK(control::findId(m, "a-node") == node);
    // Another device's answer, another schema or a malformed target: nothing.
    CHECK(!parse(TARGETS, m, "hall") && !m.valid && m.count == 0);
    CHECK(!parse(R"({"schema":"glimdock-control/2","device":"desk","targets":[]})", m));
    CHECK(!parse(R"({"schema":"glimdock-control/1","device":"desk","targets":[{"id":"x","name":"X","system":"s:x","kind":"disk","node":"n","actions":["restart"]}]})", m));
    CHECK(!parse(R"({"schema":"glimdock-control/1","device":"desk","targets":[{"id":"x","name":"X","system":"s:x","kind":"vm","node":"n","actions":["restart"]}]})", m));
    // Unknown actions are dropped; a target left with none is not shown.
    CHECK(parse(R"({"schema":"glimdock-control/1","device":"desk","targets":[{"id":"x","name":"X","system":"s:x","kind":"vm","vmid":120,"node":"n","actions":["stop"]}]})", m));
    CHECK(m.valid && m.count == 0);
    CHECK(parse(R"({"schema":"glimdock-control/1","device":"desk","targets":[]})", m) && m.valid);
}

void status_words()
{
    CHECK(strstr(control::statusText(404), "not set up"));
    CHECK(strstr(control::statusText(0), "did not answer"));
    CHECK(strlen(control::statusText(999)) > 0);
}
}  // namespace

int main()
{
    signing_message_matches_the_collector();
    ids_keys_and_actions();
    targets_answer();
    status_words();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("machine control: all checks passed");
    return 0;
}
