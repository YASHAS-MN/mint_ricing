#ifndef MAGELLAN_METRICS_H
#define MAGELLAN_METRICS_H
#include <stdbool.h>
typedef struct {
    char cpu[24], cpu_temp[24], ram[24], ram_pct[24], gpu[24], gpu_temp[24];
    char storage[48], disk_temp[24], disk_io[32], battery[24], power[24], swap[24], uptime[40];
} Stats;
void metrics_init(void);
void metrics_update(Stats *s);
#endif
