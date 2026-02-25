#ifndef MESH_H
#define MESH_H

typedef struct { float x, y; } Vec2;

void mesh_generate(const Vec2 corners[4], int subdiv,
                   float *vertices, unsigned int *indices);
int mesh_vertex_count(int subdiv);
int mesh_index_count(int subdiv);

#endif
