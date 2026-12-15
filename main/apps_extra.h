#pragma once
#include <stdint.h>
#include <stdbool.h>

void apps_extra_init(void);
void apps_extra_close(int id);
void apps_extra_draw(int id, int cx, int cy, int cw, int ch);
bool apps_extra_click(int id, int cx, int cy, int cw, int ch, int mx, int my);
bool apps_extra_key(int id, uint8_t ch);
bool apps_extra_tick(int active_id);
