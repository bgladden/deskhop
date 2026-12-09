#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include "screen.h"
#define NUM_SCREENS 2
#define OUTPUT_A 0
#define OUTPUT_B 1
#define ABSOLUTE 0
#define RELATIVE 1
#define MOUSE_ZOOM_SCALING_FACTOR 2
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MAX(a,b) ((a)>(b)?(a):(b))
enum os_type_e { LINUX = 1, MACOS = 2, WINDOWS = 3, ANDROID = 4, OTHER = 255 };
typedef struct __attribute__((packed)) { uint8_t buttons; int16_t x; int16_t y; int8_t wheel; int8_t pan; uint8_t mode; } mouse_report_t;
typedef struct { int32_t move_x, move_y, wheel, pan, buttons; } mouse_values_t;
typedef struct { uint8_t data[8]; } uart_packet_t;
enum packet_type_e { LAYOUT_STATUS_MSG = 26 };
void queue_packet(const uint8_t *, enum packet_type_e, int);
uint64_t time_us_64(void);
typedef struct { uint8_t layout_enabled; uint8_t layout_relative; uint16_t jump_threshold; output_t output[2]; monitor_t monitors[MAX_MONITORS]; } config_t;
typedef struct { config_t config; uint8_t active_output; int16_t mouse_buttons; bool switch_lock, mouse_zoom, relative_mouse, gaming_mode; int16_t pointer_x, pointer_y; layout_status_t layout_status; } device_t;
extern device_t global_state;
void output_mouse_report(mouse_report_t *, device_t *);
void set_active_output(device_t *, uint8_t);
float calculate_mouse_acceleration_factor(int32_t, int32_t);
bool layout_active(device_t *state);
void layout_process(device_t *state, mouse_values_t *values);
