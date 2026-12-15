#pragma once
#include <stdint.h>
#include <stdbool.h>

void smarthome_init(void);
void smarthome_draw(int cx, int cy, int cw, int ch);
void smarthome_click(int cx, int cy, int cw, int ch, int mx, int my);
bool smarthome_tick(void);
