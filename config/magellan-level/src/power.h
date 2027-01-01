#ifndef MAGELLAN_POWER_H
#define MAGELLAN_POWER_H
#include <dirent.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Only system power supplies count; e.g. a Bluetooth mouse battery does not.
typedef struct { int online, percent; } PowerState;

static bool power_read(const char *root, const char *name, const char *prop,
                       char *out, size_t len) {
    char path[PATH_MAX];
    int n = snprintf(path, sizeof path, "%s/%s/%s", root, name, prop);
    if (n < 0 || (size_t)n >= sizeof path) return false;
    FILE *f = fopen(path, "r");
    if (!f) return false;
    bool ok = fgets(out, len, f) != NULL;
    fclose(f);
    if (ok) out[strcspn(out, "\r\n")] = 0;
    return ok;
}
static int power_number(const char *root, const char *name, const char *prop) {
    char b[64], *end;
    if (!power_read(root, name, prop, b, sizeof b)) return -1;
    long v = strtol(b, &end, 10);
    if (end == b || *end || v < 0 || v > INT_MAX) return -1;
    return (int)v;
}
static PowerState power_read_state(const char *root) {
    PowerState s = {-1, -1};
    DIR *dir = opendir(root);
    if (!dir) return s;
    struct dirent *ent;
    long sum = 0, batteries = 0;
    while ((ent = readdir(dir))) {
        const char *name = ent->d_name;
        if (name[0] == '.') continue;
        char type[64], scope[64];
        if (!power_read(root, name, "type", type, sizeof type)) continue;
        if (power_read(root, name, "scope", scope, sizeof scope) &&
            !strcmp(scope, "Device")) continue;
        if (!strcmp(type, "Battery")) {
            if (power_number(root, name, "present") == 0) continue;
            int pct = power_number(root, name, "capacity");
            if (pct >= 0 && pct <= 100) { sum += pct; batteries++; }
        } else {
            int v = power_number(root, name, "online");
            if (v == 0 || v == 1) {
                if (s.online < 0 || v > s.online) s.online = v;
            }
        }
    }
    closedir(dir);
    if (batteries) s.percent = (int)((sum + batteries / 2) / batteries);
    return s;
}
// Seed silently, ignore duplicate power_supply events and capacity-only updates.
static bool power_transition(PowerState *old, PowerState next) {
    if (next.online < 0) return false;
    bool changed = old->online >= 0 && old->online != next.online;
    *old = next;
    return changed;
}
#endif
