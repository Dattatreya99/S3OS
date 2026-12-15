#pragma once
#include <stdint.h>
#include <stdbool.h>

void media_init(void);
void media_free(void);
void media_draw(int cx, int cy, int cw, int ch);
void media_click(int cx, int cy, int cw, int ch, int mx, int my);
bool media_key(uint8_t ch);
bool media_tick(void);
