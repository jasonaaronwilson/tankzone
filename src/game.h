#ifndef GAME_H
#define GAME_H

#include "math3d.h"
#include "world.h"
#include <SDL.h>
#include <stdbool.h>

#define MAX_ENEMIES 24
#define MAX_SHELLS 96
#define MAX_PARTICLES 240

typedef enum {
    STATE_TITLE = 0,
    STATE_SCREENSAVER,
    STATE_PLAYING,
    STATE_WAVE_CLEAR,
    STATE_PAUSED,
    STATE_GAME_OVER
} GameMode;

typedef enum {
    VEH_TANK = 0,
    VEH_HELI
} VehicleType;

typedef enum {
    SHELL_CANNON = 0,
    SHELL_MG,
    SHELL_ROCKET
} ShellKind;

typedef struct {
    float forward;   /* -1.0 .. +1.0 */
    float turn;      /* -1.0 .. +1.0 */
    bool fire;
    bool alt_fire;
    bool mode_toggle_pressed;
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
    float vx, vz;
    float yaw;
    float turret_yaw;
    float fire_cooldown;
    float ai_timer;
    float desired_yaw;
    float speed;
    float tread_phase;
    int hp;
} EnemyTank;

typedef struct {
    bool active;
    bool from_player;
    ShellKind kind;
    int damage;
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
    VehicleType vehicle;
    World world;

    /* Player */
    float px, pz;
    float p_alt;
    float pyaw;
    float p_fire_cd;
    float p_alt_fire_cd;
    float p_invuln;
    float p_hit_timer;
    float p_recoil;
    float p_tilt;
    float p_roll;
    float p_turn_rate;
    int mg_side;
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
