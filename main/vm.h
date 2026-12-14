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

// Installable .s3app package runtime
bool vm_load_pkg(const char *filename, vm_out_fn out);
const char *vm_pkg_name(void);
bool vm_pkg_active(void);
void vm_pkg_close(void);
void vm_pkg_click(int x, int y);
void vm_pkg_key(uint8_t ch);
bool vm_pkg_tick(void);
