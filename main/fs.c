#include "fs.h"
#include "esp_spiffs.h"
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

static bool s_fs_ok = false;

static void make_path(const char *name, char *out, size_t out_sz) {
    if (name[0] == '/') {
        snprintf(out, out_sz, "/fs%s", name);
    } else {
        snprintf(out, out_sz, "/fs/%s", name);
    }
}

bool fs_init(void) {
    esp_vfs_spiffs_conf_t conf = {
        .base_path = "/fs",
        .partition_label = "storage",
        .max_files = 8,
        .format_if_mount_failed = true,
    };
    if (esp_vfs_spiffs_register(&conf) != ESP_OK) {
        return false;
    }
    s_fs_ok = true;

    // Seed starter files if not present
    struct stat st;
    if (stat("/fs/readme.txt", &st) != 0) {
        const char *readme =
            "Welcome to S3OS v0.2!\n"
            "Flash FS is persistent.\n"
            "Try: run demo.bas\n"
            "Or edit files in Notepad.\n";
        fs_write("readme.txt", readme, strlen(readme));
    }
    if (stat("/fs/demo.bas", &st) != 0) {
        const char *demo =
            "PRINT \"Hello from S3OS VM!\"\n"
            "FOR I = 1 TO 5\n"
            "PRINT I\n"
            "NEXT I\n"
            "BEEP 880, 60\n";
        fs_write("demo.bas", demo, strlen(demo));
    }
    if (stat("/fs/art.bas", &st) != 0) {
        const char *art =
            "CLS 0\n"
            "FOR I = 0 TO 15\n"
            "RECT I*5, I*3, 80, 60, I\n"
            "NEXT I\n"
            "LINE 0, 0, 159, 111, 1\n"
            "BEEP 660, 80\n";
        fs_write("art.bas", art, strlen(art));
    }
    if (stat("/fs/volt.s3app", &st) != 0) {
        const char *volt =
            "#NAME: VoltMeter IO4\n"
            "CLS 0\n"
            "TEXT 6, 8, \"IO4 Live mV:\", 5\n"
            "TEXT 6, 22, A, 6\n"
            "LET W = A / 24\n"
            "RECT 6, 40, 140, 14, 1\n"
            "RECT 7, 41, W, 12, 3\n"
            "TEXT 6, 68, \"Uptime s:\", 7\n"
            "TEXT 6, 80, T, 1\n";
        fs_write("volt.s3app", volt, strlen(volt));
    }
    if (stat("/fs/orbit.js", &st) != 0) {
        const char *orbit =
            "//NAME: Orbit JS Anim\n"
            "function draw() {\n"
            "  cls(0);\n"
            "  circle(80, 56, 12, 6);\n"
            "  let a = t * 6;\n"
            "  let x1 = 80 + cos(a) * 34 / 100;\n"
            "  let y1 = 56 + sin(a) * 28 / 100;\n"
            "  circle(x1, y1, 5, 5);\n"
            "  let x2 = x1 + cos(a * 3) * 12 / 100;\n"
            "  let y2 = y1 + sin(a * 3) * 10 / 100;\n"
            "  circle(x2, y2, 2, 1);\n"
            "  text(4, 4, \"JS 30FPS\", 3);\n"
            "}\n";
        fs_write("orbit.js", orbit, strlen(orbit));
    }
    return true;
}

void fs_unmount(void) {
    if (s_fs_ok) {
        esp_vfs_spiffs_unregister("storage");
        s_fs_ok = false;
    }
}

void fs_info(size_t *total_kb, size_t *used_kb) {
    size_t tot = 0, used = 0;
    if (s_fs_ok) {
        esp_spiffs_info("storage", &tot, &used);
    }
    if (total_kb) *total_kb = tot / 1024;
    if (used_kb) *used_kb = used / 1024;
}

int fs_list(fs_entry_t *entries, int max_entries) {
    if (!s_fs_ok) return 0;
    DIR *d = opendir("/fs");
    if (!d) return 0;
    int count = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && count < max_entries) {
        if (de->d_name[0] == '.') continue;
        char path[64];
        snprintf(path, sizeof(path), "/fs/%.32s", de->d_name);
        struct stat st;
        size_t sz = (stat(path, &st) == 0) ? (size_t)st.st_size : 0;
        strncpy(entries[count].name, de->d_name, FS_NAME_LEN - 1);
        entries[count].name[FS_NAME_LEN - 1] = '\0';
        entries[count].size = sz;
        count++;
    }
    closedir(d);
    return count;
}

int fs_read(const char *name, char *buf, size_t buf_sz) {
    if (!s_fs_ok || buf_sz == 0) return -1;
    char path[64];
    make_path(name, path, sizeof(path));
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(buf, 1, buf_sz - 1, f);
    buf[n] = '\0';
    fclose(f);
    return (int)n;
}

bool fs_write(const char *name, const char *data, size_t len) {
    if (!s_fs_ok) return false;
    char path[64];
    make_path(name, path, sizeof(path));
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    size_t n = fwrite(data, 1, len, f);
    fclose(f);
    return n == len;
}

bool fs_rename(const char *old_name, const char *new_name) {
    if (!s_fs_ok) return false;
    char p1[64], p2[64];
    make_path(old_name, p1, sizeof(p1));
    make_path(new_name, p2, sizeof(p2));
    return rename(p1, p2) == 0;
}

bool fs_delete(const char *name) {
    if (!s_fs_ok) return false;
    char path[64];
    make_path(name, path, sizeof(path));
    return unlink(path) == 0;
}
