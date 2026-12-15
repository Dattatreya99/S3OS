#pragma once
#include <stdint.h>
#include <stdbool.h>

void chip8_init(void);
void chip8_free(void);
void chip8_draw(int cx, int cy, int cw, int ch);
void chip8_click(int cx, int cy, int cw, int ch, int mx, int my);
bool chip8_key(uint8_t ch);
bool chip8_tick(void);
