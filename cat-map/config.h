#ifndef CONFIG_H
#define CONFIG_H

#include "mesh.h"

#define MAX_ZONES 16

typedef struct {
    Vec2 corners[4];
    char media[512];
    int  type;  /* 0=quad, 1=circle */
} ZoneConf;

int config_load(const char *path, ZoneConf *zones, int *n);
int config_save(const char *path, const ZoneConf *zones, int n);

#endif
