#pragma once
#include "vdisp.h"
#include <stdbool.h>

void wm_init(void);
void wm_handle_input(const input_event_t *evt);
void wm_tick(void); // Periodic refresh (clock, sysmon)
void wm_render_if_needed(void);
