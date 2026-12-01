#include "game.h"
#include "vector_font.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#define TANK_RADIUS 2.6f
#define PLAYER_SPEED 26.0f
#define PLAYER_TURN_SPEED 1.35f
#define HELI_SPEED 38.0f
#define HELI_TURN_SPEED 1.55f
#define HELI_HOVER_ALT 22.0f
#define SHELL_SPEED 115.0f
#define MG_SPEED 195.0f
#define ROCKET_SPEED 128.0f

static float wrap_angle(float a) {
    while (a > 3.14159265f) a -= 6.28318530f;
    while (a < -3.14159265f) a += 6.28318530f;
    return a;
}

static float frand_range(float lo, float hi) {
    return lo + ((float)rand() / (float)RAND_MAX) * (hi - lo);
}

static void spawn_explosion(GameState *gs, float x, float y, float z, int count, float power) {
    int spawned = 0;
    for (int i = 0; i < MAX_PARTICLES && spawned < count; i++) {
        if (!gs->particles[i].active) {
            Particle *p = &gs->particles[i];
            p->active = true;
            p->x = x;
            p->y = y;
            p->z = z;
            float ang = frand_range(0.0f, 6.283185f);
            float spd = frand_range(4.0f, power);
            p->vx = cosf(ang) * spd;
            p->vz = sinf(ang) * spd;
            p->vy = frand_range(4.0f, power * 0.9f);
            p->rx = frand_range(-2.2f, 2.2f);
            p->ry = frand_range(-2.2f, 2.2f);
            p->rz = frand_range(-2.2f, 2.2f);
            p->max_life = frand_range(0.55f, 1.35f);
            p->life = p->max_life;
            spawned++;
        }
    }
}

static void spawn_shell(GameState *gs, bool from_player, ShellKind kind, int damage,
                        float x, float y, float z, float yaw, float vy, float speed) {
    for (int i = 0; i < MAX_SHELLS; i++) {
        if (!gs->shells[i].active) {
            Shell *s = &gs->shells[i];
            s->active = true;
            s->from_player = from_player;
            s->kind = kind;
            s->damage = damage;
            s->x = x;
            s->y = y;
            s->z = z;
            s->vx = sinf(yaw) * speed;
            s->vy = vy;
            s->vz = cosf(yaw) * speed;
            s->life = (kind == SHELL_MG) ? 1.6f : 3.2f;
            return;
        }
    }
}

static void spawn_enemies(GameState *gs, int wave) {
    memset(gs->enemies, 0, sizeof(gs->enemies));
    int count = (gs->vehicle == VEH_HELI) ? (7 + wave * 3) : (4 + wave * 2);
    if (count > MAX_ENEMIES) count = MAX_ENEMIES;

    float hs = gs->world.half_size;
    float lat_spread = 110.0f * (hs / WORLD_HALF_SIZE_TANK);
    int spawned = 0;
    float sgx = gs->world.goal_x - gs->world.spawn_x;
    float sgz = gs->world.goal_z - gs->world.spawn_z;
    float sg_len = sqrtf(sgx * sgx + sgz * sgz) + 1e-4f;
    float perp_x = -sgz / sg_len;
    float perp_z =  sgx / sg_len;

    for (int attempt = 0; attempt < 600 && spawned < count; attempt++) {
        EnemyRole role = (spawned % 3 == 0) ? ROLE_DEFENSIVE : ROLE_OFFENSIVE;
        float ex, ez;
        if (role == ROLE_DEFENSIVE) {
            /* Guard perimeter around the Goal on the opposite side */
            float ang = frand_range(0.0f, 6.283185f);
            float rad = frand_range(22.0f, 72.0f);
            ex = gs->world.goal_x + cosf(ang) * rad;
            ez = gs->world.goal_z + sinf(ang) * rad;
            if (fabsf(ex) > hs - 14.0f || fabsf(ez) > hs - 14.0f) continue;
        } else {
            /* Offensive interceptors patrolling along the route */
            float t = frand_range(0.22f, 0.78f);
            float lat = frand_range(-lat_spread, lat_spread);
            ex = gs->world.spawn_x + sgx * t + perp_x * lat;
            ez = gs->world.spawn_z + sgz * t + perp_z * lat;
            if (fabsf(ex) > hs - 16.0f || fabsf(ez) > hs - 16.0f) continue;
        }

        float dx = ex - gs->px;
        float dz = ez - gs->pz;
        if (dx * dx + dz * dz < 48.0f * 48.0f) continue;

        if (world_is_point_blocked_for_tank(&gs->world, ex, ez, TANK_RADIUS + 2.5f)) continue;

        bool too_close = false;
        for (int j = 0; j < spawned; j++) {
            float edx = ex - gs->enemies[j].x;
            float edz = ez - gs->enemies[j].z;
            if (edx * edx + edz * edz < 18.0f * 18.0f) {
                too_close = true;
                break;
            }
        }
        if (too_close) continue;

        EnemyTank *e = &gs->enemies[spawned++];
        e->active = true;
        e->role = role;
        e->is_super = (wave >= 2) && ((spawned % 3) == 0);
        e->x = ex;
        e->z = ez;
        e->yaw = frand_range(-3.14159f, 3.14159f);
        e->turret_yaw = e->yaw;
        e->desired_yaw = e->yaw;
        e->ai_timer = frand_range(0.5f, 2.0f);
        e->fire_cooldown = frand_range(1.2f, 2.8f);
        e->speed = e->is_super ? (15.0f + wave * 0.7f) : (10.5f + wave * 0.5f);
        if (e->speed > 21.0f) e->speed = 21.0f;
        e->hp = 3;
    }
    gs->enemies_alive = spawned;
}

void game_generate_new_board(GameState *gs, int wave) {
    gs->wave = wave;
    gs->p_fire_cd = 0.0f;
    gs->p_alt_fire_cd = 0.0f;
    gs->p_invuln = 2.2f;
    gs->p_recoil = 0.0f;
    gs->p_tilt = 0.0f;
    gs->p_roll = 0.0f;
    gs->mg_side = 1;

    memset(gs->shells, 0, sizeof(gs->shells));
    memset(gs->particles, 0, sizeof(gs->particles));

    float hs = (gs->vehicle == VEH_HELI) ? WORLD_HALF_SIZE_HELI : WORLD_HALF_SIZE_TANK;
    unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)(rand() << 16) ^ (unsigned int)(wave * 7919);
    world_generate(&gs->world, wave, seed, hs);
    gs->px = gs->world.spawn_x;
    gs->pz = gs->world.spawn_z;
    gs->pyaw = gs->world.spawn_yaw;
    gs->p_alt = world_height_at(&gs->world, gs->px, gs->pz) + HELI_HOVER_ALT;
    spawn_enemies(gs, wave);
}

static VehicleType load_vehicle_pref(void) {
#ifdef __EMSCRIPTEN__
    int v = emscripten_run_script_int(
        "(function(){ try { return localStorage.getItem('tankzone_vehicle') === '1' ? 1 : 0; } catch(e) { return 0; } })()");
    return (v == 1) ? VEH_HELI : VEH_TANK;
#else
    const char *home = getenv("HOME");
    if (!home) return VEH_TANK;
    char path[512];
    snprintf(path, sizeof(path), "%s/.tankzone_vehicle", home);
    FILE *f = fopen(path, "r");
    if (!f) return VEH_TANK;
    int v = 0;
    if (fscanf(f, "%d", &v) != 1) v = 0;
    fclose(f);
    return (v == 1) ? VEH_HELI : VEH_TANK;
#endif
}

static void save_vehicle_pref(VehicleType v) {
#ifdef __EMSCRIPTEN__
    if (v == VEH_HELI) {
        emscripten_run_script("try { localStorage.setItem('tankzone_vehicle', '1'); } catch(e) {}");
    } else {
        emscripten_run_script("try { localStorage.setItem('tankzone_vehicle', '0'); } catch(e) {}");
    }
#else
    const char *home = getenv("HOME");
    if (!home) return;
    char path[512];
    snprintf(path, sizeof(path), "%s/.tankzone_vehicle", home);
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "%d\n", (v == VEH_HELI) ? 1 : 0);
    fclose(f);
#endif
}

void game_init(GameState *gs) {
    memset(gs, 0, sizeof(*gs));
    srand((unsigned int)time(NULL));
    gs->mode = STATE_TITLE;
    gs->vehicle = load_vehicle_pref();
    gs->lives = 3;
    gs->wave = 1;
    game_generate_new_board(gs, 1);
}

void game_start_new(GameState *gs) {
    gs->score = 0;
    gs->lives = 3;
    gs->p_hit_timer = 0.0f;
    gs->mode = STATE_PLAYING;
    game_generate_new_board(gs, 1);
    gs->audio.sfx_wave = true;
}

static int find_auto_target(const GameState *gs, float max_deg, float proj_speed, float *out_yaw, float *out_vy) {
    float max_rad = max_deg * (3.14159265f / 180.0f);
    float max_range = (gs->vehicle == VEH_HELI) ? 200.0f : 175.0f;
    float best_dist2 = max_range * max_range;
    int best_idx = -1;
    float my = (gs->vehicle == VEH_HELI)
        ? (gs->p_alt - 0.6f)
        : (world_height_at(&gs->world, gs->px, gs->pz) + 2.2f);

    for (int i = 0; i < MAX_ENEMIES; i++) {
        const EnemyTank *e = &gs->enemies[i];
        if (!e->active) continue;
        float dx = e->x - gs->px;
        float dz = e->z - gs->pz;
        float d2 = dx * dx + dz * dz;
        if (d2 < 4.0f || d2 >= best_dist2) continue;

        float yaw_to = atan2f(dx, dz);
        float diff = fabsf(wrap_angle(yaw_to - gs->pyaw));
        if (diff > max_rad) continue;

        if (gs->vehicle == VEH_TANK &&
            !world_has_line_of_sight(&gs->world, gs->px, gs->pz, e->x, e->z)) {
            continue;
        }

        best_dist2 = d2;
        best_idx = i;

        /* Predictive target leading (2-iteration intercept) */
        float spd = (proj_speed > 1.0f) ? proj_speed : SHELL_SPEED;
        float d = sqrtf(d2);
        float flight_t = d / spd;
        float lead_x = e->x + e->vx * flight_t;
        float lead_z = e->z + e->vz * flight_t;
        float d_lead = sqrtf((lead_x - gs->px) * (lead_x - gs->px) +
                             (lead_z - gs->pz) * (lead_z - gs->pz));
        flight_t = d_lead / spd;
        lead_x = e->x + e->vx * flight_t;
        lead_z = e->z + e->vz * flight_t;

        if (out_yaw) *out_yaw = atan2f(lead_x - gs->px, lead_z - gs->pz);
        if (out_vy) {
            float target_y = world_height_at(&gs->world, lead_x, lead_z) + 1.5f;
            *out_vy = (target_y - my) / (flight_t > 0.02f ? flight_t : 0.02f);
        }
    }
    return best_idx;
}

static void update_enemies(GameState *gs, float dt) {
    int alive = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        EnemyTank *e = &gs->enemies[i];
        if (!e->active) continue;
        alive++;

        float dx = gs->px - e->x;
        float dz = gs->pz - e->z;
        float dist = sqrtf(dx * dx + dz * dz);
        float to_player_yaw = atan2f(dx, dz);

        bool has_los = (dist < 165.0f) &&
                       world_has_line_of_sight(&gs->world, e->x, e->z, gs->px, gs->pz);

        e->ai_timer -= dt;
        if (e->ai_timer <= 0.0f) {
            e->ai_timer = frand_range(0.6f, 1.5f);
            if (e->role == ROLE_DEFENSIVE) {
                float gdx = gs->world.goal_x - e->x;
                float gdz = gs->world.goal_z - e->z;
                float dist_to_goal = sqrtf(gdx * gdx + gdz * gdz);
                float pdx_g = gs->px - gs->world.goal_x;
                float pdz_g = gs->pz - gs->world.goal_z;
                float player_to_goal = sqrtf(pdx_g * pdx_g + pdz_g * pdz_g);

                if (dist_to_goal > 62.0f) {
                    /* Return toward the Goal defense perimeter */
                    e->desired_yaw = atan2f(gdx, gdz) + frand_range(-0.3f, 0.3f);
                } else if (player_to_goal < 75.0f && has_los) {
                    /* Intercept player approaching the Goal */
                    e->desired_yaw = to_player_yaw + frand_range(-0.3f, 0.3f);
                } else {
                    /* Patrol around the Goal facing the player's side */
                    e->desired_yaw = atan2f(gdx, gdz) + 1.57f + frand_range(-0.6f, 0.6f);
                }
            } else {
                /* ROLE_OFFENSIVE: actively hunt and flank the player */
                if (dist > 34.0f) {
                    e->desired_yaw = to_player_yaw + frand_range(-0.4f, 0.4f);
                } else {
                    e->desired_yaw = to_player_yaw + (frand_range(0.0f, 1.0f) > 0.5f ? 1.25f : -1.25f);
                }
            }
        }

        /* Obstacle avoidance lookahead */
        float look_x = e->x + sinf(e->yaw) * 8.5f;
        float look_z = e->z + cosf(e->yaw) * 8.5f;
        if (world_is_point_blocked_for_tank(&gs->world, look_x, look_z, TANK_RADIUS + 0.5f)) {
            e->desired_yaw = wrap_angle(e->yaw + 1.6f);
            e->ai_timer = 0.8f;
        }

        /* Turn hull toward desired_yaw */
        float yaw_diff = wrap_angle(e->desired_yaw - e->yaw);
        float turn_rate = e->is_super ? 1.7f : 1.15f;
        if (fabsf(yaw_diff) < turn_rate * dt) {
            e->yaw = e->desired_yaw;
        } else {
            e->yaw = wrap_angle(e->yaw + (yaw_diff > 0 ? 1.0f : -1.0f) * turn_rate * dt);
        }

        /* Move forward */
        float move_spd = (fabsf(yaw_diff) < 1.0f) ? e->speed : e->speed * 0.45f;
        e->vx = sinf(e->yaw) * move_spd;
        e->vz = cosf(e->yaw) * move_spd;
        e->x += e->vx * dt;
        e->z += e->vz * dt;
        e->tread_phase += move_spd * dt;
        world_resolve_tank_collision(&gs->world, &e->x, &e->z, TANK_RADIUS);

        /* Turret aims at player when in LOS, else aligns with hull */
        float target_turret = has_los ? to_player_yaw : e->yaw;
        float tdiff = wrap_angle(target_turret - e->turret_yaw);
        float t_rate = e->is_super ? 2.1f : 1.4f;
        if (fabsf(tdiff) < t_rate * dt) {
            e->turret_yaw = target_turret;
        } else {
            e->turret_yaw = wrap_angle(e->turret_yaw + (tdiff > 0 ? 1.0f : -1.0f) * t_rate * dt);
        }

        /* Fire at player */
        e->fire_cooldown -= dt;
        if (has_los && dist < 145.0f && fabsf(tdiff) < 0.16f && e->fire_cooldown <= 0.0f) {
            float muzzle_x = e->x + sinf(e->turret_yaw) * 3.4f;
            float muzzle_z = e->z + cosf(e->turret_yaw) * 3.4f;
            float muzzle_y = world_height_at(&gs->world, e->x, e->z) + 2.3f;
            float shot_spd = e->is_super ? 78.0f : 62.0f;
            float target_py = (gs->vehicle == VEH_HELI)
                ? gs->p_alt
                : (world_height_at(&gs->world, gs->px, gs->pz) + 2.0f);
            float flight_t = dist / shot_spd;
            float shot_vy = (target_py - muzzle_y) / (flight_t > 0.05f ? flight_t : 0.05f);
            spawn_shell(gs, false, SHELL_CANNON, 1, muzzle_x, muzzle_y, muzzle_z, e->turret_yaw, shot_vy, shot_spd);
            e->fire_cooldown = e->is_super ? frand_range(1.5f, 2.4f) : frand_range(2.2f, 3.6f);
        }

        /* Enemy vs Player tank collision (ground mode only) */
        if (gs->vehicle == VEH_TANK) {
            float pdx = gs->px - e->x;
            float pdz = gs->pz - e->z;
            float pd2 = pdx * pdx + pdz * pdz;
            float min_sep = TANK_RADIUS * 2.0f;
            if (pd2 < min_sep * min_sep && pd2 > 1e-4f) {
                float pd = sqrtf(pd2);
                float push = 0.5f * (min_sep - pd);
                gs->px += (pdx / pd) * push;
                gs->pz += (pdz / pd) * push;
                e->x -= (pdx / pd) * push;
                e->z -= (pdz / pd) * push;
            }
        }
    }

    /* Enemy vs Enemy separation */
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (!gs->enemies[i].active) continue;
        for (int j = i + 1; j < MAX_ENEMIES; j++) {
            if (!gs->enemies[j].active) continue;
            float dx = gs->enemies[j].x - gs->enemies[i].x;
            float dz = gs->enemies[j].z - gs->enemies[i].z;
            float d2 = dx * dx + dz * dz;
            float min_sep = TANK_RADIUS * 2.1f;
            if (d2 < min_sep * min_sep && d2 > 1e-4f) {
                float d = sqrtf(d2);
                float push = 0.5f * (min_sep - d);
                gs->enemies[i].x -= (dx / d) * push;
                gs->enemies[i].z -= (dz / d) * push;
                gs->enemies[j].x += (dx / d) * push;
                gs->enemies[j].z += (dz / d) * push;
            }
        }
    }

    gs->enemies_alive = alive;
}

static void update_shells(GameState *gs, float dt) {
    for (int i = 0; i < MAX_SHELLS; i++) {
        Shell *s = &gs->shells[i];
        if (!s->active) continue;

        s->life -= dt;
        if (s->life <= 0.0f) {
            s->active = false;
            continue;
        }

        /* Sub-step for accurate hit detection */
        int steps = 5;
        float sub_dt = dt / (float)steps;
        for (int st = 0; st < steps && s->active; st++) {
            s->x += s->vx * sub_dt;
            s->y += s->vy * sub_dt;
            s->z += s->vz * sub_dt;

            if (fabsf(s->x) > gs->world.half_size + 5.0f || fabsf(s->z) > gs->world.half_size + 5.0f) {
                s->active = false;
                break;
            }

            if (s->y < world_height_at(&gs->world, s->x, s->z)) {
                spawn_explosion(gs, s->x, s->y + 0.2f, s->z, 10, 12.0f);
                s->active = false;
                break;
            }

            bool destroyed = false;
            if (world_damage_at_point(&gs->world, s->x, s->y, s->z, &destroyed)) {
                if (destroyed) {
                    spawn_explosion(gs, s->x, s->y, s->z, 38, 28.0f);
                } else {
                    spawn_explosion(gs, s->x, s->y, s->z, 22, 20.0f);
                }
                gs->audio.sfx_explode = true;
                s->active = false;
                break;
            }

            if (s->from_player) {
                for (int e_idx = 0; e_idx < MAX_ENEMIES; e_idx++) {
                    EnemyTank *e = &gs->enemies[e_idx];
                    if (!e->active) continue;
                    float dx = s->x - e->x;
                    float dz = s->z - e->z;
                    if (dx * dx + dz * dz < (TANK_RADIUS + 0.6f) * (TANK_RADIUS + 0.6f)) {
                        float ey = world_height_at(&gs->world, e->x, e->z);
                        if (s->y < ey - 0.3f || s->y > ey + 3.2f) continue;
                        s->active = false;
                        e->hp -= s->damage;
                        if (e->hp <= 0) {
                            e->active = false;
                            gs->score += e->is_super ? 200 : 100;
                            if (gs->score > gs->high_score) gs->high_score = gs->score;
                            spawn_explosion(gs, e->x, ey + 1.8f, e->z, 28, 24.0f);
                            gs->audio.sfx_explode = true;
                        } else {
                            spawn_explosion(gs, s->x, s->y, s->z, 8, 12.0f);
                        }
                        break;
                    }
                }
            } else {
                float dx = s->x - gs->px;
                float dz = s->z - gs->pz;
                float py = (gs->vehicle == VEH_HELI)
                    ? gs->p_alt
                    : world_height_at(&gs->world, gs->px, gs->pz);
                float ymin = (gs->vehicle == VEH_HELI) ? (py - 1.6f) : (py - 0.3f);
                float ymax = (gs->vehicle == VEH_HELI) ? (py + 2.0f) : (py + 3.2f);
                if (dx * dx + dz * dz < (TANK_RADIUS + 0.4f) * (TANK_RADIUS + 0.4f) &&
                    s->y >= ymin && s->y <= ymax) {
                    s->active = false;
                    if (gs->p_invuln <= 0.0f) {
                        gs->lives--;
                        gs->p_hit_timer = 1.1f;
                        gs->p_invuln = 2.6f;
                        gs->audio.sfx_hit = true;
                        if (gs->lives <= 0) {
                            gs->mode = STATE_GAME_OVER;
                            gs->state_timer = 0.0f;
                        }
                    }
                    break;
                }
            }
        }
    }
}

static void update_particles(GameState *gs, float dt) {
    for (int i = 0; i < MAX_PARTICLES; i++) {
        Particle *p = &gs->particles[i];
        if (!p->active) continue;
        p->life -= dt;
        if (p->life <= 0.0f) {
            p->active = false;
            continue;
        }
        p->vy -= 18.0f * dt;
        p->x += p->vx * dt;
        p->y += p->vy * dt;
        p->z += p->vz * dt;
        float ground_y = world_height_at(&gs->world, p->x, p->z) + 0.1f;
        if (p->y < ground_y) {
            p->y = ground_y;
            p->vy = -p->vy * 0.45f;
            p->vx *= 0.75f;
            p->vz *= 0.75f;
        }
    }
}

static void spawn_volcano_ejecta(GameState *gs, int count) {
    int spawned = 0;
    for (int i = 0; i < MAX_PARTICLES && spawned < count; i++) {
        if (!gs->particles[i].active) {
            Particle *p = &gs->particles[i];
            p->active = true;
            float ang = frand_range(0.0f, 6.283185f);
            float rad = frand_range(0.0f, 5.5f);
            p->x = cosf(ang) * rad;
            p->z = sinf(ang) * rad;
            p->y = 24.5f;
            float out_spd = frand_range(4.0f, 22.0f);
            p->vx = cosf(ang) * out_spd;
            p->vz = sinf(ang) * out_spd;
            p->vy = frand_range(18.0f, 40.0f);
            p->rx = frand_range(-1.6f, 1.6f);
            p->ry = frand_range(1.2f, 2.8f);
            p->rz = frand_range(-1.6f, 1.6f);
            p->max_life = frand_range(1.6f, 3.2f);
            p->life = p->max_life;
            spawned++;
        }
    }
}

static void update_volcano_screensaver(GameState *gs, float dt) {
    gs->state_timer += dt;
    /* Continuous erupting lava bombs & sparks */
    if (rand() % 100 < 75) {
        spawn_volcano_ejecta(gs, 3);
    }
    for (int i = 0; i < MAX_PARTICLES; i++) {
        Particle *p = &gs->particles[i];
        if (!p->active) continue;
        p->life -= dt;
        if (p->life <= 0.0f) {
            p->active = false;
            continue;
        }
        p->vy -= 18.0f * dt;
        p->x += p->vx * dt;
        p->y += p->vy * dt;
        p->z += p->vz * dt;
        float r = sqrtf(p->x * p->x + p->z * p->z);
        float slope_y = (r < 46.0f) ? (26.0f * (1.0f - (r - 8.5f) / 37.5f)) : 0.0f;
        if (slope_y < 0.0f) slope_y = 0.0f;
        if (r < 8.5f) slope_y = 21.5f;
        if (p->y < slope_y + 0.2f) {
            p->y = slope_y + 0.2f;
            p->vy = -p->vy * 0.35f;
            p->vx *= 0.85f;
            p->vz *= 0.85f;
        }
    }
}

static Vec3 volcano_pt(int ring, int seg, int num_segs) {
    /* Rings 0..7 from base (r=48, y=0) to crater rim (r=9, y=26), ring 8 = inner crater */
    static const float r_tab[9] = {48.0f, 39.0f, 31.0f, 24.5f, 19.0f, 14.5f, 11.2f, 9.0f, 4.2f};
    static const float y_tab[9] = {0.0f,  2.8f,  6.2f,  10.2f, 14.5f, 18.8f, 22.8f, 26.2f, 21.0f};
    float ang = (float)seg * (6.2831853f / (float)num_segs);
    float ridge = (ring < 8)
        ? (1.0f + 0.14f * sinf(ang * 5.0f + (float)ring * 0.7f) + 0.08f * cosf(ang * 9.0f - (float)ring * 1.1f))
        : 1.0f;
    float r = r_tab[ring] * ridge;
    float y = y_tab[ring] + ((ring > 0 && ring < 8) ? (0.8f * sinf(ang * 6.0f + (float)ring)) : 0.0f);
    return vec3(cosf(ang) * r, y, sinf(ang) * r);
}

static void draw_volcano_screensaver(const GameState *gs, SDL_Renderer *ren, const Viewport *vp) {
    float t = gs->total_time;
    float orbit_yaw = t * 0.22f;
    float orbit_r = 82.0f + 8.0f * sinf(t * 0.18f);

    Camera cam;
    cam.x = -sinf(orbit_yaw) * orbit_r;
    cam.z = -cosf(orbit_yaw) * orbit_r;
    cam.y = 21.0f + 5.0f * sinf(t * 0.31f);
    cam.yaw = orbit_yaw;
    cam.pitch_offset = -18.0f;
    cam.roll = 0.0f;

    /* 1. Night horizon & twinkling wireframe stars */
    int hy = (int)(vp->horizon_y + cam.pitch_offset);
    SDL_SetRenderDrawColor(ren, 0, 55, 18, 255);
    SDL_RenderDrawLine(ren, 0, hy, vp->width, hy);

    for (int i = 0; i < 36; i++) {
        float ang = (float)i * 2.39996f;
        float sy = 22.0f + (float)(i % 7) * 5.5f;
        Vec3 st = vec3(cosf(ang) * 190.0f, sy, sinf(ang) * 190.0f);
        float tw = 0.45f + 0.55f * fabsf(sinf(t * 2.5f + (float)i));
        Uint8 g = (Uint8)(160.0f * tw);
        draw_line_3d(ren, st, vec3(st.x, st.y + 0.6f, st.z), &cam, vp, 0, g, (Uint8)(g / 2), false);
    }

    /* 2. Ground plain wireframe grid around the volcano */
    for (float g = -90.0f; g <= 90.0f; g += 18.0f) {
        draw_line_3d(ren, vec3(g, 0.0f, -90.0f), vec3(g, 0.0f, 90.0f), &cam, vp, 0, 42, 14, true);
        draw_line_3d(ren, vec3(-90.0f, 0.0f, g), vec3(90.0f, 0.0f, g), &cam, vp, 0, 42, 14, true);
    }

    /* 3. High-detail 24x9 3D Volcano Cone & Crater Mesh (384+ segments) */
    const int num_segs = 24;
    for (int ring = 0; ring < 8; ring++) {
        Uint8 gr = (Uint8)(135 + ring * 14);
        Uint8 bl = (Uint8)(40 + ring * 6);
        for (int seg = 0; seg < num_segs; seg++) {
            int seg_n = (seg + 1) % num_segs;
            Vec3 a = volcano_pt(ring, seg, num_segs);
            Vec3 b = volcano_pt(ring, seg_n, num_segs);
            Vec3 c = volcano_pt(ring + 1, seg, num_segs);
            draw_line_3d(ren, a, b, &cam, vp, 0, gr, bl, true);
            draw_line_3d(ren, a, c, &cam, vp, 0, gr, bl, true);
        }
    }
    /* Inner crater glow ring */
    for (int seg = 0; seg < num_segs; seg++) {
        int seg_n = (seg + 1) % num_segs;
        Vec3 a = volcano_pt(8, seg, num_segs);
        Vec3 b = volcano_pt(8, seg_n, num_segs);
        draw_line_3d(ren, a, b, &cam, vp, 0, 255, 160, false);
    }

    /* 4. 5 Flowing Lava Channels down the volcano flanks */
    static const int lava_segs[5] = {2, 7, 12, 16, 21};
    for (int ch = 0; ch < 5; ch++) {
        int seg = lava_segs[ch];
        for (int ring = 7; ring >= 1; ring--) {
            Vec3 top = volcano_pt(ring, seg, num_segs);
            Vec3 bot = volcano_pt(ring - 1, (seg + ((ring % 2 == 0) ? 0 : 1)) % num_segs, num_segs);
            top.y += 0.25f;
            bot.y += 0.25f;
            float pulse = fmodf(t * 1.4f + (float)ch * 0.27f + (float)(7 - ring) * 0.16f, 1.0f);
            Uint8 gb = (pulse < 0.45f) ? 255 : 175;
            Uint8 bb = (pulse < 0.45f) ? 185 : 85;
            draw_line_3d(ren, top, bot, &cam, vp, 0, gb, bb, false);
        }
    }

    /* 5. Rising billowing wireframe smoke plume above crater */
    for (int puff = 0; puff < 7; puff++) {
        float phase = fmodf(t * 0.28f + (float)puff / 7.0f, 1.0f);
        float py = 27.0f + phase * 42.0f;
        float pr = 5.0f + phase * 18.0f;
        float drift_x = sinf(t * 0.6f + phase * 3.0f) * (2.0f + phase * 8.0f);
        float drift_z = cosf(t * 0.5f + phase * 2.5f) * (2.0f + phase * 6.0f);
        Uint8 gr = (Uint8)(190.0f * (1.0f - phase * 0.75f));
        Uint8 bl = (Uint8)(70.0f * (1.0f - phase * 0.75f));
        for (int k = 0; k < 10; k++) {
            float a0 = t * 0.4f + (float)k * (6.2831853f / 10.0f);
            float a1 = t * 0.4f + (float)(k + 1) * (6.2831853f / 10.0f);
            Vec3 p0 = vec3(drift_x + cosf(a0) * pr, py + sinf(a0 * 2.0f) * 1.2f, drift_z + sinf(a0) * pr);
            Vec3 p1 = vec3(drift_x + cosf(a1) * pr, py + sinf(a1 * 2.0f) * 1.2f, drift_z + sinf(a1) * pr);
            draw_line_3d(ren, p0, p1, &cam, vp, 0, gr, bl, false);
        }
    }

    /* 6. Erupting lava bombs & sparks */
    for (int i = 0; i < MAX_PARTICLES; i++) {
        const Particle *p = &gs->particles[i];
        if (!p->active) continue;
        float fade = p->life / p->max_life;
        Uint8 g = (Uint8)(255.0f * fade);
        Uint8 b = (Uint8)(180.0f * fade);
        Vec3 head = vec3(p->x, p->y, p->z);
        Vec3 tail = vec3(p->x - p->vx * 0.06f, p->y - p->vy * 0.06f, p->z - p->vz * 0.06f);
        draw_line_3d(ren, tail, head, &cam, vp, 0, g, b, false);
    }

    vfont_draw(ren, 20, vp->height - 28, 12.0f, "TANKZONE SCREENSAVER  -  PRESS ANY KEY", 0, 150, 55);
}

void game_update(GameState *gs, const PlayerInput *in, float dt) {
    if (dt > 0.05f) dt = 0.05f;
    gs->total_time += dt;
    gs->audio.sfx_shoot = false;
    gs->audio.sfx_explode = false;
    gs->audio.sfx_hit = false;
    gs->audio.sfx_wave = false;
    gs->audio.engine_throttle = 0.0f;

    if (gs->mode == STATE_TITLE) {
        gs->pyaw += 0.18f * dt;
        gs->state_timer += dt;
        if (in->mode_toggle_pressed) {
            gs->vehicle = (gs->vehicle == VEH_TANK) ? VEH_HELI : VEH_TANK;
            save_vehicle_pref(gs->vehicle);
            gs->state_timer = 0.0f;
        }
        if (in->new_board_pressed || fabsf(in->forward) > 0.2f || fabsf(in->turn) > 0.2f) {
            gs->state_timer = 0.0f;
        }
        if (in->fire || in->alt_fire || in->start_pressed) {
            game_start_new(gs);
            return;
        }
        if (gs->state_timer >= 30.0f) {
            gs->mode = STATE_SCREENSAVER;
            gs->state_timer = 0.0f;
            memset(gs->particles, 0, sizeof(gs->particles));
            spawn_volcano_ejecta(gs, 24);
        }
        return;
    }

    if (gs->mode == STATE_SCREENSAVER) {
        update_volcano_screensaver(gs, dt);
        if (in->fire || in->alt_fire || in->start_pressed || in->mode_toggle_pressed ||
            in->new_board_pressed || fabsf(in->forward) > 0.2f || fabsf(in->turn) > 0.2f) {
            gs->mode = STATE_TITLE;
            gs->state_timer = 0.0f;
            memset(gs->particles, 0, sizeof(gs->particles));
        }
        return;
    }

    if (gs->mode == STATE_PAUSED) {
        if (in->start_pressed) {
            gs->mode = STATE_PLAYING;
        }
        return;
    }

    if (gs->mode == STATE_GAME_OVER) {
        if (gs->p_hit_timer > 0.0f) {
            gs->p_hit_timer -= dt;
            if (gs->p_hit_timer < 0.0f) gs->p_hit_timer = 0.0f;
        }
        if (gs->p_recoil > 0.0f) {
            gs->p_recoil -= 24.0f * dt;
            if (gs->p_recoil < 0.0f) gs->p_recoil = 0.0f;
        }
        if (gs->state_timer > 0.6f && in->mode_toggle_pressed) {
            gs->vehicle = (gs->vehicle == VEH_TANK) ? VEH_HELI : VEH_TANK;
            save_vehicle_pref(gs->vehicle);
        }
        update_particles(gs, dt);
        gs->state_timer += dt;
        if (gs->state_timer > 0.8f && (in->fire || in->alt_fire || in->start_pressed)) {
            game_start_new(gs);
        }
        return;
    }

    if (gs->mode == STATE_WAVE_CLEAR) {
        update_particles(gs, dt);
        gs->state_timer -= dt;
        if (gs->state_timer <= 0.0f) {
            gs->mode = STATE_PLAYING;
            game_generate_new_board(gs, gs->wave + 1);
            gs->audio.sfx_wave = true;
        }
        return;
    }

    /* STATE_PLAYING */
    if (in->start_pressed) {
        gs->mode = STATE_PAUSED;
        return;
    }

    if (in->new_board_pressed) {
        game_generate_new_board(gs, gs->wave);
        gs->audio.sfx_wave = true;
        return;
    }

    if (gs->p_fire_cd > 0.0f) gs->p_fire_cd -= dt;
    if (gs->p_alt_fire_cd > 0.0f) gs->p_alt_fire_cd -= dt;
    if (gs->p_invuln > 0.0f) gs->p_invuln -= dt;
    if (gs->p_hit_timer > 0.0f) gs->p_hit_timer -= dt;
    if (gs->p_recoil > 0.0f) {
        gs->p_recoil -= 24.0f * dt;
        if (gs->p_recoil < 0.0f) gs->p_recoil = 0.0f;
    }

    /* Smooth turn ramp-up so D-pad/keyboard taps give fine aim control */
    float turn_accel = (fabsf(in->turn) > 0.05f) ? 4.8f : 14.0f;
    gs->p_turn_rate += (in->turn - gs->p_turn_rate) * fminf(1.0f, turn_accel * dt);

    /* Player movement & weapons by vehicle mode */
    if (gs->vehicle == VEH_TANK) {
        gs->pyaw = wrap_angle(gs->pyaw + gs->p_turn_rate * PLAYER_TURN_SPEED * dt);
        float move_speed = in->forward * PLAYER_SPEED;
        gs->px += sinf(gs->pyaw) * move_speed * dt;
        gs->pz += cosf(gs->pyaw) * move_speed * dt;
        world_resolve_tank_collision(&gs->world, &gs->px, &gs->pz, TANK_RADIUS);

        gs->audio.engine_throttle = fminf(1.0f, fabsf(in->forward) + 0.5f * fabsf(in->turn));

        /* Tank heavy cannon (with +/- 12 degree barrel auto-targeting lock) */
        if ((in->fire || in->alt_fire) && gs->p_fire_cd <= 0.0f) {
            float aim_yaw = gs->pyaw;
            float aim_vy = 0.0f;
            find_auto_target(gs, 12.0f, SHELL_SPEED, &aim_yaw, &aim_vy);
            float mx = gs->px + sinf(aim_yaw) * 3.2f;
            float mz = gs->pz + cosf(aim_yaw) * 3.2f;
            float my = world_height_at(&gs->world, gs->px, gs->pz) + 2.2f;
            spawn_shell(gs, true, SHELL_CANNON, 3, mx, my, mz, aim_yaw, aim_vy, SHELL_SPEED);
            gs->p_fire_cd = 0.42f;
            gs->p_recoil = 6.0f;
            gs->audio.sfx_shoot = true;
        }
    } else { /* VEH_HELI */
        gs->pyaw = wrap_angle(gs->pyaw + gs->p_turn_rate * HELI_TURN_SPEED * dt);
        float move_speed = in->forward * HELI_SPEED;
        gs->px += sinf(gs->pyaw) * move_speed * dt;
        gs->pz += cosf(gs->pyaw) * move_speed * dt;

        float limit = gs->world.half_size - 4.0f;
        if (gs->px < -limit) gs->px = -limit;
        if (gs->px >  limit) gs->px =  limit;
        if (gs->pz < -limit) gs->pz = -limit;
        if (gs->pz >  limit) gs->pz =  limit;

        float target_alt = world_height_at(&gs->world, gs->px, gs->pz) + HELI_HOVER_ALT;
        gs->p_alt += (target_alt - gs->p_alt) * fminf(1.0f, 4.5f * dt);
        float target_tilt = (in->forward >= 0.0f) ? (in->forward * -28.0f) : (in->forward * -16.0f);
        gs->p_tilt += (target_tilt - gs->p_tilt) * fminf(1.0f, 5.5f * dt);
        gs->p_roll += (in->turn * 0.16f - gs->p_roll) * fminf(1.0f, 6.5f * dt);

        gs->audio.engine_throttle = fminf(1.0f, 0.45f + 0.55f * fabsf(in->forward));

        /* Primary fire: Twin Machine Guns (rapid fire, 1 damage per hit) */
        if (in->fire && gs->p_fire_cd <= 0.0f) {
            float aim_yaw = gs->pyaw + frand_range(-0.025f, 0.025f);
            float aim_vy = -12.0f;
            find_auto_target(gs, 10.0f, MG_SPEED, &aim_yaw, &aim_vy);
            float side_off = (float)gs->mg_side * 0.75f;
            gs->mg_side = -gs->mg_side;
            float rx = cosf(gs->pyaw) * side_off;
            float rz = -sinf(gs->pyaw) * side_off;
            float mx = gs->px + sinf(gs->pyaw) * 2.4f + rx;
            float mz = gs->pz + cosf(gs->pyaw) * 2.4f + rz;
            float my = gs->p_alt - 0.8f;
            spawn_shell(gs, true, SHELL_MG, 1, mx, my, mz, aim_yaw, aim_vy, MG_SPEED);
            gs->p_fire_cd = 0.052f;
            gs->p_recoil = 1.5f;
            gs->audio.sfx_shoot = true;
        }

        /* Secondary fire: Heavy Rockets (+/- 14 degree auto-lock, 3 damage) */
        if (in->alt_fire && gs->p_alt_fire_cd <= 0.0f) {
            float aim_yaw = gs->pyaw;
            float aim_vy = -10.5f;
            find_auto_target(gs, 14.0f, ROCKET_SPEED, &aim_yaw, &aim_vy);
            float mx = gs->px + sinf(aim_yaw) * 2.8f;
            float mz = gs->pz + cosf(aim_yaw) * 2.8f;
            float my = gs->p_alt - 1.0f;
            spawn_shell(gs, true, SHELL_ROCKET, 3, mx, my, mz, aim_yaw, aim_vy, ROCKET_SPEED);
            gs->p_alt_fire_cd = 0.65f;
            gs->p_recoil = 5.0f;
            gs->audio.sfx_shoot = true;
        }
    }

    update_enemies(gs, dt);
    update_shells(gs, dt);
    update_particles(gs, dt);

    /* Check if player reached the Goal Extraction Beacon */
    float gdx = gs->px - gs->world.goal_x;
    float gdz = gs->pz - gs->world.goal_z;
    if ((gdx * gdx + gdz * gdz) < 8.5f * 8.5f && gs->mode == STATE_PLAYING) {
        gs->mode = STATE_WAVE_CLEAR;
        gs->state_timer = 2.4f;
        gs->score += 500;
        if (gs->score > gs->high_score) gs->high_score = gs->score;
        gs->audio.sfx_wave = true;
    }
}

static Vec3 tank_pt(float tx, float ty, float tz, float yaw, float lx, float ly, float lz) {
    float c = cosf(yaw);
    float s = sinf(yaw);
    return vec3(tx + lx * c + lz * s, ty + ly, tz - lx * s + lz * c);
}

static void draw_enemy_tank(const EnemyTank *e, const World *w, SDL_Renderer *ren, const Camera *cam, const Viewport *vp) {
    Uint8 r = 0;
    Uint8 g = e->is_super ? 255 : 235;
    Uint8 b = e->is_super ? 140 : 60;

    float ey = world_height_at(w, e->x, e->z);
    float hw = e->is_super ? 1.95f : 1.78f; /* half-width */
    float hl = e->is_super ? 2.75f : 2.50f; /* half-length */
    float hh = 1.25f;                       /* low T-72 hull height */

    /* 1. T-72 Hull: lower tub, sloped glacis nose, side fenders & rear fuel drum */
    float hull_w = hw * 0.68f;
    Vec3 h_bot[4] = {
        tank_pt(e->x, ey, e->z, e->yaw, -hull_w, 0.32f, -hl * 0.92f),
        tank_pt(e->x, ey, e->z, e->yaw,  hull_w, 0.32f, -hl * 0.92f),
        tank_pt(e->x, ey, e->z, e->yaw,  hull_w, 0.42f,  hl * 1.02f), /* lower glacis */
        tank_pt(e->x, ey, e->z, e->yaw, -hull_w, 0.42f,  hl * 1.02f)
    };
    Vec3 h_top[4] = {
        tank_pt(e->x, ey, e->z, e->yaw, -hull_w, hh, -hl * 0.92f),
        tank_pt(e->x, ey, e->z, e->yaw,  hull_w, hh, -hl * 0.92f),
        tank_pt(e->x, ey, e->z, e->yaw,  hull_w, hh * 0.86f, hl * 0.62f), /* sloped glacis top */
        tank_pt(e->x, ey, e->z, e->yaw, -hull_w, hh * 0.86f, hl * 0.62f)
    };
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) % 4;
        draw_line_3d(ren, h_bot[i], h_bot[j], cam, vp, r, g, b, true);
        draw_line_3d(ren, h_top[i], h_top[j], cam, vp, r, g, b, true);
        draw_line_3d(ren, h_bot[i], h_top[i], cam, vp, r, g, b, true);
    }

    /* Rear external fuel drum (signature T-72 detail) */
    Vec3 drum_l = tank_pt(e->x, ey, e->z, e->yaw, -hull_w * 0.72f, hh + 0.25f, -hl * 0.96f);
    Vec3 drum_r = tank_pt(e->x, ey, e->z, e->yaw,  hull_w * 0.72f, hh + 0.25f, -hl * 0.96f);
    draw_line_3d(ren, drum_l, drum_r, cam, vp, 0, 175, 55, true);
    draw_line_3d(ren, tank_pt(e->x, ey, e->z, e->yaw, -hull_w * 0.72f, hh, -hl * 0.92f), drum_l, cam, vp, 0, 165, 50, true);
    draw_line_3d(ren, tank_pt(e->x, ey, e->z, e->yaw,  hull_w * 0.72f, hh, -hl * 0.92f), drum_r, cam, vp, 0, 165, 50, true);

    /* 2. Left & Right Track Assemblies with Moving Treads & 6 Road Wheels */
    float trk_in = hull_w + 0.04f;
    float trk_out = hw;
    float trk_mid = 0.5f * (trk_in + trk_out);
    float trk_hw = 0.5f * (trk_out - trk_in);
    float z_front = hl * 0.96f;
    float z_back = -hl * 0.94f;
    float z_bot_f = hl * 0.76f;
    float z_bot_b = -hl * 0.76f;
    float y_top = 0.92f;
    float y_spr = 0.62f;
    float y_bot = 0.06f;

    for (int side = -1; side <= 1; side += 2) {
        float sx_in = side * trk_in;
        float sx_out = side * trk_out;
        float sx_mid = side * trk_mid;

        /* Outer & inner track loop profile */
        Vec3 loop_out[6] = {
            tank_pt(e->x, ey, e->z, e->yaw, sx_out, y_bot, z_bot_b),
            tank_pt(e->x, ey, e->z, e->yaw, sx_out, y_bot, z_bot_f),
            tank_pt(e->x, ey, e->z, e->yaw, sx_out, y_spr, z_front),
            tank_pt(e->x, ey, e->z, e->yaw, sx_out, y_top, z_front * 0.88f),
            tank_pt(e->x, ey, e->z, e->yaw, sx_out, y_top, z_back * 0.88f),
            tank_pt(e->x, ey, e->z, e->yaw, sx_out, y_spr, z_back)
        };
        Vec3 loop_in[6] = {
            tank_pt(e->x, ey, e->z, e->yaw, sx_in, y_bot, z_bot_b),
            tank_pt(e->x, ey, e->z, e->yaw, sx_in, y_bot, z_bot_f),
            tank_pt(e->x, ey, e->z, e->yaw, sx_in, y_spr, z_front),
            tank_pt(e->x, ey, e->z, e->yaw, sx_in, y_top, z_front * 0.88f),
            tank_pt(e->x, ey, e->z, e->yaw, sx_in, y_top, z_back * 0.88f),
            tank_pt(e->x, ey, e->z, e->yaw, sx_in, y_spr, z_back)
        };
        for (int k = 0; k < 6; k++) {
            int kn = (k + 1) % 6;
            draw_line_3d(ren, loop_out[k], loop_out[kn], cam, vp, 0, 215, 65, true);
            draw_line_3d(ren, loop_in[k], loop_in[kn], cam, vp, 0, 150, 45, true);
            draw_line_3d(ren, loop_out[k], loop_in[k], cam, vp, 0, 175, 55, true);
        }

        /* 6 Road wheels with rotating spokes */
        float wheel_r = 0.28f;
        float wheel_y = y_bot + wheel_r + 0.04f;
        float wheel_rot = e->tread_phase * 2.2f;
        for (int w_idx = 0; w_idx < 6; w_idx++) {
            float wz = z_bot_b + (z_bot_f - z_bot_b) * ((float)w_idx / 5.0f);
            for (int seg = 0; seg < 6; seg++) {
                float a0 = wheel_rot + (float)seg * (6.2831853f / 6.0f);
                float a1 = wheel_rot + (float)(seg + 1) * (6.2831853f / 6.0f);
                Vec3 wp0 = tank_pt(e->x, ey, e->z, e->yaw, sx_out + side * 0.02f,
                                   wheel_y + sinf(a0) * wheel_r, wz + cosf(a0) * wheel_r);
                Vec3 wp1 = tank_pt(e->x, ey, e->z, e->yaw, sx_out + side * 0.02f,
                                   wheel_y + sinf(a1) * wheel_r, wz + cosf(a1) * wheel_r);
                draw_line_3d(ren, wp0, wp1, cam, vp, 0, 180, 55, true);
            }
            /* Rotating cross-spoke */
            Vec3 sp0 = tank_pt(e->x, ey, e->z, e->yaw, sx_out + side * 0.02f,
                               wheel_y + sinf(wheel_rot) * wheel_r, wz + cosf(wheel_rot) * wheel_r);
            Vec3 sp1 = tank_pt(e->x, ey, e->z, e->yaw, sx_out + side * 0.02f,
                               wheel_y - sinf(wheel_rot) * wheel_r, wz - cosf(wheel_rot) * wheel_r);
            draw_line_3d(ren, sp0, sp1, cam, vp, 0, 140, 45, true);
        }

        /* Animated moving tread cleats along top and bottom track runs */
        float cleat_spacing = 0.42f;
        float phase_top = fmodf(e->tread_phase, cleat_spacing);
        if (phase_top < 0.0f) phase_top += cleat_spacing;
        for (float cz = z_back * 0.88f + phase_top; cz <= z_front * 0.88f; cz += cleat_spacing) {
            draw_line_3d(ren,
                         tank_pt(e->x, ey, e->z, e->yaw, sx_mid - trk_hw, y_top + 0.03f, cz),
                         tank_pt(e->x, ey, e->z, e->yaw, sx_mid + trk_hw, y_top + 0.03f, cz),
                         cam, vp, 0, 255, 110, true);
        }
        float phase_bot = fmodf(-e->tread_phase, cleat_spacing);
        if (phase_bot < 0.0f) phase_bot += cleat_spacing;
        for (float cz = z_bot_b + phase_bot; cz <= z_bot_f; cz += cleat_spacing) {
            draw_line_3d(ren,
                         tank_pt(e->x, ey, e->z, e->yaw, sx_mid - trk_hw, y_bot, cz),
                         tank_pt(e->x, ey, e->z, e->yaw, sx_mid + trk_hw, y_bot, cz),
                         cam, vp, 0, 220, 85, true);
        }
    }

    /* 3. T-72 Cast Dome Turret (8-sided sloped "frying pan" turret) */
    float tw = e->is_super ? 1.28f : 1.15f;
    float tl = e->is_super ? 1.48f : 1.32f;
    float th = e->is_super ? 2.42f : 2.25f;
    Vec3 tb[8], tt[8];
    for (int k = 0; k < 8; k++) {
        float ang = (float)k * (6.2831853f / 8.0f) + 0.3927f;
        float sx = sinf(ang);
        float cz = cosf(ang);
        tb[k] = tank_pt(e->x, ey, e->z, e->turret_yaw, sx * tw, hh, cz * tl);
        tt[k] = tank_pt(e->x, ey, e->z, e->turret_yaw, sx * tw * 0.62f, th, cz * tl * 0.60f);
    }
    for (int k = 0; k < 8; k++) {
        int kn = (k + 1) % 8;
        draw_line_3d(ren, tb[k], tb[kn], cam, vp, r, g, b, true);
        draw_line_3d(ren, tt[k], tt[kn], cam, vp, r, g, b, true);
        draw_line_3d(ren, tb[k], tt[k], cam, vp, r, g, b, true);
    }

    /* Commander's cupola & Luna IR searchlight on turret */
    Vec3 cup_b = tank_pt(e->x, ey, e->z, e->turret_yaw, -0.32f, th, -0.15f);
    Vec3 cup_t = tank_pt(e->x, ey, e->z, e->turret_yaw, -0.32f, th + 0.30f, -0.15f);
    draw_line_3d(ren, cup_b, cup_t, cam, vp, 0, 220, 80, true);
    draw_line_3d(ren, cup_t, tank_pt(e->x, ey, e->z, e->turret_yaw, -0.05f, th + 0.30f, -0.15f),
                 cam, vp, 0, 220, 80, true);

    /* 4. 125mm Smoothbore Cannon Barrel with Bore Evacuator */
    float barrel_y = (hh + th) * 0.50f;
    float b_start = tl * 0.72f;
    float b_end = b_start + 3.0f;
    float evac_z0 = b_start + 1.15f;
    float evac_z1 = b_start + 1.70f;
    Vec3 b_base = tank_pt(e->x, ey, e->z, e->turret_yaw, 0.0f, barrel_y, b_start);
    Vec3 b_tip  = tank_pt(e->x, ey, e->z, e->turret_yaw, 0.0f, barrel_y, b_end);
    draw_line_3d(ren, b_base, b_tip, cam, vp, 0, 255, 130, true);

    /* Bore evacuator bulge */
    Vec3 ev_f0 = tank_pt(e->x, ey, e->z, e->turret_yaw, -0.14f, barrel_y + 0.10f, evac_z0);
    Vec3 ev_f1 = tank_pt(e->x, ey, e->z, e->turret_yaw,  0.14f, barrel_y + 0.10f, evac_z0);
    Vec3 ev_b0 = tank_pt(e->x, ey, e->z, e->turret_yaw, -0.14f, barrel_y + 0.10f, evac_z1);
    Vec3 ev_b1 = tank_pt(e->x, ey, e->z, e->turret_yaw,  0.14f, barrel_y + 0.10f, evac_z1);
    draw_line_3d(ren, ev_f0, ev_f1, cam, vp, 0, 255, 130, true);
    draw_line_3d(ren, ev_b0, ev_b1, cam, vp, 0, 255, 130, true);
    draw_line_3d(ren, ev_f0, ev_b0, cam, vp, 0, 255, 130, true);
    draw_line_3d(ren, ev_f1, ev_b1, cam, vp, 0, 255, 130, true);
}

static void draw_circle(SDL_Renderer *ren, int cx, int cy, int rad, int segs) {
    for (int i = 0; i < segs; i++) {
        float a0 = (float)i * (6.2831853f / segs);
        float a1 = (float)(i + 1) * (6.2831853f / segs);
        SDL_RenderDrawLine(ren,
                           cx + (int)(cosf(a0) * rad), cy + (int)(sinf(a0) * rad),
                           cx + (int)(cosf(a1) * rad), cy + (int)(sinf(a1) * rad));
    }
}

static void draw_mini_tank_icon(SDL_Renderer *ren, int x, int y) {
    SDL_SetRenderDrawColor(ren, 0, 255, 80, 255);
    SDL_RenderDrawLine(ren, x, y + 6, x + 18, y + 6);
    SDL_RenderDrawLine(ren, x + 2, y + 2, x + 16, y + 2);
    SDL_RenderDrawLine(ren, x, y + 6, x + 2, y + 2);
    SDL_RenderDrawLine(ren, x + 18, y + 6, x + 16, y + 2);
    SDL_RenderDrawLine(ren, x + 5, y + 2, x + 7, y - 2);
    SDL_RenderDrawLine(ren, x + 7, y - 2, x + 13, y - 2);
    SDL_RenderDrawLine(ren, x + 13, y - 2, x + 14, y + 2);
    SDL_RenderDrawLine(ren, x + 13, y, x + 22, y);
}

static void draw_mini_heli_icon(SDL_Renderer *ren, int x, int y) {
    SDL_SetRenderDrawColor(ren, 0, 255, 160, 255);
    /* Main rotor + mast */
    SDL_RenderDrawLine(ren, x + 2, y - 4, x + 22, y - 4);
    SDL_RenderDrawLine(ren, x + 12, y - 4, x + 12, y - 1);
    /* Cabin */
    SDL_RenderDrawLine(ren, x + 8, y - 1, x + 16, y - 1);
    SDL_RenderDrawLine(ren, x + 16, y - 1, x + 19, y + 2);
    SDL_RenderDrawLine(ren, x + 19, y + 2, x + 16, y + 4);
    SDL_RenderDrawLine(ren, x + 16, y + 4, x + 8, y + 4);
    SDL_RenderDrawLine(ren, x + 8, y + 4, x + 8, y - 1);
    /* Tail boom + tail rotor */
    SDL_RenderDrawLine(ren, x + 8, y + 1, x, y + 1);
    SDL_RenderDrawLine(ren, x, y - 2, x, y + 3);
    /* Landing skids */
    SDL_RenderDrawLine(ren, x + 7, y + 6, x + 18, y + 6);
    SDL_RenderDrawLine(ren, x + 10, y + 4, x + 10, y + 6);
    SDL_RenderDrawLine(ren, x + 15, y + 4, x + 15, y + 6);
}

static void draw_radar(const GameState *gs, SDL_Renderer *ren, const Viewport *vp) {
    int rcx = vp->width / 2;
    int rcy = 68;
    int rrad = 54;
    float radar_range = 190.0f;

    /* Radar rings */
    SDL_SetRenderDrawColor(ren, 0, 175, 55, 255);
    draw_circle(ren, rcx, rcy, rrad, 36);
    SDL_SetRenderDrawColor(ren, 0, 80, 25, 255);
    draw_circle(ren, rcx, rcy, rrad / 2, 24);

    /* FOV cone */
    float half_fov = vp->fov_rad * 0.5f;
    SDL_SetRenderDrawColor(ren, 0, 120, 40, 255);
    SDL_RenderDrawLine(ren, rcx, rcy,
                       rcx - (int)(sinf(half_fov) * rrad),
                       rcy - (int)(cosf(half_fov) * rrad));
    SDL_RenderDrawLine(ren, rcx, rcy,
                       rcx + (int)(sinf(half_fov) * rrad),
                       rcy - (int)(cosf(half_fov) * rrad));

    /* Rotating sweep line */
    float sweep = gs->total_time * 2.4f;
    SDL_SetRenderDrawColor(ren, 0, 95, 30, 255);
    SDL_RenderDrawLine(ren, rcx, rcy,
                       rcx + (int)(sinf(sweep) * rrad),
                       rcy - (int)(cosf(sweep) * rrad));

    float c = cosf(gs->pyaw);
    float s = sinf(gs->pyaw);

    /* Faint lake blips */
    SDL_SetRenderDrawColor(ren, 0, 110, 55, 255);
    for (int i = 0; i < gs->world.num_lakes; i++) {
        float dx = gs->world.lakes[i].cx - gs->px;
        float dz = gs->world.lakes[i].cz - gs->pz;
        float rx = dx * c - dz * s;
        float rz = dx * s + dz * c;
        float sx = (rx / radar_range) * rrad;
        float sy = -(rz / radar_range) * rrad;
        if (sx * sx + sy * sy < (float)(rrad - 4) * (rrad - 4)) {
            int px = rcx + (int)sx;
            int py = rcy + (int)sy;
            SDL_RenderDrawLine(ren, px - 2, py, px + 2, py);
        }
    }

    /* Goal / Extraction Beacon blip (pulsing diamond, clamped to radar rim) */
    {
        float gdx = gs->world.goal_x - gs->px;
        float gdz = gs->world.goal_z - gs->pz;
        float rx = gdx * c - gdz * s;
        float rz = gdx * s + gdz * c;
        float sx = (rx / radar_range) * rrad;
        float sy = -(rz / radar_range) * rrad;
        float d = sqrtf(sx * sx + sy * sy);
        if (d > (float)(rrad - 4)) {
            sx = (sx / d) * (rrad - 4);
            sy = (sy / d) * (rrad - 4);
        }
        int gx = rcx + (int)sx;
        int gy = rcy + (int)sy;
        int sz = ((int)(gs->total_time * 4.0f) % 2 == 0) ? 5 : 3;
        SDL_SetRenderDrawColor(ren, 0, 255, 190, 255);
        SDL_RenderDrawLine(ren, gx, gy - sz, gx + sz, gy);
        SDL_RenderDrawLine(ren, gx + sz, gy, gx, gy + sz);
        SDL_RenderDrawLine(ren, gx, gy + sz, gx - sz, gy);
        SDL_RenderDrawLine(ren, gx - sz, gy, gx, gy - sz);
    }

    /* Enemy tank blips (X = offensive hunter, + = defensive guard) */
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const EnemyTank *e = &gs->enemies[i];
        if (!e->active) continue;
        float dx = e->x - gs->px;
        float dz = e->z - gs->pz;
        float rx = dx * c - dz * s;
        float rz = dx * s + dz * c;

        float sx = (rx / radar_range) * rrad;
        float sy = -(rz / radar_range) * rrad;
        float d = sqrtf(sx * sx + sy * sy);
        if (d > (float)(rrad - 3)) {
            sx = (sx / d) * (rrad - 3);
            sy = (sy / d) * (rrad - 3);
        }
        int bx = rcx + (int)sx;
        int by = rcy + (int)sy;
        SDL_SetRenderDrawColor(ren, 0, 255, e->is_super ? 160 : 80, 255);
        if (e->role == ROLE_DEFENSIVE) {
            SDL_RenderDrawLine(ren, bx - 2, by, bx + 2, by);
            SDL_RenderDrawLine(ren, bx, by - 2, bx, by + 2);
        } else {
            SDL_RenderDrawLine(ren, bx - 2, by - 2, bx + 2, by + 2);
            SDL_RenderDrawLine(ren, bx + 2, by - 2, bx - 2, by + 2);
        }
    }
}

static void draw_reticle(const GameState *gs, const Camera *cam, SDL_Renderer *ren, const Viewport *vp) {
    int cx = vp->width / 2;
    int cy = (int)(vp->horizon_y + gs->p_recoil);
    float lock_deg = (gs->vehicle == VEH_HELI) ? 14.0f : 12.0f;
    int target_idx = find_auto_target(gs, lock_deg, SHELL_SPEED, NULL, NULL);
    bool locked = (target_idx >= 0);

    Uint8 g = locked ? 255 : 190;
    Uint8 b = locked ? 130 : 50;
    SDL_SetRenderDrawColor(ren, 0, g, b, 255);

    int gap = locked ? 8 : 13;
    int len = 14;
    /* Crosshair ticks */
    SDL_RenderDrawLine(ren, cx - gap - len, cy, cx - gap, cy);
    SDL_RenderDrawLine(ren, cx + gap, cy, cx + gap + len, cy);
    SDL_RenderDrawLine(ren, cx, cy - gap - len, cx, cy - gap);
    SDL_RenderDrawLine(ren, cx, cy + gap, cx, cy + gap + len);

    /* Corner brackets */
    int br = locked ? 24 : 30;
    int bl = 8;
    SDL_RenderDrawLine(ren, cx - br, cy - br, cx - br + bl, cy - br);
    SDL_RenderDrawLine(ren, cx - br, cy - br, cx - br, cy - br + bl);

    SDL_RenderDrawLine(ren, cx + br, cy - br, cx + br - bl, cy - br);
    SDL_RenderDrawLine(ren, cx + br, cy - br, cx + br, cy - br + bl);

    SDL_RenderDrawLine(ren, cx - br, cy + br, cx - br + bl, cy + br);
    SDL_RenderDrawLine(ren, cx - br, cy + br, cx - br, cy + br - bl);

    SDL_RenderDrawLine(ren, cx + br, cy + br, cx + br - bl, cy + br);
    SDL_RenderDrawLine(ren, cx + br, cy + br, cx + br, cy + br - bl);

    /* Auto-target lock diamond on the locked enemy tank */
    if (locked) {
        const EnemyTank *e = &gs->enemies[target_idx];
        float ey = world_height_at(&gs->world, e->x, e->z);
        Vec3 tgt = vec3(e->x, ey + 1.5f, e->z);
        int tx0, ty0, tx1, ty1;
        if (project_line_3d(tgt, tgt, cam, vp, &tx0, &ty0, &tx1, &ty1, NULL)) {
            int d = 18;
            SDL_SetRenderDrawColor(ren, 0, 255, 175, 255);
            SDL_RenderDrawLine(ren, tx0, ty0 - d, tx0 + d, ty0);
            SDL_RenderDrawLine(ren, tx0 + d, ty0, tx0, ty0 + d);
            SDL_RenderDrawLine(ren, tx0, ty0 + d, tx0 - d, ty0);
            SDL_RenderDrawLine(ren, tx0 - d, ty0, tx0, ty0 - d);
            vfont_draw_centered(ren, tx0, ty0 - d - 14, 10.0f, "LOCK", 0, 255, 175);
        }
    }
}

static void draw_cracked_glass(SDL_Renderer *ren, const Viewport *vp) {
    int cx = vp->width / 2;
    int cy = vp->height / 2;
    SDL_SetRenderDrawColor(ren, 0, 255, 110, 255);
    static const int cracks[8][4] = {
        {0, 0, -180, -140}, {0, 0, 210, -110}, {0, 0, -240, 90}, {0, 0, 170, 190},
        {-90, -70, -140, -220}, {110, -55, 290, -30}, {-120, 45, -210, 200}, {90, 100, 30, 250}
    };
    for (int i = 0; i < 8; i++) {
        SDL_RenderDrawLine(ren, cx + cracks[i][0], cy + cracks[i][1],
                           cx + cracks[i][2], cy + cracks[i][3]);
    }
}

void game_render(const GameState *gs, SDL_Renderer *ren, const Viewport *vp, const PlayerInput *in) {
    /* Pure black vector background */
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);

    if (gs->mode == STATE_SCREENSAVER) {
        draw_volcano_screensaver(gs, ren, vp);
        return;
    }

    Camera cam;
    cam.x = gs->px;
    cam.z = gs->pz;
    cam.yaw = gs->pyaw;
    cam.roll = 0.0f;
    if (gs->vehicle == VEH_HELI && gs->mode != STATE_TITLE) {
        cam.y = gs->p_alt + 0.35f * sinf(gs->total_time * 3.2f);
        cam.pitch_offset = gs->p_recoil + gs->p_tilt;
        cam.roll = gs->p_roll;
    } else {
        cam.y = world_height_at(&gs->world, gs->px, gs->pz) + 2.5f;
        float h_ahead = world_height_at(&gs->world, gs->px + sinf(gs->pyaw) * 3.0f, gs->pz + cosf(gs->pyaw) * 3.0f);
        float h_behind = world_height_at(&gs->world, gs->px - sinf(gs->pyaw) * 3.0f, gs->pz - cosf(gs->pyaw) * 3.0f);
        float slope_pitch = (h_ahead - h_behind) * 18.0f;
        if (slope_pitch > 45.0f) slope_pitch = 45.0f;
        if (slope_pitch < -45.0f) slope_pitch = -45.0f;
        cam.pitch_offset = gs->p_recoil + slope_pitch;
    }

    if (gs->p_hit_timer > 0.0f) {
        cam.pitch_offset += sinf(gs->total_time * 55.0f) * 8.0f * gs->p_hit_timer;
    }

    /* 3D World (mountains, grid, lakes, fences, buildings) */
    world_render(&gs->world, ren, &cam, vp, gs->total_time);

    /* Enemy Tanks */
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (gs->enemies[i].active) {
            draw_enemy_tank(&gs->enemies[i], &gs->world, ren, &cam, vp);
        }
    }

    /* Shells, MG tracers, and Rockets */
    for (int i = 0; i < MAX_SHELLS; i++) {
        const Shell *s = &gs->shells[i];
        if (!s->active) continue;
        Vec3 pos = vec3(s->x, s->y, s->z);
        if (s->kind == SHELL_MG) {
            Vec3 tail = vec3(s->x - s->vx * 0.032f, s->y - s->vy * 0.032f, s->z - s->vz * 0.032f);
            draw_line_3d(ren, tail, pos, &cam, vp, 0, 255, 190, false);
        } else if (s->kind == SHELL_ROCKET) {
            Vec3 tail = vec3(s->x - s->vx * 0.065f, s->y - s->vy * 0.065f, s->z - s->vz * 0.065f);
            Vec3 up = vec3(s->x, s->y + 0.45f, s->z);
            Vec3 dn = vec3(s->x, s->y - 0.45f, s->z);
            draw_line_3d(ren, tail, pos, &cam, vp, 0, 255, 160, false);
            draw_line_3d(ren, up, dn, &cam, vp, 0, 255, 210, false);
        } else {
            Vec3 tail = vec3(s->x - s->vx * 0.045f, s->y - s->vy * 0.045f, s->z - s->vz * 0.045f);
            Vec3 up = vec3(s->x, s->y + 0.35f, s->z);
            Vec3 dn = vec3(s->x, s->y - 0.35f, s->z);
            Uint8 b = s->from_player ? 150 : 60;
            draw_line_3d(ren, tail, pos, &cam, vp, 0, 255, b, false);
            draw_line_3d(ren, up, dn, &cam, vp, 0, 255, b, false);
        }
    }

    /* Wireframe Explosion Particles */
    for (int i = 0; i < MAX_PARTICLES; i++) {
        const Particle *p = &gs->particles[i];
        if (!p->active) continue;
        float fade = p->life / p->max_life;
        Uint8 g = (Uint8)(255.0f * fade);
        Uint8 b = (Uint8)(100.0f * fade);
        Vec3 a = vec3(p->x - p->rx * 0.5f, p->y - p->ry * 0.5f, p->z - p->rz * 0.5f);
        Vec3 c = vec3(p->x + p->rx * 0.5f, p->y + p->ry * 0.5f, p->z + p->rz * 0.5f);
        draw_line_3d(ren, a, c, &cam, vp, 0, g, b, false);
    }

    /* HUD Frame & Info */
    char buf[64];
    snprintf(buf, sizeof(buf), "SCORE %06d", gs->score);
    vfont_draw(ren, 22, 18, 18.0f, buf, 0, 255, 80);

    snprintf(buf, sizeof(buf), "HIGH  %06d", gs->high_score);
    vfont_draw(ren, 22, 44, 14.0f, buf, 0, 180, 60);

    snprintf(buf, sizeof(buf), "BOARD %d", gs->wave);
    vfont_draw(ren, 22, 66, 14.0f, buf, 0, 200, 70);

    snprintf(buf, sizeof(buf), "ENEMIES %d", gs->enemies_alive);
    vfont_draw(ren, 22, 88, 14.0f, buf, 0, 220, 75);

    float gdx = gs->world.goal_x - gs->px;
    float gdz = gs->world.goal_z - gs->pz;
    int goal_dist = (int)sqrtf(gdx * gdx + gdz * gdz);
    snprintf(buf, sizeof(buf), "TARGET  %dM", goal_dist);
    vfont_draw(ren, 22, 110, 14.0f, buf, 0, 255, 165);

    if (gs->vehicle == VEH_HELI) {
        int agl = (int)(gs->p_alt - world_height_at(&gs->world, gs->px, gs->pz));
        snprintf(buf, sizeof(buf), "ALT %dM  HELI", agl);
        vfont_draw(ren, 22, 132, 14.0f, buf, 0, 255, 190);
    }

    /* Top-right: Lives & Controller indicator */
    vfont_draw(ren, vp->width - 175, 18, 14.0f,
               (gs->vehicle == VEH_HELI) ? "CHOPPERS" : "TANKS", 0, 200, 70);
    for (int i = 0; i < gs->lives && i < 5; i++) {
        if (gs->vehicle == VEH_HELI) {
            draw_mini_heli_icon(ren, vp->width - 175 + i * 32, 42);
        } else {
            draw_mini_tank_icon(ren, vp->width - 175 + i * 32, 42);
        }
    }

    if (in->controller_connected) {
        vfont_draw(ren, vp->width - 210, 70, 12.0f, "PAD: CONNECTED", 0, 240, 90);
    } else {
        vfont_draw(ren, vp->width - 210, 70, 12.0f, "PAD: NONE (KB)", 0, 140, 50);
    }

    /* Radar */
    draw_radar(gs, ren, vp);

    if (gs->mode == STATE_PLAYING) {
        draw_reticle(gs, &cam, ren, vp);
        if (gs->vehicle == VEH_HELI) {
            /* Subtle spinning rotor-blade silhouette at top of canopy */
            int rrx = vp->width / 2;
            int rry = 8;
            int span = (int)(cosf(gs->total_time * 28.0f) * 260.0f);
            SDL_SetRenderDrawColor(ren, 0, 145, 65, 255);
            SDL_RenderDrawLine(ren, rrx - span, rry, rrx + span, rry);
            vfont_draw_centered(ren, vp->width / 2, vp->height - 24, 12.0f,
                                "SPACE/RT: MG   SHIFT/E/B/LT: ROCKETS", 0, 165, 70);
        }
        if (gs->p_hit_timer > 0.45f) {
            draw_cracked_glass(ren, vp);
        }
        if (gs->p_invuln > 0.0f && ((int)(gs->total_time * 8.0f) % 2 == 0)) {
            vfont_draw_centered(ren, vp->width / 2, vp->height - 46, 14.0f, "SHIELD ACTIVE", 0, 255, 120);
        }
    } else if (gs->mode == STATE_TITLE) {
        vfont_draw_centered(ren, vp->width / 2, vp->height / 2 - 95, 44.0f, "TANKZONE", 0, 255, 95);
        vfont_draw_centered(ren, vp->width / 2, vp->height / 2 - 42, 16.0f,
                            "REACH THE EXTRACTION BEACON ON THE OPPOSITE SIDE", 0, 190, 70);

        const char *mode_str = (gs->vehicle == VEH_TANK)
            ? "[ TANK ]      HELICOPTER"
            : "  TANK      [ HELICOPTER ]";
        vfont_draw_centered(ren, vp->width / 2, vp->height / 2 - 2, 22.0f, mode_str, 0, 255, 175);
        vfont_draw_centered(ren, vp->width / 2, vp->height / 2 + 26, 12.0f,
                            "(A/D OR LEFT/RIGHT TO SELECT VEHICLE)", 0, 160, 75);

        vfont_draw_centered(ren, vp->width / 2, vp->height / 2 + 60, 14.0f,
                            "TANK: SPACE/RT CANNON   |   HELI: SPACE/RT MG + SHIFT/E/B/LT ROCKETS", 0, 210, 80);
        vfont_draw_centered(ren, vp->width / 2, vp->height / 2 + 84, 14.0f,
                            "WASD/L-STICK MOVE/TURN   N NEW BOARD   Q/ESC QUIT", 0, 170, 65);
        if (((int)(gs->total_time * 2.5f) % 2) == 0) {
            vfont_draw_centered(ren, vp->width / 2, vp->height / 2 + 124, 20.0f,
                                "PRESS FIRE OR START", 0, 255, 110);
        }
    } else if (gs->mode == STATE_WAVE_CLEAR) {
        snprintf(buf, sizeof(buf), "BOARD %d CLEARED!", gs->wave);
        vfont_draw_centered(ren, vp->width / 2, vp->height / 2 - 20, 28.0f, buf, 0, 255, 100);
        vfont_draw_centered(ren, vp->width / 2, vp->height / 2 + 24, 16.0f,
                            "GENERATING NEXT BATTLEFIELD...", 0, 200, 75);
    } else if (gs->mode == STATE_PAUSED) {
        vfont_draw_centered(ren, vp->width / 2, vp->height / 2 - 16, 30.0f, "PAUSED", 0, 255, 95);
        vfont_draw_centered(ren, vp->width / 2, vp->height / 2 + 28, 16.0f,
                            "PRESS START OR P TO RESUME", 0, 190, 70);
    } else if (gs->mode == STATE_GAME_OVER) {
        vfont_draw_centered(ren, vp->width / 2, vp->height / 2 - 56, 36.0f, "GAME OVER", 0, 255, 95);
        snprintf(buf, sizeof(buf), "FINAL SCORE: %d", gs->score);
        vfont_draw_centered(ren, vp->width / 2, vp->height / 2 - 6, 20.0f, buf, 0, 220, 80);
        const char *mode_str = (gs->vehicle == VEH_TANK)
            ? "[ TANK ]      HELICOPTER"
            : "  TANK      [ HELICOPTER ]";
        vfont_draw_centered(ren, vp->width / 2, vp->height / 2 + 34, 18.0f, mode_str, 0, 255, 175);
        vfont_draw_centered(ren, vp->width / 2, vp->height / 2 + 72, 16.0f,
                            "PRESS FIRE OR START TO PLAY AGAIN", 0, 190, 70);
    }
}
