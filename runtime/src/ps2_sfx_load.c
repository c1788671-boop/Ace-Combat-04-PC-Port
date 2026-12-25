/* Reads the recordings of the modern sound effects from the folder "sounds". */
#include "ps2_sfx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>

static int has(const char *dir) {
    char probe[1100];
    FILE *f;
    snprintf(probe, sizeof probe, "%s/loop-idle.wav", dir);
    f = fopen(probe, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static int find(char *dir, size_t cap) {
    const char *given = getenv("PS2_SOUND_DIR"), *shaders = getenv("PS2_SHADER_DIR"), *base = SDL_GetBasePath();
    if (given) { snprintf(dir, cap, "%s", given); return has(dir); }
    if (shaders) { snprintf(dir, cap, "%s/../sounds", shaders); if (has(dir)) return 1; }
    if (base) { snprintf(dir, cap, "%ssounds", base); if (has(dir)) return 1; }
    snprintf(dir, cap, "runtime/sounds");
    return has(dir);
}

static int SDLCALL load(void *unused) {
    char dir[1024], path[1400], name[64];
    char **files;
    int i, n = 0, kept = 0;
    Uint64 began = SDL_GetTicks();
    const SDL_AudioSpec want = { SDL_AUDIO_S16, 0, 48000 };
    (void)unused;
    if (!find(dir, sizeof dir)) {
        ps2_log("sound: no folder with recordings, the game's own effects stay");
        return 0;
    }
    /* the last block of a packed file is filled up with silence, which a loop must not play */
    SDL_SetHint(SDL_HINT_WAVE_FACT_CHUNK, "truncate");
    files = SDL_GlobDirectory(dir, "*.wav", 0, &n);
    for (i = 0; files && i < n; i++) {
        SDL_AudioSpec spec, to = want;
        Uint8 *raw = NULL, *pcm = NULL;
        Uint32 bytes = 0;
        int size = 0;
        const char *dot = strrchr(files[i], '.');
        if (!dot || (size_t)(dot - files[i]) >= sizeof name) continue;
        snprintf(name, sizeof name, "%.*s", (int)(dot - files[i]), files[i]);
        snprintf(path, sizeof path, "%s/%s", dir, files[i]);
        if (!SDL_LoadWAV(path, &spec, &raw, &bytes)) { ps2_log("sound: %s: %s", files[i], SDL_GetError()); continue; }
        to.channels = spec.channels > 1 ? 2 : 1;
        if (SDL_ConvertAudioSamples(&spec, raw, (int)bytes, &to, &pcm, &size)
            && ps2_sfx_give(name, (const s16 *)pcm, (u32)size / (2u * (u32)to.channels), to.channels)) kept++;
        else SDL_free(pcm);
        SDL_free(raw);
    }
    SDL_free(files);
    ps2_sfx_ready();
    ps2_log("sound: %d recordings read in %d ms", kept, (int)(SDL_GetTicks() - began));
    return 0;
}

void ps2_sfx_load(void) {
    SDL_Thread *t = SDL_CreateThread(load, "sounds", NULL);
    if (t) SDL_DetachThread(t);
    else load(NULL);
}
