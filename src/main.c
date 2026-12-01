#include "game.h"
#include "math3d.h"
#include <SDL.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#define STICK_DEADZONE 6500

typedef struct {
    float shoot_t;
    float explode_t;
    float hit_t;
    float wave_t;
    float engine_throttle;
    float engine_phase;
    unsigned int noise_seed;
} SynthAudio;

static void audio_callback(void *userdata, Uint8 *stream, int len) {
    SynthAudio *sa = (SynthAudio *)userdata;
    Sint16 *out = (Sint16 *)stream;
    int samples = len / (int)sizeof(Sint16);
    float dt = 1.0f / 44100.0f;

    for (int i = 0; i < samples; i++) {
        float mix = 0.0f;

        /* Engine low rumble */
        float eng_freq = 42.0f + sa->engine_throttle * 34.0f;
        sa->engine_phase += eng_freq * dt;
        if (sa->engine_phase >= 1.0f) sa->engine_phase -= 1.0f;
        float eng_wave = (sa->engine_phase < 0.5f) ? 1.0f : -1.0f;
        mix += eng_wave * (0.025f + 0.045f * sa->engine_throttle);

        /* Noise generator */
        sa->noise_seed = sa->noise_seed * 1664525u + 1013904223u;
        float noise = ((float)((sa->noise_seed >> 16) & 0xFFFF) / 32768.0f) - 1.0f;

        /* Cannon shoot */
        if (sa->shoot_t > 0.0f) {
            float env = sa->shoot_t / 0.22f;
            float freq = 140.0f + 420.0f * env;
            mix += (sinf(sa->shoot_t * freq * 6.283f) * 0.4f + noise * 0.6f) * env * 0.35f;
            sa->shoot_t -= dt;
        }

        /* Explosion */
        if (sa->explode_t > 0.0f) {
            float env = sa->explode_t / 0.55f;
            mix += noise * env * 0.45f;
            sa->explode_t -= dt;
        }

        /* Player hit */
        if (sa->hit_t > 0.0f) {
            float env = sa->hit_t / 0.35f;
            mix += (noise * 0.7f + sinf(sa->hit_t * 95.0f * 6.283f) * 0.3f) * env * 0.4f;
            sa->hit_t -= dt;
        }

        /* Wave start chime */
        if (sa->wave_t > 0.0f) {
            float env = sa->wave_t / 0.4f;
            float f = (sa->wave_t > 0.2f) ? 440.0f : 660.0f;
            mix += sinf(sa->wave_t * f * 6.283f) * env * 0.22f;
            sa->wave_t -= dt;
        }

        if (mix > 0.95f) mix = 0.95f;
        if (mix < -0.95f) mix = -0.95f;
        out[i] = (Sint16)(mix * 28000.0f);
    }
}

static float normalize_axis(Sint16 val) {
    if (val > -STICK_DEADZONE && val < STICK_DEADZONE) return 0.0f;
    float sign = (val < 0) ? -1.0f : 1.0f;
    float mag = (float)(abs((int)val) - STICK_DEADZONE) / (float)(32767 - STICK_DEADZONE);
    if (mag > 1.0f) mag = 1.0f;
    return sign * mag;
}

static SDL_GameController *open_first_controller(void) {
    int n = SDL_NumJoysticks();
    for (int i = 0; i < n; i++) {
        if (SDL_IsGameController(i)) {
            SDL_GameController *pad = SDL_GameControllerOpen(i);
            if (pad) return pad;
        }
    }
    return NULL;
}

#ifndef TANKZONE_VERSION
#define TANKZONE_VERSION 0
#endif

typedef struct {
    SDL_Window *win;
    SDL_Renderer *ren;
    SDL_AudioDeviceID audio_dev;
    SynthAudio synth;
    SDL_GameController *pad;
    GameState gs;
    Viewport vp;
    int win_w;
    int win_h;
    bool running;
    bool prev_start;
    bool prev_new_board;
    bool prev_mode_toggle;
    bool prev_quit;
    Uint64 prev_ticks;
    double freq;
} AppContext;

static void main_loop_step(void *arg) {
    AppContext *ctx = (AppContext *)arg;
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT) {
            ctx->running = false;
        } else if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_RESIZED) {
            ctx->win_w = ev.window.data1;
            ctx->win_h = ev.window.data2;
            ctx->vp = viewport_create(ctx->win_w, ctx->win_h, 75.0f);
        } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
            if (!ctx->pad) {
                ctx->pad = SDL_GameControllerOpen(ev.cdevice.which);
            }
        } else if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
            if (ctx->pad) {
                SDL_Joystick *js = SDL_GameControllerGetJoystick(ctx->pad);
                if (js && SDL_JoystickInstanceID(js) == ev.cdevice.which) {
                    SDL_GameControllerClose(ctx->pad);
                    ctx->pad = open_first_controller();
                }
            }
        }
    }

    const Uint8 *keys = SDL_GetKeyboardState(NULL);
    bool quit_down = keys[SDL_SCANCODE_ESCAPE] || keys[SDL_SCANCODE_Q];
    bool quit_pressed = quit_down && !ctx->prev_quit;
    ctx->prev_quit = quit_down;
#ifdef __EMSCRIPTEN__
    if (quit_pressed) {
        int confirmed = emscripten_run_script_int("window.confirm('Exit TANKZONE?') ? 1 : 0");
        ctx->prev_quit = false;
        SDL_ResetKeyboard();
        if (confirmed) {
            emscripten_run_script("window.location.href = 'about:blank';");
            ctx->running = false;
            return;
        }
    }
#else
    if (quit_pressed) {
        ctx->running = false;
    }
#endif

    PlayerInput in;
    memset(&in, 0, sizeof(in));

    /* Keyboard input */
    if (keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP]) in.forward += 1.0f;
    if (keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN]) in.forward -= 1.0f;
    if (keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT]) in.turn -= 1.0f;
    if (keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT]) in.turn += 1.0f;
    if (keys[SDL_SCANCODE_SPACE] || keys[SDL_SCANCODE_Z]) in.fire = true;
    if (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT] ||
        keys[SDL_SCANCODE_E] || keys[SDL_SCANCODE_F] || keys[SDL_SCANCODE_C]) {
        in.alt_fire = true;
    }

    bool start_down = keys[SDL_SCANCODE_RETURN] || keys[SDL_SCANCODE_P];
    bool new_board_down = keys[SDL_SCANCODE_N];

    /* Game Controller input */
    if (ctx->pad && SDL_GameControllerGetAttached(ctx->pad)) {
        in.controller_connected = true;
        const char *cname = SDL_GameControllerName(ctx->pad);
        if (cname) {
            snprintf(in.controller_name, sizeof(in.controller_name), "%s", cname);
        }

        float ly = -normalize_axis(SDL_GameControllerGetAxis(ctx->pad, SDL_CONTROLLER_AXIS_LEFTY));
        float lx = normalize_axis(SDL_GameControllerGetAxis(ctx->pad, SDL_CONTROLLER_AXIS_LEFTX));
        float rx = normalize_axis(SDL_GameControllerGetAxis(ctx->pad, SDL_CONTROLLER_AXIS_RIGHTX));
        Sint16 rt = SDL_GameControllerGetAxis(ctx->pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
        Sint16 lt = SDL_GameControllerGetAxis(ctx->pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT);

        in.forward += ly;
        in.turn += lx + rx * 0.75f;

        if (SDL_GameControllerGetButton(ctx->pad, SDL_CONTROLLER_BUTTON_DPAD_UP)) in.forward += 1.0f;
        if (SDL_GameControllerGetButton(ctx->pad, SDL_CONTROLLER_BUTTON_DPAD_DOWN)) in.forward -= 1.0f;
        if (SDL_GameControllerGetButton(ctx->pad, SDL_CONTROLLER_BUTTON_DPAD_LEFT)) in.turn -= 1.0f;
        if (SDL_GameControllerGetButton(ctx->pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) in.turn += 1.0f;

        if (rt > 8000 ||
            SDL_GameControllerGetButton(ctx->pad, SDL_CONTROLLER_BUTTON_A) ||
            SDL_GameControllerGetButton(ctx->pad, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) {
            in.fire = true;
        }
        if (lt > 8000 ||
            SDL_GameControllerGetButton(ctx->pad, SDL_CONTROLLER_BUTTON_B) ||
            SDL_GameControllerGetButton(ctx->pad, SDL_CONTROLLER_BUTTON_X) ||
            SDL_GameControllerGetButton(ctx->pad, SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) {
            in.alt_fire = true;
        }

        if (SDL_GameControllerGetButton(ctx->pad, SDL_CONTROLLER_BUTTON_START)) {
            start_down = true;
        }
        if (SDL_GameControllerGetButton(ctx->pad, SDL_CONTROLLER_BUTTON_Y) ||
            SDL_GameControllerGetButton(ctx->pad, SDL_CONTROLLER_BUTTON_BACK)) {
            new_board_down = true;
        }
    }

    if (in.forward > 1.0f) in.forward = 1.0f;
    if (in.forward < -1.0f) in.forward = -1.0f;
    if (in.turn > 1.0f) in.turn = 1.0f;
    if (in.turn < -1.0f) in.turn = -1.0f;

    bool mode_toggle_down = fabsf(in.turn) > 0.55f || keys[SDL_SCANCODE_TAB];
    in.mode_toggle_pressed = mode_toggle_down && !ctx->prev_mode_toggle;
    ctx->prev_mode_toggle = mode_toggle_down;

    in.start_pressed = start_down && !ctx->prev_start;
    in.new_board_pressed = new_board_down && !ctx->prev_new_board;
    ctx->prev_start = start_down;
    ctx->prev_new_board = new_board_down;

    Uint64 now = SDL_GetPerformanceCounter();
    float dt = (float)((double)(now - ctx->prev_ticks) / ctx->freq);
    ctx->prev_ticks = now;

    game_update(&ctx->gs, &in, dt);

    if (ctx->audio_dev > 0) {
        SDL_LockAudioDevice(ctx->audio_dev);
        ctx->synth.engine_throttle = ctx->gs.audio.engine_throttle;
        if (ctx->gs.audio.sfx_shoot) ctx->synth.shoot_t = 0.22f;
        if (ctx->gs.audio.sfx_explode) ctx->synth.explode_t = 0.55f;
        if (ctx->gs.audio.sfx_hit) ctx->synth.hit_t = 0.35f;
        if (ctx->gs.audio.sfx_wave) ctx->synth.wave_t = 0.40f;
        SDL_UnlockAudioDevice(ctx->audio_dev);
    }

    game_render(&ctx->gs, ctx->ren, &ctx->vp, &in);
    SDL_RenderPresent(ctx->ren);

#ifdef __EMSCRIPTEN__
    if (!ctx->running) {
        emscripten_cancel_main_loop();
    }
#endif
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    fprintf(stderr, "tankzone version %d\n", TANKZONE_VERSION);

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    static AppContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.win_w = 1280;
    ctx.win_h = 800;

    ctx.win = SDL_CreateWindow(
        "TANKZONE - Vector Battlefield",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        ctx.win_w, ctx.win_h,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN);
    if (!ctx.win) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    ctx.ren = SDL_CreateRenderer(
        ctx.win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ctx.ren) {
        ctx.ren = SDL_CreateRenderer(ctx.win, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!ctx.ren) {
        fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(ctx.win);
        SDL_Quit();
        return 1;
    }

    /* Setup optional retro audio */
    ctx.synth.noise_seed = 0x9E3779B9u;

    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = 44100;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 1024;
    want.callback = audio_callback;
    want.userdata = &ctx.synth;
    ctx.audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (ctx.audio_dev > 0) {
        SDL_PauseAudioDevice(ctx.audio_dev, 0);
    }

    ctx.pad = open_first_controller();

    game_init(&ctx.gs);
    ctx.vp = viewport_create(ctx.win_w, ctx.win_h, 75.0f);
    ctx.running = true;
    ctx.prev_ticks = SDL_GetPerformanceCounter();
    ctx.freq = (double)SDL_GetPerformanceFrequency();

#ifdef __EMSCRIPTEN__
    emscripten_set_main_loop_arg(main_loop_step, &ctx, 0, 1);
#else
    while (ctx.running) {
        main_loop_step(&ctx);
    }
#endif

    if (ctx.pad) SDL_GameControllerClose(ctx.pad);
    if (ctx.audio_dev > 0) SDL_CloseAudioDevice(ctx.audio_dev);
    SDL_DestroyRenderer(ctx.ren);
    SDL_DestroyWindow(ctx.win);
    SDL_Quit();
    return 0;
}
