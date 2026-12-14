#pragma once
#include <stdint.h>

#define FONT_W 6
#define FONT_H 8

const uint8_t *font_get_glyph(char c);
