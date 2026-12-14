#pragma once
#include <stdint.h>
#include <stdbool.h>

#define VM_GFX_W 160
#define VM_GFX_H 112

typedef void (*vm_out_fn)(const char *line);

void vm_init(void);
uint16_t *vm_canvas(void);
bool vm_has_gfx(void);
void vm_run_script(const char *src, vm_out_fn out);
