/*
 * C99 gate for VxpPower.
 *
 * A game generated from template_blank is C, not C++, so the header has to parse
 * as C, the event constants have to be plain macros, and the hook typedefs have
 * to accept ordinary static functions. The test drives the same lifecycle as the
 * C++ regression and additionally pins VXPE_POWER_MSG_* to the VM_MSG_* values
 * the template feeds in raw: if the mirror ever drifts, the template would send
 * CREATE as an unknown message and the screen would simply never be kept on.
 */
#include "platforms/VxpPower.h"

#include <stdio.h>

static int g_failures = 0;
static int g_calls = 0;
static int g_last_keep = -1;
static unsigned int g_now = 0;

static void set_mode(int keep_on) {
    ++g_calls;
    g_last_keep = keep_on ? 1 : 0;
}

static unsigned int get_ms(void) {
    return g_now;
}

static void expect(int ok, const char* what) {
    if (!ok) {
        ++g_failures;
        printf("FAIL: %s\n", what);
    }
}

static void reset(void) {
    g_calls = 0;
    g_last_keep = -1;
    g_now = 0;
    vxpe_power_set_hooks(set_mode, get_ms);
    vxpe_power_set_pref_callback(NULL, NULL);
}

int main(void) {
    expect(VXPE_POWER_MSG_ACTIVE == 2, "ACTIVE mirrors VM_MSG_ACTIVE");
    expect(VXPE_POWER_MSG_INACTIVE == 3, "INACTIVE mirrors VM_MSG_INACTIVE");
    expect(VXPE_POWER_MSG_CREATE == 4, "CREATE mirrors VM_MSG_CREATE");
    expect(VXPE_POWER_MSG_QUIT == 5, "QUIT mirrors VM_MSG_QUIT");

    reset();
    vxpe_power_init(1, 0u);
    expect(g_calls == 0, "init sends nothing");
    expect(vxpe_power_get_keep_on() == 1, "init stores the default preference");
    vxpe_power_get_state(NULL); /* must be inert */

    g_now = 10u;
    vxpe_power_on_sysevt(VXPE_POWER_MSG_CREATE);
    expect(g_calls == 1 && g_last_keep == 1, "CREATE applies keep-on");
    expect(vxpe_power_is_keeping_on() == 1, "state reports keep-on");

    g_now = 20u;
    vxpe_power_on_sysevt(VXPE_POWER_MSG_INACTIVE);
    expect(g_calls == 2 && g_last_keep == 0, "INACTIVE restores turn_on_mode");

    g_now = 30u;
    vxpe_power_on_sysevt(VXPE_POWER_MSG_ACTIVE);
    expect(g_calls == 3 && g_last_keep == 1, "ACTIVE re-applies keep-on");

    g_now = 40u;
    vxpe_power_on_sysevt(VXPE_POWER_MSG_QUIT);
    expect(g_calls == 4 && g_last_keep == 0, "QUIT restores turn_on_mode");

    reset();
    vxpe_power_init(1, 500u);
    vxpe_power_on_sysevt(VXPE_POWER_MSG_CREATE);
    vxpe_power_tick(499u);
    expect(g_calls == 1, "under the idle limit nothing is sent");
    vxpe_power_tick(500u);
    expect(g_calls == 2 && g_last_keep == 0, "the idle limit releases the screen");

    if (g_failures == 0) {
        printf("PASS_ALL vxpe_power_c_api\n");
        return 0;
    }
    printf("FAILURES %d\n", g_failures);
    return 1;
}
