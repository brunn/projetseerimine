#ifndef MESH_H
#define MESH_H

typedef struct { float x, y; } Vec2;

/* quad mesh */
void mesh_generate(const Vec2 corners[4], int subdiv,
                   float *vertices, unsigned int *indices);
int mesh_vertex_count(int subdiv);
int mesh_index_count(int subdiv);

/* circle mesh */
#define CIRCLE_SEGS 64
void mesh_generate_circle(Vec2 center, float radius,
                          float *vertices, unsigned int *indices);
int mesh_circle_vertex_count(void);
int mesh_circle_index_count(void);

#endif
