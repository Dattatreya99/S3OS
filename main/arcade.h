#pragma once
#include <stdint.h>
#include <stdbool.h>

void arcade_init(void);
void arcade_draw(int cx, int cy, int cw, int ch);
bool arcade_click(int cx, int cy, int cw, int ch, int mx, int my);
bool arcade_key(uint8_t ch);
