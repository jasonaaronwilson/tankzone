#ifndef WORLD_H
#define WORLD_H

#include "math3d.h"
#include <SDL.h>
#include <stdbool.h>

#define WORLD_HALF_SIZE_TANK 300.0f
#define WORLD_HALF_SIZE_HELI 660.0f
#define MAX_LAKES 14
#define MAX_LAKE_VERTS 14
#define MAX_BUILDINGS 48
#define MAX_FENCES 32
#define MAX_FENCE_PTS 7
#define MAX_TREES 110
#define MAX_SHRUBS 140
#define MAX_RIVER_PTS 24
#define MOUNTAIN_SEGMENTS 48

typedef enum {
    BLDG_COTTAGE = 0,
    BLDG_COLONIAL,
    BLDG_BARN,
    BLDG_BRICK
} BuildingType;

typedef enum {
    TREE_PINE = 0,
    TREE_OAK,
    TREE_CYPRESS,
    TREE_DEAD
} TreeType;

typedef enum {
    SHRUB_BRAMBLE = 0,
    SHRUB_FERN,
    SHRUB_SAGE
} ShrubType;

typedef struct {
    float x, z;
    float base_y;
    float height;
    float radius;
    float yaw;
    ShrubType type;
} Shrub;

typedef struct {
    float x, z;
    float base_y;
    float height;
    float radius;
    float yaw;
    TreeType type;
} Tree;

typedef struct {
    float x, z;
    float base_y;
    float hx, hz;
    float height;
    float yaw;
    BuildingType type;
    int hp;
    int max_hp;
} Building;

typedef struct {
    float cx, cz;
    float water_y;
    float bound_r;
    int num_verts;
    float vx[MAX_LAKE_VERTS];
    float vz[MAX_LAKE_VERTS];
} Lake;

typedef struct {
    int num_pts;
    float px[MAX_FENCE_PTS];
    float py[MAX_FENCE_PTS];
    float pz[MAX_FENCE_PTS];
    float height;
    int seg_hp[MAX_FENCE_PTS - 1];
} Fence;

typedef struct {
    int num_pts;
    float rx[MAX_RIVER_PTS];
    float rz[MAX_RIVER_PTS];
    float water_y[MAX_RIVER_PTS];
    float half_width;
    float bridge_x, bridge_z;
    float bridge_yaw;
    float bridge_hw, bridge_hl;
} River;

typedef struct {
    unsigned int seed;
    int board_num;
    float half_size;

    float spawn_x, spawn_z, spawn_yaw;
    float goal_x, goal_z;
    float terrain_phase[4];

    River river;

    int num_lakes;
    Lake lakes[MAX_LAKES];

    int num_buildings;
    Building buildings[MAX_BUILDINGS];

    int num_fences;
    Fence fences[MAX_FENCES];

    int num_trees;
    Tree trees[MAX_TREES];

    int num_shrubs;
    Shrub shrubs[MAX_SHRUBS];

    float mountain_x[MOUNTAIN_SEGMENTS];
    float mountain_z[MOUNTAIN_SEGMENTS];
    float mountain_y[MOUNTAIN_SEGMENTS];
} World;

void world_generate(World *w, int board_num, unsigned int seed, float half_size);
void world_render(const World *w, SDL_Renderer *ren, const Camera *cam, const Viewport *vp, float time_sec);

/* Collision & spatial queries */
float world_height_at(const World *w, float x, float z);
bool world_is_point_blocked_for_tank(const World *w, float x, float z, float radius);
void world_resolve_tank_collision(const World *w, float *x, float *z, float radius);
bool world_point_hits_building(const World *w, float x, float y, float z);
bool world_damage_at_point(World *w, float x, float y, float z, bool *destroyed_out);
bool world_has_line_of_sight(const World *w, float x0, float z0, float x1, float z1);

#endif
