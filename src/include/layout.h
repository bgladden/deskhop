/*
 * This file is part of DeskHop (https://github.com/hrvach/deskhop).
 *
 * Custom screen layout: monitors of both computers placed freely on a shared
 * canvas (side by side, stacked, mixed sizes), with the pointer moving between
 * them in any direction.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 3.
 *
 * See the file LICENSE for the full license text.
 */
#pragma once

#include <stdbool.h>
#include "structs.h"
#include "hid_parser.h"

bool layout_active(device_t *state);
void layout_process(device_t *state, mouse_values_t *values);
void handle_layout_status_msg(uart_packet_t *packet, device_t *state);
