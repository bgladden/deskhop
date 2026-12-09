/*
 * This file is part of DeskHop (https://github.com/hrvach/deskhop).
 * Copyright (c) 2025 Hrvoje Cavrak
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 3.
 *
 * See the file LICENSE for the full license text.
 */
#pragma once

#include <stdint.h>


/*==============================================================================
 *  Constants
 *==============================================================================*/

#define MAX_SCREEN_COORD 32767
#define MIN_SCREEN_COORD 0

/*==============================================================================
 *  Data Structures
 *==============================================================================*/

typedef struct {
    int top;    // When jumping from a smaller to a bigger screen, go to THIS top height
    int bottom; // When jumping from a smaller to a bigger screen, go to THIS bottom
                // height
} border_size_t;

/* Custom screen layout: every monitor of both computers placed on one shared canvas */
#define MAX_MONITORS     6
#define MONITOR_UNUSED   0xFF
#define MONITOR_PRIMARY  0x01 /* Windows: the monitor absolute coordinates land on */

typedef struct {
    uint8_t output; // OUTPUT_A, OUTPUT_B or MONITOR_UNUSED
    uint8_t flags;  // MONITOR_PRIMARY
    int16_t x;      // Top left corner on the shared canvas, in pixels
    int16_t y;
    uint16_t w;     // Size in pixels (on macOS, the "looks like" resolution)
    uint16_t h;
} monitor_t;

/* What the custom layout is doing right now, for the config page */
typedef struct {
    uint8_t active;     // Custom layout in use
    uint8_t monitor;    // Monitor DeskHop's pointer is on (0xFF = none)
    uint8_t os_mon[2];  // Display each computer's own cursor was last moved onto (0xFF = unknown)
    int16_t x;          // Pointer position on the canvas, in pixels
    int16_t y;
} layout_status_t;

typedef struct {
    uint8_t mode;
    uint8_t only_if_inactive;
    uint64_t idle_time_us;
    uint64_t max_time_us;
} screensaver_t;

typedef struct {
    uint32_t number;           // Number of this output (e.g. OUTPUT_A = 0 etc)
    uint32_t screen_count;     // How many monitors per output (e.g. Output A is Windows with 3 monitors)
    uint32_t screen_index;     // Current active screen
    int32_t speed_x;           // Mouse speed per output, in direction X
    int32_t speed_y;           // Mouse speed per output, in direction Y
    border_size_t border;      // Screen border size/offset to keep cursor at same height when switching
    uint8_t os;                // Operating system on this output
    uint8_t pos;               // Screen position on this output
    uint8_t mouse_park_pos;    // Where the mouse goes after switch
    screensaver_t screensaver; // Screensaver parameters for this output
} output_t;
