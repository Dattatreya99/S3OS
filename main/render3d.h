#pragma once
#include <stdint.h>
#include <stdbool.h>

void render3d_init(void);
void render3d_free(void);
void render3d_draw(int cx, int cy, int cw, int ch);
void render3d_click(int cx, int cy, int cw, int ch, int mx, int my);
bool render3d_key(uint8_t ch);
bool render3d_tick(void);
