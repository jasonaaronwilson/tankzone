#include "world.h"
#include <math.h>
#include <stddef.h>

static unsigned int rng_state = 1;

static void rng_seed(unsigned int s) {
    rng_state = s ? s : 0x12345678u;
}

static unsigned int rng_next(void) {
    unsigned int x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static float rng_float(float lo, float hi) {
    float t = (float)(rng_next() & 0x00FFFFFFu) / (float)0x01000000u;
    return lo + t * (hi - lo);
}

static int rng_int(int lo, int hi) {
    if (hi <= lo) return lo;
    return lo + (int)(rng_next() % (unsigned int)(hi - lo + 1));
}

static float dist_sq(float x0, float z0, float x1, float z1) {
    float dx = x1 - x0;
    float dz = z1 - z0;
    return dx * dx + dz * dz;
}

/* Closest point on segment (ax, az)-(bx, bz) to (px, pz) */
static void closest_point_on_seg(float px, float pz, float ax, float az, float bx, float bz,
                                 float *ox, float *oz) {
    float abx = bx - ax;
    float abz = bz - az;
    float len2 = abx * abx + abz * abz;
    if (len2 < 1e-6f) {
        *ox = ax;
        *oz = az;
        return;
    }
    float t = ((px - ax) * abx + (pz - az) * abz) / len2;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    *ox = ax + abx * t;
    *oz = az + abz * t;
}

static bool point_in_lake(const Lake *lk, float x, float z) {
    bool inside = false;
    int n = lk->num_verts;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        float xi = lk->vx[i], zi = lk->vz[i];
        float xj = lk->vx[j], zj = lk->vz[j];
        bool intersect = ((zi > z) != (zj > z)) &&
                         (x < (xj - xi) * (z - zi) / ((zj - zi) + 1e-7f) + xi);
        if (intersect) inside = !inside;
    }
    return inside;
}

static bool circle_hits_lake(const Lake *lk, float x, float z, float radius) {
    float max_r = lk->bound_r + radius;
    if (dist_sq(x, z, lk->cx, lk->cz) > max_r * max_r) {
        return false;
    }
    if (point_in_lake(lk, x, z)) {
        return true;
    }
    float r2 = radius * radius;
    int n = lk->num_verts;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        float cx, cz;
        closest_point_on_seg(x, z, lk->vx[i], lk->vz[i], lk->vx[j], lk->vz[j], &cx, &cz);
        if (dist_sq(x, z, cx, cz) < r2) {
            return true;
        }
    }
    return false;
}

static bool circle_hits_building(const Building *b, float x, float z, float radius) {
    float dx = x - b->x;
    float dz = z - b->z;
    float c = cosf(-b->yaw);
    float s = sinf(-b->yaw);
    float lx = dx * c - dz * s;
    float lz = dx * s + dz * c;

    float clx = lx;
    if (clx < -b->hx) clx = -b->hx;
    if (clx > b->hx) clx = b->hx;

    float clz = lz;
    if (clz < -b->hz) clz = -b->hz;
    if (clz > b->hz) clz = b->hz;

    float ex = lx - clx;
    float ez = lz - clz;
    return (ex * ex + ez * ez) < (radius * radius);
}

static bool circle_hits_fence(const Fence *f, float x, float z, float radius) {
    float r2 = radius * radius;
    for (int i = 0; i < f->num_pts - 1; i++) {
        if (f->seg_hp[i] <= 0) continue;
        float cx, cz;
        closest_point_on_seg(x, z, f->px[i], f->pz[i], f->px[i + 1], f->pz[i + 1], &cx, &cz);
        if (dist_sq(x, z, cx, cz) < r2) {
            return true;
        }
    }
    return false;
}

static float river_closest(const River *rv, float x, float z, float *out_cx, float *out_cz, float *out_wy) {
    float best_d2 = 1e12f;
    float best_cx = x, best_cz = z, best_wy = 0.0f;
    for (int i = 0; i < rv->num_pts - 1; i++) {
        float ax = rv->rx[i], az = rv->rz[i];
        float bx = rv->rx[i + 1], bz = rv->rz[i + 1];
        float abx = bx - ax, abz = bz - az;
        float len2 = abx * abx + abz * abz;
        float t = (len2 > 1e-6f) ? ((x - ax) * abx + (z - az) * abz) / len2 : 0.0f;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        float cx = ax + abx * t;
        float cz = az + abz * t;
        float d2 = dist_sq(x, z, cx, cz);
        if (d2 < best_d2) {
            best_d2 = d2;
            best_cx = cx;
            best_cz = cz;
            best_wy = rv->water_y[i] + (rv->water_y[i + 1] - rv->water_y[i]) * t;
        }
    }
    if (out_cx) *out_cx = best_cx;
    if (out_cz) *out_cz = best_cz;
    if (out_wy) *out_wy = best_wy;
    return sqrtf(best_d2);
}

static bool is_on_bridge(const River *rv, float x, float z, float margin) {
    if (rv->num_pts < 2) return false;
    float dx = x - rv->bridge_x;
    float dz = z - rv->bridge_z;
    float c = cosf(-rv->bridge_yaw);
    float s = sinf(-rv->bridge_yaw);
    float lx = dx * c - dz * s;
    float lz = dx * s + dz * c;
    return fabsf(lx) <= (rv->bridge_hw - margin) && fabsf(lz) <= (rv->bridge_hl + 2.0f);
}

static bool circle_hits_river(const River *rv, float x, float z, float radius) {
    if (rv->num_pts < 2) return false;
    if (is_on_bridge(rv, x, z, 0.0f)) return false;
    float d = river_closest(rv, x, z, NULL, NULL, NULL);
    return d < (rv->half_width + radius);
}

bool world_is_point_blocked_for_tank(const World *w, float x, float z, float radius) {
    float hs = w->half_size;
    if (x < -hs + radius || x > hs - radius ||
        z < -hs + radius || z > hs - radius) {
        return true;
    }
    if (circle_hits_river(&w->river, x, z, radius)) return true;
    for (int i = 0; i < w->num_lakes; i++) {
        if (circle_hits_lake(&w->lakes[i], x, z, radius)) return true;
    }
    for (int i = 0; i < w->num_buildings; i++) {
        if (w->buildings[i].hp > 0 && circle_hits_building(&w->buildings[i], x, z, radius)) return true;
    }
    for (int i = 0; i < w->num_fences; i++) {
        if (circle_hits_fence(&w->fences[i], x, z, radius)) return true;
    }
    for (int i = 0; i < w->num_trees; i++) {
        float tr = w->trees[i].radius * 0.35f + radius;
        if (dist_sq(x, z, w->trees[i].x, w->trees[i].z) < tr * tr) return true;
    }
    return false;
}

void world_resolve_tank_collision(const World *w, float *x, float *z, float radius) {
    /* Arena bounds */
    float limit = w->half_size - radius;
    if (*x < -limit) *x = -limit;
    if (*x > limit) *x = limit;
    if (*z < -limit) *z = -limit;
    if (*z > limit) *z = limit;

    /* Buildings (OBB push-out) */
    for (int i = 0; i < w->num_buildings; i++) {
        const Building *b = &w->buildings[i];
        if (b->hp <= 0) continue;
        float dx = *x - b->x;
        float dz = *z - b->z;
        float c = cosf(-b->yaw);
        float s = sinf(-b->yaw);
        float lx = dx * c - dz * s;
        float lz = dx * s + dz * c;

        float clx = fmaxf(-b->hx, fminf(b->hx, lx));
        float clz = fmaxf(-b->hz, fminf(b->hz, lz));

        float ex = lx - clx;
        float ez = lz - clz;
        float d2 = ex * ex + ez * ez;

        if (d2 < radius * radius) {
            float push_lx = 0.0f, push_lz = 0.0f;
            if (d2 > 1e-6f) {
                float d = sqrtf(d2);
                float pen = radius - d;
                push_lx = (ex / d) * pen;
                push_lz = (ez / d) * pen;
            } else {
                /* Center inside box: push out along nearest face */
                float ox = b->hx - fabsf(lx);
                float oz = b->hz - fabsf(lz);
                if (ox < oz) {
                    push_lx = (lx >= 0.0f ? 1.0f : -1.0f) * (ox + radius);
                } else {
                    push_lz = (lz >= 0.0f ? 1.0f : -1.0f) * (oz + radius);
                }
            }
            float cw = cosf(b->yaw);
            float sw = sinf(b->yaw);
            *x += push_lx * cw - push_lz * sw;
            *z += push_lx * sw + push_lz * cw;
        }
    }

    /* Fences (segment push-out) */
    for (int i = 0; i < w->num_fences; i++) {
        const Fence *f = &w->fences[i];
        for (int s = 0; s < f->num_pts - 1; s++) {
            if (f->seg_hp[s] <= 0) continue;
            float cx, cz;
            closest_point_on_seg(*x, *z, f->px[s], f->pz[s], f->px[s + 1], f->pz[s + 1], &cx, &cz);
            float dx = *x - cx;
            float dz = *z - cz;
            float d2 = dx * dx + dz * dz;
            if (d2 < radius * radius && d2 > 1e-6f) {
                float d = sqrtf(d2);
                float pen = radius - d;
                *x += (dx / d) * pen;
                *z += (dz / d) * pen;
            }
        }
    }

    /* Lakes (push away from shoreline) */
    for (int i = 0; i < w->num_lakes; i++) {
        const Lake *lk = &w->lakes[i];
        float max_r = lk->bound_r + radius;
        if (dist_sq(*x, *z, lk->cx, lk->cz) > max_r * max_r) continue;

        bool inside = point_in_lake(lk, *x, *z);
        float best_d2 = 1e9f;
        float best_cx = *x, best_cz = *z;
        int n = lk->num_verts;
        for (int v = 0; v < n; v++) {
            int vn = (v + 1) % n;
            float cx, cz;
            closest_point_on_seg(*x, *z, lk->vx[v], lk->vz[v], lk->vx[vn], lk->vz[vn], &cx, &cz);
            float d2 = dist_sq(*x, *z, cx, cz);
            if (d2 < best_d2) {
                best_d2 = d2;
                best_cx = cx;
                best_cz = cz;
            }
        }

        if (inside) {
            float dx = best_cx - *x;
            float dz = best_cz - *z;
            float d = sqrtf(dx * dx + dz * dz);
            if (d > 1e-4f) {
                *x = best_cx + (dx / d) * radius;
                *z = best_cz + (dz / d) * radius;
            } else {
                float rx = *x - lk->cx;
                float rz = *z - lk->cz;
                float rd = sqrtf(rx * rx + rz * rz) + 1e-4f;
                *x += (rx / rd) * radius;
                *z += (rz / rd) * radius;
            }
        } else if (best_d2 < radius * radius && best_d2 > 1e-6f) {
            float d = sqrtf(best_d2);
            float pen = radius - d;
            *x += ((*x - best_cx) / d) * pen;
            *z += ((*z - best_cz) / d) * pen;
        }
    }

    /* River (push tanks onto banks unless crossing the bridge) */
    if (w->river.num_pts >= 2 && !is_on_bridge(&w->river, *x, *z, radius * 0.4f)) {
        float cx, cz;
        float d = river_closest(&w->river, *x, *z, &cx, &cz, NULL);
        float min_d = w->river.half_width + radius;
        if (d < min_d && d > 1e-4f) {
            float pen = min_d - d;
            *x += ((*x - cx) / d) * pen;
            *z += ((*z - cz) / d) * pen;
        }
    }

    /* Trees (trunk push-out) */
    for (int i = 0; i < w->num_trees; i++) {
        const Tree *t = &w->trees[i];
        float trunk_r = t->radius * 0.32f;
        float min_d = trunk_r + radius;
        float dx = *x - t->x;
        float dz = *z - t->z;
        float d2 = dx * dx + dz * dz;
        if (d2 < min_d * min_d && d2 > 1e-6f) {
            float d = sqrtf(d2);
            float pen = min_d - d;
            *x += (dx / d) * pen;
            *z += (dz / d) * pen;
        }
    }
}

static float raw_terrain_height(const World *w, float x, float z) {
    /* Attenuate elevation along the main spawn->goal corridor; keep full hills off to the sides */
    float cx, cz;
    closest_point_on_seg(x, z, w->spawn_x, w->spawn_z, w->goal_x, w->goal_z, &cx, &cz);
    float perp_d = sqrtf(dist_sq(x, z, cx, cz));
    float t_lat = (perp_d - 55.0f) / 95.0f;
    if (t_lat < 0.0f) t_lat = 0.0f;
    if (t_lat > 1.0f) t_lat = 1.0f;
    float s = t_lat * t_lat * (3.0f - 2.0f * t_lat);
    float amp = 0.35f + 0.65f * s;

    float wave = 4.5f * sinf(x * 0.036f + w->terrain_phase[0]) * cosf(z * 0.034f + w->terrain_phase[1])
        + 2.4f * sinf((x + z) * 0.048f + w->terrain_phase[2])
        + 1.4f * cosf((x - z) * 0.064f + w->terrain_phase[3]);
    return 7.5f + amp * wave;
}

float world_height_at(const World *w, float x, float z) {
    float h = raw_terrain_height(w, x, z);
    if (w->river.num_pts >= 2) {
        float rwy = 0.0f;
        float d = river_closest(&w->river, x, z, NULL, NULL, &rwy);
        float bank_outer = w->river.half_width + 10.0f;
        if (is_on_bridge(&w->river, x, z, 0.0f)) {
            return rwy + 1.85f;
        }
        if (d <= w->river.half_width) {
            h = rwy;
        } else if (d < bank_outer) {
            float t = (d - w->river.half_width) / 10.0f;
            float s = t * t * (3.0f - 2.0f * t);
            h = rwy + (h - rwy) * s;
        }
    }
    for (int i = 0; i < w->num_lakes; i++) {
        const Lake *lk = &w->lakes[i];
        float dx = x - lk->cx;
        float dz = z - lk->cz;
        float d2 = dx * dx + dz * dz;
        float outer = lk->bound_r + 16.0f;
        if (d2 < outer * outer) {
            float d = sqrtf(d2);
            if (d <= lk->bound_r) {
                return lk->water_y;
            }
            float t = (d - lk->bound_r) / 16.0f;
            float s = t * t * (3.0f - 2.0f * t);
            h = lk->water_y + (h - lk->water_y) * s;
        }
    }
    return h;
}

bool world_point_hits_building(const World *w, float x, float y, float z) {
    for (int i = 0; i < w->num_buildings; i++) {
        const Building *b = &w->buildings[i];
        if (b->hp <= 0) continue;
        if (y < b->base_y || y > b->base_y + b->height) continue;
        if (circle_hits_building(b, x, z, 0.35f)) {
            return true;
        }
    }
    return false;
}

bool world_damage_at_point(World *w, float x, float y, float z, bool *destroyed_out) {
    if (destroyed_out) *destroyed_out = false;

    for (int i = 0; i < w->num_buildings; i++) {
        Building *b = &w->buildings[i];
        if (b->hp <= 0) continue;
        if (y < b->base_y || y > b->base_y + b->height) continue;
        if (circle_hits_building(b, x, z, 0.45f)) {
            b->hp--;
            if (b->hp <= 0 && destroyed_out) *destroyed_out = true;
            return true;
        }
    }

    for (int i = 0; i < w->num_fences; i++) {
        Fence *f = &w->fences[i];
        for (int s = 0; s < f->num_pts - 1; s++) {
            if (f->seg_hp[s] <= 0) continue;
            float fy = 0.5f * (f->py[s] + f->py[s + 1]);
            if (y < fy - 0.5f || y > fy + f->height + 0.6f) continue;
            float cx, cz;
            closest_point_on_seg(x, z, f->px[s], f->pz[s], f->px[s + 1], f->pz[s + 1], &cx, &cz);
            if (dist_sq(x, z, cx, cz) < 0.75f * 0.75f) {
                f->seg_hp[s]--;
                if (f->seg_hp[s] <= 0 && destroyed_out) *destroyed_out = true;
                return true;
            }
        }
    }

    return false;
}

bool world_has_line_of_sight(const World *w, float x0, float z0, float x1, float z1) {
    float y0 = world_height_at(w, x0, z0) + 2.3f;
    float y1 = world_height_at(w, x1, z1) + 2.3f;
    float dx = x1 - x0;
    float dz = z1 - z0;
    float dist = sqrtf(dx * dx + dz * dz);
    int steps = (int)(dist / 4.0f);
    if (steps < 2) steps = 2;
    for (int s = 1; s < steps; s++) {
        float t = (float)s / (float)steps;
        float px = x0 + dx * t;
        float py = y0 + (y1 - y0) * t;
        float pz = z0 + dz * t;
        if (py < world_height_at(w, px, pz) + 0.3f) {
            return false;
        }
        if (world_point_hits_building(w, px, py, pz)) {
            return false;
        }
    }
    return true;
}

void world_generate(World *w, int board_num, unsigned int seed, float half_size) {
    w->seed = seed;
    w->board_num = board_num;
    w->half_size = half_size;
    float hs = half_size;
    float scale = hs / WORLD_HALF_SIZE_TANK;
    w->num_lakes = 0;
    w->num_buildings = 0;
    w->num_fences = 0;
    w->num_trees = 0;
    w->num_shrubs = 0;

    rng_seed(seed);

    for (int i = 0; i < 4; i++) {
        w->terrain_phase[i] = rng_float(0.0f, 6.283185f);
    }

    /* Choose opposite-side Spawn and Goal positions */
    float edge = hs - 26.0f;
    int side = rng_int(0, 3);
    float lat0 = rng_float(-80.0f * scale, 80.0f * scale);
    float lat1 = rng_float(-80.0f * scale, 80.0f * scale);
    if (side == 0) { /* South -> North */
        w->spawn_x = lat0; w->spawn_z = -edge; w->spawn_yaw = 0.0f;
        w->goal_x  = lat1; w->goal_z  =  edge;
    } else if (side == 1) { /* North -> South */
        w->spawn_x = lat0; w->spawn_z =  edge; w->spawn_yaw = 3.14159265f;
        w->goal_x  = lat1; w->goal_z  = -edge;
    } else if (side == 2) { /* West -> East */
        w->spawn_x = -edge; w->spawn_z = lat0; w->spawn_yaw = 1.5707963f;
        w->goal_x  =  edge; w->goal_z  = lat1;
    } else { /* East -> West */
        w->spawn_x =  edge; w->spawn_z = lat0; w->spawn_yaw = -1.5707963f;
        w->goal_x  = -edge; w->goal_z  = lat1;
    }

    /* Generate distant mountain ring */
    int volcano_idx = rng_int(4, MOUNTAIN_SEGMENTS - 5);
    for (int i = 0; i < MOUNTAIN_SEGMENTS; i++) {
        float ang = (float)i * (2.0f * 3.14159265f / MOUNTAIN_SEGMENTS);
        float rad = hs + 220.0f + rng_float(-20.0f, 20.0f);
        w->mountain_x[i] = sinf(ang) * rad;
        w->mountain_z[i] = cosf(ang) * rad;
        if (i == volcano_idx) {
            w->mountain_y[i] = 64.0f;
        } else if (i == volcano_idx - 1 || i == volcano_idx + 1) {
            w->mountain_y[i] = 42.0f;
        } else {
            w->mountain_y[i] = rng_float(14.0f, 40.0f);
        }
    }

    /* 0. Generate Procedural River between Spawn and Goal + Bridge */
    {
        River *rv = &w->river;
        rv->num_pts = MAX_RIVER_PTS;
        rv->half_width = rng_float(8.5f, 11.5f);

        float sgx = w->goal_x - w->spawn_x;
        float sgz = w->goal_z - w->spawn_z;
        float sg_len = sqrtf(sgx * sgx + sgz * sgz) + 1e-4f;
        float dir_x = sgx / sg_len;
        float dir_z = sgz / sg_len;
        float perp_x = -dir_z;
        float perp_z =  dir_x;

        float mid_t = rng_float(0.42f, 0.58f);
        float mid_x = w->spawn_x + sgx * mid_t;
        float mid_z = w->spawn_z + sgz * mid_t;
        float r_phase = rng_float(0.0f, 6.283185f);
        float r_amp = rng_float(18.0f, 34.0f);
        float span = hs + 20.0f;

        for (int p = 0; p < rv->num_pts; p++) {
            float u = -span + (2.0f * span) * ((float)p / (float)(rv->num_pts - 1));
            float meander = sinf(u * 0.018f + r_phase) * r_amp;
            float rx = mid_x + perp_x * u + dir_x * meander;
            float rz = mid_z + perp_z * u + dir_z * meander;
            rv->rx[p] = rx;
            rv->rz[p] = rz;
            rv->water_y[p] = raw_terrain_height(w, rx, rz) - 1.8f;
        }

        /* Place a bridge across the river near the middle corridor */
        int b_idx = (rv->num_pts / 2) + rng_int(-2, 2);
        rv->bridge_x = 0.5f * (rv->rx[b_idx] + rv->rx[b_idx + 1]);
        rv->bridge_z = 0.5f * (rv->rz[b_idx] + rv->rz[b_idx + 1]);
        float rdx = rv->rx[b_idx + 1] - rv->rx[b_idx];
        float rdz = rv->rz[b_idx + 1] - rv->rz[b_idx];
        /* Bridge spans perpendicular to river tangent */
        rv->bridge_yaw = atan2f(-rdz, rdx);
        rv->bridge_hw = 6.8f;
        rv->bridge_hl = rv->half_width + 4.5f;
    }

    /* 1. Generate Lakes */
    int target_lakes = (scale > 1.5f) ? rng_int(9, MAX_LAKES) : rng_int(4, 7);
    for (int attempt = 0; attempt < 120 && w->num_lakes < target_lakes; attempt++) {
        float cx = rng_float(-hs + 40.0f, hs - 40.0f);
        float cz = rng_float(-hs + 40.0f, hs - 40.0f);
        float base_r = rng_float(14.0f, 28.0f);

        /* Keep clear of player spawn, goal, and river */
        float clr = (base_r + 28.0f) * (base_r + 28.0f);
        if (dist_sq(cx, cz, w->spawn_x, w->spawn_z) < clr) continue;
        if (dist_sq(cx, cz, w->goal_x, w->goal_z) < clr) continue;
        if (river_closest(&w->river, cx, cz, NULL, NULL, NULL) < w->river.half_width + base_r + 14.0f) continue;

        /* Keep clear of other lakes */
        bool overlap = false;
        for (int i = 0; i < w->num_lakes; i++) {
            float min_d = base_r + w->lakes[i].bound_r + 18.0f;
            if (dist_sq(cx, cz, w->lakes[i].cx, w->lakes[i].cz) < min_d * min_d) {
                overlap = true;
                break;
            }
        }
        if (overlap) continue;

        Lake *lk = &w->lakes[w->num_lakes++];
        lk->cx = cx;
        lk->cz = cz;
        lk->water_y = raw_terrain_height(w, cx, cz) - 0.35f;
        lk->num_verts = rng_int(10, MAX_LAKE_VERTS);
        float max_r = 0.0f;
        float phase = rng_float(0.0f, 6.28f);
        for (int v = 0; v < lk->num_verts; v++) {
            float ang = (float)v * (2.0f * 3.14159265f / lk->num_verts);
            float wobble = 0.78f + 0.25f * sinf(ang * 2.0f + phase) + rng_float(-0.08f, 0.12f);
            float r = base_r * wobble;
            if (r > max_r) max_r = r;
            lk->vx[v] = cx + cosf(ang) * r;
            lk->vz[v] = cz + sinf(ang) * r;
        }
        lk->bound_r = max_r;
    }

    /* 2. Generate Buildings */
    int target_bldgs = (scale > 1.5f) ? rng_int(34, MAX_BUILDINGS) : rng_int(18, 28);
    for (int attempt = 0; attempt < 320 && w->num_buildings < target_bldgs; attempt++) {
        float x = rng_float(-hs + 20.0f, hs - 20.0f);
        float z = rng_float(-hs + 20.0f, hs - 20.0f);
        float hx = rng_float(4.0f, 9.5f);
        float hz = rng_float(4.0f, 9.5f);
        float r_bound = sqrtf(hx * hx + hz * hz) + 4.0f;

        float clr = (r_bound + 24.0f) * (r_bound + 24.0f);
        if (dist_sq(x, z, w->spawn_x, w->spawn_z) < clr) continue;
        if (dist_sq(x, z, w->goal_x, w->goal_z) < clr) continue;
        if (river_closest(&w->river, x, z, NULL, NULL, NULL) < w->river.half_width + r_bound + 10.0f) continue;

        bool overlap = false;
        for (int i = 0; i < w->num_lakes; i++) {
            if (circle_hits_lake(&w->lakes[i], x, z, r_bound + 4.0f)) {
                overlap = true;
                break;
            }
        }
        if (overlap) continue;

        for (int i = 0; i < w->num_buildings; i++) {
            float br = sqrtf(w->buildings[i].hx * w->buildings[i].hx +
                             w->buildings[i].hz * w->buildings[i].hz);
            float min_d = r_bound + br + 8.0f;
            if (dist_sq(x, z, w->buildings[i].x, w->buildings[i].z) < min_d * min_d) {
                overlap = true;
                break;
            }
        }
        if (overlap) continue;

        Building *b = &w->buildings[w->num_buildings++];
        b->x = x;
        b->z = z;
        b->base_y = world_height_at(w, x, z);
        b->hx = hx;
        b->hz = hz;
        b->type = (BuildingType)rng_int(0, 3);
        b->yaw = rng_float(0.0f, 3.14159265f);
        b->max_hp = 3;
        b->hp = 3;
        if (b->type == BLDG_COTTAGE) {
            b->height = rng_float(7.5f, 10.5f);
        } else if (b->type == BLDG_COLONIAL) {
            b->height = rng_float(11.5f, 15.5f);
        } else if (b->type == BLDG_BARN) {
            b->height = rng_float(9.0f, 12.5f);
        } else { /* BLDG_BRICK */
            b->height = rng_float(9.5f, 13.5f);
        }
    }

    /* 3. Generate Fences */
    int target_fences = (scale > 1.5f) ? rng_int(20, MAX_FENCES) : rng_int(10, 18);
    for (int attempt = 0; attempt < 220 && w->num_fences < target_fences; attempt++) {
        Fence f;
        f.num_pts = rng_int(3, MAX_FENCE_PTS);
        f.height = 2.2f;

        float sx = rng_float(-hs + 25.0f, hs - 25.0f);
        float sz = rng_float(-hs + 25.0f, hs - 25.0f);
        float ang = rng_float(0.0f, 6.283185f);

        bool valid = true;
        for (int p = 0; p < f.num_pts; p++) {
            f.px[p] = sx;
            f.py[p] = world_height_at(w, sx, sz);
            f.pz[p] = sz;

            if (fabsf(sx) > hs - 12.0f || fabsf(sz) > hs - 12.0f ||
                dist_sq(sx, sz, w->spawn_x, w->spawn_z) < 22.0f * 22.0f ||
                dist_sq(sx, sz, w->goal_x, w->goal_z) < 22.0f * 22.0f ||
                river_closest(&w->river, sx, sz, NULL, NULL, NULL) < w->river.half_width + 8.0f) {
                valid = false;
                break;
            }
            for (int l = 0; l < w->num_lakes; l++) {
                if (circle_hits_lake(&w->lakes[l], sx, sz, 4.0f)) {
                    valid = false;
                    break;
                }
            }
            for (int b = 0; b < w->num_buildings; b++) {
                if (circle_hits_building(&w->buildings[b], sx, sz, 4.0f)) {
                    valid = false;
                    break;
                }
            }
            if (!valid) break;

            float seg_len = rng_float(8.0f, 14.0f);
            ang += rng_float(-0.55f, 0.55f);
            sx += sinf(ang) * seg_len;
            sz += cosf(ang) * seg_len;
        }

        if (valid) {
            for (int s = 0; s < f.num_pts - 1; s++) {
                f.seg_hp[s] = 2;
            }
            w->fences[w->num_fences++] = f;
        }
    }

    /* 4. Generate Trees */
    int target_trees = (scale > 1.5f) ? rng_int(80, MAX_TREES) : rng_int(44, 64);
    for (int attempt = 0; attempt < 420 && w->num_trees < target_trees; attempt++) {
        float tx = rng_float(-hs + 12.0f, hs - 12.0f);
        float tz = rng_float(-hs + 12.0f, hs - 12.0f);

        if (dist_sq(tx, tz, w->spawn_x, w->spawn_z) < 18.0f * 18.0f) continue;
        if (dist_sq(tx, tz, w->goal_x, w->goal_z) < 18.0f * 18.0f) continue;
        if (river_closest(&w->river, tx, tz, NULL, NULL, NULL) < w->river.half_width + 6.0f) continue;

        bool blocked = false;
        for (int l = 0; l < w->num_lakes && !blocked; l++) {
            if (circle_hits_lake(&w->lakes[l], tx, tz, 3.2f)) blocked = true;
        }
        for (int b = 0; b < w->num_buildings && !blocked; b++) {
            if (circle_hits_building(&w->buildings[b], tx, tz, 4.5f)) blocked = true;
        }
        for (int f = 0; f < w->num_fences && !blocked; f++) {
            if (circle_hits_fence(&w->fences[f], tx, tz, 3.0f)) blocked = true;
        }
        for (int t = 0; t < w->num_trees && !blocked; t++) {
            if (dist_sq(tx, tz, w->trees[t].x, w->trees[t].z) < 7.5f * 7.5f) blocked = true;
        }
        if (blocked) continue;

        Tree *tr = &w->trees[w->num_trees++];
        tr->x = tx;
        tr->z = tz;
        tr->base_y = world_height_at(w, tx, tz);
        tr->type = (TreeType)rng_int(0, 3);
        tr->yaw = rng_float(0.0f, 6.283185f);
        if (tr->type == TREE_PINE) {
            tr->height = rng_float(8.5f, 14.0f);
            tr->radius = rng_float(2.4f, 3.6f);
        } else if (tr->type == TREE_OAK) {
            tr->height = rng_float(7.5f, 12.0f);
            tr->radius = rng_float(3.0f, 4.4f);
        } else if (tr->type == TREE_CYPRESS) {
            tr->height = rng_float(10.0f, 15.5f);
            tr->radius = rng_float(1.4f, 2.1f);
        } else { /* TREE_DEAD */
            tr->height = rng_float(6.5f, 10.5f);
            tr->radius = rng_float(2.2f, 3.4f);
        }
    }

    /* 5. Generate Small Shrubs */
    int target_shrubs = (scale > 1.5f) ? rng_int(100, MAX_SHRUBS) : rng_int(55, 85);
    for (int attempt = 0; attempt < 450 && w->num_shrubs < target_shrubs; attempt++) {
        float sx = rng_float(-hs + 8.0f, hs - 8.0f);
        float sz = rng_float(-hs + 8.0f, hs - 8.0f);

        if (dist_sq(sx, sz, w->spawn_x, w->spawn_z) < 12.0f * 12.0f) continue;
        if (dist_sq(sx, sz, w->goal_x, w->goal_z) < 12.0f * 12.0f) continue;
        if (river_closest(&w->river, sx, sz, NULL, NULL, NULL) < w->river.half_width + 3.0f) continue;

        bool blocked = false;
        for (int l = 0; l < w->num_lakes && !blocked; l++) {
            if (circle_hits_lake(&w->lakes[l], sx, sz, 2.0f)) blocked = true;
        }
        for (int b = 0; b < w->num_buildings && !blocked; b++) {
            if (circle_hits_building(&w->buildings[b], sx, sz, 2.5f)) blocked = true;
        }
        if (blocked) continue;

        Shrub *sh = &w->shrubs[w->num_shrubs++];
        sh->x = sx;
        sh->z = sz;
        sh->base_y = world_height_at(w, sx, sz);
        sh->type = (ShrubType)rng_int(0, 2);
        sh->height = rng_float(1.2f, 2.1f);
        sh->radius = rng_float(1.1f, 1.9f);
        sh->yaw = rng_float(0.0f, 6.283185f);
    }
}

static Vec3 bldg_pt(const Building *b, float lx, float ly, float lz) {
    if (b->hp > 0 && b->hp < b->max_hp) {
        float dmg = (float)(b->max_hp - b->hp);
        float h_norm = ly / (b->height > 0.1f ? b->height : 1.0f);
        ly *= (1.0f - 0.22f * dmg);
        lx += h_norm * 1.6f * dmg;
        lz -= h_norm * 1.1f * dmg;
    }
    float c = cosf(b->yaw);
    float s = sinf(b->yaw);
    return vec3(b->x + lx * c - lz * s, b->base_y + ly, b->z + lx * s + lz * c);
}

static void draw_wire_box(SDL_Renderer *ren, const Building *b,
                          float hx, float hz, float y0, float y1,
                          const Camera *cam, const Viewport *vp,
                          Uint8 r, Uint8 g, Uint8 bl) {
    Vec3 p[8] = {
        bldg_pt(b, -hx, y0, -hz), bldg_pt(b,  hx, y0, -hz),
        bldg_pt(b,  hx, y0,  hz), bldg_pt(b, -hx, y0,  hz),
        bldg_pt(b, -hx, y1, -hz), bldg_pt(b,  hx, y1, -hz),
        bldg_pt(b,  hx, y1,  hz), bldg_pt(b, -hx, y1,  hz)
    };
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) % 4;
        draw_line_3d(ren, p[i], p[j], cam, vp, r, g, bl, true);
        draw_line_3d(ren, p[i + 4], p[j + 4], cam, vp, r, g, bl, true);
        draw_line_3d(ren, p[i], p[i + 4], cam, vp, r, g, bl, true);
    }
}

typedef enum {
    FACE_FRONT = 0, /* +z */
    FACE_BACK,      /* -z */
    FACE_RIGHT,     /* +x */
    FACE_LEFT       /* -x */
} WallFace;

static Vec3 face_pt(const Building *b, WallFace face, float u, float y, float offset) {
    switch (face) {
    case FACE_FRONT: return bldg_pt(b,  u, y,  b->hz + offset);
    case FACE_BACK:  return bldg_pt(b, -u, y, -b->hz - offset);
    case FACE_RIGHT: return bldg_pt(b,  b->hx + offset, y, -u);
    case FACE_LEFT:  return bldg_pt(b, -b->hx - offset, y,  u);
    }
    return bldg_pt(b, 0.0f, y, 0.0f);
}

static void draw_face_rect(SDL_Renderer *ren, const Building *b, WallFace face,
                           float u0, float y0, float u1, float y1,
                           const Camera *cam, const Viewport *vp,
                           Uint8 r, Uint8 g, Uint8 bl) {
    Vec3 p0 = face_pt(b, face, u0, y0, 0.0f);
    Vec3 p1 = face_pt(b, face, u1, y0, 0.0f);
    Vec3 p2 = face_pt(b, face, u1, y1, 0.0f);
    Vec3 p3 = face_pt(b, face, u0, y1, 0.0f);
    draw_line_3d(ren, p0, p1, cam, vp, r, g, bl, true);
    draw_line_3d(ren, p1, p2, cam, vp, r, g, bl, true);
    draw_line_3d(ren, p2, p3, cam, vp, r, g, bl, true);
    draw_line_3d(ren, p3, p0, cam, vp, r, g, bl, true);
}

static void draw_window(SDL_Renderer *ren, const Building *b, WallFace face,
                        float cu, float cy, float hw, float hh, bool cross,
                        const Camera *cam, const Viewport *vp) {
    draw_face_rect(ren, b, face, cu - hw, cy - hh, cu + hw, cy + hh, cam, vp, 0, 195, 70);
    if (cross) {
        draw_line_3d(ren, face_pt(b, face, cu, cy - hh, 0.0f),
                     face_pt(b, face, cu, cy + hh, 0.0f), cam, vp, 0, 130, 45, true);
        draw_line_3d(ren, face_pt(b, face, cu - hw, cy, 0.0f),
                     face_pt(b, face, cu + hw, cy, 0.0f), cam, vp, 0, 130, 45, true);
    }
}

static void draw_door(SDL_Renderer *ren, const Building *b, WallFace face,
                      float cu, float w, float h,
                      const Camera *cam, const Viewport *vp) {
    float hw = w * 0.5f;
    draw_face_rect(ren, b, face, cu - hw, 0.0f, cu + hw, h, cam, vp, 0, 235, 85);
    /* Inner door panel & threshold */
    draw_face_rect(ren, b, face, cu - hw * 0.7f, h * 0.1f, cu + hw * 0.7f, h * 0.9f,
                   cam, vp, 0, 145, 50);
}

static void draw_chimney(SDL_Renderer *ren, const Building *b,
                         float cx, float cz, float y0, float y1, float hw,
                         const Camera *cam, const Viewport *vp) {
    Vec3 p[8] = {
        bldg_pt(b, cx - hw, y0, cz - hw), bldg_pt(b, cx + hw, y0, cz - hw),
        bldg_pt(b, cx + hw, y0, cz + hw), bldg_pt(b, cx - hw, y0, cz + hw),
        bldg_pt(b, cx - hw, y1, cz - hw), bldg_pt(b, cx + hw, y1, cz - hw),
        bldg_pt(b, cx + hw, y1, cz + hw), bldg_pt(b, cx - hw, y1, cz + hw)
    };
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) % 4;
        draw_line_3d(ren, p[i + 4], p[j + 4], cam, vp, 0, 230, 75, true);
        draw_line_3d(ren, p[i], p[i + 4], cam, vp, 0, 200, 65, true);
    }
}

/* Style 1: Classic Gable-Roof Cottage with chimney, porch steps, door & cross-pane windows */
static void draw_house_cottage(SDL_Renderer *ren, const Building *b,
                               const Camera *cam, const Viewport *vp) {
    float wall_h = b->height * 0.62f;
    draw_wire_box(ren, b, b->hx, b->hz, 0.0f, wall_h, cam, vp, 0, 245, 80);

    /* Overhanging gable roof */
    float ex = b->hx * 1.10f;
    float ez = b->hz * 1.08f;
    Vec3 r0 = bldg_pt(b, 0.0f, b->height, -ez);
    Vec3 r1 = bldg_pt(b, 0.0f, b->height,  ez);
    Vec3 e[4] = {
        bldg_pt(b, -ex, wall_h * 0.94f, -ez), bldg_pt(b,  ex, wall_h * 0.94f, -ez),
        bldg_pt(b,  ex, wall_h * 0.94f,  ez), bldg_pt(b, -ex, wall_h * 0.94f,  ez)
    };
    draw_line_3d(ren, r0, r1, cam, vp, 0, 255, 95, true);
    draw_line_3d(ren, e[0], e[3], cam, vp, 0, 220, 75, true);
    draw_line_3d(ren, e[1], e[2], cam, vp, 0, 220, 75, true);
    draw_line_3d(ren, e[0], r0, cam, vp, 0, 240, 80, true);
    draw_line_3d(ren, e[1], r0, cam, vp, 0, 240, 80, true);
    draw_line_3d(ren, e[3], r1, cam, vp, 0, 240, 80, true);
    draw_line_3d(ren, e[2], r1, cam, vp, 0, 240, 80, true);

    /* Chimney */
    draw_chimney(ren, b, b->hx * 0.45f, -b->hz * 0.35f,
                 wall_h + (b->height - wall_h) * 0.45f, b->height + 1.4f, 0.65f, cam, vp);

    /* Front door + porch stoop + flanking windows */
    float door_h = fminf(wall_h * 0.62f, 3.4f);
    draw_door(ren, b, FACE_FRONT, 0.0f, 1.8f, door_h, cam, vp);
    draw_door(ren, b, FACE_BACK, 0.0f, 1.6f, door_h, cam, vp);

    /* Small porch awning over front door */
    Vec3 a0 = face_pt(b, FACE_FRONT, -1.3f, door_h + 0.35f, 0.0f);
    Vec3 a1 = face_pt(b, FACE_FRONT,  1.3f, door_h + 0.35f, 0.0f);
    Vec3 a2 = face_pt(b, FACE_FRONT,  1.3f, door_h + 0.1f,  1.2f);
    Vec3 a3 = face_pt(b, FACE_FRONT, -1.3f, door_h + 0.1f,  1.2f);
    draw_line_3d(ren, a0, a3, cam, vp, 0, 200, 70, true);
    draw_line_3d(ren, a1, a2, cam, vp, 0, 200, 70, true);
    draw_line_3d(ren, a3, a2, cam, vp, 0, 200, 70, true);

    float win_y = wall_h * 0.52f;
    float wu = b->hx * 0.56f;
    draw_window(ren, b, FACE_FRONT, -wu, win_y, 0.85f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_FRONT,  wu, win_y, 0.85f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_BACK,  -wu, win_y, 0.85f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_BACK,   wu, win_y, 0.85f, 0.85f, true, cam, vp);

    float swu = b->hz * 0.48f;
    draw_window(ren, b, FACE_RIGHT, -swu, win_y, 0.85f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_RIGHT,  swu, win_y, 0.85f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_LEFT,  -swu, win_y, 0.85f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_LEFT,   swu, win_y, 0.85f, 0.85f, true, cam, vp);
}

/* Style 2: Two-Story Colonial Manor with hipped roof, columned portico & 2 stories of windows */
static void draw_house_colonial(SDL_Renderer *ren, const Building *b,
                                const Camera *cam, const Viewport *vp) {
    float wall_h = b->height * 0.72f;
    float mid_h = wall_h * 0.50f;
    draw_wire_box(ren, b, b->hx, b->hz, 0.0f, wall_h, cam, vp, 0, 245, 80);

    /* Mid-floor belt trim */
    Vec3 m[4] = {
        bldg_pt(b, -b->hx, mid_h, -b->hz), bldg_pt(b,  b->hx, mid_h, -b->hz),
        bldg_pt(b,  b->hx, mid_h,  b->hz), bldg_pt(b, -b->hx, mid_h,  b->hz)
    };
    for (int i = 0; i < 4; i++) {
        draw_line_3d(ren, m[i], m[(i + 1) % 4], cam, vp, 0, 145, 50, true);
    }

    /* Hipped roof with ridge & overhang */
    float ex = b->hx * 1.07f;
    float ez = b->hz * 1.07f;
    float ridge_z = b->hz * 0.42f;
    Vec3 r0 = bldg_pt(b, 0.0f, b->height, -ridge_z);
    Vec3 r1 = bldg_pt(b, 0.0f, b->height,  ridge_z);
    Vec3 e[4] = {
        bldg_pt(b, -ex, wall_h, -ez), bldg_pt(b,  ex, wall_h, -ez),
        bldg_pt(b,  ex, wall_h,  ez), bldg_pt(b, -ex, wall_h,  ez)
    };
    for (int i = 0; i < 4; i++) {
        draw_line_3d(ren, e[i], e[(i + 1) % 4], cam, vp, 0, 220, 75, true);
    }
    draw_line_3d(ren, r0, r1, cam, vp, 0, 255, 95, true);
    draw_line_3d(ren, e[0], r0, cam, vp, 0, 235, 80, true);
    draw_line_3d(ren, e[1], r0, cam, vp, 0, 235, 80, true);
    draw_line_3d(ren, e[2], r1, cam, vp, 0, 235, 80, true);
    draw_line_3d(ren, e[3], r1, cam, vp, 0, 235, 80, true);

    /* Twin chimneys */
    draw_chimney(ren, b, -b->hx * 0.55f, 0.0f, wall_h + 0.5f, b->height + 1.2f, 0.55f, cam, vp);
    draw_chimney(ren, b,  b->hx * 0.55f, 0.0f, wall_h + 0.5f, b->height + 1.2f, 0.55f, cam, vp);

    /* Front door + columned portico */
    float door_h = fminf(mid_h * 0.78f, 3.6f);
    draw_door(ren, b, FACE_FRONT, 0.0f, 1.9f, door_h, cam, vp);
    float pw = 1.6f;
    float pd = 1.8f;
    float ph = mid_h * 0.95f;
    Vec3 p_base_l = face_pt(b, FACE_FRONT, -pw, 0.0f, pd);
    Vec3 p_base_r = face_pt(b, FACE_FRONT,  pw, 0.0f, pd);
    Vec3 p_top_l  = face_pt(b, FACE_FRONT, -pw, ph,   pd);
    Vec3 p_top_r  = face_pt(b, FACE_FRONT,  pw, ph,   pd);
    Vec3 p_wall_l = face_pt(b, FACE_FRONT, -pw, ph,   0.0f);
    Vec3 p_wall_r = face_pt(b, FACE_FRONT,  pw, ph,   0.0f);
    Vec3 p_peak   = face_pt(b, FACE_FRONT, 0.0f, ph + 1.1f, pd);
    draw_line_3d(ren, p_base_l, p_top_l, cam, vp, 0, 230, 80, true);
    draw_line_3d(ren, p_base_r, p_top_r, cam, vp, 0, 230, 80, true);
    draw_line_3d(ren, p_top_l, p_top_r, cam, vp, 0, 240, 85, true);
    draw_line_3d(ren, p_top_l, p_wall_l, cam, vp, 0, 200, 70, true);
    draw_line_3d(ren, p_top_r, p_wall_r, cam, vp, 0, 200, 70, true);
    draw_line_3d(ren, p_top_l, p_peak, cam, vp, 0, 240, 85, true);
    draw_line_3d(ren, p_top_r, p_peak, cam, vp, 0, 240, 85, true);

    /* Two stories of windows */
    float y1 = mid_h * 0.52f;
    float y2 = mid_h + (wall_h - mid_h) * 0.52f;
    float wu = b->hx * 0.58f;
    draw_window(ren, b, FACE_FRONT, -wu, y1, 0.75f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_FRONT,  wu, y1, 0.75f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_FRONT, -wu, y2, 0.75f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_FRONT,  0.0f, y2, 0.75f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_FRONT,  wu, y2, 0.75f, 0.85f, true, cam, vp);

    draw_window(ren, b, FACE_BACK, -wu, y1, 0.75f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_BACK,  wu, y1, 0.75f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_BACK, -wu, y2, 0.75f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_BACK,  wu, y2, 0.75f, 0.85f, true, cam, vp);

    float swu = b->hz * 0.48f;
    draw_window(ren, b, FACE_RIGHT, -swu, y1, 0.75f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_RIGHT,  swu, y1, 0.75f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_RIGHT, -swu, y2, 0.75f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_RIGHT,  swu, y2, 0.75f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_LEFT,  -swu, y1, 0.75f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_LEFT,   swu, y1, 0.75f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_LEFT,  -swu, y2, 0.75f, 0.85f, true, cam, vp);
    draw_window(ren, b, FACE_LEFT,   swu, y2, 0.75f, 0.85f, true, cam, vp);
}

static void draw_brick_wall(SDL_Renderer *ren, const Building *b, WallFace face,
                            float half_w, float wall_h, bool has_door, float door_hw, float door_h,
                            float win_u, float win_y, float win_hw, float win_hh,
                            const Camera *cam, const Viewport *vp) {
    float course_h = 0.72f;
    float brick_w = 1.45f;
    int rows = (int)(wall_h / course_h);
    if (rows < 4) rows = 4;
    if (rows > 12) rows = 12;
    float dy = wall_h / (float)rows;

    for (int r = 0; r < rows; r++) {
        float y0 = (float)r * dy;
        float y1 = y0 + dy;
        if (r > 0) {
            /* Horizontal mortar course line */
            draw_line_3d(ren, face_pt(b, face, -half_w, y0, 0.0f),
                         face_pt(b, face, half_w, y0, 0.0f), cam, vp, 0, 135, 45, true);
        }

        /* Staggered vertical brick joints for running bond */
        float offset = (r % 2 == 0) ? 0.0f : (brick_w * 0.5f);
        for (float u = -half_w + brick_w * 0.5f + offset; u < half_w - 0.15f; u += brick_w) {
            float ym = 0.5f * (y0 + y1);
            if (has_door && fabsf(u) < door_hw && ym < door_h) continue;
            if (fabsf(ym - win_y) < win_hh &&
                (fabsf(u - win_u) < win_hw || fabsf(u + win_u) < win_hw)) {
                continue;
            }
            draw_line_3d(ren, face_pt(b, face, u, y0, 0.0f),
                         face_pt(b, face, u, y1, 0.0f), cam, vp, 0, 155, 50, true);
        }
    }
}

/* Style 3: Intricate Brick House with running-bond brickwork, brick chimney, sills & lintels */
static void draw_house_brick(SDL_Renderer *ren, const Building *b,
                             const Camera *cam, const Viewport *vp) {
    float wall_h = b->height * 0.65f;
    draw_wire_box(ren, b, b->hx, b->hz, 0.0f, wall_h, cam, vp, 0, 250, 85);

    /* Gable roof with overhanging eaves and ridge rafters */
    float ex = b->hx * 1.08f;
    float ez = b->hz * 1.06f;
    Vec3 r0 = bldg_pt(b, 0.0f, b->height, -ez);
    Vec3 r1 = bldg_pt(b, 0.0f, b->height,  ez);
    Vec3 e[4] = {
        bldg_pt(b, -ex, wall_h * 0.96f, -ez), bldg_pt(b,  ex, wall_h * 0.96f, -ez),
        bldg_pt(b,  ex, wall_h * 0.96f,  ez), bldg_pt(b, -ex, wall_h * 0.96f,  ez)
    };
    draw_line_3d(ren, r0, r1, cam, vp, 0, 255, 95, true);
    draw_line_3d(ren, e[0], e[3], cam, vp, 0, 225, 75, true);
    draw_line_3d(ren, e[1], e[2], cam, vp, 0, 225, 75, true);
    draw_line_3d(ren, e[0], r0, cam, vp, 0, 240, 80, true);
    draw_line_3d(ren, e[1], r0, cam, vp, 0, 240, 80, true);
    draw_line_3d(ren, e[3], r1, cam, vp, 0, 240, 80, true);
    draw_line_3d(ren, e[2], r1, cam, vp, 0, 240, 80, true);

    /* Brick chimney with mortar bands */
    float ch_x = b->hx * 0.48f, ch_z = -b->hz * 0.32f;
    float ch_y0 = wall_h + (b->height - wall_h) * 0.35f;
    float ch_y1 = b->height + 1.5f;
    draw_chimney(ren, b, ch_x, ch_z, ch_y0, ch_y1, 0.65f, cam, vp);
    for (float cy = ch_y0 + 0.55f; cy < ch_y1 - 0.2f; cy += 0.55f) {
        draw_line_3d(ren, bldg_pt(b, ch_x - 0.65f, cy, ch_z - 0.65f),
                     bldg_pt(b, ch_x + 0.65f, cy, ch_z - 0.65f), cam, vp, 0, 155, 50, true);
        draw_line_3d(ren, bldg_pt(b, ch_x - 0.65f, cy, ch_z + 0.65f),
                     bldg_pt(b, ch_x + 0.65f, cy, ch_z + 0.65f), cam, vp, 0, 155, 50, true);
    }

    /* Doors & multi-pane windows with lintels/sills */
    float door_h = fminf(wall_h * 0.62f, 3.4f);
    float door_hw = 0.9f;
    draw_door(ren, b, FACE_FRONT, 0.0f, door_hw * 2.0f, door_h, cam, vp);
    draw_door(ren, b, FACE_BACK,  0.0f, door_hw * 1.8f, door_h, cam, vp);

    float win_y = wall_h * 0.54f;
    float win_hw = 0.85f, win_hh = 0.85f;
    float wu = b->hx * 0.56f;
    float swu = b->hz * 0.48f;
    draw_window(ren, b, FACE_FRONT, -wu, win_y, win_hw, win_hh, true, cam, vp);
    draw_window(ren, b, FACE_FRONT,  wu, win_y, win_hw, win_hh, true, cam, vp);
    draw_window(ren, b, FACE_BACK,  -wu, win_y, win_hw, win_hh, true, cam, vp);
    draw_window(ren, b, FACE_BACK,   wu, win_y, win_hw, win_hh, true, cam, vp);
    draw_window(ren, b, FACE_RIGHT, -swu, win_y, win_hw, win_hh, true, cam, vp);
    draw_window(ren, b, FACE_RIGHT,  swu, win_y, win_hw, win_hh, true, cam, vp);
    draw_window(ren, b, FACE_LEFT,  -swu, win_y, win_hw, win_hh, true, cam, vp);
    draw_window(ren, b, FACE_LEFT,   swu, win_y, win_hw, win_hh, true, cam, vp);

    /* Individual running-bond bricks on all 4 walls when within 145 units */
    if (dist_sq(b->x, b->z, cam->x, cam->z) < 145.0f * 145.0f) {
        draw_brick_wall(ren, b, FACE_FRONT, b->hx, wall_h, true, door_hw, door_h,
                        wu, win_y, win_hw, win_hh, cam, vp);
        draw_brick_wall(ren, b, FACE_BACK, b->hx, wall_h, true, door_hw * 0.9f, door_h,
                        wu, win_y, win_hw, win_hh, cam, vp);
        draw_brick_wall(ren, b, FACE_RIGHT, b->hz, wall_h, false, 0.0f, 0.0f,
                        swu, win_y, win_hw, win_hh, cam, vp);
        draw_brick_wall(ren, b, FACE_LEFT, b->hz, wall_h, false, 0.0f, 0.0f,
                        swu, win_y, win_hw, win_hh, cam, vp);
    }
}

/* Style 4: Gambrel-Roof Farmhouse / Barn with X-braced double doors & loft window */
static void draw_house_barn(SDL_Renderer *ren, const Building *b,
                            const Camera *cam, const Viewport *vp) {
    float wall_h = b->height * 0.48f;
    float gamb_h = b->height * 0.78f;
    draw_wire_box(ren, b, b->hx, b->hz, 0.0f, wall_h, cam, vp, 0, 235, 75);

    /* Gambrel roof */
    float gx = b->hx * 0.56f;
    Vec3 g_front[2] = { bldg_pt(b, -gx, gamb_h, b->hz), bldg_pt(b, gx, gamb_h, b->hz) };
    Vec3 g_back[2]  = { bldg_pt(b, -gx, gamb_h, -b->hz), bldg_pt(b, gx, gamb_h, -b->hz) };
    Vec3 ridge_f = bldg_pt(b, 0.0f, b->height,  b->hz);
    Vec3 ridge_b = bldg_pt(b, 0.0f, b->height, -b->hz);

    draw_line_3d(ren, ridge_f, ridge_b, cam, vp, 0, 255, 90, true);
    draw_line_3d(ren, g_front[0], g_back[0], cam, vp, 0, 220, 75, true);
    draw_line_3d(ren, g_front[1], g_back[1], cam, vp, 0, 220, 75, true);

    draw_line_3d(ren, bldg_pt(b, -b->hx, wall_h,  b->hz), g_front[0], cam, vp, 0, 240, 80, true);
    draw_line_3d(ren, g_front[0], ridge_f, cam, vp, 0, 240, 80, true);
    draw_line_3d(ren, ridge_f, g_front[1], cam, vp, 0, 240, 80, true);
    draw_line_3d(ren, g_front[1], bldg_pt(b,  b->hx, wall_h,  b->hz), cam, vp, 0, 240, 80, true);

    draw_line_3d(ren, bldg_pt(b, -b->hx, wall_h, -b->hz), g_back[0], cam, vp, 0, 240, 80, true);
    draw_line_3d(ren, g_back[0], ridge_b, cam, vp, 0, 240, 80, true);
    draw_line_3d(ren, ridge_b, g_back[1], cam, vp, 0, 240, 80, true);
    draw_line_3d(ren, g_back[1], bldg_pt(b,  b->hx, wall_h, -b->hz), cam, vp, 0, 240, 80, true);

    /* X-braced double barn doors on front and back */
    float dw = b->hx * 0.48f;
    float dh = wall_h * 0.85f;
    draw_face_rect(ren, b, FACE_FRONT, -dw, 0.0f, dw, dh, cam, vp, 0, 255, 90);
    draw_line_3d(ren, face_pt(b, FACE_FRONT, 0.0f, 0.0f, 0.0f),
                 face_pt(b, FACE_FRONT, 0.0f, dh, 0.0f), cam, vp, 0, 210, 75, true);
    draw_line_3d(ren, face_pt(b, FACE_FRONT, -dw, 0.0f, 0.0f),
                 face_pt(b, FACE_FRONT, 0.0f, dh, 0.0f), cam, vp, 0, 150, 55, true);
    draw_line_3d(ren, face_pt(b, FACE_FRONT, 0.0f, 0.0f, 0.0f),
                 face_pt(b, FACE_FRONT,  dw, dh, 0.0f), cam, vp, 0, 150, 55, true);
    draw_line_3d(ren, face_pt(b, FACE_FRONT, -dw, dh, 0.0f),
                 face_pt(b, FACE_FRONT, 0.0f, 0.0f, 0.0f), cam, vp, 0, 150, 55, true);
    draw_line_3d(ren, face_pt(b, FACE_FRONT, 0.0f, dh, 0.0f),
                 face_pt(b, FACE_FRONT,  dw, 0.0f, 0.0f), cam, vp, 0, 150, 55, true);

    draw_face_rect(ren, b, FACE_BACK, -dw, 0.0f, dw, dh, cam, vp, 0, 220, 75);
    /* Loft windows */
    draw_window(ren, b, FACE_FRONT, 0.0f, gamb_h * 0.86f, 0.8f, 0.8f, true, cam, vp);
    draw_window(ren, b, FACE_BACK,  0.0f, gamb_h * 0.86f, 0.8f, 0.8f, true, cam, vp);

    float swu = b->hz * 0.45f;
    draw_window(ren, b, FACE_RIGHT, -swu, wall_h * 0.55f, 0.7f, 0.7f, true, cam, vp);
    draw_window(ren, b, FACE_RIGHT,  swu, wall_h * 0.55f, 0.7f, 0.7f, true, cam, vp);
    draw_window(ren, b, FACE_LEFT,  -swu, wall_h * 0.55f, 0.7f, 0.7f, true, cam, vp);
    draw_window(ren, b, FACE_LEFT,   swu, wall_h * 0.55f, 0.7f, 0.7f, true, cam, vp);
}

static Vec3 tree_pt(const Tree *t, float lx, float ly, float lz) {
    float c = cosf(t->yaw);
    float s = sinf(t->yaw);
    return vec3(t->x + lx * c - lz * s, t->base_y + ly, t->z + lx * s + lz * c);
}

static void draw_tree_ring(SDL_Renderer *ren, const Tree *t, float y, float r, int sides,
                           const Camera *cam, const Viewport *vp, Uint8 rd, Uint8 gr, Uint8 bl) {
    for (int i = 0; i < sides; i++) {
        float a0 = (float)i * (6.2831853f / sides);
        float a1 = (float)(i + 1) * (6.2831853f / sides);
        Vec3 p0 = tree_pt(t, cosf(a0) * r, y, sinf(a0) * r);
        Vec3 p1 = tree_pt(t, cosf(a1) * r, y, sinf(a1) * r);
        draw_line_3d(ren, p0, p1, cam, vp, rd, gr, bl, true);
    }
}

static void draw_tree(SDL_Renderer *ren, const Tree *t, const Camera *cam, const Viewport *vp) {
    float h = t->height;
    float r = t->radius;

    if (t->type == TREE_PINE) {
        /* Trunk */
        float trunk_top = h * 0.34f;
        draw_line_3d(ren, tree_pt(t, 0.0f, 0.0f, 0.0f), tree_pt(t, 0.0f, trunk_top, 0.0f), cam, vp, 0, 155, 45, true);
        /* 3 tiered evergreen cones */
        for (int tier = 0; tier < 3; tier++) {
            float y_bot = h * (0.24f + tier * 0.22f);
            float y_top = h * (0.56f + tier * 0.22f);
            float tr = r * (1.0f - tier * 0.26f);
            draw_tree_ring(ren, t, y_bot, tr, 6, cam, vp, 0, 215, 65);
            Vec3 tip = tree_pt(t, 0.0f, y_top, 0.0f);
            for (int k = 0; k < 6; k++) {
                float ang = (float)k * (6.2831853f / 6.0f);
                draw_line_3d(ren, tree_pt(t, cosf(ang) * tr, y_bot, sinf(ang) * tr),
                             tip, cam, vp, 0, 225, 70, true);
            }
        }
    } else if (t->type == TREE_OAK) {
        /* Sturdy trunk + angled main branches */
        float fork_y = h * 0.42f;
        draw_line_3d(ren, tree_pt(t, 0.0f, 0.0f, 0.0f), tree_pt(t, 0.0f, fork_y, 0.0f), cam, vp, 0, 150, 45, true);
        for (int b = 0; b < 3; b++) {
            float ang = (float)b * 2.0944f;
            draw_line_3d(ren, tree_pt(t, 0.0f, fork_y * 0.85f, 0.0f),
                         tree_pt(t, cosf(ang) * r * 0.55f, h * 0.65f, sinf(ang) * r * 0.55f),
                         cam, vp, 0, 150, 45, true);
        }
        /* Rounded layered wireframe canopy */
        float y_lo = h * 0.48f;
        float y_mid = h * 0.72f;
        float y_hi = h * 0.94f;
        draw_tree_ring(ren, t, y_lo, r * 0.72f, 7, cam, vp, 0, 200, 65);
        draw_tree_ring(ren, t, y_mid, r, 7, cam, vp, 0, 235, 75);
        draw_tree_ring(ren, t, y_hi, r * 0.55f, 7, cam, vp, 0, 210, 70);
        for (int k = 0; k < 7; k++) {
            float ang = (float)k * (6.2831853f / 7.0f);
            Vec3 p_lo = tree_pt(t, cosf(ang) * r * 0.72f, y_lo, sinf(ang) * r * 0.72f);
            Vec3 p_mid = tree_pt(t, cosf(ang) * r, y_mid, sinf(ang) * r);
            Vec3 p_hi = tree_pt(t, cosf(ang) * r * 0.55f, y_hi, sinf(ang) * r * 0.55f);
            draw_line_3d(ren, p_lo, p_mid, cam, vp, 0, 210, 65, true);
            draw_line_3d(ren, p_mid, p_hi, cam, vp, 0, 210, 65, true);
            draw_line_3d(ren, p_hi, tree_pt(t, 0.0f, h, 0.0f), cam, vp, 0, 220, 70, true);
        }
    } else if (t->type == TREE_CYPRESS) {
        /* Tall narrow columnar cypress */
        float base_y = h * 0.14f;
        float mid_y = h * 0.48f;
        draw_line_3d(ren, tree_pt(t, 0.0f, 0.0f, 0.0f), tree_pt(t, 0.0f, base_y, 0.0f), cam, vp, 0, 150, 45, true);
        draw_tree_ring(ren, t, base_y, r * 0.55f, 6, cam, vp, 0, 195, 65);
        draw_tree_ring(ren, t, mid_y, r, 6, cam, vp, 0, 230, 75);
        Vec3 tip = tree_pt(t, 0.0f, h, 0.0f);
        for (int k = 0; k < 6; k++) {
            float ang = (float)k * (6.2831853f / 6.0f);
            Vec3 pb = tree_pt(t, cosf(ang) * r * 0.55f, base_y, sinf(ang) * r * 0.55f);
            Vec3 pm = tree_pt(t, cosf(ang) * r, mid_y, sinf(ang) * r);
            draw_line_3d(ren, pb, pm, cam, vp, 0, 210, 70, true);
            draw_line_3d(ren, pm, tip, cam, vp, 0, 225, 75, true);
        }
    } else { /* TREE_DEAD */
        /* Gnarled bare trunk with forked branches */
        Vec3 p0 = tree_pt(t, 0.0f, 0.0f, 0.0f);
        Vec3 p1 = tree_pt(t, r * 0.12f, h * 0.42f, 0.0f);
        Vec3 p2 = tree_pt(t, -r * 0.08f, h * 0.72f, r * 0.08f);
        draw_line_3d(ren, p0, p1, cam, vp, 0, 180, 55, true);
        draw_line_3d(ren, p1, p2, cam, vp, 0, 180, 55, true);
        draw_line_3d(ren, p2, tree_pt(t, -r * 0.35f, h, r * 0.25f), cam, vp, 0, 165, 50, true);
        draw_line_3d(ren, p2, tree_pt(t, r * 0.45f, h * 0.94f, -r * 0.3f), cam, vp, 0, 165, 50, true);
        draw_line_3d(ren, p1, tree_pt(t, r * 0.75f, h * 0.68f, r * 0.4f), cam, vp, 0, 165, 50, true);
        draw_line_3d(ren, p1, tree_pt(t, -r * 0.65f, h * 0.62f, -r * 0.5f), cam, vp, 0, 165, 50, true);
    }
}

static void draw_shrub_branch(SDL_Renderer *ren, const Camera *cam, const Viewport *vp,
                              Vec3 origin, float yaw, float pitch, float len,
                              int depth, int max_depth, int split,
                              float yaw_spread, float pitch_delta, Uint8 g_base) {
    float cp = cosf(pitch);
    Vec3 tip = vec3(origin.x + cosf(yaw) * cp * len,
                    origin.y + sinf(pitch) * len,
                    origin.z + sinf(yaw) * cp * len);

    Uint8 gr = (Uint8)(g_base + (max_depth - depth) * 24);
    Uint8 bl = (Uint8)(40 + (max_depth - depth) * 10);
    draw_line_3d(ren, origin, tip, cam, vp, 0, gr, bl, true);

    if (depth <= 0) return;

    float next_len = len * 0.66f;
    if (split == 3) {
        draw_shrub_branch(ren, cam, vp, tip, yaw - yaw_spread, pitch + pitch_delta,
                          next_len, depth - 1, max_depth, 2, yaw_spread * 0.85f, pitch_delta, g_base);
        draw_shrub_branch(ren, cam, vp, tip, yaw, pitch + pitch_delta * 1.15f,
                          next_len * 1.05f, depth - 1, max_depth, 2, yaw_spread * 0.85f, pitch_delta, g_base);
        draw_shrub_branch(ren, cam, vp, tip, yaw + yaw_spread, pitch + pitch_delta * 0.85f,
                          next_len, depth - 1, max_depth, 2, yaw_spread * 0.85f, pitch_delta, g_base);
    } else {
        draw_shrub_branch(ren, cam, vp, tip, yaw - yaw_spread, pitch + pitch_delta,
                          next_len, depth - 1, max_depth, 2, yaw_spread * 0.88f, pitch_delta, g_base);
        draw_shrub_branch(ren, cam, vp, tip, yaw + yaw_spread, pitch + pitch_delta * 0.7f,
                          next_len * 0.92f, depth - 1, max_depth, 2, yaw_spread * 0.88f, pitch_delta, g_base);
    }
}

static void draw_shrub(SDL_Renderer *ren, const Shrub *sh, const Camera *cam, const Viewport *vp) {
    Vec3 root = vec3(sh->x, sh->base_y, sh->z);
    float low_h = sh->height * 0.24f;
    float mid_h = sh->height * 0.46f;
    Vec3 stem_low = vec3(sh->x, sh->base_y + low_h, sh->z);
    Vec3 stem_mid = vec3(sh->x, sh->base_y + mid_h, sh->z);
    draw_line_3d(ren, root, stem_mid, cam, vp, 0, 145, 42, true);

    float len = sh->height * 0.56f;

    if (sh->type == SHRUB_BRAMBLE) {
        /* Dense two-tier thicket with 3-way fractal branching + foliage crown */
        for (int k = 0; k < 7; k++) {
            float yaw = sh->yaw + (float)k * (6.2831853f / 7.0f);
            draw_shrub_branch(ren, cam, vp, stem_low, yaw, 0.55f, len * 0.95f,
                              2, 2, 3, 0.65f, 0.12f, 145);
        }
        for (int k = 0; k < 5; k++) {
            float yaw = sh->yaw + 0.35f + (float)k * (6.2831853f / 5.0f);
            draw_shrub_branch(ren, cam, vp, stem_mid, yaw, 0.98f, len * 0.78f,
                              2, 2, 3, 0.60f, 0.16f, 165);
        }
    } else if (sh->type == SHRUB_FERN) {
        /* 8 lower spreading fronds + 5 upper inner fronds */
        for (int k = 0; k < 8; k++) {
            float yaw = sh->yaw + (float)k * (6.2831853f / 8.0f);
            draw_shrub_branch(ren, cam, vp, stem_low, yaw, 0.68f, len * 1.05f,
                              3, 3, 2, 0.45f, -0.18f, 155);
        }
        for (int k = 0; k < 5; k++) {
            float yaw = sh->yaw + 0.3f + (float)k * (6.2831853f / 5.0f);
            draw_shrub_branch(ren, cam, vp, stem_mid, yaw, 1.02f, len * 0.78f,
                              2, 2, 3, 0.48f, -0.10f, 175);
        }
    } else { /* SHRUB_SAGE */
        /* Multi-tiered woody sagebrush with dense 3-way twiggy crown */
        for (int k = 0; k < 6; k++) {
            float yaw = sh->yaw + (float)k * (6.2831853f / 6.0f) + 0.2f;
            draw_shrub_branch(ren, cam, vp, stem_low, yaw, 0.78f, len * 0.95f,
                              2, 2, 3, 0.58f, 0.08f, 140);
        }
        for (int k = 0; k < 4; k++) {
            float yaw = sh->yaw + 0.5f + (float)k * (6.2831853f / 4.0f);
            draw_shrub_branch(ren, cam, vp, stem_mid, yaw, 1.12f, len * 0.75f,
                              2, 2, 3, 0.55f, 0.05f, 160);
        }
    }
}

static Vec3 bridge_pt(const River *rv, float lx, float ly, float lz) {
    float c = cosf(rv->bridge_yaw);
    float s = sinf(rv->bridge_yaw);
    return vec3(rv->bridge_x + lx * c - lz * s, ly, rv->bridge_z + lx * s + lz * c);
}

static void draw_river(const World *w, SDL_Renderer *ren, const Camera *cam, const Viewport *vp, float time_sec) {
    const River *rv = &w->river;
    if (rv->num_pts < 2) return;

    float hw = rv->half_width;
    float bank_hw = hw + 3.2f;

    /* River water edges, raised banks, and animated flowing water streaks */
    for (int i = 0; i < rv->num_pts - 1; i++) {
        float x0 = rv->rx[i], z0 = rv->rz[i], y0 = rv->water_y[i];
        float x1 = rv->rx[i + 1], z1 = rv->rz[i + 1], y1 = rv->water_y[i + 1];
        float dx = x1 - x0, dz = z1 - z0;
        float len = sqrtf(dx * dx + dz * dz) + 1e-4f;
        float nx = -dz / len;
        float nz =  dx / len;

        /* Recessed water edge lines */
        draw_line_3d(ren, vec3(x0 + nx * hw, y0, z0 + nz * hw),
                     vec3(x1 + nx * hw, y1, z1 + nz * hw), cam, vp, 0, 225, 115, true);
        draw_line_3d(ren, vec3(x0 - nx * hw, y0, z0 - nz * hw),
                     vec3(x1 - nx * hw, y1, z1 - nz * hw), cam, vp, 0, 225, 115, true);

        /* Surrounding bank top lines (higher than water) */
        float by0 = y0 + 1.55f, by1 = y1 + 1.55f;
        draw_line_3d(ren, vec3(x0 + nx * bank_hw, by0, z0 + nz * bank_hw),
                     vec3(x1 + nx * bank_hw, by1, z1 + nz * bank_hw), cam, vp, 0, 120, 45, true);
        draw_line_3d(ren, vec3(x0 - nx * bank_hw, by0, z0 - nz * bank_hw),
                     vec3(x1 - nx * bank_hw, by1, z1 - nz * bank_hw), cam, vp, 0, 120, 45, true);

        /* Animated flowing water dashes inside this river segment */
        if (dist_sq(0.5f * (x0 + x1), 0.5f * (z0 + z1), cam->x, cam->z) < 250.0f * 250.0f) {
            for (int lane = 0; lane < 3; lane++) {
                float lat = ((float)lane - 1.0f) * (hw * 0.48f) + sinf((float)(i * 7 + lane * 3)) * 1.4f;
                float flow = fmodf(time_sec * 0.55f + (float)lane * 0.33f + (float)(i % 3) * 0.19f, 1.0f);
                float t0 = flow;
                float t1 = flow + 0.22f;
                if (t1 > 1.0f) t1 = 1.0f;
                if (t1 - t0 > 0.04f) {
                    Vec3 p0 = vec3(x0 + dx * t0 + nx * lat, y0 + (y1 - y0) * t0 + 0.05f, z0 + dz * t0 + nz * lat);
                    Vec3 p1 = vec3(x0 + dx * t1 + nx * lat, y0 + (y1 - y0) * t1 + 0.05f, z0 + dz * t1 + nz * lat);
                    draw_line_3d(ren, p0, p1, cam, vp, 0, 175, 95, true);
                }
            }
        }
    }

    /* 3D Wireframe Bridge across the river */
    float bwy = 0.0f;
    river_closest(rv, rv->bridge_x, rv->bridge_z, NULL, NULL, &bwy);
    float deck_y = bwy + 1.85f;
    float rail_y = deck_y + 1.45f;
    float bhw = rv->bridge_hw;
    float bhl = rv->bridge_hl;

    Vec3 d[4] = {
        bridge_pt(rv, -bhw, deck_y, -bhl), bridge_pt(rv,  bhw, deck_y, -bhl),
        bridge_pt(rv,  bhw, deck_y,  bhl), bridge_pt(rv, -bhw, deck_y,  bhl)
    };
    Vec3 r_top[4] = {
        bridge_pt(rv, -bhw, rail_y, -bhl), bridge_pt(rv,  bhw, rail_y, -bhl),
        bridge_pt(rv,  bhw, rail_y,  bhl), bridge_pt(rv, -bhw, rail_y,  bhl)
    };
    /* Deck edges & side truss rails */
    draw_line_3d(ren, d[0], d[3], cam, vp, 0, 255, 100, true);
    draw_line_3d(ren, d[1], d[2], cam, vp, 0, 255, 100, true);
    draw_line_3d(ren, r_top[0], r_top[3], cam, vp, 0, 255, 100, true);
    draw_line_3d(ren, r_top[1], r_top[2], cam, vp, 0, 255, 100, true);
    for (int k = 0; k < 4; k++) {
        draw_line_3d(ren, d[k], r_top[k], cam, vp, 0, 220, 80, true);
        draw_line_3d(ren, bridge_pt(rv, (k == 0 || k == 3) ? -bhw : bhw, bwy, (k < 2) ? -bhl : bhl),
                     d[k], cam, vp, 0, 175, 60, true);
    }
    /* Deck planks & side truss posts */
    for (int pl = -3; pl <= 3; pl++) {
        float lz = ((float)pl / 3.5f) * bhl;
        draw_line_3d(ren, bridge_pt(rv, -bhw, deck_y, lz), bridge_pt(rv, bhw, deck_y, lz),
                     cam, vp, 0, 185, 65, true);
        draw_line_3d(ren, bridge_pt(rv, -bhw, deck_y, lz), bridge_pt(rv, -bhw, rail_y, lz),
                     cam, vp, 0, 185, 65, true);
        draw_line_3d(ren, bridge_pt(rv,  bhw, deck_y, lz), bridge_pt(rv,  bhw, rail_y, lz),
                     cam, vp, 0, 185, 65, true);
    }
}

void world_render(const World *w, SDL_Renderer *ren, const Camera *cam, const Viewport *vp, float time_sec) {
    /* 1. Horizon line & distant mountain silhouette */
    float hy = vp->horizon_y + cam->pitch_offset;
    float cx = vp->width * 0.5f;
    float roll_dy = tanf(cam->roll) * cx;
    SDL_SetRenderDrawColor(ren, 0, 75, 20, 255);
    SDL_RenderDrawLine(ren, 0, (int)(hy + roll_dy), vp->width, (int)(hy - roll_dy));

    for (int i = 0; i < MOUNTAIN_SEGMENTS; i++) {
        int j = (i + 1) % MOUNTAIN_SEGMENTS;
        Vec3 a = vec3(w->mountain_x[i], w->mountain_y[i], w->mountain_z[i]);
        Vec3 b = vec3(w->mountain_x[j], w->mountain_y[j], w->mountain_z[j]);
        Vec3 a0 = vec3(a.x, 0.0f, a.z);
        draw_line_3d(ren, a, b, cam, vp, 0, 120, 35, false);
        draw_line_3d(ren, a0, a, cam, vp, 0, 65, 20, false);
    }

    /* 2. Segmented terrain elevation mesh & perimeter (culled around camera) */
    float hs = w->half_size;
    float grid_step = 30.0f;
    float seg_step = 15.0f;
    float gx_min = floorf(fmaxf(-hs, cam->x - 240.0f) / grid_step) * grid_step;
    float gx_max = ceilf(fminf(hs, cam->x + 240.0f) / grid_step) * grid_step;
    float gz_min = floorf(fmaxf(-hs, cam->z - 240.0f) / grid_step) * grid_step;
    float gz_max = ceilf(fminf(hs, cam->z + 240.0f) / grid_step) * grid_step;
    float sx_min = floorf(fmaxf(-hs, cam->x - 240.0f) / seg_step) * seg_step;
    float sx_max = ceilf(fminf(hs, cam->x + 240.0f) / seg_step) * seg_step;
    float sz_min = floorf(fmaxf(-hs, cam->z - 240.0f) / seg_step) * seg_step;
    float sz_max = ceilf(fminf(hs, cam->z + 240.0f) / seg_step) * seg_step;

    for (float g = gx_min; g <= gx_max; g += grid_step) {
        for (float s = sz_min; s < sz_max; s += seg_step) {
            float sn = s + seg_step;
            if (sn > hs) sn = hs;
            draw_line_3d(ren, vec3(g, world_height_at(w, g, s), s),
                         vec3(g, world_height_at(w, g, sn), sn), cam, vp, 0, 95, 32, true);
        }
    }
    for (float g = gz_min; g <= gz_max; g += grid_step) {
        for (float s = sx_min; s < sx_max; s += seg_step) {
            float sn = s + seg_step;
            if (sn > hs) sn = hs;
            draw_line_3d(ren, vec3(s, world_height_at(w, s, g), g),
                         vec3(sn, world_height_at(w, sn, g), g), cam, vp, 0, 95, 32, true);
        }
    }

    /* Perimeter boundary posts */
    for (float p = -hs; p <= hs; p += 30.0f) {
        float y0 = world_height_at(w, p, -hs);
        float y1 = world_height_at(w, p,  hs);
        float y2 = world_height_at(w, -hs, p);
        float y3 = world_height_at(w,  hs, p);
        draw_line_3d(ren, vec3(p, y0, -hs), vec3(p, y0 + 3.5f, -hs), cam, vp, 0, 170, 50, true);
        draw_line_3d(ren, vec3(p, y1,  hs), vec3(p, y1 + 3.5f,  hs), cam, vp, 0, 170, 50, true);
        draw_line_3d(ren, vec3(-hs, y2, p), vec3(-hs, y2 + 3.5f, p), cam, vp, 0, 170, 50, true);
        draw_line_3d(ren, vec3( hs, y3, p), vec3( hs, y3 + 3.5f, p), cam, vp, 0, 170, 50, true);
    }

    /* 3. Lakes (shoreline + inner ripple ring + water shimmer dashes) */
    for (int i = 0; i < w->num_lakes; i++) {
        const Lake *lk = &w->lakes[i];
        if (dist_sq(lk->cx, lk->cz, cam->x, cam->z) > 330.0f * 330.0f) continue;

        float wy = lk->water_y;
        float shimmer = 0.68f + 0.06f * sinf(time_sec * 2.2f + (float)i);
        for (int v = 0; v < lk->num_verts; v++) {
            int vn = (v + 1) % lk->num_verts;
            Vec3 a = vec3(lk->vx[v], wy, lk->vz[v]);
            Vec3 b = vec3(lk->vx[vn], wy, lk->vz[vn]);
            draw_line_3d(ren, a, b, cam, vp, 0, 235, 110, true);

            /* Inner concentric water ring */
            Vec3 ia = vec3(lk->cx + (lk->vx[v] - lk->cx) * shimmer, wy,
                           lk->cz + (lk->vz[v] - lk->cz) * shimmer);
            Vec3 ib = vec3(lk->cx + (lk->vx[vn] - lk->cx) * shimmer, wy,
                           lk->cz + (lk->vz[vn] - lk->cz) * shimmer);
            draw_line_3d(ren, ia, ib, cam, vp, 0, 140, 70, true);
        }

        /* Water wave dashes inside lake */
        for (int wv = -2; wv <= 2; wv++) {
            float off_z = wv * (lk->bound_r * 0.22f);
            float half_w = lk->bound_r * (0.42f - 0.08f * fabsf((float)wv));
            float shift = sinf(time_sec * 1.8f + wv * 1.3f) * 1.5f;
            draw_line_3d(ren,
                         vec3(lk->cx - half_w + shift, wy, lk->cz + off_z),
                         vec3(lk->cx + half_w + shift, wy, lk->cz + off_z),
                         cam, vp, 0, 120, 60, true);
        }
    }

    /* 3b. Procedural River & Bridge */
    draw_river(w, ren, cam, vp, time_sec);

    /* 4. Fences (posts + 2 horizontal rails, with damage states) */
    for (int i = 0; i < w->num_fences; i++) {
        const Fence *f = &w->fences[i];
        for (int p = 0; p < f->num_pts; p++) {
            bool left_ok = (p > 0) && (f->seg_hp[p - 1] > 0);
            bool right_ok = (p < f->num_pts - 1) && (f->seg_hp[p] > 0);
            float py = f->py[p];
            if (left_ok || right_ok) {
                Vec3 bot = vec3(f->px[p], py, f->pz[p]);
                Vec3 top = vec3(f->px[p], py + f->height, f->pz[p]);
                draw_line_3d(ren, bot, top, cam, vp, 0, 220, 75, true);
            }

            if (p < f->num_pts - 1 && f->seg_hp[p] > 0) {
                float py_n = f->py[p + 1];
                if (f->seg_hp[p] >= 2) {
                    Vec3 top = vec3(f->px[p], py + f->height, f->pz[p]);
                    Vec3 top_n = vec3(f->px[p + 1], py_n + f->height, f->pz[p + 1]);
                    Vec3 mid = vec3(f->px[p], py + f->height * 0.5f, f->pz[p]);
                    Vec3 mid_n = vec3(f->px[p + 1], py_n + f->height * 0.5f, f->pz[p + 1]);
                    draw_line_3d(ren, top, top_n, cam, vp, 0, 210, 70, true);
                    draw_line_3d(ren, mid, mid_n, cam, vp, 0, 165, 55, true);
                } else {
                    /* Damaged fence segment: broken/sagging rails */
                    float mx = 0.5f * (f->px[p] + f->px[p + 1]);
                    float my = 0.5f * (py + py_n);
                    float mz = 0.5f * (f->pz[p] + f->pz[p + 1]);
                    draw_line_3d(ren, vec3(f->px[p], py + f->height * 0.85f, f->pz[p]),
                                 vec3(mx, my + f->height * 0.25f, mz), cam, vp, 0, 150, 45, true);
                    draw_line_3d(ren, vec3(mx, my + f->height * 0.45f, mz),
                                 vec3(f->px[p + 1], py_n + f->height * 0.65f, f->pz[p + 1]), cam, vp, 0, 150, 45, true);
                }
            }
        }
    }

    /* 5. Houses / Buildings (with damage cracks and destroyed rubble) */
    for (int i = 0; i < w->num_buildings; i++) {
        const Building *b = &w->buildings[i];
        if (dist_sq(b->x, b->z, cam->x, cam->z) > 280.0f * 280.0f) continue;

        if (b->hp <= 0) {
            /* Destroyed house: jagged rubble pile & fallen beams */
            draw_wire_box(ren, b, b->hx, b->hz, 0.0f, 0.35f, cam, vp, 0, 110, 35);
            draw_line_3d(ren, bldg_pt(b, -b->hx, 0.1f, -b->hz),
                         bldg_pt(b, b->hx * 0.4f, 1.9f, b->hz * 0.3f), cam, vp, 0, 140, 45, true);
            draw_line_3d(ren, bldg_pt(b, b->hx, 0.1f, -b->hz),
                         bldg_pt(b, -b->hx * 0.3f, 1.6f, b->hz * 0.5f), cam, vp, 0, 140, 45, true);
            draw_line_3d(ren, bldg_pt(b, -b->hx * 0.8f, 0.1f, b->hz),
                         bldg_pt(b, b->hx * 0.2f, 2.2f, -b->hz * 0.2f), cam, vp, 0, 125, 40, true);
            draw_line_3d(ren, bldg_pt(b, b->hx * 0.9f, 0.1f, b->hz * 0.8f),
                         bldg_pt(b, -b->hx * 0.5f, 1.3f, -b->hz * 0.6f), cam, vp, 0, 125, 40, true);
            continue;
        }

        switch (b->type) {
        case BLDG_COTTAGE:  draw_house_cottage(ren, b, cam, vp); break;
        case BLDG_COLONIAL: draw_house_colonial(ren, b, cam, vp); break;
        case BLDG_BARN:     draw_house_barn(ren, b, cam, vp); break;
        case BLDG_BRICK:    draw_house_brick(ren, b, cam, vp); break;
        }

        /* Visible structural damage cracks & fallen debris when hit */
        if (b->hp < b->max_hp) {
            float ch = b->height * 0.65f;
            draw_line_3d(ren, face_pt(b, FACE_FRONT, -b->hx * 0.7f, ch, 0.08f),
                         face_pt(b, FACE_FRONT, b->hx * 0.4f, ch * 0.15f, 0.08f), cam, vp, 0, 255, 130, true);
            draw_line_3d(ren, face_pt(b, FACE_FRONT, b->hx * 0.5f, ch * 0.85f, 0.08f),
                         face_pt(b, FACE_FRONT, -b->hx * 0.2f, ch * 0.25f, 0.08f), cam, vp, 0, 255, 130, true);
            draw_line_3d(ren, face_pt(b, FACE_BACK, b->hx * 0.6f, ch, 0.08f),
                         face_pt(b, FACE_BACK, -b->hx * 0.4f, ch * 0.2f, 0.08f), cam, vp, 0, 255, 130, true);
            draw_line_3d(ren, face_pt(b, FACE_RIGHT, -b->hz * 0.5f, ch * 0.9f, 0.08f),
                         face_pt(b, FACE_RIGHT, b->hz * 0.4f, 0.2f, 0.08f), cam, vp, 0, 255, 130, true);
            draw_line_3d(ren, face_pt(b, FACE_LEFT, b->hz * 0.5f, ch * 0.85f, 0.08f),
                         face_pt(b, FACE_LEFT, -b->hz * 0.4f, 0.2f, 0.08f), cam, vp, 0, 255, 130, true);
            /* Scattered debris at base */
            draw_line_3d(ren, bldg_pt(b, -b->hx * 1.15f, 0.05f, b->hz * 0.9f),
                         bldg_pt(b, -b->hx * 0.4f, 1.1f, b->hz * 1.25f), cam, vp, 0, 170, 60, true);
            draw_line_3d(ren, bldg_pt(b, b->hx * 1.1f, 0.05f, -b->hz * 0.8f),
                         bldg_pt(b, b->hx * 0.5f, 0.9f, -b->hz * 1.2f), cam, vp, 0, 170, 60, true);
        }
    }

    /* 6. Trees */
    for (int i = 0; i < w->num_trees; i++) {
        const Tree *t = &w->trees[i];
        if (dist_sq(t->x, t->z, cam->x, cam->z) > 260.0f * 260.0f) continue;
        draw_tree(ren, t, cam, vp);
    }

    /* 6b. Fractal Shrubs */
    for (int i = 0; i < w->num_shrubs; i++) {
        const Shrub *sh = &w->shrubs[i];
        if (dist_sq(sh->x, sh->z, cam->x, cam->z) > 145.0f * 145.0f) continue;
        draw_shrub(ren, sh, cam, vp);
    }

    /* 7. Goal / Extraction Beacon on opposite side */
    {
        float gx = w->goal_x;
        float gz = w->goal_z;
        float gy = world_height_at(w, gx, gz);
        float pulse = 1.0f + 0.14f * sinf(time_sec * 4.5f);
        float outer_r = 7.5f * pulse;
        float inner_r = 4.2f;

        for (int k = 0; k < 8; k++) {
            float a0 = (float)k * (6.2831853f / 8.0f);
            float a1 = (float)(k + 1) * (6.2831853f / 8.0f);
            draw_line_3d(ren,
                         vec3(gx + cosf(a0) * outer_r, gy + 0.05f, gz + sinf(a0) * outer_r),
                         vec3(gx + cosf(a1) * outer_r, gy + 0.05f, gz + sinf(a1) * outer_r),
                         cam, vp, 0, 255, 165, false);
            draw_line_3d(ren,
                         vec3(gx + cosf(a0) * inner_r, gy + 0.05f, gz + sinf(a0) * inner_r),
                         vec3(gx + cosf(a1) * inner_r, gy + 0.05f, gz + sinf(a1) * inner_r),
                         cam, vp, 0, 210, 120, false);
            if (k % 2 == 0) {
                draw_line_3d(ren,
                             vec3(gx + cosf(a0) * outer_r, gy, gz + sinf(a0) * outer_r),
                             vec3(gx + cosf(a0) * outer_r, gy + 6.0f, gz + sinf(a0) * outer_r),
                             cam, vp, 0, 240, 140, false);
            }
        }

        /* Tall sky-beam so target is visible across the battlefield */
        draw_line_3d(ren, vec3(gx, gy, gz), vec3(gx, gy + 46.0f, gz), cam, vp, 0, 255, 180, false);

        /* Rotating hovering octahedron */
        float spin = time_sec * 1.8f;
        float cy = gy + 7.5f + 0.9f * sinf(time_sec * 2.8f);
        float dr = 2.6f;
        Vec3 top_p = vec3(gx, cy + 3.0f, gz);
        Vec3 bot_p = vec3(gx, cy - 3.0f, gz);
        Vec3 ring[4];
        for (int k = 0; k < 4; k++) {
            float ang = spin + (float)k * 1.5707963f;
            ring[k] = vec3(gx + cosf(ang) * dr, cy, gz + sinf(ang) * dr);
        }
        for (int k = 0; k < 4; k++) {
            int kn = (k + 1) % 4;
            draw_line_3d(ren, ring[k], ring[kn], cam, vp, 0, 255, 180, false);
            draw_line_3d(ren, ring[k], top_p, cam, vp, 0, 255, 180, false);
            draw_line_3d(ren, ring[k], bot_p, cam, vp, 0, 255, 180, false);
        }
    }
}
