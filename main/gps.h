#pragma once
#include <stdint.h>
#include <stdbool.h>

void gps_init(void);
void gps_draw(int cx, int cy, int cw, int ch);
void gps_click(int cx, int cy, int cw, int ch, int mx, int my);
bool gps_tick(void);
