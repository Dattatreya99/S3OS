#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    void (*fill_rect)(int x, int y, int w, int h, uint16_t col);
    void (*text)(int x, int y, const char *s, uint16_t fg, uint16_t bg, bool trans);
    void (*beep)(uint16_t freq, uint16_t dur);
    void (*read_adc)(uint16_t mv_out[6]);
} s3os_api_t;

typedef void (*elf_out_fn)(const char *msg);

bool elf_ldr_run(const char *filename, elf_out_fn out);
