#include "mesh.h"

void mesh_generate(const Vec2 c[4], int s, float *v, unsigned int *idx)
{
    int cols = s + 1;
    /* vertices: bilinear interpolation of 4 corners */
    /* corners: 0=TL 1=TR 2=BR 3=BL */
    for (int j = 0; j <= s; j++) {
        float t = (float)j / s;
        for (int i = 0; i <= s; i++) {
            float u = (float)i / s;
            int k = (j * cols + i) * 4;
            v[k+0] = (1-t)*((1-u)*c[0].x + u*c[1].x) + t*((1-u)*c[3].x + u*c[2].x);
            v[k+1] = (1-t)*((1-u)*c[0].y + u*c[1].y) + t*((1-u)*c[3].y + u*c[2].y);
            v[k+2] = u;
            v[k+3] = t;
        }
    }
    /* indices: two triangles per grid cell */
    if (!idx) return;
    int n = 0;
    for (int j = 0; j < s; j++)
        for (int i = 0; i < s; i++) {
            int tl = j*cols+i, tr = tl+1, bl = tl+cols, br = bl+1;
            idx[n++] = tl; idx[n++] = bl; idx[n++] = tr;
            idx[n++] = tr; idx[n++] = bl; idx[n++] = br;
        }
}

int mesh_vertex_count(int s) { return (s+1)*(s+1); }
int mesh_index_count(int s)  { return s*s*6; }
