#include "math3d.h"

#define NEAR_PLANE_Z 0.6f
#define FAR_FADE_DIST 340.0f

Viewport viewport_create(int width, int height, float fov_deg) {
    Viewport vp;
    vp.width = width;
    vp.height = height;
    vp.fov_rad = fov_deg * (3.14159265f / 180.0f);
    vp.focal_len = (width * 0.5f) / tanf(vp.fov_rad * 0.5f);
    vp.horizon_y = height * 0.52f;
    return vp;
}

Vec3 world_to_camera(Vec3 p, const Camera *cam) {
    float dx = p.x - cam->x;
    float dy = p.y - cam->y;
    float dz = p.z - cam->z;
    float c = cosf(cam->yaw);
    float s = sinf(cam->yaw);
    Vec3 out;
    out.x = dx * c - dz * s;
    out.y = dy;
    out.z = dx * s + dz * c;
    return out;
}

bool project_line_3d(Vec3 a_world, Vec3 b_world, const Camera *cam, const Viewport *vp,
                     int *x0, int *y0, int *x1, int *y1, float *avg_z) {
    Vec3 a = world_to_camera(a_world, cam);
    Vec3 b = world_to_camera(b_world, cam);

    if (a.z < NEAR_PLANE_Z && b.z < NEAR_PLANE_Z) {
        return false;
    }

    if (a.z < NEAR_PLANE_Z) {
        float t = (NEAR_PLANE_Z - a.z) / (b.z - a.z);
        a.x += (b.x - a.x) * t;
        a.y += (b.y - a.y) * t;
        a.z = NEAR_PLANE_Z;
    } else if (b.z < NEAR_PLANE_Z) {
        float t = (NEAR_PLANE_Z - b.z) / (a.z - b.z);
        b.x += (a.x - b.x) * t;
        b.y += (a.y - b.y) * t;
        b.z = NEAR_PLANE_Z;
    }

    float hy = vp->horizon_y + cam->pitch_offset;
    float cx = vp->width * 0.5f;

    float sx0 = (a.x / a.z) * vp->focal_len;
    float sy0 = -(a.y / a.z) * vp->focal_len;
    float sx1 = (b.x / b.z) * vp->focal_len;
    float sy1 = -(b.y / b.z) * vp->focal_len;

    if (fabsf(cam->roll) > 1e-4f) {
        float cr = cosf(cam->roll);
        float sr = sinf(cam->roll);
        float rx0 = sx0 * cr + sy0 * sr;
        float ry0 = -sx0 * sr + sy0 * cr;
        float rx1 = sx1 * cr + sy1 * sr;
        float ry1 = -sx1 * sr + sy1 * cr;
        sx0 = rx0; sy0 = ry0;
        sx1 = rx1; sy1 = ry1;
    }

    *x0 = (int)(cx + sx0);
    *y0 = (int)(hy + sy0);
    *x1 = (int)(cx + sx1);
    *y1 = (int)(hy + sy1);

    if (avg_z) {
        *avg_z = 0.5f * (a.z + b.z);
    }

    /* Quick reject if completely offscreen on one side */
    if ((*x0 < -200 && *x1 < -200) || (*x0 > vp->width + 200 && *x1 > vp->width + 200) ||
        (*y0 < -200 && *y1 < -200) || (*y0 > vp->height + 200 && *y1 > vp->height + 200)) {
        return false;
    }

    return true;
}

void draw_line_3d(SDL_Renderer *ren, Vec3 a_world, Vec3 b_world, const Camera *cam,
                  const Viewport *vp, Uint8 r, Uint8 g, Uint8 b, bool dist_fade) {
    int x0, y0, x1, y1;
    float avg_z = 0.0f;
    if (!project_line_3d(a_world, b_world, cam, vp, &x0, &y0, &x1, &y1, &avg_z)) {
        return;
    }

    if (dist_fade) {
        float factor = 1.0f - (avg_z / FAR_FADE_DIST);
        if (factor < 0.18f) factor = 0.18f;
        if (factor > 1.0f) factor = 1.0f;
        r = (Uint8)(r * factor);
        g = (Uint8)(g * factor);
        b = (Uint8)(b * factor);
    }

    SDL_SetRenderDrawColor(ren, r, g, b, 255);
    SDL_RenderDrawLine(ren, x0, y0, x1, y1);
}
