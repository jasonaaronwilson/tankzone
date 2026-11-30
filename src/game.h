#ifndef GAME_H
#define GAME_H

#include "math3d.h"
#include "world.h"
#include <SDL.h>
#include <stdbool.h>

#define MAX_ENEMIES 16
#define MAX_SHELLS 32
#define MAX_PARTICLES 160

typedef enum {
    STATE_TITLE = 0,
    STATE_PLAYING,
    STATE_WAVE_CLEAR,
    STATE_PAUSED,
    STATE_GAME_OVER
} GameMode;

typedef struct {
    float forward;   /* -1.0 .. +1.0 */
    float turn;      /* -1.0 .. +1.0 */
    bool fire;
    bool start_pressed;
    bool new_board_pressed;
    bool controller_connected;
    char controller_name[64];
} PlayerInput;

typedef enum {
    ROLE_OFFENSIVE = 0,
    ROLE_DEFENSIVE
} EnemyRole;

typedef struct {
    bool active;
    bool is_super;
    EnemyRole role;
    float x, z;
    float yaw;
    float turret_yaw;
    float fire_cooldown;
    float ai_timer;
    float desired_yaw;
    float speed;
    float tread_phase;
} EnemyTank;

typedef struct {
    bool active;
    bool from_player;
    float x, y, z;
    float vx, vy, vz;
    float life;
} Shell;

typedef struct {
    bool active;
    float x, y, z;
    float vx, vy, vz;
    float rx, ry, rz;
    float life;
    float max_life;
} Particle;

typedef struct {
    bool sfx_shoot;
    bool sfx_explode;
    bool sfx_hit;
    bool sfx_wave;
    float engine_throttle;
} AudioEvents;

typedef struct {
    GameMode mode;
    World world;

    /* Player */
    float px, pz;
    float pyaw;
    float p_fire_cd;
    float p_invuln;
    float p_hit_timer;
    float p_recoil;
    int lives;
    int score;
    int high_score;
    int wave;
    int enemies_alive;

    float state_timer;
    float total_time;

    EnemyTank enemies[MAX_ENEMIES];
    Shell shells[MAX_SHELLS];
    Particle particles[MAX_PARTICLES];

    AudioEvents audio;
} GameState;

void game_init(GameState *gs);
void game_start_new(GameState *gs);
void game_generate_new_board(GameState *gs, int wave);
void game_update(GameState *gs, const PlayerInput *in, float dt);
void game_render(const GameState *gs, SDL_Renderer *ren, const Viewport *vp, const PlayerInput *in);

#endif
