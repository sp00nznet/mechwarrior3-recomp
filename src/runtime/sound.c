/*
 * sound.c - --wav FILE: what the game plays through DirectSound, mixed into
 * a WAV, so a muted run (PCRECOMP_MUTE mutes the audio session, not the
 * game's buffers) can prove its sound.
 *
 * MechWarrior 3 lets DirectSound mix: each effect is a secondary buffer it
 * fills and Plays. So the tap is a mixer of its own: at each Play the
 * buffer's samples (as they are then) are mixed into a 22050 Hz mono
 * timeline at the moment of the Play, at the buffer's volume. A looping
 * buffer counts once, and a streamed one (refilled while it plays) only
 * with what it held at its Play: enough to hear which sounds played when,
 * not a recording. The file is written again every few seconds, since the
 * run is stopped from outside.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmreg.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "native32.h"

#define RATE 22050
#define SECONDS 900                      /* ponytail: a fixed timeline, longer runs are cut */
static int32_t* g_mix;
static long g_end;                       /* samples of the timeline used */
static DWORD g_t0;
static char g_path[MAX_PATH];
static long g_plays;
static CRITICAL_SECTION g_lock;

typedef HRESULT (WINAPI *create_t)(const GUID*, void**, void*);
typedef HRESULT (WINAPI *csb_t)(void*, const void*, void**, void*);
typedef HRESULT (WINAPI *play_t)(void*, DWORD, DWORD, DWORD);
typedef HRESULT (WINAPI *getfmt_t)(void*, WAVEFORMATEX*, DWORD, DWORD*);
typedef HRESULT (WINAPI *getvol_t)(void*, LONG*);
typedef HRESULT (WINAPI *lock_t)(void*, DWORD, DWORD, void**, DWORD*, void**, DWORD*, DWORD);
typedef HRESULT (WINAPI *unlock_t)(void*, void*, DWORD, void*, DWORD);
static csb_t g_csb;
static struct { void** vt; play_t real; } g_play[4];   /* Play in each buffer class's vtable */

static void* vt_hook(void** vt, int i, void* fn) {
    DWORD old;
    void* was = vt[i];
    VirtualProtect(&vt[i], sizeof(void*), PAGE_READWRITE, &old);
    vt[i] = fn;
    VirtualProtect(&vt[i], sizeof(void*), old, &old);
    return was;
}
#define VT(b, i) ((*(void***)(b))[i])

static void mix(void* b) {
    WAVEFORMATEX f;
    DWORD got, n1 = 0, n2 = 0;
    void *p1 = NULL, *p2 = NULL;
    LONG vol = 0;
    if (((getfmt_t)VT(b, 5))(b, &f, sizeof f, &got) != S_OK || f.wFormatTag != WAVE_FORMAT_PCM ||
        (f.wBitsPerSample != 8 && f.wBitsPerSample != 16) || !f.nChannels || !f.nSamplesPerSec) return;
    ((getvol_t)VT(b, 7))(b, &vol);           /* hundredths of a dB, 0 loudest */
    double gain = pow(10.0, vol / 2000.0);
    if (((lock_t)VT(b, 11))(b, 0, 0, &p1, &n1, &p2, &n2, 2 /* DSBLOCK_ENTIREBUFFER */) != S_OK) return;
    int frame = f.nChannels * f.wBitsPerSample / 8;
    long frames = (long)(n1 / frame), at = (long)((GetTickCount() - g_t0) * (RATE / 1000.0));
    long out = (long)((double)frames * RATE / f.nSamplesPerSec);
    EnterCriticalSection(&g_lock);
    for (long i = 0; i < out && at + i < (long)RATE * SECONDS; i++) {
        const uint8_t* s = (const uint8_t*)p1 + (long)((double)i * f.nSamplesPerSec / RATE) * frame;
        int v = f.wBitsPerSample == 16 ? *(const int16_t*)s : (s[0] - 128) * 256;   /* the first channel */
        g_mix[at + i] += (int32_t)(v * gain);
    }
    if (at + out > g_end) g_end = at + out < (long)RATE * SECONDS ? at + out : (long)RATE * SECONDS;
    g_plays++;
    LeaveCriticalSection(&g_lock);
    ((unlock_t)VT(b, 19))(b, p1, n1, p2, n2);
}

static HRESULT WINAPI hook_Play(void* b, DWORD r1, DWORD prio, DWORD flags) {
    play_t real = NULL;
    for (int i = 0; i < 4; i++) if (g_play[i].vt == *(void***)b) real = g_play[i].real;
    mix(b);
    return real(b, r1, prio, flags);
}

static void hook_buffer(void* b) {
    for (int i = 0; i < 4; i++) {
        if (g_play[i].vt == *(void***)b) return;
        if (!g_play[i].vt) {
            g_play[i].vt = *(void***)b;
            g_play[i].real = (play_t)vt_hook(g_play[i].vt, 12, (void*)hook_Play);
            return;
        }
    }
}

static HRESULT WINAPI hook_CreateSoundBuffer(void* ds, const void* desc, void** out, void* outer) {
    HRESULT r = g_csb(ds, desc, out, outer);
    if (r == S_OK && *out) hook_buffer(*out);
    return r;
}

static void write_wav(void) {
    FILE* f = fopen(g_path, "wb");
    if (!f) return;
    EnterCriticalSection(&g_lock);
    DWORD data = (DWORD)g_end * 2, riff = 36 + data, fsize = 16;
    WAVEFORMATEX w = { WAVE_FORMAT_PCM, 1, RATE, RATE * 2, 2, 16, 0 };
    fwrite("RIFF", 1, 4, f), fwrite(&riff, 4, 1, f), fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&fsize, 4, 1, f), fwrite(&w, 16, 1, f), fwrite("data", 1, 4, f), fwrite(&data, 4, 1, f);
    for (long i = 0; i < g_end; i++) {
        int32_t v = g_mix[i];
        int16_t s = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        fwrite(&s, 2, 1, f);
    }
    LeaveCriticalSection(&g_lock);
    fclose(f);
}

static DWORD WINAPI writer(LPVOID unused) {
    long said = -1;
    (void)unused;
    for (;;) {
        Sleep(5000);
        if (g_plays != said) write_wav(), said = g_plays;
    }
}

/* The game's DirectSoundCreate (DSOUND.dll #1). */
void shim_DirectSoundCreate(void) {
    static create_t real;
    uint32_t a0 = MEM32(g_esp + 4), a1 = MEM32(g_esp + 8), a2 = MEM32(g_esp + 12);
    if (!real) real = (create_t)GetProcAddress(LoadLibraryA("dsound.dll"), "DirectSoundCreate");
    void** out = (void**)(uintptr_t)a1;
    g_eax = (uint32_t)real((const GUID*)(uintptr_t)a0, out, (void*)(uintptr_t)a2);
    if (g_mix && g_eax == S_OK && out && *out && !g_csb)
        g_csb = (csb_t)vt_hook(*(void***)*out, 3, (void*)hook_CreateSoundBuffer);
    g_esp += 4 + 12;
}

/* --wav FILE */
void sound_tap(const char* path) {
    GetFullPathNameA(path, MAX_PATH, g_path, NULL);
    g_mix = (int32_t*)calloc((size_t)RATE * SECONDS, sizeof *g_mix);
    InitializeCriticalSection(&g_lock);
    g_t0 = GetTickCount();
    CloseHandle(CreateThread(NULL, 0, writer, NULL, 0, NULL));
    fprintf(stderr, "[sound] the tap: %s\n", g_path);
}
