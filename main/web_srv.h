#pragma once
#include <stdbool.h>

void web_srv_start(void);
bool web_srv_running(void);
bool web_srv_pop_click(int *x, int *y);
