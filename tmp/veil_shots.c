/* Drives the real VampireVeilDemo main.c on the host and dumps the frames a
 * reviewer needs to judge: the attract title, the menu and help page, every
 * hunter state, the pen pad, and a long scripted run east that should cross the
 * terrace, the spike trench, the balcony ledges, the crypt wall and the chasm
 * and end at the Warden. Build and run with tmp/make_veil_shots.sh.
 *
 * The only inputs are the app's own key and pen callbacks, so what the sheet
 * shows is exactly what a handset can produce - no harness back door into the
 * game's statics. The menu cursor starts on NIGHT HUNT, so the hunt begins with
 * one OK and the destructive rows (LEAVE THE VEIL) come last. */
#include "vmsys.h"
#include "vmio.h"
#include <stdio.h>

void dump_frame(const char* tag);
void advance(int ms);
extern int g_exited;

void handle_sysevt(VMINT message, VMINT param);
void handle_keyevt(VMINT event, VMINT keycode);
void handle_penevt(VMINT event, VMINT x, VMINT y);

static void tap(int key) {
    handle_keyevt(VM_KEY_EVENT_DOWN, key);
    advance(33);
    handle_keyevt(VM_KEY_EVENT_UP, key);
}
static void shot(const char* tag, int ms) {
    advance(ms);
    dump_frame(tag);
}
static void key_shot(const char* tag, int key, int ms) {
    tap(key);
    advance(33);
    dump_frame(tag);
    if (ms) advance(ms);
}
static void hold(const char* tag, int key, int ms) {
    handle_keyevt(VM_KEY_EVENT_DOWN, key);
    advance(ms);
    dump_frame(tag);
    handle_keyevt(VM_KEY_EVENT_UP, key);
    advance(33);
}

/* One swing sampled a sim step at a time from the press. advance() runs the
 * app timer at its real 33 ms cadence, so step k lands at 33*(k+1) ms: the
 * 70 ms windup ends inside step 2, the 130 ms hitbox dies at step 6 and the
 * 190 ms follow-through runs out at step 11. */
static void whip_sequence(const char* prefix) {
    char tag[40];
    int i;
    handle_keyevt(VM_KEY_EVENT_DOWN, VM_KEY_NUM5);
    for (i = 0; i < 12; ++i) {
        advance(33);
        sprintf(tag, "%s_s%02d", prefix, i);
        dump_frame(tag);
    }
    handle_keyevt(VM_KEY_EVENT_UP, VM_KEY_NUM5);
    advance(200);
}

int main(void) {
    char tag[40];
    int i;

    /* --- attract and the front end ------------------------------------- */
    handle_sysevt(VM_MSG_CREATE, 0);
    dump_frame("splash_000");
    shot("splash_600", 570);
    shot("splash_1200", 600);

    key_shot("menu_open", VM_KEY_OK, 120);
    for (i = 0; i < 3; ++i) {
        sprintf(tag, "menu_cursor%d", i);
        key_shot(tag, VM_KEY_NUM8, 120);
    }
    key_shot("menu_row1", VM_KEY_NUM2, 120);
    key_shot("help_page", VM_KEY_OK, 200);        /* HOW TO PLAY */
    key_shot("help_back", VM_KEY_NUM1, 120);
    key_shot("menu_up", VM_KEY_NUM8, 120);        /* back to row 0 */

    /* --- the hunt: one OK from row 0 ----------------------------------- */
    key_shot("game_start", VM_KEY_OK, 400);
    dump_frame("hero_idle");
    hold("hero_run_right", VM_KEY_RIGHT, 700);
    hold("hero_run_left", VM_KEY_LEFT, 600);
    key_shot("hero_jump", VM_KEY_NUM7, 120);
    dump_frame("hero_air_rise");
    advance(250);
    dump_frame("hero_air_fall");
    advance(400);
    whip_sequence("whip");

    /* --- the pen pad ---------------------------------------------------- */
    /* MP only fills from landed hits, so grind a few swings on the gate-green
     * bats first: a burst fired at 0 MP is a no-op and proves nothing. */
    handle_keyevt(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT);
    for (i = 0; i < 60; ++i) {
        advance(33);
        if ((i & 11) == 0) handle_keyevt(VM_KEY_EVENT_DOWN, VM_KEY_NUM5);
        else if ((i & 11) == 3) handle_keyevt(VM_KEY_EVENT_UP, VM_KEY_NUM5);
    }
    handle_keyevt(VM_KEY_EVENT_UP, VM_KEY_NUM5);
    handle_keyevt(VM_KEY_EVENT_UP, VM_KEY_RIGHT);
    advance(150);
    dump_frame("mp_earned");

    /* The grind left the hero facing east, so this pass judges the crescent on
     * its unflipped side - the pivot lands on a different pixel either way. */
    whip_sequence("whipr");

    handle_penevt(VM_PEN_EVENT_MOVE, 30, 300);        /* bottom left: run west */
    advance(500);
    dump_frame("pen_run_left");
    handle_penevt(VM_PEN_EVENT_MOVE, 210, 300);       /* bottom right: run east */
    advance(700);
    dump_frame("pen_run_right");
    handle_penevt(VM_PEN_EVENT_RELEASE, 210, 300);
    advance(60);
    handle_penevt(VM_PEN_EVENT_TAP, 120, 160);        /* middle: whip */
    advance(100);
    dump_frame("pen_whip");
    handle_penevt(VM_PEN_EVENT_RELEASE, 120, 160);
    advance(120);
    handle_penevt(VM_PEN_EVENT_TAP, 120, 40);         /* sky: leap */
    advance(200);
    dump_frame("pen_jump");
    handle_penevt(VM_PEN_EVENT_RELEASE, 120, 40);
    advance(400);
    handle_penevt(VM_PEN_EVENT_TAP, 120, 300);        /* bottom middle: burst */
    advance(120);
    dump_frame("pen_burst");
    handle_penevt(VM_PEN_EVENT_RELEASE, 120, 300);
    advance(300);

    /* --- the long run east ----------------------------------------------
     * Hold right, hop every ~800 ms to clear the two-tile drops, whip every
     * ~700 ms so the bats get met. Columns 3..112 are ~1750 px, and 26 cycles
     * of 792 ms - 20.5 s - is what the bot needs to reach the east court with
     * the ladder route; every other cycle is dumped.
     *
     * The hop comes from a pen tap on the sky, not from a key. OK and 7 are the
     * jump, and the menu treats a jump press as confirm, so a key hop would
     * silently restart the hunt the moment this run reached the verdict screen
     * and the sheet would be two lives stitched together. */
    handle_keyevt(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT);
    /* UP stays held for the traversal. A blind bot cannot time a hop onto the
     * trench slabs, but the mover grabs a ladder column the moment it touches
     * one, so holding up turns every ladder into an automatic way out - and the
     * bot arrives at the court at full health instead of bleeding out in the
     * spike trench. It has to be released before the boss: held up, it also
     * drives the menu cursor once this hero dies. */
    handle_keyevt(VM_KEY_EVENT_DOWN, VM_KEY_UP);
    for (i = 0; i < 26; ++i) {
        int j;
        for (j = 0; j < 24; ++j) {
            advance(33);
            if (j == 6) handle_penevt(VM_PEN_EVENT_TAP, 120, 40);
            else if (j == 11) handle_penevt(VM_PEN_EVENT_RELEASE, 120, 40);
            /* The whip is a press, not a hold, and one swing costs 390 ms, so
             * two presses per dump is the fastest rate the game will honour. */
            if (j == 0 || j == 13) handle_keyevt(VM_KEY_EVENT_DOWN, VM_KEY_NUM5);
            else if (j == 2 || j == 15) handle_keyevt(VM_KEY_EVENT_UP, VM_KEY_NUM5);
        }
        if ((i & 1) == 0) {
            sprintf(tag, "run_%02d", i / 2);
            dump_frame(tag);
        }
    }
    handle_keyevt(VM_KEY_EVENT_UP, VM_KEY_UP);

    /* --- the Warden ------------------------------------------------------
     * The wake lands at about the 21 s mark, and a bot that cannot dodge loses
     * all eight hearts inside two seconds, so this samples at 400 ms: eight
     * frames cover the wake message, the name plate, the hit flash and the
     * death, which is the whole story of this fight. */
    for (i = 0; i < 8; ++i) {
        int j;
        for (j = 0; j < 12; ++j) {
            advance(33);
            if (j == 0) handle_keyevt(VM_KEY_EVENT_DOWN, VM_KEY_NUM5);
            else if (j == 2) handle_keyevt(VM_KEY_EVENT_UP, VM_KEY_NUM5);
        }
        sprintf(tag, "warden_%02d", i);
        dump_frame(tag);
    }
    handle_keyevt(VM_KEY_EVENT_UP, VM_KEY_RIGHT);
    handle_keyevt(VM_KEY_EVENT_UP, VM_KEY_NUM5);
    handle_penevt(VM_PEN_EVENT_RELEASE, 120, 40);
    advance(600);
    dump_frame("run_tail");

    /* --- whatever verdict the run reached ------------------------------- */
    dump_frame("verdict_0");
    advance(1600);
    dump_frame("verdict_1");

    /* --- a clean pause, on a hunt we know is live -----------------------
     * One pen tap anywhere off the pad leaves a verdict screen for the menu, and
     * the menu's cursor is on NIGHT HUNT, so OK starts a fresh hunt either way. */
    handle_penevt(VM_PEN_EVENT_TAP, 120, 120);
    advance(33);
    handle_penevt(VM_PEN_EVENT_RELEASE, 120, 120);
    advance(200);
    key_shot("hunt_restart", VM_KEY_OK, 700);
    key_shot("pause", VM_KEY_NUM9, 100);
    key_shot("pause_to_menu", VM_KEY_NUM1, 400);

    /* The quit row last: it tears the app down. to_menu() leaves the cursor on
     * row 0, and one step up wraps to LEAVE THE VEIL. */
    key_shot("menu_before_quit", VM_KEY_NUM8, 100);
    key_shot("quit", VM_KEY_OK, 100);

    handle_sysevt(VM_MSG_QUIT, 0);
    printf("veil_shots done, exited=%d\n", g_exited);
    return 0;
}
