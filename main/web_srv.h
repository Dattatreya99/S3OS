#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

void web_srv_start(void);
bool web_srv_running(void);
bool web_srv_pop_click(int *x, int *y);
bool web_srv_pop_key(uint8_t *ch);
bool web_srv_pop_run(char *name, size_t sz);
