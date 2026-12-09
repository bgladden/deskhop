/*
 * Host-side test of the custom screen layout logic (src/layout.c), no hardware needed.
 * Run from the repository root:
 *   gcc -std=gnu11 -Itest -Isrc/include -o layout_test test/layout_test.c src/layout.c -lm && ./layout_test
 */
#include "main.h"
#include <stdlib.h>
device_t global_state;
static int nrep; static mouse_report_t reps[512]; static uint8_t rep_out[512];
void output_mouse_report(mouse_report_t *r, device_t *s) { rep_out[nrep] = s->active_output; reps[nrep++] = *r; }
void set_active_output(device_t *s, uint8_t o) { s->active_output = o; }
float calculate_mouse_acceleration_factor(int32_t x, int32_t y) { return 1.0f; }
static int status_packets;
void queue_packet(const uint8_t *d, enum packet_type_e t, int len) { status_packets++; }
static uint64_t fake_time;
uint64_t time_us_64(void) { return fake_time += 1000; }
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("    FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static mouse_report_t *last(void) { return &reps[nrep-1]; }
/* 1 count = 1.25 px at speed 16, so 4 counts = 5 px. px() moves by whole pixels in steps of <=100px */
static void step(int dx, int dy, int buttons) { mouse_values_t v = {.move_x = dx, .move_y = dy, .buttons = buttons}; nrep = 0; layout_process(&global_state, &v); }
static void px(int dx, int dy) { while (dx || dy) { int sx = dx > 100 ? 100 : dx < -100 ? -100 : dx; int sy = dy > 100 ? 100 : dy < -100 ? -100 : dy; step(sx * 4 / 5, sy * 4 / 5, 0); dx -= sx; dy -= sy; } }
static int px_of(int coord, int size) { return (int)((int64_t)coord * (size - 1) / 32767); }
static void show(const char *what) { printf("  %-40s -> %c %s x=%5d y=%5d (%d reports)\n", what, 'A'+global_state.active_output, last()->mode==ABSOLUTE?"abs":"rel", last()->x, last()->y, nrep); }

int main(void) {
    device_t *s = &global_state;
    for (int o = 0; o < 2; o++) { s->config.output[o].speed_x = s->config.output[o].speed_y = 16; s->config.output[o].mouse_park_pos = 3; s->config.output[o].os = MACOS; }
    s->config.layout_enabled = 1;
    for (int i = 0; i < MAX_MONITORS; i++) s->config.monitors[i].output = MONITOR_UNUSED;
    /* A: two 2560x1440 stacked vertically.  B: two 1920x1080 side by side, right of A, level with A's lower monitor */
    s->config.monitors[0] = (monitor_t){OUTPUT_A, MONITOR_PRIMARY, 0,    0,    2560, 1440};
    s->config.monitors[1] = (monitor_t){OUTPUT_A, 0,               0,    1440, 2560, 1440};
    s->config.monitors[2] = (monitor_t){OUTPUT_B, MONITOR_PRIMARY, 2560, 1440, 1920, 1080};
    s->config.monitors[3] = (monitor_t){OUTPUT_B, 0,               4480, 1440, 1920, 1080};
    CHECK(layout_active(s), "layout active");

    printf("Layout: A = 2 monitors stacked, B = 2 side by side, both macOS\n");
    s->active_output = OUTPUT_A;
    step(0, 0, 0); show("start");
    CHECK(px_of(last()->x, 2560) == 1279 && px_of(last()->y, 1440) == 719, "starts in the middle of A top");

    px(0, 800); show("down 800px");
    CHECK(s->active_output == OUTPUT_A && abs(px_of(last()->y, 1440) - 80) <= 2, "80px into A bottom (y=%d)", px_of(last()->y, 1440));
    int edge = 0, nudges = 0;
    /* Find the crossing in the last few reports: we need to redo one crossing to inspect it */
    px(0, -100); px(0, 100);
    for (int i = 0; i < nrep; i++) { if (reps[i].mode == ABSOLUTE && reps[i].y == 32767) edge++; if (reps[i].mode == RELATIVE && reps[i].y > 0 && reps[i].x == 0) nudges++; }
    CHECK(edge == 1 && nudges == 5, "macOS crossing downwards = cursor to bottom edge + 5 downward nudges (edge=%d nudges=%d)", edge, nudges);
    CHECK(last()->mode == ABSOLUTE, "then absolute again on the lower display");

    px(1280 + 200, 0); show("right 1480px");
    CHECK(s->active_output == OUTPUT_B, "switched to B");
    CHECK(abs(px_of(last()->x, 1920) - 199) <= 2 && abs(px_of(last()->y, 1080) - 80) <= 2, "200px into B left, same height (x=%d y=%d)", px_of(last()->x, 1920), px_of(last()->y, 1080));

    px(1920, 0); show("right 1920px");
    CHECK(s->active_output == OUTPUT_B && abs(px_of(last()->x, 1920) - 199) <= 2, "200px into B right monitor");
    px(5000, 0); show("keep going right");
    CHECK(last()->x == 32767, "stops at B's right edge");
    px(0, -500); show("up 500px");
    CHECK(last()->y == 0, "nothing above B, stops at the top");

    px(-1920 - 1920 - 100, 0); show("left 3940px");
    CHECK(s->active_output == OUTPUT_A, "back on A");
    CHECK(abs(px_of(last()->x, 2560) - 2459) <= 2 && px_of(last()->y, 1440) == 0, "A bottom, 100px from its right edge, top row");

    px(0, -10); px(500, 0); show("up into A top, then right");
    CHECK(s->active_output == OUTPUT_A && last()->x == 32767, "A top has nothing to its right: no switch");

    printf("Dragging\n");
    px(0, 300); /* back into A bottom */
    step(80, 0, 1); step(80, 0, 1); show("drag right with button held");
    CHECK(s->active_output == OUTPUT_A, "no switch while dragging");
    step(80, 0, 0); show("released, push right");
    CHECK(s->active_output == OUTPUT_B, "switches once released");

    printf("Jump threshold\n");
    px(-300, 0); CHECK(s->active_output == OUTPUT_A, "back on A");
    s->config.jump_threshold = 3000; /* ~9%% of the monitor width */
    px(200, 0); show("push 200px past the edge");
    CHECK(s->active_output == OUTPUT_A, "not enough push yet");
    px(300, 0); show("push another 300px (threshold is ~234px)");
    CHECK(s->active_output == OUTPUT_B, "switched after enough push");
    s->config.jump_threshold = 0;

    printf("Hotkey switching remembers positions\n");
    px(2100, 0); show("onto B right monitor");
    CHECK(s->active_output == OUTPUT_B && abs(px_of(last()->x, 1920) - 180) <= 3, "180px into B right (x=%d)", px_of(last()->x, 1920));
    int bx = last()->x;
    s->active_output = OUTPUT_A; step(0, 0, 0); show("hotkey to A");
    CHECK(s->active_output == OUTPUT_A, "on A");
    int walk = 0; for (int i = 0; i < nrep; i++) if (reps[i].mode == RELATIVE) walk++;
    s->active_output = OUTPUT_B; step(0, 0, 0); show("hotkey back to B");
    CHECK(abs(last()->x - bx) < 50, "B position restored");

    printf("Linux maps onto the bounding box of its monitors\n");
    s->config.output[1].os = LINUX; step(0, 0, 0); show("B (Linux) right monitor");
    CHECK(abs(last()->x - (int)((int64_t)(4480 + 180 - 2560) * 32767 / 3839)) < 30, "x in the bounding box (%d)", last()->x);
    s->config.output[1].os = MACOS;

    printf("Windows: primary absolute, others relative\n");
    s->config.output[1].os = WINDOWS; step(4, 0, 0); show("B (Windows) right monitor");
    CHECK(last()->mode == RELATIVE && s->relative_mouse, "relative on the secondary display");
    px(-1920, 0); show("B (Windows) primary");
    CHECK(last()->mode == ABSOLUTE && !s->relative_mouse, "absolute on the primary display");
    s->config.output[1].os = MACOS;

    printf("Live status for the config page\n");
    s->active_output = OUTPUT_A; step(0, 0, 0);
    CHECK(s->layout_status.active == 1 && s->layout_status.monitor <= 1, "status shows pointer on an A monitor (%d)", s->layout_status.monitor);
    CHECK(status_packets > 0, "status sent to the other board");

    printf("macOS fallback: lower display driven with relative movement\n");
    s->config.layout_relative = 1 << 1;            /* A2 relative */
    px(0, -3000); px(-3000, 0); px(1280, 720);     /* A1, middle */
    CHECK(s->layout_status.monitor == 0 && last()->mode == ABSOLUTE, "absolute on A1");
    px(0, 800); show("down into A2 (relative)");
    CHECK(s->layout_status.monitor == 1 && last()->mode == RELATIVE, "relative on A2");
    int down_nudges = 0; for (int i = 0; i < nrep; i++) if (reps[i].mode == RELATIVE && reps[i].x == 0 && reps[i].y == 10) down_nudges++;
    CHECK(down_nudges == 5, "crossing down still nudges across (%d)", down_nudges);
    px(0, -100); show("back up into A1");
    int big = 0, up_nudges = 0; for (int i = 0; i < nrep; i++) { if (reps[i].mode == RELATIVE && (abs(reps[i].y) >= 100)) big++; if (reps[i].mode == RELATIVE && reps[i].y == -10) up_nudges++; }
    CHECK(s->layout_status.monitor == 0 && last()->mode == ABSOLUTE, "absolute again on A1");
    CHECK(big == 0 && up_nudges == 5, "leaving a relative display only nudges (big=%d nudges=%d)", big, up_nudges);
    s->config.layout_relative = 0;

    printf("Layout disabled or incomplete\n");
    s->config.layout_enabled = 0; CHECK(!layout_active(s), "disabled -> classic mode");
    s->config.layout_enabled = 1; s->config.monitors[2].output = s->config.monitors[3].output = MONITOR_UNUSED;
    CHECK(!layout_active(s), "B has no monitors -> classic mode");

    printf("\n%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
