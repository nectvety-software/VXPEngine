/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpPower: keep the handset backlight on while the app is playing, and give it
 * back to the platform the moment the app leaves the foreground.
 *
 * MRE exposes one raw call, vm_switch_power_saving_mode(turn_on_mode |
 * turn_off_mode) in vmsys.h. Its contract has three traps that every game gets
 * wrong the same way:
 *
 *   - turn_off_mode only works while the app owns the foreground, and the
 *     platform expects turn_on_mode again on INACTIVE/QUIT. A game that returns
 *     to the launcher without restoring it leaves the phone with the display
 *     timer disabled, so the screen stays lit until the battery dies.
 *   - the call is a system round trip, so it must not run per frame; only a
 *     changed decision may reach the platform.
 *   - after INACTIVE the platform may have moved the mode on its own, so the
 *     first decision after ACTIVE has to be sent again even when it matches the
 *     one this module sent before.
 *
 * The module owns that state machine. It is C99, allocation-free, exception-free
 * and has no writable data beyond one static instance. The MRE calls are behind
 * two function pointers so the host regression can drive the whole event
 * sequence - including the idle release - with a fake clock and no handset.
 *
 * Event codes mirror vmsys.h VM_MSG_* so a game passes its raw sysevt message:
 *
 *   VM_MSG_ACTIVE = 2, VM_MSG_INACTIVE = 3, VM_MSG_CREATE = 4, VM_MSG_QUIT = 5
 *
 * Call order that matters: send the INACTIVE/QUIT event to this module before
 * deleting layers or timers, otherwise the phone can be left in keep-on mode.
 *
 * Persistence is deliberately not done here: a game already owns a save blob,
 * and one more hidden file per module is not something a 2 MB VXP should pay
 * for. vxpe_power_set_pref_callback() reports the player's decision so the game
 * can store it next to the rest of its settings.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* These equal the VM_MSG_* values in vmsys.h; kept here so the header is usable
 * from a host test without the MRE SDK. */
#define VXPE_POWER_MSG_ACTIVE 2
#define VXPE_POWER_MSG_INACTIVE 3
#define VXPE_POWER_MSG_CREATE 4
#define VXPE_POWER_MSG_QUIT 5

/* Value of VxpePowerState.applied. */
#define VXPE_POWER_APPLIED_UNKNOWN (-1)
#define VXPE_POWER_APPLIED_OFF 0
#define VXPE_POWER_APPLIED_ON 1

/* keep_on is 1 to request turn_off_mode (display stays lit) and 0 to request
 * turn_on_mode (the platform's normal display timeout). */
typedef void (*VxpePowerSetModeFn)(int keep_on);
typedef unsigned int (*VxpePowerGetMsFn)(void);
typedef void (*VxpePowerPrefChangedFn)(void* user, int keep_on);

typedef struct VxpePowerState {
    int pref_keep_on;        /* the player's choice, default on */
    int foreground;          /* 1 between CREATE/ACTIVE and INACTIVE/QUIT */
    int applied;             /* see VXPE_POWER_APPLIED_* */
    unsigned int last_input_ms;
    unsigned int idle_limit_ms; /* 0 disables the automatic release */
} VxpePowerState;

/* default_keep_on is the stored preference; idle_limit_ms of 0 means "never
 * release automatically". The app is not foreground yet, so nothing is sent to
 * the platform until the CREATE/ACTIVE event arrives. */
void vxpe_power_init(int default_keep_on, unsigned int idle_limit_ms);

/* Replace the platform hooks. Passing NULL restores the defaults: the real MRE
 * calls on a device build, no-ops on a host build. A test calls this before
 * vxpe_power_init(). */
void vxpe_power_set_hooks(VxpePowerSetModeFn set_mode, VxpePowerGetMsFn get_ms);

/* Called only when the stored preference actually changes; the game writes it
 * to its save blob here. It is not called by vxpe_power_init(). */
void vxpe_power_set_pref_callback(VxpePowerPrefChangedFn callback, void* user);

/* Player toggles the setting. Applied immediately, also while backgrounded
 * (then it only records the choice; foreground stays in charge). */
void vxpe_power_set_keep_on(int keep_on);
int vxpe_power_get_keep_on(void);

/* Feed the raw handle_sysevt message through this before start/stop work. */
void vxpe_power_on_sysevt(int vm_msg);

/* Any key-down or pen event. Re-arms the idle timer and restores keep-on at
 * once if the automatic release had dropped it. */
void vxpe_power_notify_input(void);

/* Call about once per second when idle_limit_ms > 0. now_ms is the game's
 * millisecond clock; the module sends nothing unless the decision changed. */
void vxpe_power_tick(unsigned int now_ms);

/* 1 when the platform was last told to keep the display lit. A settings screen
 * should show this, not pref_keep_on: while backgrounded or idle-released the
 * two differ. */
int vxpe_power_is_keeping_on(void);

void vxpe_power_get_state(VxpePowerState* out);

#ifdef __cplusplus
}
#endif
