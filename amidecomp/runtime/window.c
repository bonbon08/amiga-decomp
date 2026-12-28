#include <SDL.h>
#include "amiga.h"
#include "remaster.h"

static int amiga_key(SDL_Scancode s) {
    static const u8 az[26] = {0x20, 0x35, 0x33, 0x22, 0x12, 0x23, 0x24, 0x25, 0x17, 0x26, 0x27, 0x28, 0x37,
                              0x36, 0x18, 0x19, 0x10, 0x13, 0x21, 0x14, 0x16, 0x34, 0x11, 0x32, 0x15, 0x31};
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) return az[s - SDL_SCANCODE_A];
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_0) return 1 + s - SDL_SCANCODE_1;
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F10) return 0x50 + s - SDL_SCANCODE_F1;
    switch (s) {
    case SDL_SCANCODE_SPACE: return 0x40; case SDL_SCANCODE_BACKSPACE: return 0x41; case SDL_SCANCODE_TAB: return 0x42;
    case SDL_SCANCODE_RETURN: return 0x44; case SDL_SCANCODE_ESCAPE: return 0x45; case SDL_SCANCODE_DELETE: return 0x46;
    case SDL_SCANCODE_UP: return 0x4C; case SDL_SCANCODE_DOWN: return 0x4D; case SDL_SCANCODE_RIGHT: return 0x4E;
    case SDL_SCANCODE_LEFT: return 0x4F; case SDL_SCANCODE_LSHIFT: return 0x60; case SDL_SCANCODE_RSHIFT: return 0x61;
    default: return -1;
    }
}
int window_main(const char *title, int scale) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER)) { SDL_Log("%s", SDL_GetError()); return 1; }
    SDL_Window *w = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, (rm_wide ? 1152 : FB_W) * scale, (rm_wide ? 648 : FB_H * 2) * scale, SDL_WINDOW_RESIZABLE);
    SDL_Renderer *r = SDL_CreateRenderer(w, -1, 0);
    SDL_RenderSetLogicalSize(r, FB_W, FB_H * 2);
    SDL_Texture *t = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, FB_W, FB_H);
    SDL_AudioSpec want = {.freq = AUDIO_RATE, .format = AUDIO_S16SYS, .channels = 2, .samples = 1024};
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(0, 0, &want, 0, 0);
    SDL_PauseAudioDevice(dev, 0);
    SDL_GameController *pad = 0;
    for (int i = 0; i < SDL_NumJoysticks(); i++) if (SDL_IsGameController(i)) { pad = SDL_GameControllerOpen(i); break; }
    u64 start = SDL_GetTicks64(), n = 0;
    for (int run = 1; run;) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) run = 0;
            if ((e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) && !e.key.repeat) {
                int k = amiga_key(e.key.keysym.scancode);
                if (e.type == SDL_KEYDOWN && e.key.keysym.scancode == SDL_SCANCODE_F11)
                    SDL_SetWindowFullscreen(w, SDL_GetWindowFlags(w) & SDL_WINDOW_FULLSCREEN_DESKTOP ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
                else if (k >= 0) key_event(k, e.type == SDL_KEYDOWN);
            }
        }
        const u8 *k = SDL_GetKeyboardState(0);
        u8 j = k[SDL_SCANCODE_UP] | k[SDL_SCANCODE_DOWN] << 1 | k[SDL_SCANCODE_LEFT] << 2 | k[SDL_SCANCODE_RIGHT] << 3 |
               (k[SDL_SCANCODE_LCTRL] | k[SDL_SCANCODE_RCTRL]) << 4;
        if (pad) {
            int x = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX), y = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY);
#define B(b) SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_##b)
            j |= (B(DPAD_UP) | (y < -12000)) | (B(DPAD_DOWN) | (y > 12000)) << 1 | (B(DPAD_LEFT) | (x < -12000)) << 2 |
                 (B(DPAD_RIGHT) | (x > 12000)) << 3 | (B(A) | B(X)) << 4;
        }
        joy[1] = j;
        amiga_frame();
        if (crashed && ++crashed > 100) amiga_boot();
        static i16 buf[8192][2];
        int s = audio_take(buf[0], 8192);
        if (SDL_GetQueuedAudioSize(dev) < AUDIO_RATE) SDL_QueueAudio(dev, buf, s * 4);
        static int tw = FB_W, th = FB_H;
        if (rm_scale && (rm_w != tw || rm_h != th)) {
            tw = rm_w; th = rm_h;
            SDL_DestroyTexture(t);
            SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
            t = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, tw, th);
            SDL_RenderSetLogicalSize(r, tw, th);
        }
        if (rm_scale) SDL_UpdateTexture(t, 0, rm_out, tw * 4); else SDL_UpdateTexture(t, 0, framebuffer, FB_W * 4);
        SDL_RenderClear(r); SDL_RenderCopy(r, t, 0, 0); SDL_RenderPresent(r);
        i64 wait = (i64)(start + ++n * 20) - (i64)SDL_GetTicks64();
        if (wait > 0) SDL_Delay(wait); else if (wait < -200) start = SDL_GetTicks64(), n = 0;
    }
    SDL_Quit();
    return 0;
}
