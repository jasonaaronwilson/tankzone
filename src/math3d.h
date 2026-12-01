#ifndef MATH3D_H
#define MATH3D_H

#include <SDL.h>
#include <math.h>
#include <stdbool.h>

typedef struct {
    float x, y, z;
} Vec3;

typedef struct {
    float x, y, z;
    float yaw;
    float pitch_offset; /* subtle recoil/bump vertical screen shift */
    float roll;         /* banking roll angle in radians */
} Camera;

typedef struct {
    int width;
    int height;
    float fov_rad;
    float focal_len;
    float horizon_y;
} Viewport;

static inline Vec3 vec3(float x, float y, float z) {
    Vec3 v = {x, y, z};
    return v;
}

static inline Vec3 vec3_add(Vec3 a, Vec3 b) {
    return vec3(a.x + b.x, a.y + b.y, a.z + b.z);
}

static inline Vec3 vec3_sub(Vec3 a, Vec3 b) {
    return vec3(a.x - b.x, a.y - b.y, a.z - b.z);
}

static inline Vec3 vec3_scale(Vec3 v, float s) {
    return vec3(v.x * s, v.y * s, v.z * s);
}

static inline Vec3 vec3_rot_y(Vec3 v, float angle) {
    float c = cosf(angle);
    float s = sinf(angle);
    return vec3(v.x * c + v.z * s, v.y, -v.x * s + v.z * c);
}

Viewport viewport_create(int width, int height, float fov_deg);
Vec3 world_to_camera(Vec3 p, const Camera *cam);
bool project_line_3d(Vec3 a_world, Vec3 b_world, const Camera *cam, const Viewport *vp,
                     int *x0, int *y0, int *x1, int *y1, float *avg_z);
void draw_line_3d(SDL_Renderer *ren, Vec3 a_world, Vec3 b_world, const Camera *cam,
                  const Viewport *vp, Uint8 r, Uint8 g, Uint8 b, bool dist_fade);

#endif
