#pragma once
#include <stdint.h>
#include <stdbool.h>

void rewind_init(void);
void rewind_capture_tick(int active_app_id);
void rewind_draw(int cx, int cy, int cw, int ch);
void rewind_click(int cx, int cy, int cw, int ch, int mx, int my);
bool rewind_key(uint8_t ch);
bool rewind_tick(void);
