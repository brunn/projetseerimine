#include "config.h"
#include <stdio.h>
#include <string.h>

int config_load(const char *path, ZoneConf *z, int *n)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    *n = 0;
    char line[1024];
    while (*n < MAX_ZONES && fgets(line, sizeof(line), f)) {
        if (strncmp(line, "zone", 4) != 0) continue;
        if (!fgets(line, sizeof(line), f)) break;
        Vec2 *c = z[*n].corners;
        if (sscanf(line, "%f %f %f %f %f %f %f %f",
                   &c[0].x, &c[0].y, &c[1].x, &c[1].y,
                   &c[2].x, &c[2].y, &c[3].x, &c[3].y) != 8) break;
        z[*n].media[0] = 0;
        if (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = 0;
            strncpy(z[*n].media, line, 511);
        }
        (*n)++;
    }
    fclose(f);
    return 0;
}

int config_save(const char *path, const ZoneConf *z, int n)
{
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    for (int i = 0; i < n; i++) {
        const Vec2 *c = z[i].corners;
        fprintf(f, "zone\n%.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f\n%s\n",
                c[0].x, c[0].y, c[1].x, c[1].y,
                c[2].x, c[2].y, c[3].x, c[3].y,
                z[i].media);
    }
    fclose(f);
    return 0;
}
