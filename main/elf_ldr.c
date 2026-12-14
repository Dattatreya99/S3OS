#include "elf_ldr.h"
#include "gfx.h"
#include "vdisp.h"
#include "sensors.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint32_t e_entry;
    uint32_t e_phoff;
    uint32_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} __attribute__((packed)) elf32_ehdr_t;

typedef struct {
    uint32_t p_type;
    uint32_t p_offset;
    uint32_t p_vaddr;
    uint32_t p_paddr;
    uint32_t p_filesz;
    uint32_t p_memsz;
    uint32_t p_flags;
    uint32_t p_align;
} __attribute__((packed)) elf32_phdr_t;

bool elf_ldr_run(const char *filename, elf_out_fn out) {
    char path[48];
    snprintf(path, sizeof(path), "/fs/%s", filename);
    FILE *f = fopen(path, "rb");
    if (!f) { if (out) out("ELF not found"); return false; }

    elf32_ehdr_t eh;
    if (fread(&eh, 1, sizeof(eh), f) != sizeof(eh) ||
        eh.e_ident[0] != 0x7F || eh.e_ident[1] != 'E' || eh.e_ident[2] != 'L' || eh.e_ident[3] != 'F') {
        fclose(f);
        if (out) out("Bad ELF magic");
        return false;
    }
    if (eh.e_machine != 94) { // EM_XTENSA = 94
        fclose(f);
        if (out) out("Not Xtensa ELF");
        return false;
    }

    uint32_t min_v = 0xFFFFFFFF, max_v = 0;
    for (int i = 0; i < eh.e_phnum; i++) {
        elf32_phdr_t ph;
        fseek(f, eh.e_phoff + i * eh.e_phentsize, SEEK_SET);
        if (fread(&ph, 1, sizeof(ph), f) != sizeof(ph)) continue;
        if (ph.p_type == 1 && ph.p_memsz > 0) {
            if (ph.p_vaddr < min_v) min_v = ph.p_vaddr;
            if (ph.p_vaddr + ph.p_memsz > max_v) max_v = ph.p_vaddr + ph.p_memsz;
        }
    }
    if (max_v <= min_v || (max_v - min_v) > 65536) {
        fclose(f);
        if (out) out("ELF size invalid");
        return false;
    }

    size_t span = (size_t)(max_v - min_v);
    uint8_t *mem = heap_caps_malloc(span, MALLOC_CAP_EXEC | MALLOC_CAP_32BIT);
    if (!mem) {
        fclose(f);
        if (out) out("No EXEC RAM");
        return false;
    }
    memset(mem, 0, span);

    for (int i = 0; i < eh.e_phnum; i++) {
        elf32_phdr_t ph;
        fseek(f, eh.e_phoff + i * eh.e_phentsize, SEEK_SET);
        if (fread(&ph, 1, sizeof(ph), f) != sizeof(ph)) continue;
        if (ph.p_type == 1 && ph.p_filesz > 0) {
            fseek(f, ph.p_offset, SEEK_SET);
            fread(mem + (ph.p_vaddr - min_v), 1, ph.p_filesz, f);
        }
    }
    fclose(f);

    s3os_api_t api = {
        .fill_rect = gfx_fill_rect,
        .text = gfx_text,
        .beep = vdisp_beep,
        .read_adc = sensors_read_adc_mv,
    };
    typedef void (*elf_entry_fn)(const s3os_api_t *api);
    elf_entry_fn fn = (elf_entry_fn)(mem + (eh.e_entry - min_v));
    fn(&api);
    heap_caps_free(mem);
    if (out) out("ELF exited OK");
    return true;
}
