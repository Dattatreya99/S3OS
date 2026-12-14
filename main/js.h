#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef void (*js_print_fn)(const char *line);

bool js_load_file(const char *filename, js_print_fn out);
bool js_active(void);
void js_close(void);
const char *js_app_name(void);
bool js_tick(void);
void js_click(int x, int y);
void js_key(uint8_t ch);
