#include "game.h"
#include "math3d.h"
#include <SDL.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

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

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    fprintf(stderr, "tankzone version %d\n", TANKZONE_VERSION);

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    int win_w = 1280;
    int win_h = 800;
    SDL_Window *win = SDL_CreateWindow(
        "TANKZONE - Vector Battlefield",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        win_w, win_h,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN);
    if (!win) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_Renderer *ren = SDL_CreateRenderer(
        win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) {
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!ren) {
        fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }

    /* Setup optional retro audio */
    SynthAudio synth;
    memset(&synth, 0, sizeof(synth));
    synth.noise_seed = 0x9E3779B9u;

    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = 44100;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 1024;
    want.callback = audio_callback;
    want.userdata = &synth;
    SDL_AudioDeviceID audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (audio_dev > 0) {
        SDL_PauseAudioDevice(audio_dev, 0);
    }

    SDL_GameController *pad = open_first_controller();

    GameState gs;
    game_init(&gs);
    Viewport vp = viewport_create(win_w, win_h, 75.0f);

    bool running = true;
    bool prev_start = false;
    bool prev_new_board = false;
    Uint64 prev_ticks = SDL_GetPerformanceCounter();
    double freq = (double)SDL_GetPerformanceFrequency();

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                running = false;
            } else if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_RESIZED) {
                win_w = ev.window.data1;
                win_h = ev.window.data2;
                vp = viewport_create(win_w, win_h, 75.0f);
            } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
                if (!pad) {
                    pad = SDL_GameControllerOpen(ev.cdevice.which);
                }
            } else if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
                if (pad) {
                    SDL_Joystick *js = SDL_GameControllerGetJoystick(pad);
                    if (js && SDL_JoystickInstanceID(js) == ev.cdevice.which) {
                        SDL_GameControllerClose(pad);
                        pad = open_first_controller();
                    }
                }
            }
        }

        const Uint8 *keys = SDL_GetKeyboardState(NULL);
        if (keys[SDL_SCANCODE_ESCAPE]) {
            running = false;
        }

        PlayerInput in;
        memset(&in, 0, sizeof(in));

        /* Keyboard input */
        if (keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP]) in.forward += 1.0f;
        if (keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN]) in.forward -= 1.0f;
        if (keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT]) in.turn -= 1.0f;
        if (keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT]) in.turn += 1.0f;
        if (keys[SDL_SCANCODE_SPACE] || keys[SDL_SCANCODE_Z]) in.fire = true;

        bool start_down = keys[SDL_SCANCODE_RETURN] || keys[SDL_SCANCODE_P];
        bool new_board_down = keys[SDL_SCANCODE_N];

        /* Game Controller input */
        if (pad && SDL_GameControllerGetAttached(pad)) {
            in.controller_connected = true;
            const char *cname = SDL_GameControllerName(pad);
            if (cname) {
                snprintf(in.controller_name, sizeof(in.controller_name), "%s", cname);
            }

            float ly = -normalize_axis(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY));
            float lx = normalize_axis(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX));
            float rx = normalize_axis(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_RIGHTX));
            Sint16 rt = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT);

            in.forward += ly;
            in.turn += lx + rx * 0.75f;

            if (SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_UP)) in.forward += 1.0f;
            if (SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_DOWN)) in.forward -= 1.0f;
            if (SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_LEFT)) in.turn -= 1.0f;
            if (SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) in.turn += 1.0f;

            if (rt > 8000 ||
                SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_A) ||
                SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_X) ||
                SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) {
                in.fire = true;
            }

            if (SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_START)) {
                start_down = true;
            }
            if (SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_Y) ||
                SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_BACK)) {
                new_board_down = true;
            }
        }

        if (in.forward > 1.0f) in.forward = 1.0f;
        if (in.forward < -1.0f) in.forward = -1.0f;
        if (in.turn > 1.0f) in.turn = 1.0f;
        if (in.turn < -1.0f) in.turn = -1.0f;

        in.start_pressed = start_down && !prev_start;
        in.new_board_pressed = new_board_down && !prev_new_board;
        prev_start = start_down;
        prev_new_board = new_board_down;

        Uint64 now = SDL_GetPerformanceCounter();
        float dt = (float)((double)(now - prev_ticks) / freq);
        prev_ticks = now;

        game_update(&gs, &in, dt);

        if (audio_dev > 0) {
            SDL_LockAudioDevice(audio_dev);
            synth.engine_throttle = gs.audio.engine_throttle;
            if (gs.audio.sfx_shoot) synth.shoot_t = 0.22f;
            if (gs.audio.sfx_explode) synth.explode_t = 0.55f;
            if (gs.audio.sfx_hit) synth.hit_t = 0.35f;
            if (gs.audio.sfx_wave) synth.wave_t = 0.40f;
            SDL_UnlockAudioDevice(audio_dev);
        }

        game_render(&gs, ren, &vp, &in);
        SDL_RenderPresent(ren);
    }

    if (pad) SDL_GameControllerClose(pad);
    if (audio_dev > 0) SDL_CloseAudioDevice(audio_dev);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
