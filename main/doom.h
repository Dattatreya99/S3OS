#pragma once
#include <stdint.h>
#include <stdbool.h>

void doom_init(void);
void doom_draw(int cx, int cy, int cw, int ch);
void doom_click(int cx, int cy, int cw, int ch, int mx, int my);
bool doom_key(uint8_t ch);
bool doom_tick(void);
