#include "platforms/VxpPower.h"

#if defined(COREMRE_PLATFORM_MRE)
#include "vmsys.h"
#endif

namespace {

#if defined(COREMRE_PLATFORM_MRE)
/* turn_off_mode is the platform's name for "disable power saving", i.e. keep the
 * backlight lit. The return code is ignored on purpose: a handset that refuses
 * the request (some firmware only honours it in the foreground) must not wedge
 * the state machine, and the next event would resend anyway. */
void mre_set_mode(int keep_on) {
    (void)vm_switch_power_saving_mode(keep_on ? turn_off_mode : turn_on_mode);
}

unsigned int mre_get_ms(void) {
    return (unsigned int)vm_get_tick_count();
}
#else
void host_set_mode(int keep_on) {
    (void)keep_on;
}

unsigned int host_get_ms(void) {
    return 0u;
}
#endif

VxpePowerSetModeFn g_set_mode;
VxpePowerGetMsFn g_get_ms;
VxpePowerPrefChangedFn g_pref_changed;
void* g_pref_user;

int g_pref_keep_on = 1;
int g_foreground = 0;
int g_applied = VXPE_POWER_APPLIED_UNKNOWN;
unsigned int g_last_input_ms = 0;
unsigned int g_idle_limit_ms = 0;

int want_keep(unsigned int now_ms) {
    if (!g_pref_keep_on || !g_foreground) {
        return 0;
    }
    if (g_idle_limit_ms == 0) {
        return 1;
    }
    /* Unsigned subtraction, so the 32-bit millisecond clock wrapping after ~49
     * days does not look like a 4-billion-ms idle gap. */
    return (unsigned int)(now_ms - g_last_input_ms) < g_idle_limit_ms;
}

void apply(unsigned int now_ms) {
    const int want = want_keep(now_ms);
    if (want == g_applied) {
        return;
    }
    g_applied = want;
    g_set_mode(want);
}

void use_default_hooks() {
#if defined(COREMRE_PLATFORM_MRE)
    g_set_mode = mre_set_mode;
    g_get_ms = mre_get_ms;
#else
    g_set_mode = host_set_mode;
    g_get_ms = host_get_ms;
#endif
}

} // namespace

extern "C" {

void vxpe_power_init(int default_keep_on, unsigned int idle_limit_ms) {
    if (g_set_mode == nullptr || g_get_ms == nullptr) {
        use_default_hooks();
    }
    g_pref_keep_on = default_keep_on ? 1 : 0;
    g_idle_limit_ms = idle_limit_ms;
    g_foreground = 0;
    g_applied = VXPE_POWER_APPLIED_UNKNOWN;
    g_last_input_ms = g_get_ms();
}

void vxpe_power_set_hooks(VxpePowerSetModeFn set_mode, VxpePowerGetMsFn get_ms) {
    if (set_mode != nullptr && get_ms != nullptr) {
        g_set_mode = set_mode;
        g_get_ms = get_ms;
    } else {
        use_default_hooks();
    }
}

void vxpe_power_set_pref_callback(VxpePowerPrefChangedFn callback, void* user) {
    g_pref_changed = callback;
    g_pref_user = user;
}

void vxpe_power_set_keep_on(int keep_on) {
    const int value = keep_on ? 1 : 0;
    const unsigned int now = g_get_ms();
    if (value == g_pref_keep_on) {
        apply(now);
        return;
    }
    g_pref_keep_on = value;
    if (g_pref_changed != nullptr) {
        g_pref_changed(g_pref_user, value);
    }
    apply(now);
}

int vxpe_power_get_keep_on(void) {
    return g_pref_keep_on;
}

void vxpe_power_on_sysevt(int vm_msg) {
    const unsigned int now = g_get_ms();
    switch (vm_msg) {
    case VXPE_POWER_MSG_CREATE:
    case VXPE_POWER_MSG_ACTIVE:
        g_foreground = 1;
        g_last_input_ms = now;
        /* The platform may have restored its own default while the app was in
         * the background, so the first decision after activation is resent even
         * when it equals the previous one. */
        g_applied = VXPE_POWER_APPLIED_UNKNOWN;
        apply(now);
        break;
    case VXPE_POWER_MSG_INACTIVE:
    case VXPE_POWER_MSG_QUIT:
        g_foreground = 0;
        apply(now);
        break;
    default:
        break;
    }
}

void vxpe_power_notify_input(void) {
    const unsigned int now = g_get_ms();
    g_last_input_ms = now;
    apply(now);
}

void vxpe_power_tick(unsigned int now_ms) {
    if (g_idle_limit_ms == 0 || !g_foreground || !g_pref_keep_on) {
        return;
    }
    if ((unsigned int)(now_ms - g_last_input_ms) >= g_idle_limit_ms) {
        apply(now_ms);
    }
}

int vxpe_power_is_keeping_on(void) {
    return g_applied == VXPE_POWER_APPLIED_ON;
}

void vxpe_power_get_state(VxpePowerState* out) {
    if (out == nullptr) {
        return;
    }
    out->pref_keep_on = g_pref_keep_on;
    out->foreground = g_foreground;
    out->applied = g_applied;
    out->last_input_ms = g_last_input_ms;
    out->idle_limit_ms = g_idle_limit_ms;
}

} // extern "C"
