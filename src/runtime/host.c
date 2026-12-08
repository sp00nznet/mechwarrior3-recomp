/*
 * MechWarrior 3 - static recompilation host.
 *
 * A 32-bit host on pcrecomp's runtime/native32 (the native bridge, callbacks
 * and the machine lock; see its header). The lifted Mech3.exe calls the real
 * MFC42.DLL, DirectDraw, DirectSound and DirectInput through the bridge;
 * what is here is only what is specific to this game: the guest image, its
 * folder, its command line and the fault report. docs/architecture.md has
 * the reasoning.
 *
 * Linked at /BASE:0x60000000 (CMakeLists.txt) so 0x00400000 (Mech3.exe) is
 * free when main() maps the image.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vfw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "native32.h"
#include "recomp_trace.h"
#include "gpu3d/gpu3d.h"
#include "gpu3d/d3d6.h"
#include "present/present.h"

extern const uint32_t mw3_entry_va;      /* recomp_dispatch.c */

#define MW3_BASE 0x00400000u

static DWORD g_watchdog_s;
static char  g_game[MAX_PATH];           /* the game folder, with a trailing '\' */
static char  g_guest_exe[MAX_PATH], g_guest_cmdline[2 * MAX_PATH];

#define ARG(n) MEM32(g_esp + 4 + 4 * (n))
#define RET(v, nargs) do { g_eax = (uint32_t)(v); g_esp += 4 + 4 * (nargs); } while (0)

/* ------------------------------------------------------------- the guest */

/* The guest is Mech3.exe in the game folder, not this host: its hInstance
 * (icons, dialogs, strings) is GetModuleHandleA(NULL). The CRT startup passes
 * it on to MFC's AfxWinMain, which takes its resources from there. */
static void shim_GetModuleHandleA(void) {
    uint32_t name = ARG(0);
    RET(name ? (uint32_t)(uintptr_t)GetModuleHandleA((const char*)(uintptr_t)name) : MW3_BASE, 1);
}

/* GetModuleFileNameA for the guest's handle (or NULL): Mech3.exe, not this
 * host. -1 if h is some other module. */
static int guest_file_name(uint32_t h, char* out, uint32_t size) {
    if (h != 0 && h != MW3_BASE) return -1;
    uint32_t n = (uint32_t)strlen(g_guest_exe);
    if (size) {
        if (n >= size) n = size - 1;
        memcpy(out, g_guest_exe, n);
        out[n] = 0;
    }
    return (int)n;
}

static void shim_GetModuleFileNameA(void) {
    uint32_t h = ARG(0), size = ARG(2);
    char* out = (char*)(uintptr_t)ARG(1);
    int n = guest_file_name(h, out, size);
    RET(n >= 0 ? (uint32_t)n : GetModuleFileNameA((HMODULE)(uintptr_t)h, out, size), 3);
}

/* The same, for native MFC42.DLL: CWinApp::SetCurrentHandles asks for
 * m_hInstance's file name, then writes through strrchr(name, '.'). The real
 * call does not know 0x00400000 (mapped, not loaded), returns "" and MFC
 * writes to NULL. */
static DWORD WINAPI native_GetModuleFileNameA(HMODULE h, LPSTR out, DWORD size) {
    int n = guest_file_name((uint32_t)(uintptr_t)h, out, size);
    return n >= 0 ? (DWORD)n : GetModuleFileNameA(h, out, size);
}

/* Point one import of a natively loaded DLL at fn. 0 if not found. */
static int patch_native_import(const char* module, const char* name, void* fn) {
    uint8_t* b = (uint8_t*)GetModuleHandleA(module);
    if (!b) return 0;
    IMAGE_NT_HEADERS32* nt = (IMAGE_NT_HEADERS32*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    IMAGE_DATA_DIRECTORY dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (IMAGE_IMPORT_DESCRIPTOR* d = (IMAGE_IMPORT_DESCRIPTOR*)(b + dd.VirtualAddress);
         dd.VirtualAddress && d->Name; d++) {
        uint32_t* names = (uint32_t*)(b + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        uint32_t* iat = (uint32_t*)(b + d->FirstThunk);
        for (int i = 0; names[i]; i++) {
            if (IMAGE_SNAP_BY_ORDINAL32(names[i])) continue;
            if (strcmp(((IMAGE_IMPORT_BY_NAME*)(b + names[i]))->Name, name)) continue;
            DWORD old;
            VirtualProtect(&iat[i], 4, PAGE_READWRITE, &old);
            iat[i] = (uint32_t)(uintptr_t)fn;
            VirtualProtect(&iat[i], 4, old, &old);
            return 1;
        }
    }
    return 0;
}

static void shim_GetCommandLineA(void) { RET((uintptr_t)g_guest_cmdline, 0); }

static void shim_ExitProcess(void) {
    fprintf(stderr, "[exit] ExitProcess(%u)\n", ARG(0));
    fflush(stderr);
    ExitProcess(ARG(0));
}

/* The CD check (sub_0056F770) walks the drive roots for a CD-ROM with
 * video\c1.avi, and the movie loaders fall back to it. The game folder holds
 * the disc's files, so it is the only drive, and it is a CD-ROM. These two
 * imports have no other callers. */
static void shim_GetLogicalDriveStringsA(void) {
    uint32_t size = ARG(0), n = (uint32_t)strlen(g_game);
    char* out = (char*)(uintptr_t)ARG(1);
    if (n + 2 > size) { RET(n + 2, 2); return; }
    memcpy(out, g_game, n + 1);
    out[n + 1] = 0;
    RET(n + 1, 2);
}

static void shim_GetDriveTypeA(void) {
    const char* root = (const char*)(uintptr_t)ARG(0);
    RET(root && !_stricmp(root, g_game) ? DRIVE_CDROM : GetDriveTypeA(root), 1);
}

/* The installer's key, HKLM\SOFTWARE\MicroProse\MechWarrior 3\1.0, holds
 * InstallOptions: a mask of the installed components (sub_00591370 tests
 * it). Bits 0x1/0x2/0x4 are the hardware renderer's file sets, 0x100/0x200/
 * 0x400 the software renderer's, 0x10000 and 0x40000 two more; with none the
 * game stops at "Software Render Files ... not installed". The game folder is
 * a full install, so every bit the game tests is set. The key is read from
 * HKCU instead (no installer, no admin), next to the game's own settings. */
#define MW3_KEY "SOFTWARE\\MicroProse\\MechWarrior 3\\1.0"
#define MW3_INSTALL_OPTIONS 0x50707u

static void shim_RegOpenKeyExA(void) {
    HKEY root = (HKEY)(uintptr_t)ARG(0);
    const char* sub = (const char*)(uintptr_t)ARG(1);
    PHKEY out = (PHKEY)(uintptr_t)ARG(4);
    if (root == HKEY_LOCAL_MACHINE && sub && !_stricmp(sub, MW3_KEY)) {
        LONG r = RegCreateKeyExA(HKEY_CURRENT_USER, MW3_KEY, 0, NULL, 0, KEY_ALL_ACCESS, NULL, out, NULL);
        DWORD opts = MW3_INSTALL_OPTIONS;
        if (r == ERROR_SUCCESS && RegQueryValueExA(*out, "InstallOptions", NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
            RegSetValueExA(*out, "InstallOptions", 0, REG_DWORD, (const BYTE*)&opts, sizeof opts);
        RET(r, 5);
        return;
    }
    RET(RegOpenKeyExA(root, sub, ARG(2), ARG(3), out), 5);
}

/* DirectDrawCreate: native32's own (its DirectDraw fixes), then Direct3D 6
 * on Direct3D 11 (pcrecomp gpu3d/d3d6). */
static void shim_DirectDrawCreate(void) {
    uint32_t out = ARG(1);
    native32_shim("DirectDrawCreate")();
    if (g_d3d6.log) fprintf(stderr, "[host] DirectDrawCreate: %08X\n", g_eax);
    if (g_eax == 0 && out && MEM32(out)) d3d6_attach((void*)(uintptr_t)MEM32(out));
}

/* ---- the window: pcrecomp's presenter ------------------------------------
 * d3d6 keeps the game's full screen in its own window (d3d6_window, from its
 * SetCooperativeLevel). At the game's next PeekMessage, on its thread, the
 * window goes to present_attach: resizable, F10's menu, F11 and Alt+Enter,
 * its place and size in mw3.ini. gpu3d draws into it at its size, and ours,
 * under the presenter's procedure, tells d3d6 when the size changed.
 * --classic leaves the window as the game made it. */
present_hooks present_title = { .name = "MechWarrior 3", .section = "mw3" };
static WNDPROC g_game_proc;
static int g_classic, g_fps;
static LRESULT CALLBACK host_wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    /* The game's procedure answers WM_WINDOWPOSCHANGED itself, so Windows
     * never sends its window WM_SIZE: the size is taken from both. */
    if ((m == WM_SIZE && wp != SIZE_MINIMIZED) ||
        (m == WM_WINDOWPOSCHANGED && !(((WINDOWPOS*)lp)->flags & SWP_NOSIZE) && !IsIconic(h)))
        d3d6_resized();
    if (m == WM_ERASEBKGND) return 1;   /* the swap chain covers it */
    return CallWindowProcA(g_game_proc, h, m, wp, lp);
}
static void attach_window(void) {
    static int done;
    HWND w = (HWND)d3d6_window();
    if (done || !w || g_classic) return;
    done = 1;
    {
        char cls[64] = "";
        RECT c0;
        GetClassNameA(w, cls, sizeof cls);
        GetClientRect(w, &c0);
        fprintf(stderr, "[host] the game's window %p \"%s\": %dx%d, style %08lX, parent %p\n", (void*)w, cls,
                (int)c0.right, (int)c0.bottom, (unsigned long)GetWindowLongA(w, GWL_STYLE), (void*)GetParent(w));
    }
    RECT wa, r;   /* the first size: 4:3 at 85% of the work area's height (then the ini's) */
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0);
    int ch = (wa.bottom - wa.top) * 85 / 100;
    SetRect(&r, 0, 0, ch * 4 / 3, ch);
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    SetWindowPos(w, HWND_NOTOPMOST, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE);
    g_game_proc = (WNDPROC)SetWindowLongPtrA(w, GWLP_WNDPROC, (LONG_PTR)host_wndproc);
    present_attach(w);
    g_gpu3d.vsync = g_present.vsync;
    GetClientRect(w, &r);
    fprintf(stderr, "[host] the window: %dx%d (F10 settings, F11 fullscreen)\n", (int)r.right, (int)r.bottom);
}
static void shim_PeekMessageA(void) {
    attach_window();
    RET(PeekMessageA((LPMSG)(uintptr_t)ARG(0), (HWND)(uintptr_t)ARG(1), ARG(2), ARG(3), ARG(4)), 5);
}

void shim_DirectSoundCreate(void);   /* sound.c */
void sound_tap(const char* path);

static native32_shim_t g_shims[] = {
    { "PeekMessageA", shim_PeekMessageA },
    { "DirectDrawCreate", shim_DirectDrawCreate },
    { "DSOUND.dll#1", shim_DirectSoundCreate },   /* sound.c: --wav */
    { "RegOpenKeyExA", shim_RegOpenKeyExA },
    { "GetLogicalDriveStringsA", shim_GetLogicalDriveStringsA },
    { "GetDriveTypeA", shim_GetDriveTypeA },
    { "GetModuleHandleA", shim_GetModuleHandleA },
    { "GetModuleFileNameA", shim_GetModuleFileNameA },
    { "GetCommandLineA", shim_GetCommandLineA },
    { "ExitProcess", shim_ExitProcess },
};

/* The movies are Indeo 5 (IV50). The game ships the codec, Ir50_32.dll, and
 * its installer registered it; Windows no longer does. Install it for this
 * process only, so ICLocate finds it. A function driver is never sent
 * DRV_LOAD and DRV_ENABLE, which set the codec up (without them its first
 * query reads through NULL): they go to it once, first (POD's indeo.c). */
static DRIVERPROC g_ir50;
static LRESULT CALLBACK ir50_proc(DWORD_PTR id, HDRVR drv, UINT msg, LPARAM l1, LPARAM l2) {
    static LONG loaded;
    if (!InterlockedExchange(&loaded, 1)) {
        g_ir50(0, (HDRVR)1, DRV_LOAD, 0, 0);
        g_ir50(0, (HDRVR)1, DRV_ENABLE, 0, 0);
    }
    if (msg == DRV_LOAD || msg == DRV_ENABLE || msg == DRV_DISABLE || msg == DRV_FREE) return 1;
    /* VfW sends a function driver ICM_GETINFO with id 0 and no DRV_OPEN
     * first: such messages get one instance, opened here (POD's indeo.c) */
    static DWORD_PTR shared;
    if (!id && msg >= DRV_USER) {
        if (!shared) {
            static ICOPEN open = { sizeof open, ICTYPE_VIDEO, mmioFOURCC('i', 'v', '5', '0'), 0, ICMODE_QUERY };
            shared = (DWORD_PTR)g_ir50(0, (HDRVR)1, DRV_OPEN, 0, (LPARAM)&open);
        }
        id = shared;
    }
    return g_ir50(id, drv ? drv : (HDRVR)1, msg, l1, l2);
}
static void install_indeo(void) {
    HMODULE ir50 = LoadLibraryA("Ir50_32.dll");
    g_ir50 = ir50 ? (DRIVERPROC)GetProcAddress(ir50, "DriverProc") : NULL;
    if (!g_ir50 || !ICInstall(ICTYPE_VIDEO, mmioFOURCC('I', 'V', '5', '0'), (LPARAM)ir50_proc, NULL, ICINSTALL_FUNCTION))
        fprintf(stderr, "  warning: Indeo 5 codec not installed, the movies will not play\n");
}

/* ------------------------------------------------------------ reports */

recomp_func_t recomp_lookup_manual(uint32_t va) { (void)va; return NULL; }

/* Added after native32's own handler, so callbacks are resolved first and
 * only real faults get here. */
static LONG CALLBACK crash(EXCEPTION_POINTERS* ep) {
    EXCEPTION_RECORD* r = ep->ExceptionRecord;
    if ((r->ExceptionCode & 0xF0000000u) != 0xC0000000u) {
        fprintf(stderr, "[exception] 0x%08lX at 0x%p, in sub_%08X, last native call %s\n",
                r->ExceptionCode, r->ExceptionAddress, g_cur_func, g_cur_import);
        return EXCEPTION_CONTINUE_SEARCH;
    }
    HMODULE in = NULL;
    char mod[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)r->ExceptionAddress, &in))
        GetModuleFileNameA(in, mod, sizeof mod);
    fprintf(stderr, "\n=== fault 0x%08lX at 0x%p (%s+0x%X) ===\n", r->ExceptionCode, r->ExceptionAddress,
            mod, (unsigned)((uintptr_t)r->ExceptionAddress - (uintptr_t)in));
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2) {
        ULONG_PTR op = r->ExceptionInformation[0];
        uint32_t at = (uint32_t)r->ExceptionInformation[1];
        fprintf(stderr, "  %s of 0x%08X%s\n", op == 0 ? "read" : op == 1 ? "write" : "execute", at,
                native32_in_guest(at) ? " (inside the guest image)" : at < 0x10000 ? " (null/low)" : "");
    }
    recomp_trace_flush();
    fprintf(stderr, "  in lifted sub_%08X, last native call %s\n", g_cur_func, g_cur_import);
    fprintf(stderr, "  eax=%08X ecx=%08X edx=%08X ebx=%08X esp=%08X ebp=%08X esi=%08X edi=%08X\n",
            g_eax, g_ecx, g_edx, g_ebx, g_esp, g_ebp, g_esi, g_edi);
    native32_dump_icalls(12);
    recomp_dump_trace("fault");
    fflush(stderr);
    TerminateProcess(GetCurrentProcess(), 3);
    return EXCEPTION_CONTINUE_SEARCH;
}

/* --shot S FILE: the picture presented S seconds in, as a BMP. */
static struct { DWORD s; const char* file; } g_shots[16];
static int g_nshots;
/* Before gpu3d has presented anything: the screen through GDI. */
static void shot_screen(const char* file) {
    int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    HDC sdc = GetDC(NULL), mdc = CreateCompatibleDC(sdc);
    BITMAPINFOHEADER bi = { sizeof bi, w, h, 1, 24, BI_RGB };
    void* bits = NULL;
    HBITMAP bm = CreateDIBSection(sdc, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
    FILE* f = bm ? fopen(file, "wb") : NULL;
    if (f) {
        SelectObject(mdc, bm);
        BitBlt(mdc, 0, 0, w, h, sdc, 0, 0, SRCCOPY);
        GdiFlush();
        DWORD size = (DWORD)(((w * 3 + 3) & ~3) * h);
        BITMAPFILEHEADER fh = { 0x4D42, sizeof fh + sizeof bi + size, 0, 0, sizeof fh + sizeof bi };
        fwrite(&fh, sizeof fh, 1, f), fwrite(&bi, sizeof bi, 1, f), fwrite(bits, size, 1, f);
        fclose(f);
    }
    if (bm) DeleteObject(bm);
    DeleteDC(mdc);
    ReleaseDC(NULL, sdc);
}

static DWORD WINAPI shooter(LPVOID unused) {
    DWORD t = 0;
    (void)unused;
    for (int i = 0; i < g_nshots; i++) {
        if (g_shots[i].s > t) Sleep((g_shots[i].s - t) * 1000), t = g_shots[i].s;
        fprintf(stderr, "[shot] %u s: %s (%ld frames)\n", (unsigned)t, g_shots[i].file, d3d6_frames());
        if (gpu3d_ready() && d3d6_frames()) gpu3d_shot(g_shots[i].file);
        else shot_screen(g_shots[i].file);
    }
    return 0;
}

/* --script FILE: timed input through native32's synthetic DirectInput, one
 * step a line, S seconds from the start (# comments):
 *   S key DIK [MS]     a key (DIK_ code, 0x1C Enter) down, MS ms (100), up
 *   S down DIK / S up DIK
 *   S mouse DX DY      the mouse moved
 *   S click [B] [MS]   a mouse button (0 left) pressed and let go
 *   S shot FILE        the picture now, as --shot
 *   S screen FILE      the whole screen, through GDI */
static char g_script[MAX_PATH];
static DWORD WINAPI scripter(LPVOID unused) {
    FILE* f = fopen(g_script, "r");
    char line[512], what[16], file[2 * MAX_PATH];
    double s, t = 0;
    (void)unused;
    if (!f) { fprintf(stderr, "[script] cannot open %s\n", g_script); return 0; }
    while (fgets(line, sizeof line, f)) {
        int a = 0, b = 0, n;
        if (line[0] == '#' || sscanf(line, "%lf %15s %n", &s, what, &n) < 2) continue;
        if (s > t) Sleep((DWORD)((s - t) * 1000)), t = s;
        const char* rest = line + n;
        fprintf(stderr, "[script] %s", line);
        if (!strcmp(what, "key") || !strcmp(what, "down") || !strcmp(what, "up")) {
            b = 100;
            sscanf(rest, "%i %i", &a, &b);
            if (strcmp(what, "up")) native32_input_key(a, 1);
            if (!strcmp(what, "key")) Sleep(b), t += b / 1000.0;
            if (strcmp(what, "down")) native32_input_key(a, 0);
        } else if (!strcmp(what, "mouse")) {
            sscanf(rest, "%i %i", &a, &b);
            native32_input_mouse(a, b, 0);
        } else if (!strcmp(what, "click")) {
            b = 100;
            sscanf(rest, "%i %i", &a, &b);
            native32_input_button(a, 1), Sleep(b), t += b / 1000.0, native32_input_button(a, 0);
        } else if ((!strcmp(what, "shot") || !strcmp(what, "screen")) && sscanf(rest, "%200s", file) == 1) {
            if (!strchr(file, ':')) {   /* beside the script */
                char dir[MAX_PATH];
                strcpy(dir, g_script);
                *strrchr(dir, '\\') = 0;
                memmove(file + strlen(dir) + 1, file, strlen(file) + 1);
                memcpy(file, dir, strlen(dir)), file[strlen(dir)] = '\\';
            }
            if (what[1] == 'h' && gpu3d_ready() && d3d6_frames()) gpu3d_shot(file);
            else shot_screen(file);
        }
    }
    fclose(f);
    return 0;
}

/* --fps: d3d6's counts every 5 s, a frame's worth. */
static DWORD WINAPI fps_line(LPVOID unused) {
    d3d6_counts c0 = g_d3d6_counts;
    (void)unused;
    for (;;) {
        Sleep(5000);
        d3d6_counts c = g_d3d6_counts;
        long f = c.frames - c0.frames ? c.frames - c0.frames : 1;
        fprintf(stderr, "[fps] %.1f  (a frame: %ld draws, %ld triangles, %ld uploads, %ld 2D layers, %.1f ms in d3d6; %ld blits, %.1f ms)\n",
                (c.frames - c0.frames) / 5.0, (c.draws - c0.draws) / f, (c.tris - c0.tris) / f,
                (c.uploads - c0.uploads) / f, (c.layers - c0.layers) / f, (c.us - c0.us) / 1000.0 / f,
                (c.blits - c0.blits) / f, (c.blit_us - c0.blit_us) / 1000.0 / f);
        c0 = c;
    }
}

static DWORD WINAPI watchdog(LPVOID unused) {
    (void)unused;
    Sleep(g_watchdog_s * 1000);
    fprintf(stderr, "\n[watchdog] %lu s: in sub_%08X, last native call %s, %u indirect calls\n",
            g_watchdog_s, g_cur_func, g_cur_import, g_icall_count);
    native32_dump_icalls(8);
    fflush(stderr);
    TerminateProcess(GetCurrentProcess(), 4);
    return 0;
}

int main(int argc, char** argv) {
    const char* game = "game";
    int run = 0, guest_args = argc;
    /* Redirected stderr is block-buffered, and the guest can end the process
     * natively (TerminateProcess, MSVCRT's exit): keep every line. */
    setvbuf(stderr, NULL, _IONBF, 0);
    present_load_settings();   /* mw3.ini beside the program; the command line wins */
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--")) { guest_args = i + 1; break; }   /* the rest is the game's */
        int n = recomp_trace_arg(argc, argv, i);
        if (n) { i += n - 1; continue; }
        if (!strcmp(argv[i], "--run")) run = 1;
        else if (!strcmp(argv[i], "--game") && i + 1 < argc) game = argv[++i];
        else if (!strcmp(argv[i], "--watchdog") && i + 1 < argc) g_watchdog_s = strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--native-trace")) native32_trace_native = 1;
        else if (!strcmp(argv[i], "--callbacks")) native32_trace_callbacks = 1;
        else if (!strcmp(argv[i], "--d3d6-log")) g_d3d6.log = 1;
        else if (!strcmp(argv[i], "--fps")) g_fps = 1;
        else if (!strcmp(argv[i], "--wav") && i + 1 < argc) sound_tap(argv[++i]);
        else if (!strcmp(argv[i], "--env") && i + 1 < argc) _putenv(argv[++i]);   /* D3D6_LOG=1, ... */
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) GetFullPathNameA(argv[++i], MAX_PATH, g_script, NULL);
        else if (!strcmp(argv[i], "--classic")) g_d3d6.gpu = 0, g_classic = 1;
        else if (present_arg(argc, argv, &i)) continue;   /* --fullscreen, --windowed, --vsync 0|1, --no-pad */
        else if (!strcmp(argv[i], "--shot") && i + 2 < argc && g_nshots < 16)
            g_shots[g_nshots].s = strtoul(argv[i + 1], NULL, 0), g_shots[g_nshots++].file = argv[i + 2], i += 2;
        else {
            printf("usage: mw3 [--run] [--game DIR] [--watchdog S] [--native-trace] [--callbacks]\n"
                   "           [--d3d6-log] [--fps] [--wav FILE] [--classic] [--shot S FILE.bmp]... [--script FILE] [-- game args]\n"
                   "  without --run: map and bind Mech3.exe, then stop (no window)\n");
            recomp_trace_help();
            return argv[i][1] == 'h' || argv[i][2] == 'h' ? 0 : 1;
        }
    }
    GetFullPathNameA(game, MAX_PATH - 1, g_game, NULL);
    if (g_game[strlen(g_game) - 1] != '\\') strcat(g_game, "\\");
    _snprintf(g_guest_exe, sizeof g_guest_exe - 1, "%sMech3.exe", g_game);
    _snprintf(g_guest_cmdline, sizeof g_guest_cmdline - 1, "\"%s\"", g_guest_exe);
    for (int i = guest_args; i < argc; i++)   /* -nofmv, ... */
        strncat(strncat(g_guest_cmdline, " ", sizeof g_guest_cmdline - strlen(g_guest_cmdline) - 1),
                argv[i], sizeof g_guest_cmdline - strlen(g_guest_cmdline) - 1);

    /* MFC42.DLL, MSVCP50.DLL and IFORCE2.dll come from the game folder, as
     * they did from the install folder on Windows 98. */
    SetDllDirectoryA(g_game);
    native32_init();
    if (!g_classic) present_dpi_aware();
    install_indeo();
    AddVectoredExceptionHandler(0, crash);
    printf("MechWarrior 3 recomp host\n  lifted functions in dispatch: %u\n", recomp_dispatch_count);
    uint32_t span = native32_map(g_guest_exe, MW3_BASE);
    if (!span) { fprintf(stderr, "cannot map %s at 0x%08X\n", g_guest_exe, MW3_BASE); return 1; }
    printf("  mapped Mech3.exe: 0x%08X-0x%08X\n", MW3_BASE, MW3_BASE + span);
    int unresolved = native32_bind(MW3_BASE, g_shims, (int)(sizeof g_shims / sizeof g_shims[0]));
    printf("  imports bound, %d unresolved\n", unresolved);
    if (unresolved) return 1;
    if (!patch_native_import("MFC42.DLL", "GetModuleFileNameA", native_GetModuleFileNameA))
        fprintf(stderr, "  warning: MFC42.DLL GetModuleFileNameA not patched\n");
    if (!run) {
        printf("\n(dry run: image mapped and bound; --run enters 0x%08X)\n", mw3_entry_va);
        return 0;
    }
    /* The CRT startup takes WinMain's lpCmdLine from MSVCRT's _acmdln, not
     * from GetCommandLineA: give it the guest's, not this host's flags. */
    char** acmdln = (char**)GetProcAddress(GetModuleHandleA("MSVCRT.dll"), "_acmdln");
    if (acmdln) *acmdln = g_guest_cmdline;
    /* The game opens zbd\ and video\ relative to its own folder. */
    if (!SetCurrentDirectoryA(g_game)) { fprintf(stderr, "cannot enter %s\n", g_game); return 1; }
    if (g_watchdog_s) CloseHandle(CreateThread(NULL, 0, watchdog, NULL, 0, NULL));
    if (g_nshots) CloseHandle(CreateThread(NULL, 0, shooter, NULL, 0, NULL));
    if (g_fps) CloseHandle(CreateThread(NULL, 0, fps_line, NULL, 0, NULL));
    if (g_script[0]) native32_input_synthetic(1), CloseHandle(CreateThread(NULL, 0, scripter, NULL, 0, NULL));
    printf("  entering 0x%08X\n\n", mw3_entry_va);
    fflush(stdout);
    native32_call_guest(mw3_entry_va, 0, NULL);
    printf("\nentry returned eax=%08X\n", g_eax);
    return (int)g_eax;
}
