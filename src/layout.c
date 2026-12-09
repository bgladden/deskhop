/*
 * This file is part of DeskHop (https://github.com/hrvach/deskhop).
 *
 * Custom screen layout.
 *
 * Every monitor of both computers is a rectangle on one shared canvas, in
 * pixels, arranged the way they stand on the desk. DeskHop keeps the pointer
 * position on that canvas. Moving past a monitor edge continues onto whichever
 * monitor touches that edge, in any direction. If that monitor belongs to the
 * other computer, outputs are switched.
 *
 * How the pointer is placed on each OS:
 *   Linux and others - absolute coordinates cover all of that computer's
 *                      monitors together, so we map onto their bounding box.
 *   macOS            - absolute coordinates land on the display the cursor is
 *                      currently on. To change display, we put the cursor on
 *                      the shared edge and nudge it across with relative moves
 *                      (the same trick DeskHop already uses for macOS).
 *   Windows          - absolute coordinates land on the primary monitor, other
 *                      monitors are driven with relative movement.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 3.
 *
 * See the file LICENSE for the full license text.
 */

#include "main.h"
#include <math.h>

#define SUB            16    /* Sub-pixel steps per pixel, keeps slow movements smooth */
#define MAX_GAP        64    /* Monitors this close (pixels) still count as touching */
#define NUDGE_STEP     10    /* Relative nudge used to cross onto another display */
#define NUDGE_COUNT    5
#define SPEED_FACTOR   1.25f /* Speed 16 ~ 1.25 pixel per mouse count, similar to the classic mode */

enum dir_e { DIR_LEFT, DIR_RIGHT, DIR_UP, DIR_DOWN };

typedef struct {
    int32_t x, y;
    int8_t mon;
} position_t;

static int8_t cur_mon = -1;    /* Monitor the pointer is on */
static int32_t cur_x, cur_y;   /* Pointer position on the canvas, in sub-pixels */
static int32_t push;           /* How far we've pushed against an edge towards the other computer */
static int8_t push_dir = -1;

static position_t last_pos[NUM_SCREENS] = {{0, 0, -1}, {0, 0, -1}}; /* Where we left each computer */
static int8_t os_mon[NUM_SCREENS] = {-1, -1}; /* Display the OS cursor is on (macOS / Windows) */

/* ==================================================== *
 * Geometry helpers
 * ==================================================== */

static inline const monitor_t *mon(int i) {
    return &global_state.config.monitors[i];
}

static inline bool mon_valid(int i) {
    return i >= 0 && i < MAX_MONITORS && mon(i)->output < NUM_SCREENS && mon(i)->w > 0 && mon(i)->h > 0;
}

/* Edges in sub-pixels, inclusive */
static inline int32_t mon_l(const monitor_t *m) { return (int32_t)m->x * SUB; }
static inline int32_t mon_r(const monitor_t *m) { return ((int32_t)m->x + m->w) * SUB - 1; }
static inline int32_t mon_t(const monitor_t *m) { return (int32_t)m->y * SUB; }
static inline int32_t mon_b(const monitor_t *m) { return ((int32_t)m->y + m->h) * SUB - 1; }

static inline int32_t clamp32(int32_t v, int32_t lo, int32_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline int32_t abs32(int32_t v) {
    return v < 0 ? -v : v;
}

/* Preferred monitor of an output: the one marked primary, else the first one */
static int8_t home_monitor(uint8_t output) {
    int8_t first = -1;

    for (int i = 0; i < MAX_MONITORS; i++) {
        if (!mon_valid(i) || mon(i)->output != output)
            continue;

        if (mon(i)->flags & MONITOR_PRIMARY)
            return i;

        if (first < 0)
            first = i;
    }
    return first;
}

bool layout_active(device_t *state) {
    return state->config.layout_enabled && home_monitor(OUTPUT_A) >= 0 && home_monitor(OUTPUT_B) >= 0;
}

/* Does monitor b touch monitor a on side dir? If so, return the shared stretch of edge. */
static bool touches(int a, int b, int dir, int32_t *from, int32_t *to) {
    const monitor_t *ma = mon(a), *mb = mon(b);
    int32_t gap;

    switch (dir) {
        case DIR_RIGHT: gap = (int32_t)mb->x - (ma->x + ma->w); break;
        case DIR_LEFT:  gap = (int32_t)ma->x - (mb->x + mb->w); break;
        case DIR_DOWN:  gap = (int32_t)mb->y - (ma->y + ma->h); break;
        default:        gap = (int32_t)ma->y - (mb->y + mb->h); break;
    }

    if (abs32(gap) > MAX_GAP)
        return false;

    bool horizontal = (dir == DIR_LEFT || dir == DIR_RIGHT);
    *from = horizontal ? MAX(mon_t(ma), mon_t(mb)) : MAX(mon_l(ma), mon_l(mb));
    *to   = horizontal ? MIN(mon_b(ma), mon_b(mb)) : MIN(mon_r(ma), mon_r(mb));

    return *from <= *to;
}

/* Monitor reached by leaving monitor a on side dir at the given position along that edge */
static int8_t neighbour(int a, int dir, int32_t along) {
    int8_t best = -1;
    int32_t best_gap = INT32_MAX;

    for (int b = 0; b < MAX_MONITORS; b++) {
        int32_t from, to;

        if (b == a || !mon_valid(b) || !touches(a, b, dir, &from, &to))
            continue;

        if (along < from || along > to)
            continue;

        /* Several candidates? Take the closest one */
        const monitor_t *ma = mon(a), *mb = mon(b);
        int32_t gap = (dir == DIR_LEFT || dir == DIR_RIGHT) ? abs32(mb->x - ma->x) : abs32(mb->y - ma->y);

        if (gap < best_gap) {
            best     = b;
            best_gap = gap;
        }
    }
    return best;
}

/* ==================================================== *
 * Talking to the computer
 * ==================================================== */

/* Convert a canvas point into the absolute coordinates the computer expects */
static void to_host(uint8_t output, int m, int32_t x, int32_t y, int16_t *hx, int16_t *hy) {
    int32_t l, r, t, b;

    switch (global_state.config.output[output].os) {
        case MACOS:
        case WINDOWS:
            /* Coordinates are relative to a single display */
            l = mon_l(mon(m)), r = mon_r(mon(m)), t = mon_t(mon(m)), b = mon_b(mon(m));
            break;

        default:
            /* Coordinates span all of this computer's displays */
            l = t = INT32_MAX;
            r = b = INT32_MIN;
            for (int i = 0; i < MAX_MONITORS; i++) {
                if (!mon_valid(i) || mon(i)->output != output)
                    continue;
                l = MIN(l, mon_l(mon(i)));
                r = MAX(r, mon_r(mon(i)));
                t = MIN(t, mon_t(mon(i)));
                b = MAX(b, mon_b(mon(i)));
            }
            break;
    }

    x = clamp32(x, l, r);
    y = clamp32(y, t, b);

    *hx = (r > l) ? (int16_t)(((int64_t)(x - l) * MAX_SCREEN_COORD) / (r - l)) : 0;
    *hy = (b > t) ? (int16_t)(((int64_t)(y - t) * MAX_SCREEN_COORD) / (b - t)) : 0;
}

static void send_absolute(device_t *state, uint8_t output, int m, int32_t x, int32_t y, mouse_values_t *v) {
    mouse_report_t report = {.mode = ABSOLUTE, .buttons = state->mouse_buttons};
    int16_t hx, hy;

    /* mouse_report_t is packed, so don't let to_host() write through pointers into it */
    to_host(output, m, x, y, &hx, &hy);
    report.x = hx;
    report.y = hy;

    if (v != NULL) {
        report.wheel = v->wheel;
        report.pan   = v->pan;
    }

    state->pointer_x = report.x;
    state->pointer_y = report.y;
    output_mouse_report(&report, state);
}

static void send_relative(device_t *state, int16_t dx, int16_t dy, mouse_values_t *v) {
    mouse_report_t report = {.mode = RELATIVE, .x = dx, .y = dy, .buttons = state->mouse_buttons};

    if (v != NULL) {
        report.wheel = v->wheel;
        report.pan   = v->pan;
    }
    output_mouse_report(&report, state);
}

/* Monitors the computer can't place absolutely: on Windows everything but the main
   monitor, on macOS the ones ticked "Relative" in the config page */
static bool is_relative(int m) {
    uint8_t os = global_state.config.output[mon(m)->output].os;

    if (os == WINDOWS)
        return !(mon(m)->flags & MONITOR_PRIMARY);

    if (os == MACOS)
        return (global_state.config.layout_relative >> m) & 1;

    return false;
}

/* Move the OS cursor from display a to the adjacent display b. With traverse set, the
   cursor may be anywhere on a relative display, so we sweep across it first. */
static void cross_displays(device_t *state, uint8_t output, int a, int b, bool traverse) {
    static const int16_t step[4][2] = {
        [DIR_LEFT] = {-NUDGE_STEP, 0}, [DIR_RIGHT] = {NUDGE_STEP, 0},
        [DIR_UP]   = {0, -NUDGE_STEP}, [DIR_DOWN]  = {0, NUDGE_STEP},
    };
    int32_t from = 0, to = 0;
    int dir;

    for (dir = 0; dir < 4; dir++)
        if (touches(a, b, dir, &from, &to))
            break;

    if (dir == 4)
        return;

    /* Aim for the middle of the shared edge, so small differences between our layout
       and the OS arrangement don't matter */
    int32_t mid = from + (to - from) / 2;
    const monitor_t *ma = mon(a);
    int32_t x = (dir == DIR_LEFT) ? mon_l(ma) : (dir == DIR_RIGHT) ? mon_r(ma) : mid;
    int32_t y = (dir == DIR_UP) ? mon_t(ma) : (dir == DIR_DOWN) ? mon_b(ma) : mid;

    if (!is_relative(a)) {
        send_absolute(state, output, a, x, y, NULL);
    } else if (traverse) {
        /* Can't place it absolutely: travel across the display with relative moves */
        int32_t span = (dir == DIR_LEFT || dir == DIR_RIGHT) ? ma->w : ma->h;
        for (int32_t moved = 0; moved < span; moved += 100)
            send_relative(state, step[dir][0] * 10, step[dir][1] * 10, NULL);
    }

    /* Relative moves always go out with no buttons, so a drag can't leave a button stuck
       on the helper mouse interface */
    for (int i = 0; i < NUDGE_COUNT; i++) {
        mouse_report_t nudge = {.mode = RELATIVE, .x = step[dir][0], .y = step[dir][1]};
        output_mouse_report(&nudge, state);
    }

    os_mon[output] = b;
}

/* Walk the OS cursor from the display it's on to monitor target, one shared edge at a time */
static void walk_to(device_t *state, uint8_t output, int target) {
    int8_t prev[MAX_MONITORS];
    int8_t queue[MAX_MONITORS];
    int head = 0, tail = 0;
    int start = os_mon[output];

    if (!mon_valid(start) || mon(start)->output != output)
        start = home_monitor(output);

    if (start == target || start < 0) {
        os_mon[output] = target;
        return;
    }

    /* Breadth-first search over this computer's monitors */
    memset(prev, -1, sizeof(prev));
    prev[start]    = start;
    queue[tail++]  = start;

    while (head < tail && prev[target] < 0) {
        int a = queue[head++];

        for (int b = 0; b < MAX_MONITORS; b++) {
            int32_t from, to;
            bool adjacent = false;

            if (prev[b] >= 0 || !mon_valid(b) || mon(b)->output != output)
                continue;

            for (int dir = 0; dir < 4 && !adjacent; dir++)
                adjacent = touches(a, b, dir, &from, &to);

            if (adjacent) {
                prev[b]       = a;
                queue[tail++] = b;
            }
        }
    }

    /* No path between them in our layout, best we can do is assume we're there */
    if (prev[target] < 0) {
        os_mon[output] = target;
        return;
    }

    int8_t path[MAX_MONITORS];
    int len = 0;
    for (int m = target; m != start; m = prev[m])
        path[len++] = m;

    /* A single hop from a relative display means our own movement already carried the
       cursor to that edge, so only nudge it over. Longer walks have to sweep across. */
    int a = start;
    for (int i = len - 1; i >= 0; i--) {
        cross_displays(state, output, a, path[i], len > 1);
        a = path[i];
    }
}

/* Tell the active computer where the pointer is */
static void report_position(device_t *state, mouse_values_t *v) {
    const monitor_t *m = mon(cur_mon);
    uint8_t output     = m->output;

    switch (state->config.output[output].os) {
        case MACOS:
        case WINDOWS:
            if (is_relative(cur_mon)) {
                if (os_mon[output] != cur_mon)
                    walk_to(state, output, cur_mon);
                state->relative_mouse = true;
                send_relative(state, v->move_x, v->move_y, v);
            } else {
                /* Windows always puts absolute coordinates on the main monitor */
                if (state->config.output[output].os == WINDOWS)
                    os_mon[output] = cur_mon;
                else if (os_mon[output] != cur_mon)
                    walk_to(state, output, cur_mon);

                state->relative_mouse = false;
                send_absolute(state, output, cur_mon, cur_x, cur_y, v);
            }
            break;

        default:
            state->relative_mouse = false;
            send_absolute(state, output, cur_mon, cur_x, cur_y, v);
            break;
    }
}

/* ==================================================== *
 * Pointer movement
 * ==================================================== */

/* Make sure the pointer is on a valid monitor of the active computer */
static void settle_pointer(device_t *state) {
    uint8_t active = state->active_output;

    if (mon_valid(cur_mon) && mon(cur_mon)->output == active) {
        cur_x = clamp32(cur_x, mon_l(mon(cur_mon)), mon_r(mon(cur_mon)));
        cur_y = clamp32(cur_y, mon_t(mon(cur_mon)), mon_b(mon(cur_mon)));
        return;
    }

    /* Switched by hotkey: remember where we were on the computer we left */
    if (mon_valid(cur_mon))
        last_pos[mon(cur_mon)->output] = (position_t){.x = cur_x, .y = cur_y, .mon = cur_mon};

    /* Go back to where we left this computer (or its main monitor after boot / layout change) */
    position_t *last = &last_pos[active];

    if (mon_valid(last->mon) && mon(last->mon)->output == active) {
        cur_mon = last->mon;
        cur_x   = clamp32(last->x, mon_l(mon(cur_mon)), mon_r(mon(cur_mon)));
        cur_y   = clamp32(last->y, mon_t(mon(cur_mon)), mon_b(mon(cur_mon)));
    } else {
        cur_mon = home_monitor(active);
        cur_x   = (mon_l(mon(cur_mon)) + mon_r(mon(cur_mon))) / 2;
        cur_y   = (mon_t(mon(cur_mon)) + mon_b(mon(cur_mon))) / 2;
    }
    push = 0;
}

/* Leave this computer: park its cursor on the edge we went through */
static void park(device_t *state, int dir) {
    const monitor_t *m = mon(cur_mon);
    uint8_t output     = m->output;
    int32_t x = cur_x, y = cur_y;

    last_pos[output] = (position_t){.x = cur_x, .y = cur_y, .mon = cur_mon};

    if (dir == DIR_LEFT || dir == DIR_RIGHT) {
        uint8_t park_pos = state->config.output[output].mouse_park_pos;
        y = (park_pos == 0) ? mon_t(m) : (park_pos == 1) ? mon_b(m) : y;
    }

    /* Windows off the primary display can't be addressed absolutely, leave it be */
    if (state->config.output[output].os == WINDOWS && !(m->flags & MONITOR_PRIMARY))
        return;

    if (state->config.output[output].os == MACOS && os_mon[output] != cur_mon)
        return;

    mouse_report_t report = {.mode = ABSOLUTE};
    int16_t hx, hy;

    to_host(output, cur_mon, x, y, &hx, &hy);
    report.x = hx;
    report.y = hy;
    output_mouse_report(&report, state);
}

/* Move along one axis, crossing onto a neighbouring monitor if we run off the edge */
static void move_axis(device_t *state, bool horizontal, int32_t delta) {
    if (delta == 0)
        return;

    const monitor_t *m = mon(cur_mon);
    int32_t *pos       = horizontal ? &cur_x : &cur_y;
    int32_t lo         = horizontal ? mon_l(m) : mon_t(m);
    int32_t hi         = horizontal ? mon_r(m) : mon_b(m);
    int32_t target     = *pos + delta;

    if (target >= lo && target <= hi) {
        *pos = target;
        push = 0;
        return;
    }

    int dir      = horizontal ? (delta > 0 ? DIR_RIGHT : DIR_LEFT) : (delta > 0 ? DIR_DOWN : DIR_UP);
    int32_t over = (delta > 0) ? target - hi : lo - target;

    /* Stop at the edge for now */
    *pos = (delta > 0) ? hi : lo;

    int8_t next = neighbour(cur_mon, dir, horizontal ? cur_y : cur_x);
    if (next < 0) {
        push = 0;
        return;
    }

    bool other_computer = mon(next)->output != m->output;

    if (other_computer) {
        /* Same rules as the classic mode: no switching when locked or while dragging */
        if (state->switch_lock || state->mouse_buttons) {
            push = 0;
            return;
        }

        /* Optionally require pushing against the edge for a while */
        if (push_dir != dir) {
            push_dir = dir;
            push     = 0;
        }
        push += over;

        int32_t size     = horizontal ? m->w : m->h;
        int32_t required = (int32_t)(((int64_t)state->config.jump_threshold * size * SUB) / MAX_SCREEN_COORD);
        if (push < required)
            return;
    }
    /* Carry on onto the next monitor with the rest of the movement (unless it was spent
       pushing against the edge), keeping the position along the edge */
    const monitor_t *n = mon(next);
    bool carry_on      = !other_computer || state->config.jump_threshold == 0;
    push               = 0;

    if (horizontal)
        cur_x = carry_on ? clamp32(target, mon_l(n), mon_r(n)) : (dir == DIR_RIGHT ? mon_l(n) : mon_r(n));
    else
        cur_y = carry_on ? clamp32(target, mon_t(n), mon_b(n)) : (dir == DIR_DOWN ? mon_t(n) : mon_b(n));

    if (other_computer) {
        park(state, dir);
        set_active_output(state, n->output);
    }

    cur_mon = next;
}

/* Keep the config page informed. The board with the mouse tells the other one too, since
   the config page might be talking to either. */
static void publish_status(device_t *state) {
    static uint64_t last_sent = 0;
    layout_status_t status = {
        .active  = 1,
        .monitor = (uint8_t)cur_mon,
        .os_mon  = {(uint8_t)os_mon[0], (uint8_t)os_mon[1]},
        .x       = (int16_t)(cur_x / SUB),
        .y       = (int16_t)(cur_y / SUB),
    };
    bool moved_display = status.monitor != state->layout_status.monitor
                      || status.os_mon[0] != state->layout_status.os_mon[0]
                      || status.os_mon[1] != state->layout_status.os_mon[1];

    if (memcmp(&status, &state->layout_status, sizeof(status)) == 0)
        return;

    state->layout_status = status;

    /* Position updates are only for show, don't flood the serial link with them */
    if (!moved_display && time_us_64() - last_sent < 50000)
        return;

    last_sent = time_us_64();
    queue_packet((uint8_t *)&status, LAYOUT_STATUS_MSG, sizeof(status));
}

void handle_layout_status_msg(uart_packet_t *packet, device_t *state) {
    memcpy(&state->layout_status, packet->data, sizeof(layout_status_t));
}

void layout_process(device_t *state, mouse_values_t *values) {
    settle_pointer(state);

    output_t *output     = &state->config.output[mon(cur_mon)->output];
    uint8_t reduce_speed = state->mouse_zoom ? MOUSE_ZOOM_SCALING_FACTOR : 0;
    float accel          = calculate_mouse_acceleration_factor(values->move_x, values->move_y);

    int32_t dx = (int32_t)lroundf(values->move_x * accel * (output->speed_x >> reduce_speed) * SPEED_FACTOR);
    int32_t dy = (int32_t)lroundf(values->move_y * accel * (output->speed_y >> reduce_speed) * SPEED_FACTOR);

    state->mouse_buttons = values->buttons;

    move_axis(state, true, dx);
    move_axis(state, false, dy);

    report_position(state, values);
    publish_status(state);
}
