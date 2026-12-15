#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FS_MAX_FILES 32
#define FS_NAME_LEN  24

typedef struct {
    char name[FS_NAME_LEN];
    size_t size;
} fs_entry_t;

bool fs_init(void);
void fs_unmount(void);
void fs_info(size_t *total_kb, size_t *used_kb);
int  fs_list(fs_entry_t *entries, int max_entries);
int  fs_read(const char *name, char *buf, size_t buf_sz);
bool fs_write(const char *name, const char *data, size_t len);
bool fs_rename(const char *old_name, const char *new_name);
bool fs_delete(const char *name);
