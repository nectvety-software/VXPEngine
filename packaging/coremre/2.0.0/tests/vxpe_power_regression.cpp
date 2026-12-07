/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * Regression gate for VxpPower - the foreground/keep-on state machine around
 * vm_switch_power_saving_mode.
 *
 * The platform call is replaced by a recording fake, so the gate checks the
 * exact sequence a real handset would see: one call per *changed* decision, no
 * call from init, an unconditional restore on INACTIVE/QUIT, a forced resend on
 * ACTIVE (the phone may have restored its own default while backgrounded), and
 * the idle release with its input re-arm.
 *
 * The clock is a plain unsigned counter handed to the module through the hook or
 * the tick parameter, which is what makes the wrap-around case testable: a
 * 32-bit millisecond clock rolls over after ~49 days and a naive `now -
 * last_input` comparison would release the screen for a moment every time.
 */
#include "platforms/VxpPower.h"

#include <cstdio>

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    if (ok) {
        return;
    }
    ++g_failures;
    std::printf("FAIL: %s\n", what);
    std::fflush(stdout);
}

int g_calls = 0;
int g_last_keep = -1;
unsigned int g_now = 0;

void fake_set_mode(int keep_on) {
    ++g_calls;
    g_last_keep = keep_on ? 1 : 0;
}

unsigned int fake_get_ms(void) {
    return g_now;
}

int g_pref_calls = 0;
int g_pref_last = -1;
int g_pref_user_ok = 0;
void fake_pref_changed(void* user, int keep_on) {
    ++g_pref_calls;
    g_pref_last = keep_on;
    g_pref_user_ok = (user == reinterpret_cast<void*>(static_cast<unsigned long long>(0x1234)));
}

void reset_world() {
    g_calls = 0;
    g_last_keep = -1;
    g_now = 0;
    g_pref_calls = 0;
    g_pref_last = -1;
    g_pref_user_ok = 0;
    vxpe_power_set_hooks(fake_set_mode, fake_get_ms);
    vxpe_power_set_pref_callback(nullptr, nullptr);
}

/* The whole reason the module exists: CREATE lights up, INACTIVE gives the
 * screen back, ACTIVE lights up again, QUIT gives it back even though the
 * player's preference is still "on". */
void test_lifecycle() {
    reset_world();
    vxpe_power_set_pref_callback(fake_pref_changed, reinterpret_cast<void*>(static_cast<unsigned long long>(0x1234)));
    vxpe_power_init(1, 0);
    check(g_calls == 0, "init sends nothing before the app is foreground");
    check(!vxpe_power_is_keeping_on(), "nothing is applied before CREATE");

    g_now = 100;
    vxpe_power_on_sysevt(VXPE_POWER_MSG_CREATE);
    check(g_calls == 1 && g_last_keep == 1, "CREATE applies keep-on once");
    check(vxpe_power_is_keeping_on(), "CREATE leaves the display kept on");

    g_now = 200;
    vxpe_power_on_sysevt(VXPE_POWER_MSG_ACTIVE);
    check(g_calls == 2 && g_last_keep == 1,
          "ACTIVE resends keep-on even though it matches the last applied value");

    g_now = 300;
    vxpe_power_on_sysevt(VXPE_POWER_MSG_INACTIVE);
    check(g_calls == 3 && g_last_keep == 0, "INACTIVE restores turn_on_mode");
    check(!vxpe_power_is_keeping_on(), "INACTIVE is not keep-on");

    g_now = 400;
    vxpe_power_on_sysevt(VXPE_POWER_MSG_ACTIVE);
    check(g_calls == 4 && g_last_keep == 1, "ACTIVE after INACTIVE keeps the screen on again");

    g_now = 500;
    vxpe_power_on_sysevt(VXPE_POWER_MSG_QUIT);
    check(g_calls == 5 && g_last_keep == 0, "QUIT always ends at turn_on_mode");
    check(!vxpe_power_is_keeping_on(), "QUIT leaves nothing applied");

    VxpePowerState state;
    vxpe_power_get_state(&state);
    check(state.pref_keep_on == 1, "the player's preference survives QUIT");
    check(state.foreground == 0, "foreground is clear after QUIT");
    check(state.applied == VXPE_POWER_APPLIED_OFF, "applied records the restore");
}

/* The platform round trip is expensive and, on some firmware, changes the
 * backlight immediately; a repeated input or tick must not reach it. */
void test_no_redundant_calls() {
    reset_world();
    vxpe_power_init(1, 0);
    vxpe_power_on_sysevt(VXPE_POWER_MSG_CREATE);
    check(g_calls == 1, "baseline CREATE call");

    for (int i = 0; i < 10; ++i) {
        ++g_now;
        vxpe_power_notify_input();
        vxpe_power_tick(g_now);
        vxpe_power_set_keep_on(1);
    }
    check(g_calls == 1, "input, tick and an unchanged setting add no platform calls");

    vxpe_power_on_sysevt(VXPE_POWER_MSG_INACTIVE);
    vxpe_power_on_sysevt(VXPE_POWER_MSG_INACTIVE);
    check(g_calls == 2, "a second INACTIVE is a no-op");

    vxpe_power_on_sysevt(VXPE_POWER_MSG_QUIT);
    check(g_calls == 2, "QUIT while already restored is a no-op");
}

void test_preference_toggle() {
    reset_world();
    vxpe_power_set_pref_callback(fake_pref_changed, reinterpret_cast<void*>(static_cast<unsigned long long>(0x1234)));
    vxpe_power_init(1, 0);
    g_now = 10;
    vxpe_power_on_sysevt(VXPE_POWER_MSG_CREATE);
    check(g_calls == 1 && g_last_keep == 1, "baseline keep-on");

    vxpe_power_set_keep_on(0);
    check(g_calls == 2 && g_last_keep == 0, "turning the setting off releases immediately");
    check(g_pref_calls == 1 && g_pref_last == 0 && g_pref_user_ok,
          "the save callback fires once with the new value and the user pointer");
    check(vxpe_power_get_keep_on() == 0, "the setting reads back off");

    vxpe_power_set_keep_on(0);
    check(g_calls == 2 && g_pref_calls == 1, "setting the same value changes nothing");

    vxpe_power_set_keep_on(1);
    check(g_calls == 3 && g_last_keep == 1, "turning the setting back on re-applies keep-on");
    check(g_pref_calls == 2 && g_pref_last == 1, "the save callback fires for the new value");
}

void test_idle_release_and_rearm() {
    reset_world();
    vxpe_power_init(1, 1000);
    g_now = 0;
    vxpe_power_on_sysevt(VXPE_POWER_MSG_CREATE);
    check(g_calls == 1 && g_last_keep == 1, "idle test baseline");

    vxpe_power_tick(999);
    check(g_calls == 1, "just under the limit keeps the screen on");

    vxpe_power_tick(1000);
    check(g_calls == 2 && g_last_keep == 0, "reaching the limit releases the screen once");

    vxpe_power_tick(5000);
    check(g_calls == 2, "staying idle does not resend the release");

    g_now = 1200;
    vxpe_power_notify_input();
    check(g_calls == 3 && g_last_keep == 1, "input takes the screen back immediately");

    vxpe_power_tick(2199);
    check(g_calls == 3, "the idle window restarts from the last input");

    vxpe_power_tick(2200);
    check(g_calls == 4 && g_last_keep == 0, "the restarted window releases again");

    g_now = 2300;
    vxpe_power_notify_input();
    check(g_calls == 5 && g_last_keep == 1,
          "input after a release re-arms the idle window");
    vxpe_power_tick(2399);
    check(g_calls == 5, "the re-armed window still counts from the input");
    vxpe_power_tick(3300);
    check(g_calls == 6 && g_last_keep == 0, "the re-armed window releases at its own deadline");
}

void test_idle_disabled() {
    reset_world();
    vxpe_power_init(1, 0);
    vxpe_power_on_sysevt(VXPE_POWER_MSG_CREATE);
    vxpe_power_tick(0xFFFFFFFFu);
    check(g_calls == 1 && g_last_keep == 1, "idle_limit 0 never releases");

    vxpe_power_set_keep_on(0);
    vxpe_power_tick(0xFFFFFFFFu);
    check(g_calls == 2 && g_last_keep == 0, "a disabled setting wins over the idle timer");
}

void test_clock_wrap() {
    reset_world();
    vxpe_power_init(1, 1000);
    g_now = 0xFFFFFF00u;
    vxpe_power_on_sysevt(VXPE_POWER_MSG_CREATE);
    check(g_calls == 1, "wrap baseline");

    vxpe_power_tick(0x00000100u);
    check(g_calls == 1, "the wrapped elapsed time is 512 ms, still under the limit");

    vxpe_power_tick(0x00000200u);
    check(g_calls == 1, "the wrapped elapsed time is 768 ms, still under the limit");

    vxpe_power_tick(0x00000300u);
    check(g_calls == 2 && g_last_keep == 0,
          "the wrapped elapsed time is 1024 ms and the screen is released");
}

/* A player can clear the setting while backgrounded; it must not light the
 * screen until the app is foreground again. */
void test_setting_while_backgrounded() {
    reset_world();
    vxpe_power_init(1, 0);
    vxpe_power_on_sysevt(VXPE_POWER_MSG_CREATE);
    vxpe_power_on_sysevt(VXPE_POWER_MSG_INACTIVE);
    check(g_calls == 2 && g_last_keep == 0, "backgrounded baseline");

    vxpe_power_set_keep_on(0);
    check(g_calls == 2, "a setting change in the background sends nothing");
    vxpe_power_set_keep_on(1);
    check(g_calls == 2, "turning it back on in the background still sends nothing");

    vxpe_power_on_sysevt(VXPE_POWER_MSG_ACTIVE);
    check(g_calls == 3 && g_last_keep == 1, "ACTIVE applies the stored choice");
}

/* Re-init is what the template does on ACTIVE-after-INACTIVE because start() is
 * shared with CREATE. It must not pretend a foreground app is backgrounded. */
void test_reinit_is_clean() {
    reset_world();
    vxpe_power_init(0, 0);
    check(!vxpe_power_get_keep_on(), "init stores a default of off");
    g_now = 50;
    vxpe_power_on_sysevt(VXPE_POWER_MSG_CREATE);
    check(g_calls == 1 && g_last_keep == 0,
          "a default-off preference explicitly restores turn_on_mode on CREATE");

    vxpe_power_init(1, 0);
    vxpe_power_on_sysevt(VXPE_POWER_MSG_CREATE);
    check(g_calls == 2 && g_last_keep == 1,
          "re-init then CREATE applies the new preference once");
}

} /* namespace */

int main() {
    test_lifecycle();
    test_no_redundant_calls();
    test_preference_toggle();
    test_idle_release_and_rearm();
    test_idle_disabled();
    test_clock_wrap();
    test_setting_while_backgrounded();
    test_reinit_is_clean();
    if (g_failures == 0) {
        std::printf("PASS_ALL vxpe_power_regression\n");
        return 0;
    }
    std::printf("FAILURES %d\n", g_failures);
    return 1;
}
