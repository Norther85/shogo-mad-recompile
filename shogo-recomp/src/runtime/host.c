/*
 * Shogo: Mobile Armor Division (2.2) - static recompilation host.
 *
 * A 32-bit host on pcrecomp's runtime/native32 (the native bridge, callbacks
 * and machine lock; see its header), with the loader from the UT99 recomp.
 * LithTech is an engine exe (Client.exe) and a set of DLLs, every one lifted:
 * the renderer (d3d.ren), the server (server.dll), and the game code that
 * ships inside SHOGOP3.REZ (CSHELL.DLL, CRES.DLL, SRES.DLL, OBJECT.LTO).
 * Each is mapped at the base tools/rebase.py gave it, bound, and attached
 * (its DllMain run) the first time the engine loads it, the way Windows would.
 *
 * The engine copies the rez-resident DLLs to GetTempFileName files and
 * LoadLibrary's those, so a load is matched by name first, then by the PE
 * timestamp in the file it names.
 *
 * Linked at /BASE:0x60000000 (CMakeLists.txt) so 0x00400000 (Client.exe)
 * and 0x10000000..0x1076B000 (everything else) are free.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include <dbghelp.h>

#include "native32.h"
#include "recomp_trace.h"
#include "gpu3d/gpu3d.h"
#include "gpu3d/d3d6.h"
#include "present/present.h"
#include "ail_funcs.inc"

/* Forward an intercepted Miles call to the real export, logging the first
 * calls of each (the init sequence is what matters: AIL_lock/unlock fire
 * every frame). The @N decoration is the stdcall stack size, so the arity
 * is known. Diagnostic: forwards faithfully, including NULL callbacks. */
static void ail_forward(int idx) {
    static FARPROC real[AIL_COUNT];
    static int seen[AIL_COUNT];
    const char* name = ail_names[idx];
    uint32_t a[7];
    for (int i = 0; i < 7; i++) a[i] = MEM32(g_esp + 4 + 4 * i);
    if (seen[idx]++ < 8)
        fprintf(stderr, "[mss] %s(%08X %08X %08X %08X)\n", name, a[0], a[1], a[2], a[3]);
    if (!real[idx]) {
        HMODULE m = GetModuleHandleA("mss32.dll");
        real[idx] = m ? GetProcAddress(m, name) : NULL;
    }
    int bytes = 0;
    const char* at = strrchr(name, '@');
    if (at) bytes = atoi(at + 1);
    if (!real[idx]) { g_eax = 0; g_esp += 4 + bytes; return; }
    unsigned r = 0;
    switch (bytes / 4) {
        case 0: r = ((unsigned (__stdcall*)(void))real[idx])(); break;
        case 1: r = ((unsigned (__stdcall*)(uint32_t))real[idx])(a[0]); break;
        case 2: r = ((unsigned (__stdcall*)(uint32_t, uint32_t))real[idx])(a[0], a[1]); break;
        case 3: r = ((unsigned (__stdcall*)(uint32_t, uint32_t, uint32_t))real[idx])(a[0], a[1], a[2]); break;
        case 4: r = ((unsigned (__stdcall*)(uint32_t, uint32_t, uint32_t, uint32_t))real[idx])(a[0], a[1], a[2], a[3]); break;
        case 5: r = ((unsigned (__stdcall*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t))real[idx])(a[0], a[1], a[2], a[3], a[4]); break;
        case 6: r = ((unsigned (__stdcall*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t))real[idx])(a[0], a[1], a[2], a[3], a[4], a[5]); break;
        default: r = ((unsigned (__stdcall*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t))real[idx])(a[0], a[1], a[2], a[3], a[4], a[5], a[6]); break;
    }
    g_eax = r;
    g_esp += 4 + bytes;
}

/* ---- the guest modules: same bases as tools/rebase.py ------------------ */
typedef struct {
    const char* name;
    uint32_t    base;
    int         attached;
    uint32_t    stamp;      /* PE TimeDateStamp, read once mapped */
} module_t;

#ifdef SHOGO_SERVER
/* The dedicated server's set (build/shogosrv.exe): ShogoSrv.exe replaces
 * Client.exe at 0x00400000 -- they never share a process -- and the server
 * loads no renderers. Lifted with run_lift.py --dispatch-suffix _server. */
static module_t g_modules[] = {
    { "ShogoSrv.exe", 0x00400000u },
    { "server.dll",   0x10000000u },
    { "CSHELL.DLL",   0x10200000u },
    { "CRES.DLL",     0x10300000u },
    { "OBJECT.LTO",   0x10400000u },
    { "SRES.DLL",     0x10600000u },
};
#else
static module_t g_modules[] = {
    { "Client.exe", 0x00400000u },
    { "server.dll", 0x10000000u },
    { "d3d.ren",    0x10100000u },
    { "CSHELL.DLL", 0x10200000u },
    { "CRES.DLL",   0x10300000u },
    { "OBJECT.LTO", 0x10400000u },
    { "SRES.DLL",   0x10600000u },
    { "soft.ren",   0x10700000u },
};
#endif
#define NMODULES ((int)(sizeof g_modules / sizeof g_modules[0]))

static module_t* g_exe = &g_modules[0];
static char g_game_dir[MAX_PATH];
static char g_guest_cmdline[2048];
static DWORD g_watchdog_s;

#define ARG(n) MEM32(g_esp + 4 + 4 * (n))

static IMAGE_NT_HEADERS32* nt_of(uint32_t base) {
    uint8_t* b = (uint8_t*)(uintptr_t)base;
    return (IMAGE_NT_HEADERS32*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
}

static module_t* module_by_base(uint32_t h) {
    for (int i = 0; i < NMODULES; i++)
        if (g_modules[i].base == h) return &g_modules[i];
    return NULL;
}

static module_t* module_by_name(const char* path) {
    const char* p = path;
    for (const char* s = path; *s; s++)
        if (*s == '\\' || *s == '/' || *s == ':') p = s + 1;
    for (int i = 0; i < NMODULES; i++)
        if (!_stricmp(p, g_modules[i].name)) return &g_modules[i];
    return NULL;
}

/* A temp copy of a rez DLL: the file's PE timestamp names the module. A
 * different build of the same DLL (another rez won) is reported and runs
 * nothing: its code is not what was lifted. */
static module_t* module_by_file(const char* path) {
    uint8_t hdr[4096];
    DWORD got = 0;
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    ReadFile(h, hdr, sizeof hdr, &got, NULL);
    CloseHandle(h);
    if (got < 0x200 || hdr[0] != 'M' || hdr[1] != 'Z') return NULL;
    uint32_t lfa = *(uint32_t*)(hdr + 0x3C);
    if (lfa + 0x100 > got) return NULL;
    uint32_t stamp = *(uint32_t*)(hdr + lfa + 8);
    for (int i = 0; i < NMODULES; i++)
        if (g_modules[i].stamp == stamp) return &g_modules[i];
    fprintf(stderr, "[load] %s: a PE we did not lift (stamp 0x%08X)\n", path, stamp);
    return NULL;
}

static int attach(module_t* m) {
    if (m->attached) return 1;
    m->attached = 1;
    uint8_t* b = (uint8_t*)(uintptr_t)m->base;
    IMAGE_NT_HEADERS32* nt = nt_of(m->base);
    IMAGE_DATA_DIRECTORY dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (IMAGE_IMPORT_DESCRIPTOR* d = (IMAGE_IMPORT_DESCRIPTOR*)(b + dd.VirtualAddress);
         dd.VirtualAddress && d->Name; d++) {
        module_t* dep = module_by_name((const char*)(b + d->Name));
        if (dep && !attach(dep)) return 0;
    }
    if (nt->FileHeader.Characteristics & IMAGE_FILE_DLL && nt->OptionalHeader.AddressOfEntryPoint) {
        uint32_t args[3] = { m->base, DLL_PROCESS_ATTACH, 0 };
        fprintf(stderr, "[load] %s: DllMain\n", m->name);
        native32_call_guest(m->base + nt->OptionalHeader.AddressOfEntryPoint, 3, args);
        if (!g_eax) { fprintf(stderr, "[load] %s: DllMain failed\n", m->name); return 0; }
    }
    return 1;
}

/* ---- the IMA music engine on one core ----------------------------------
 * ima.dll (native, not lifted) drives Microsoft's Interactive Music runtime
 * of 1997: IMUSIC25's worker threads, IMRT25's and AM18's multimedia-timer
 * callbacks, MSYNTH25. None of it takes a lock the others honour; it was
 * written for one CPU, where a callback and a worker never truly overlap.
 * On a many-core machine they do, and at the title -> menu switch two of its
 * threads released the same objects (IMRT25+0x1821, a COM Release through a
 * freed vtable, and an IMUSIC25 thread jumping to 0xC through MSYNTH25):
 * the "crash in the menu". Every thread the engine creates and every timer
 * callback it registers runs on one core here, as on the machines it was
 * made for; the game's own threads stay where Windows puts them.
 * SHOGO_MUSIC_ANYCORE=1 turns it off. */
static DWORD_PTR g_music_core;
static void music_pin_self(void) {
    static __declspec(thread) int pinned;
    if (!pinned) pinned = 1, SetThreadAffinityMask(GetCurrentThread(), g_music_core);
}
typedef HANDLE (WINAPI* createthread_t)(LPSECURITY_ATTRIBUTES, SIZE_T, LPTHREAD_START_ROUTINE, LPVOID, DWORD, LPDWORD);
static createthread_t g_real_createthread;
static HANDLE WINAPI music_CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T st, LPTHREAD_START_ROUTINE fn, LPVOID arg,
                                        DWORD flags, LPDWORD id) {
    HANDLE h = g_real_createthread(sa, st, fn, arg, flags | CREATE_SUSPENDED, id);
    if (h) {
        SetThreadAffinityMask(h, g_music_core);
        if (!(flags & CREATE_SUSPENDED)) ResumeThread(h);
    }
    return h;
}
typedef void (CALLBACK* timecb_t)(UINT, UINT, DWORD_PTR, DWORD_PTR, DWORD_PTR);
typedef UINT (WINAPI* timesetevent_t)(UINT, UINT, timecb_t, DWORD_PTR, UINT);
static timesetevent_t g_real_timesetevent;
static struct { timecb_t fn; DWORD_PTR user; } g_music_timers[64];
static volatile LONG g_music_ntimers;
static void CALLBACK music_timer(UINT id, UINT msg, DWORD_PTR slot, DWORD_PTR a, DWORD_PTR b) {
    music_pin_self();   /* winmm's timer thread: every multimedia timer's */
    g_music_timers[slot].fn(id, msg, g_music_timers[slot].user, a, b);
}
static UINT WINAPI music_timeSetEvent(UINT delay, UINT res, timecb_t fn, DWORD_PTR user, UINT ev) {
    if ((ev & 0x30) == 0 /* TIME_CALLBACK_FUNCTION */ && fn) {
        LONG k = InterlockedIncrement(&g_music_ntimers) - 1;
        if (k < 64) {
            g_music_timers[k].fn = fn, g_music_timers[k].user = user;
            return g_real_timesetevent(delay, res, music_timer, (DWORD_PTR)k, ev);
        }
    }
    return g_real_timesetevent(delay, res, fn, user, ev);
}
static void iat_hook(const char* mod, const char* dll, const char* fn, void* hook, void** real) {
    unsigned char* b = (unsigned char*)GetModuleHandleA(mod);
    if (!b) return;
    IMAGE_NT_HEADERS32* nt = (IMAGE_NT_HEADERS32*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    IMAGE_DATA_DIRECTORY dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dd.VirtualAddress) return;
    for (IMAGE_IMPORT_DESCRIPTOR* imp = (IMAGE_IMPORT_DESCRIPTOR*)(b + dd.VirtualAddress); imp->Name; imp++) {
        if (_stricmp((const char*)(b + imp->Name), dll)) continue;
        uint32_t* iat = (uint32_t*)(b + imp->FirstThunk);
        uint32_t* ilt = (uint32_t*)(b + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        for (int k = 0; ilt[k]; k++) {
            if ((ilt[k] & 0x80000000u) || strcmp((const char*)(b + ilt[k] + 2), fn)) continue;
            if (iat[k] == (uint32_t)(uintptr_t)hook) return;
            if (!*real) *real = (void*)(uintptr_t)iat[k];
            DWORD old;
            VirtualProtect(&iat[k], 4, PAGE_READWRITE, &old);
            iat[k] = (uint32_t)(uintptr_t)hook;
            VirtualProtect(&iat[k], 4, old, &old);
            fprintf(stderr, "[host] %s!%s: music engine on one core\n", mod, fn);
        }
    }
}
typedef HMODULE (WINAPI* loadlib_t)(LPCSTR);
static loadlib_t g_real_loadlib;
static void music_hook_all(void);
/* IMUSIC25 loads IMRT25 (and the synth) itself, after ima.dll is in. */
static HMODULE WINAPI music_LoadLibraryA(LPCSTR name) {
    HMODULE m = g_real_loadlib(name);
    music_hook_all();
    return m;
}
static void music_hook_all(void) {
    iat_hook("IMUSIC25.DLL", "KERNEL32.dll", "CreateThread", (void*)music_CreateThread, (void**)&g_real_createthread);
    iat_hook("IMUSIC25.DLL", "KERNEL32.dll", "LoadLibraryA", (void*)music_LoadLibraryA, (void**)&g_real_loadlib);
    iat_hook("ima.dll", "KERNEL32.dll", "LoadLibraryA", (void*)music_LoadLibraryA, (void**)&g_real_loadlib);
    iat_hook("MSynth25.dll", "KERNEL32.dll", "LoadLibraryA", (void*)music_LoadLibraryA, (void**)&g_real_loadlib);
    iat_hook("IMRT25.DLL", "WINMM.dll", "timeSetEvent", (void*)music_timeSetEvent, (void**)&g_real_timesetevent);
    iat_hook("AM18.dll", "WINMM.dll", "timeSetEvent", (void*)music_timeSetEvent, (void**)&g_real_timesetevent);
}
static void music_one_core(void) {
    if (!GetModuleHandleA("IMUSIC25.DLL") || getenv("SHOGO_MUSIC_ANYCORE")) return;
    if (!g_music_core) {
        DWORD_PTR proc, sys;
        GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys);
        g_music_core = proc & (~proc + 1);   /* the lowest core the process may use */
    }
    music_hook_all();
}

/* ---- the loader's shims (stdcall, arguments from g_esp) ----------------- */

static void shim_LoadLibraryA(void) {
    const char* name = (const char*)(uintptr_t)ARG(0);
    module_t* m = module_by_name(name);
    if (!m) m = module_by_file(name);
    if (m) {
        fprintf(stderr, "[load] %s -> %s\n", name, m->name);
        g_eax = attach(m) ? m->base : 0;
    } else {
        g_eax = (uint32_t)(uintptr_t)LoadLibraryA(name);
        fprintf(stderr, "[load] %s native -> %08X\n", name, g_eax);
        music_one_core();
    }
    g_esp += 4 + 1 * 4;
}

static void shim_FreeLibrary(void) {
    g_eax = module_by_base(ARG(0)) ? TRUE : FreeLibrary((HMODULE)(uintptr_t)ARG(0));
    g_esp += 4 + 1 * 4;
}

static void shim_GetProcAddress(void) {
    uint32_t h = ARG(0);
    const char* name = (const char*)(uintptr_t)ARG(1);
    g_eax = module_by_base(h) ? native32_export(h, name)
                              : (uint32_t)(uintptr_t)GetProcAddress((HMODULE)(uintptr_t)h, name);
    if (module_by_base(h) && !g_eax && (uintptr_t)name > 0xFFFF)
        fprintf(stderr, "[load] GetProcAddress(%s, %s): no such export\n", module_by_base(h)->name, name);
    g_esp += 4 + 2 * 4;
}

static void shim_GetModuleHandleA(void) {
    const char* name = (const char*)(uintptr_t)ARG(0);
    module_t* m = name ? module_by_name(name) : g_exe;
    g_eax = m ? m->base : (uint32_t)(uintptr_t)GetModuleHandleA(name);
    g_esp += 4 + 1 * 4;
}

static void shim_GetModuleFileNameA(void) {
    char* out = (char*)(uintptr_t)ARG(1);
    uint32_t size = ARG(2);
    module_t* m = ARG(0) ? module_by_base(ARG(0)) : g_exe;
    if (m) {
        char path[MAX_PATH];
        _snprintf(path, sizeof path - 1, "%s\\%s", g_game_dir, m->name);
        path[MAX_PATH - 1] = 0;
        uint32_t len = (uint32_t)strlen(path);
        if (size) {
            uint32_t k = len < size ? len : size - 1;
            memcpy(out, path, k);
            out[k] = 0;
            len = k;
        }
        g_eax = len;
    } else {
        g_eax = GetModuleFileNameA((HMODULE)(uintptr_t)ARG(0), out, size);
    }
    g_esp += 4 + 3 * 4;
}

static void shim_GetCommandLineA(void) { g_eax = (uint32_t)(uintptr_t)g_guest_cmdline; g_esp += 4; }

static void shim_MessageBoxA(void) {
    fprintf(stderr, "[messagebox] %s: %s\n", (char*)(uintptr_t)ARG(2), (char*)(uintptr_t)ARG(1));
    g_eax = IDOK;
    g_esp += 4 + 4 * 4;
}

/* Miles' AIL_startup, called from the lifted engine, faults inside Windows
 * on a wild read two runs in three; called once from the host's own stack
 * before the guest starts it never has. So it runs here, early, and the
 * engine's call only reports that Miles is up. Symmetrically the engine's
 * AIL_shutdown must NOT tear that init down: the game shut Miles down and
 * then "started" it through the no-op -- Miles stayed down while everyone
 * believed it was up (half-initialized samples, NULL fill callbacks, no
 * sound). Both are lifetime no-ops on the host's own init. */
static void shim_AIL_startup(void) { g_esp += 4; }
static void shim_AIL_shutdown(void) { g_esp += 4; }

extern int g_census;
extern DWORD g_census_frame_s;
void census_attach(void* ddraw);

/* DirectDrawCreate: native32's own (its DirectDraw fixes), then Direct3D 6 on
 * the GPU (pcrecomp gpu3d/d3d6), then --census's counting layer over it. */
static void shim_DirectDrawCreate(void) {
    uint32_t out = MEM32(g_esp + 8);
    native32_shim("DirectDrawCreate")();
    if (g_d3d6.log) fprintf(stderr, "[host] DirectDrawCreate: %08X\n", g_eax);
    if (g_eax == 0 && out && MEM32(out)) {
        d3d6_attach((void*)(uintptr_t)MEM32(out));
        census_attach((void*)(uintptr_t)MEM32(out));
    }
}
void census_present(void);
void census_report(void);

/* DirectPlay stubs. Windows 11's dplayx.dll is a broken stub whose DllMain
 * blocks LoadLibrary forever (reproduced with tools/test_dlls.c), and its
 * ordinals 2/4 do not even exist in the export table. All three of the game's
 * dplayx imports are shimmed here so the DLL is never loaded at all.
 * Ordinal -> function and stack arity come from the game's own call sites
 * (tools/dplay_xrefs.py): #1 DirectPlayCreate (3 args), #2
 * DirectPlayEnumerateA (2 args), #4 DirectPlayLobbyCreateA (5 args).
 * DirectPlay multiplayer is not implemented: enumerations report zero
 * providers and the creates fail, which is what the engine already expects
 * on machines without DirectPlay. */
/* Miles Sound System callback shims. mss32's own timer thread calls the
 * callbacks registered through these APIs; a NULL one (a half-disabled sound
 * init, or a fill that lost a race) faults at address 0 from inside mss32
 * (crash: "execute of 0x00000000, returns to mss32.dll+0xECFC"). A NULL
 * callback means "none" to the caller, so it is replaced with a no-op of the
 * same convention (the name's @N gives the stdcall arity). Guest callbacks
 * are left alone: they run lifted through the ud2 trampoline. */
/* The waveOut callback shape (hwo, msg, instance, p1, p2): 5 dwords, stdcall,
 * no return -- the caller at mss32+0xECFC pops its own args off the callee. */
static void __stdcall stub_mss_wom(void* a, unsigned b, uintptr_t c, uintptr_t d, uintptr_t e) {
    (void)a; (void)b; (void)c; (void)d; (void)e;
}
static unsigned __stdcall stub_mss_eos(unsigned a) { (void)a; return 0; }
typedef unsigned (__stdcall* ail_wo_t)(void*, void*, void*, void*);
static ail_wo_t g_real_wo;
/* The game's own provider selection never opens one (its gate fails in the
 * recomp and _AIL_open_3D_provider has zero call sites) -- without a provider
 * Miles' processing chain (the +0x218 service proc) is never registered and
 * the mixer outputs silence. The host opens the provider itself, right after
 * the digital driver exists: enumerate, prefer the software DS3D one, fall
 * back to the Miles Fast 2D provider. */
static void host_open_3d_provider(void) {
    /* Called after every successful driver open: the game closes and reopens
     * the driver on level changes (new game!), and the provider chain must be
     * re-attached each time or the sound dies after the first transition. */
    HMODULE m = GetModuleHandleA("mss32.dll");
    if (!m) return;
    typedef unsigned (__stdcall* enum_t)(void*, void*, void*);
    typedef unsigned (__stdcall* openp_t)(unsigned);
    enum_t enum3d = (enum_t)GetProcAddress(m, "_AIL_enumerate_3D_providers@12");
    openp_t openp = (openp_t)GetProcAddress(m, "_AIL_open_3D_provider@4");
    if (!enum3d || !openp) return;
    unsigned next = 0, dest = 0, pick = 0, fast = 0;
    for (int i = 0; i < 8; i++) {
        char* name = NULL;
        if (!enum3d(&next, &dest, &name)) break;
        char nm[64] = "?";
        if (name && !IsBadReadPtr(name, 60)) { memcpy(nm, name, 60); nm[63] = 0; }
        fprintf(stderr, "[host] 3D provider %u: \"%s\"\n", dest, nm);
        if (strstr(nm, "Miles Fast")) pick = dest;             /* waveOut output: the probe sees it */
        else if (strstr(nm, "software emulation")) fast = dest; /* DirectSound output */
    }
    if (!pick) pick = fast;
    if (pick) {
        unsigned r = openp(pick);
        fprintf(stderr, "[host] AIL_open_3D_provider(%u) -> %u\n", pick, r);
    } else {
        fprintf(stderr, "[host] no usable 3D provider found\n");
    }
}

/* Last-link audio proof: mss32 writes buffers to winmm's waveOutWrite itself
 * (native->native, invisible to guest shims), so its IAT is patched at load.
 * The wrapper reports the buffer's peak sample: real data flowing with real
 * amplitude = the mixer works and the problem is device routing; zeros = the
 * mixer produces silence. */
typedef unsigned (WINAPI* woutwrite_t)(void*, void*, unsigned);
static woutwrite_t g_real_woutwrite;
static long g_wout_count;
static unsigned WINAPI hook_waveOutWrite(void* h, void* hdr, unsigned size) {
    unsigned peak = 0;
    if (hdr && !IsBadReadPtr(hdr, 32)) {
        unsigned char* buf = *(unsigned char**)(uintptr_t)hdr;
        unsigned len = *((unsigned*)(uintptr_t)hdr + 1);
        if (buf && !IsBadReadPtr(buf, len ? len : 1))
            for (unsigned i = 0; i + 1 < len && i < 4096; i += 2) {
                short s = (short)(buf[i] | (buf[i + 1] << 8));
                unsigned a = s < 0 ? (unsigned)(-s) : (unsigned)s;
                if (a > peak) peak = a;
            }
    }
    if (g_wout_count++ < 12 || (g_wout_count % 2000) == 0)
        fprintf(stderr, "[host] waveOutWrite #%ld size=%u peak=%u\n", g_wout_count, size, peak);
    return g_real_woutwrite ? g_real_woutwrite(h, hdr, size) : 0;
}

typedef unsigned (WINAPI* woutopen_t)(void**, unsigned, void*, unsigned, unsigned, unsigned);
static woutopen_t g_real_woutopen;
static unsigned WINAPI hook_waveOutOpen(void** phwo, unsigned dev, void* fmt, unsigned cb,
                                        unsigned inst, unsigned flags) {
    unsigned r = g_real_woutopen ? g_real_woutopen(phwo, dev, fmt, cb, inst, flags) : 0;
    fprintf(stderr, "[host] winmm!waveOutOpen(dev=%u cb=%08X fl=%u fmt=%p) -> %u\n",
            dev, cb, flags, fmt, r);
    return r;
}

typedef unsigned (WINAPI* woutnum_t)(void);
static woutnum_t g_real_woutnum;
static unsigned WINAPI hook_waveOutGetNumDevs(void) {
    unsigned n = g_real_woutnum ? g_real_woutnum() : 0;
    fprintf(stderr, "[host] winmm!waveOutGetNumDevs -> %u\n", n);
    return n;
}

static void patch_one_winmm_iat(HMODULE m, const char* label) {
    if (!m) return;
    unsigned char* b = (unsigned char*)m;
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)b;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    IMAGE_NT_HEADERS32* nt = (IMAGE_NT_HEADERS32*)(b + dos->e_lfanew);
    IMAGE_DATA_DIRECTORY dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dd.VirtualAddress) return;
    IMAGE_IMPORT_DESCRIPTOR* imp = (IMAGE_IMPORT_DESCRIPTOR*)(b + dd.VirtualAddress);
    for (; imp->Name; imp++) {
        const char* dll = (const char*)(b + imp->Name);
        if (_stricmp(dll, "winmm.dll")) continue;
        uint32_t* iat = (uint32_t*)(b + imp->FirstThunk);
        uint32_t* ilt = (uint32_t*)(b + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        for (int k = 0; ilt[k]; k++) {
            const char* nm = (ilt[k] & 0x80000000u) ? NULL : (const char*)(b + ilt[k] + 2);
            if (nm && (!strcmp(nm, "waveOutWrite") || !strcmp(nm, "waveOutOpen") ||
                       !strcmp(nm, "waveOutGetNumDevs"))) {
                if (iat[k] == (uint32_t)(uintptr_t)hook_waveOutWrite ||
                    iat[k] == (uint32_t)(uintptr_t)hook_waveOutOpen ||
                    iat[k] == (uint32_t)(uintptr_t)hook_waveOutGetNumDevs) continue;  /* already */
                DWORD old;
                VirtualProtect(&iat[k], 4, PAGE_READWRITE, &old);
                if (!strcmp(nm, "waveOutWrite")) {
                    if (!g_real_woutwrite)
                        g_real_woutwrite = (woutwrite_t)GetProcAddress(GetModuleHandleA("winmm.dll"), "waveOutWrite");
                    iat[k] = (uint32_t)(uintptr_t)hook_waveOutWrite;
                } else if (!strcmp(nm, "waveOutOpen")) {
                    if (!g_real_woutopen) g_real_woutopen = (woutopen_t)(uintptr_t)iat[k];
                    iat[k] = (uint32_t)(uintptr_t)hook_waveOutOpen;
                } else {
                    if (!g_real_woutnum)
                        g_real_woutnum = (woutnum_t)GetProcAddress(GetModuleHandleA("winmm.dll"), "waveOutGetNumDevs");
                    iat[k] = (uint32_t)(uintptr_t)hook_waveOutGetNumDevs;
                }
                VirtualProtect(&iat[k], 4, old, &old);
                fprintf(stderr, "[host] %s!%s hooked (audio probe)\n", label, nm);
            }
        }
    }
}

/* The providers (mssfast.dll, mssds3ds.dll, ...) import winmm themselves -- the
 * output calls come from whichever .M3D is active, not from mss32. Patch every
 * module that touches winmm. */
static void patch_mss32_waveout(void) {
    /* Idempotent (per-slot guard): call again after the providers load. */
    patch_one_winmm_iat(GetModuleHandleA("mss32.dll"), "mss32");
    const char* mods[] = { "mssfast.dll", "mssds3ds.dll", "mssds3dh.dll", "msseax.dll",
                           "mssa3d.dll", "mssrsx.dll", NULL };
    for (int i = 0; mods[i]; i++)
        patch_one_winmm_iat(GetModuleHandleA(mods[i]), mods[i]);
}

static void shim_AIL_waveOutOpen(void) {
    uint32_t a1 = MEM32(g_esp + 4), a2 = MEM32(g_esp + 8), a3 = MEM32(g_esp + 12), a4 = MEM32(g_esp + 16);
    /* arg4 is the WAVEFORMATEX pointer. The game passes NULL at some init
     * paths; the real open then has no format (mss32 dies, the engine
     * restarts and exits 127). A sane default -- 44.1 kHz, 16-bit stereo,
     * what the game's own "Sound16Bit" setting implies -- keeps the open
     * valid and gives the mixer a real output format. */
    static unsigned char fmt[18];
    if (!a4) {
        fmt[0] = 1; fmt[1] = 0;            /* WAVE_FORMAT_PCM */
        fmt[2] = 2; fmt[3] = 0;            /* channels */
        fmt[4] = 0x44; fmt[5] = 0xAC; fmt[6] = 0; fmt[7] = 0;   /* 44100 */
        fmt[8] = 0x10; fmt[9] = 0xB1; fmt[10] = 0x02; fmt[11] = 0; /* avg bytes/sec */
        fmt[12] = 4; fmt[13] = 0;          /* block align */
        fmt[14] = 16; fmt[15] = 0;         /* bits */
        fmt[16] = 0; fmt[17] = 0;
        a4 = (uint32_t)(uintptr_t)fmt;
        fprintf(stderr, "[mss] _AIL_waveOutOpen: NULL format -> default 44.1kHz/16/stereo\n");
    }
    if (!g_real_wo) {
        HMODULE m = GetModuleHandleA("mss32.dll");
        g_real_wo = (ail_wo_t)(m ? GetProcAddress(m, "_AIL_waveOutOpen@16") : NULL);
    }
    g_eax = g_real_wo ? g_real_wo((void*)(uintptr_t)a1, (void*)(uintptr_t)a2, (void*)(uintptr_t)a3,
                                  (void*)(uintptr_t)a4) : 0;
    fprintf(stderr, "[mss] _AIL_waveOutOpen(%08X %08X %08X %08X) -> %08X\n", a1, a2, a3, a4, g_eax);
    if (!g_eax) host_open_3d_provider();   /* 0 = MMSYSERR_NOERROR: the driver exists now */
    patch_mss32_waveout();                 /* the last-link probe lives on the same path */
    g_esp += 4 + 4 * 4;
}
typedef unsigned (__stdcall* ail_eos_t)(void*, void*);
static ail_eos_t g_real_eos;
static void shim_AIL_register_EOS_callback(void) {
    uint32_t a1 = MEM32(g_esp + 4), a2 = MEM32(g_esp + 8);
    /* THE memory-corruption source: the game registers a lifted guest
     * function (0x0045B500) as the end-of-sample callback, and native Miles
     * then CALLS it as raw machine code -- no virtualization, registers in
     * the wrong state, every sample end stomps memory ("SUCK" bytes as
     * pointers, NULL writes, the window-event crashes). Register the address
     * with the ud2 callback trampoline first so native->guest calls dispatch
     * into the lift properly. */
    if (a2) {
        uint32_t cb = a2;
        native32_lift_in_native(&cb, 1);
    }
    if (!a2) {
        fprintf(stderr, "[mss] NULL EOS callback -> no-op stub\n");
        a2 = (uint32_t)(uintptr_t)stub_mss_eos;
    }
    if (!g_real_eos) {
        HMODULE m = GetModuleHandleA("mss32.dll");
        g_real_eos = (ail_eos_t)(m ? GetProcAddress(m, "_AIL_register_EOS_callback@8") : NULL);
    }
    g_eax = g_real_eos ? g_real_eos((void*)(uintptr_t)a1, (void*)(uintptr_t)a2) : 0;
    fprintf(stderr, "[mss] _AIL_register_EOS_callback(%08X, %08X) -> %08X\n", a1, a2, g_eax);
    g_esp += 4 + 4 * 2;
}

/* Provider enumeration logging: the game walks all 6 .M3D providers and then
 * never opens one -- without a provider Miles' processing chain (the +0x218
 * service proc) is never registered and there is no sound. The returned name
 * and handle say whether the walk sees usable providers at all. */
typedef unsigned (__stdcall* ail_enum3d_t)(void*, void*, void*, void*);
static ail_enum3d_t g_real_enum3d;
static void shim_AIL_enumerate_3D_providers(void) {
    uint32_t a1 = MEM32(g_esp + 4), a2 = MEM32(g_esp + 8), a3 = MEM32(g_esp + 12), a4 = MEM32(g_esp + 16);
    if (!g_real_enum3d) {
        HMODULE m = GetModuleHandleA("mss32.dll");
        g_real_enum3d = (ail_enum3d_t)(m ? GetProcAddress(m, "_AIL_enumerate_3D_providers@12") : NULL);
    }
    g_eax = g_real_enum3d ? g_real_enum3d((void*)(uintptr_t)a1, (void*)(uintptr_t)a2,
                                          (void*)(uintptr_t)a3, (void*)(uintptr_t)a4) : 0;
    uint32_t dest = 0, namep = 0;
    if (a2 && !IsBadReadPtr((void*)(uintptr_t)a2, 4)) dest = MEM32(a2);
    if (a3 && !IsBadReadPtr((void*)(uintptr_t)a3, 4)) namep = MEM32(a3);
    char nm[64] = "<none>";
    if (namep && !IsBadReadPtr((void*)(uintptr_t)namep, 60)) {
        memcpy(nm, (void*)(uintptr_t)namep, 60);
        nm[63] = 0;
    }
    fprintf(stderr, "[mss] enumerate_3D_providers -> %u  handle=%08X name=\"%s\"\n",
            g_eax, dest, nm);
    g_esp += 4 + 4 * 3;
}

static void shim_DirectPlayCreate(void) {
    fprintf(stderr, "[dplay] DirectPlayCreate -> E_FAIL\n");
    g_eax = 0x80004005; g_esp += 4 + 4 * 3;
}
static void shim_DirectPlayEnumerateA(void) {
    fprintf(stderr, "[dplay] DirectPlayEnumerateA -> DP_OK (0 providers)\n");
    g_eax = 0; g_esp += 4 + 4 * 2;
}
static void shim_DirectPlayLobbyCreateA(void) {
    fprintf(stderr, "[dplay] DirectPlayLobbyCreateA -> E_FAIL\n");
    g_eax = 0x80004005; g_esp += 4 + 4 * 5;
}

static void shim_SetUnhandledExceptionFilter(void);
static native32_shim_t g_shims[] = {
    { "DirectDrawCreate", shim_DirectDrawCreate },
    { "_AIL_startup@0", shim_AIL_startup },
    { "_AIL_shutdown@0", shim_AIL_shutdown },
    { "LoadLibraryA", shim_LoadLibraryA },
    { "FreeLibrary", shim_FreeLibrary },
    { "GetProcAddress", shim_GetProcAddress },
    { "GetModuleHandleA", shim_GetModuleHandleA },
    { "GetModuleFileNameA", shim_GetModuleFileNameA },
    { "GetCommandLineA", shim_GetCommandLineA },
    { "MessageBoxA", shim_MessageBoxA },
    { "SetUnhandledExceptionFilter", shim_SetUnhandledExceptionFilter },
    { "DPLAYX.dll#1", shim_DirectPlayCreate },
    { "DPLAYX.dll#2", shim_DirectPlayEnumerateA },
    { "DPLAYX.dll#4", shim_DirectPlayLobbyCreateA },
    { "_AIL_waveOutOpen@16", shim_AIL_waveOutOpen },
    { "_AIL_register_EOS_callback@8", shim_AIL_register_EOS_callback },
    AIL_SHIMS
};

/* ---- diagnostics ---------------------------------------------------------- */


void recomp_not_lifted(uint32_t va) {
    fprintf(stderr, "\n[not-lifted] sub_%08X  (called from 0x%08X)\n", va, g_cur_func);
    recomp_dump_trace("not-lifted");
    native32_dump_icalls(8);
    fflush(stderr);
    TerminateProcess(GetCurrentProcess(), 2);
}

static const char* module_of(uint32_t va) {
    for (int i = 0; i < NMODULES; i++) {
        if (va < g_modules[i].base || !native32_in_guest(g_modules[i].base)) continue;
        if (va < g_modules[i].base + nt_of(g_modules[i].base)->OptionalHeader.SizeOfImage)
            return g_modules[i].name;
    }
    return "";
}

static char g_crash_buf[4096];
static int g_crash_len;
static void crash_emit(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnprintf(g_crash_buf + g_crash_len, sizeof g_crash_buf - 1 - g_crash_len, fmt, ap);
    va_end(ap);
    if (n > 0) g_crash_len += n;
}

static LONG crash_report(EXCEPTION_POINTERS* ep);
static LONG CALLBACK crash(EXCEPTION_POINTERS* ep) {
    EXCEPTION_RECORD* r = ep->ExceptionRecord;
    if ((r->ExceptionCode & 0xF0000000u) != 0xC0000000u) return EXCEPTION_CONTINUE_SEARCH;
    /* A native call to a NULL callback (execute of 0): mss32's timer thread
     * calls [esi+0x118] (its per-sample service proc) on samples the game
     * allocated but never AIL_init_sample'd -- the field stays NULL. The call
     * site (mss32, `FF 96 18 01 00 00` = call [esi+0x118]) is stdcall with 5
     * args and ignores the result, so a NULL means "no processing": return 0
     * from a no-op instead of dying. Only this exact call site is excused. */
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2 &&
        r->ExceptionInformation[0] == 8 /* execute */ && r->ExceptionInformation[1] == 0) {
        CONTEXT* c = ep->ContextRecord;
        uint32_t ra = c->Esp ? *(uint32_t*)(uintptr_t)c->Esp : 0;
        HMODULE m = GetModuleHandleA("mss32.dll");
        /* Known NULL-callback call sites in mss32: call [esi+disp32] (FF 96),
         * each with its own stdcall cleanup (calibrated empirically: +0x118 =
         * 5 args, +0x218 = 12 args; a wrong pop shows up as stack drift
         * elsewhere in mss32). Both sites ignore the return value. */
        static const struct { uint32_t disp; int callee_pops; } sites[] = {
            { 0x118, 20 }, { 0x218, 48 }, { 0x258, 20 },
        };
        if (m && ra >= (uint32_t)(uintptr_t)m && ra < (uint32_t)(uintptr_t)m + 0x100000 && ra >= 6 &&
            !IsBadReadPtr((void*)(uintptr_t)(ra - 6), 6)) {   /* a garbage ra must not re-fault here */
            const unsigned char* p = (const unsigned char*)(uintptr_t)(ra - 6);
            for (int i = 0; i < (int)(sizeof sites / sizeof sites[0]); i++) {
                unsigned char want[6] = { 0xFF, 0x96, 0, 0, 0, 0 };
                memcpy(want + 2, &sites[i].disp, 4);
                if (memcmp(p, want, 6) == 0) {
                    fprintf(stderr, "[host] NULL mss32 callback [esi+0x%X] (%p+0x%X): no-op\n",
                            sites[i].disp, (void*)(uintptr_t)m, (unsigned)(ra - (uint32_t)(uintptr_t)m));
                    uint32_t obj = c->Esi;
                    __try {
                        const uint32_t* o = (const uint32_t*)(uintptr_t)obj;
                        fprintf(stderr, "[host]   object %08X:", obj);
                        for (int j = 0; j < 10; j++) fprintf(stderr, " %08X", o[j]);
                        fprintf(stderr, "\n");
                    } __except (EXCEPTION_EXECUTE_HANDLER) {
                        fprintf(stderr, "[host]   object %08X: <unreadable>\n", obj);
                    }
                    c->Eip = ra;
                    c->Esp += 4 + sites[i].callee_pops;
                    c->Eax = 0;
                    return EXCEPTION_CONTINUE_EXECUTION;
                }
            }
            fprintf(stderr, "[host] UNKNOWN mss32 NULL-callback site %p+0x%X, call bytes "
                            "%02X %02X %02X %02X %02X %02X\n", (void*)(uintptr_t)m,
                    (unsigned)(ra - (uint32_t)(uintptr_t)m), p[0], p[1], p[2], p[3], p[4], p[5]);
        }
    }
    /* A fault inside a native DLL (a sound or GPU driver, DirectSound, a
     * kernel32 probe such as IsBadReadPtr) is first-chance: this vectored
     * handler sees it before the DLL's own __try does, and most are handled
     * there. Treating them as fatal killed the game for exceptions Windows
     * would have absorbed. Leave them to their handlers; one nobody handles
     * reaches crash_unhandled (the process's unhandled-exception filter). */
    if (!(r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2 &&
          r->ExceptionInformation[0] == 8)) {
        HMODULE fm = NULL;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCSTR)r->ExceptionAddress, &fm) && fm && fm != GetModuleHandleA(NULL)) {
            static volatile LONG nlog;
            if (InterlockedIncrement(&nlog) <= 20) {
                char mod[MAX_PATH] = "?";
                GetModuleFileNameA(fm, mod, sizeof mod);
                const char* sl = strrchr(mod, '\\');
                char buf[400];
                int n = _snprintf(buf, sizeof buf, "[host] first-chance 0x%08lX in %s+0x%X (thread %lu, t=%lu): left to its handler\n",
                                  r->ExceptionCode, sl ? sl + 1 : mod,
                                  (unsigned)((uintptr_t)r->ExceptionAddress - (uintptr_t)fm), GetCurrentThreadId(),
                                  GetTickCount());
                DWORD w;
                if (n > 0) WriteFile(GetStdHandle(STD_ERROR_HANDLE), buf, (DWORD)n, &w, NULL);
            }
            return EXCEPTION_CONTINUE_SEARCH;
        }
    }
    return crash_report(ep);
}

/* The report and the end of the process: a fault in lifted code (the host
 * image), an execute fault anywhere, or whatever no handler took. */
static LONG crash_report(EXCEPTION_POINTERS* ep) {
    static volatile LONG once;
    EXCEPTION_RECORD* r = ep->ExceptionRecord;
    if (InterlockedExchange(&once, 1)) {
        /* Another thread's report is in flight: let it finish (it ends the
         * process) rather than cutting it off -- the first fault is the one
         * that matters. Say so, then wait. */
        char buf[160];
        int n = _snprintf(buf, sizeof buf, "\n[crash] SECOND fault 0x%08lX at %p while reporting; terminating\n",
                          r->ExceptionCode, r->ExceptionAddress);
        DWORD w;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), buf, n > 0 ? (DWORD)n : 0, &w, NULL);
        HANDLE f2 = CreateFileA("shogo_crash.log", GENERIC_WRITE, FILE_SHARE_READ, NULL,
                                OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f2 != INVALID_HANDLE_VALUE) {
            SetFilePointer(f2, 0, NULL, FILE_END);
            WriteFile(f2, buf, n > 0 ? (DWORD)n : 0, &w, NULL);
            CloseHandle(f2);
        }
        Sleep(15000);                     /* the first report ends the process well before */
        TerminateProcess(GetCurrentProcess(), 3);
    }
    crash_emit("\n=== fault 0x%08lX at 0x%p, thread %lu, t=%lu ===\n", r->ExceptionCode, r->ExceptionAddress,
               GetCurrentThreadId(), GetTickCount());
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2) {
        ULONG_PTR op = r->ExceptionInformation[0];
        uint32_t at = (uint32_t)r->ExceptionInformation[1];
        crash_emit("  %s of 0x%08X %s\n", op == 0 ? "read" : op == 1 ? "write" : "execute", at, module_of(at));
    }
    crash_emit("  in lifted sub_%08X (%s), last native call %s\n", g_cur_func, module_of(g_cur_func),
               g_cur_import);
    {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery(r->ExceptionAddress, &mbi, sizeof mbi))
            crash_emit("  fault region: base %p size 0x%X type 0x%X protect 0x%X\n", mbi.AllocationBase,
                       (unsigned)mbi.RegionSize, (unsigned)mbi.Type, (unsigned)mbi.Protect);
    }
    {
        /* The native side of the story: who jumped to NULL / into the wild.
         * dbghelp in a fault handler can be fragile, but this path ends in
         * TerminateProcess anyway. */
        HANDLE proc = GetCurrentProcess(), thr = GetCurrentThread();
        STACKFRAME64 sf;
        CONTEXT ctx = *ep->ContextRecord;
        memset(&sf, 0, sizeof sf);
        /* The fault is AT a bad target (execute of 0): [esp] holds the return
         * address of the code that jumped there, and address 0 has no unwind
         * info -- seed the walk with that return address instead. */
        DWORD ra = ctx.Esp ? *(DWORD*)(uintptr_t)ctx.Esp : 0;
        sf.AddrPC.Offset = ra ? ra : ctx.Eip;
        sf.AddrPC.Mode = AddrModeFlat;
        sf.AddrFrame.Offset = ctx.Ebp; sf.AddrFrame.Mode = AddrModeFlat;
        sf.AddrStack.Offset = ctx.Esp + 4; sf.AddrStack.Mode = AddrModeFlat;
        SymSetOptions(SymGetOptions() | SYMOPT_LOAD_LINES);
        SymInitialize(proc, NULL, TRUE);
        __try {
        {
            DWORD64 rb = ra ? SymGetModuleBase64(proc, ra) : 0;
            char rmod[MAX_PATH] = "?";
            if (rb) GetModuleFileNameA((HMODULE)(uintptr_t)rb, rmod, sizeof rmod);
            const char* rslash = strrchr(rmod, '\\');
            crash_emit("  faulting jump returns to %p  %s+0x%X\n", (void*)(uintptr_t)ra,
                       rslash ? rslash + 1 : rmod, (unsigned)(ra - rb));
        }
        {
            /* The faulting instruction's lifted function, from the pdb. */
            char sym[256] = "";
            DWORD64 disp = 0;
            SYMBOL_INFO* si = (SYMBOL_INFO*)sym;
            si->SizeOfStruct = sizeof(SYMBOL_INFO);
            si->MaxNameLen = sizeof(sym) - sizeof(SYMBOL_INFO);
            if (SymFromAddr(proc, r->ExceptionAddress, &disp, si))
                crash_emit("  faulting instruction in %s+0x%X\n", si->Name, (unsigned)disp);
            /* ...and its generated C line, whose comment names the original
             * x86 instruction (the guest address). */
            IMAGEHLP_LINE64 ln;
            DWORD ld = 0;
            memset(&ln, 0, sizeof ln);
            ln.SizeOfStruct = sizeof ln;
            if (SymGetLineFromAddr64(proc, (DWORD64)(uintptr_t)r->ExceptionAddress, &ld, &ln)) {
                crash_emit("  at %s:%lu\n", ln.FileName, ln.LineNumber);
                FILE* src = fopen(ln.FileName, "r");
                char line[512];
                for (DWORD k = 1; src && fgets(line, sizeof line, src); k++)
                    if (k + 2 >= ln.LineNumber && k <= ln.LineNumber + 1)
                        crash_emit("    %s%5lu: %s", k == ln.LineNumber ? ">" : " ", k, line);
                    else if (k > ln.LineNumber + 1) break;
                if (src) fclose(src);
            }
        }
        crash_emit("  native stack:\n");
        for (int i = 0; i < 14; i++) {
            if (!StackWalk64(IMAGE_FILE_MACHINE_I386, proc, thr, &sf, &ctx, NULL,
                             SymFunctionTableAccess64, SymGetModuleBase64, NULL))
                break;
            if (!sf.AddrPC.Offset) break;
            DWORD64 base = SymGetModuleBase64(proc, sf.AddrPC.Offset);
            char mod[MAX_PATH] = "?";
            if (base) GetModuleFileNameA((HMODULE)(uintptr_t)base, mod, sizeof mod);
            const char* slash = strrchr(mod, '\\');
            char sname[128] = "";
            DWORD64 sd = 0;
            SYMBOL_INFO* si2 = (SYMBOL_INFO*)sname;
            si2->SizeOfStruct = sizeof(SYMBOL_INFO);
            si2->MaxNameLen = sizeof(sname) - sizeof(SYMBOL_INFO);
            if (SymFromAddr(proc, sf.AddrPC.Offset, &sd, si2))
                crash_emit("    %p  %s+0x%X\n", (void*)(uintptr_t)sf.AddrPC.Offset, si2->Name,
                           (unsigned)sd);
            else
                crash_emit("    %p  %s+0x%X\n", (void*)(uintptr_t)sf.AddrPC.Offset,
                           slash ? slash + 1 : mod, (unsigned)(sf.AddrPC.Offset - base));
        }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            crash_emit("  (native stack walk faulted; the rest of the report stands)\n");
        }
    }
    crash_emit("  eax=%08X ecx=%08X edx=%08X ebx=%08X esp=%08X ebp=%08X esi=%08X edi=%08X\n",
               g_eax, g_ecx, g_edx, g_ebx, g_esp, g_ebp, g_esi, g_edi);
    crash_emit("last indirect calls (newest first):\n");
    for (int i = 1; i <= 12 && i <= (int)g_icall_trace_idx; i++) {
        uint32_t k = (g_icall_trace_idx - i) & (ICALL_TRACE_SIZE - 1);
        const char* nm = native32_name(g_icall_trace[k]);
        if (!nm) nm = native32_shim_name_by_va(g_icall_trace[k]);
        crash_emit("  0x%08X  from 0x%08X  %s%s\n", g_icall_trace[k], g_icall_from[k], nm ? nm : "",
                   nm ? "" : module_of(g_icall_trace[k]));
        if (!nm) {
            MEMORY_BASIC_INFORMATION mbi;
            if (VirtualQuery((void*)(uintptr_t)g_icall_trace[k], &mbi, sizeof mbi))
                crash_emit("      region: base %p size 0x%X type 0x%X\n", mbi.AllocationBase,
                           (unsigned)mbi.RegionSize, (unsigned)mbi.Type);
        }
    }
    DWORD w;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), g_crash_buf, (DWORD)g_crash_len, &w, NULL);
    /* Also to a file: the console window dies with the process and takes the
     * report with it. */
    HANDLE f = CreateFileA("shogo_crash.log", GENERIC_WRITE, FILE_SHARE_READ, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        WriteFile(f, g_crash_buf, (DWORD)g_crash_len, &w, NULL);
        CloseHandle(f);
    }
    recomp_trace_flush();
    TerminateProcess(GetCurrentProcess(), 3);
    return EXCEPTION_CONTINUE_SEARCH;
}

/* ---- --shot S FILE: the game window, from the screen, as a .bmp ----------- */
static DWORD g_shot_s[8];
static char g_shot_file[8][MAX_PATH];
static int g_shots;

static BOOL CALLBACK find_window(HWND w, LPARAM out) {
    DWORD pid;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(w)) { *(HWND*)out = w; return FALSE; }
    return TRUE;
}

/* d3d.ren's surfaces (IDirectDrawSurface4s it keeps at these VAs), locked
 * and read as 16-bit RGB: a GDI copy of the screen is black. The primary
 * holds the finished frame (windowed, its part under the client area); the
 * back buffer is the fallback, and may be caught mid-frame. */
#define D3D_BACK_SURFACE    0x10145AC0u
#define D3D_PRIMARY_SURFACE 0x10145AC4u
static int shot_surface(const char* file, uint32_t slot, RECT* rc) {
    void** surf = (void**)(uintptr_t)MEM32(slot);
    if (!native32_in_guest(slot) || !surf) return 0;
    typedef HRESULT (WINAPI *lock_t)(void*, RECT*, void*, DWORD, HANDLE);
    typedef HRESULT (WINAPI *unlock_t)(void*, RECT*);
    void** vt = *(void***)surf;
    uint8_t d[0x7C] = { 0 };
    *(DWORD*)d = sizeof d;
    if (((lock_t)vt[25])(surf, rc, d, 1 /* DDLOCK_WAIT */, NULL)) return 0;
    int w = rc ? rc->right - rc->left : *(int*)(d + 0x0C), h = rc ? rc->bottom - rc->top : *(int*)(d + 0x08);
    int pitch = *(int*)(d + 0x10);
    uint32_t bits = *(uint32_t*)(d + 0x54), rmask = *(uint32_t*)(d + 0x58);
    const uint8_t* src = *(const uint8_t**)(d + 0x24);
    DWORD stride = (w * 3 + 3) & ~3u;
    uint8_t* out = (uint8_t*)calloc(stride, h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t* o = out + (h - 1 - y) * stride + x * 3;
            if (bits == 16) {
                uint16_t p = ((const uint16_t*)(src + y * pitch))[x];
                int r5 = rmask == 0x7C00 ? (p >> 10) & 31 : p >> 11;
                int g = rmask == 0x7C00 ? ((p >> 5) & 31) << 3 : ((p >> 5) & 63) << 2;
                o[0] = (uint8_t)((p & 31) << 3); o[1] = (uint8_t)g; o[2] = (uint8_t)(r5 << 3);
            } else {
                memcpy(o, src + y * pitch + x * 4, 3);
            }
        }
    ((unlock_t)vt[32])(surf, rc);
    BITMAPINFOHEADER bh = { sizeof bh, w, h, 1, 24, BI_RGB };
    BITMAPFILEHEADER fh = { 0x4D42, sizeof fh + sizeof bh + stride * h, 0, 0, sizeof fh + sizeof bh };
    FILE* f = fopen(file, "wb");
    if (f) {
        fwrite(&fh, sizeof fh, 1, f);
        fwrite(&bh, sizeof bh, 1, f);
        fwrite(out, stride * h, 1, f);
        fclose(f);
        printf("[shot] %s %dx%d %ubpp -> %s\n", rc ? "screen" : "back buffer", w, h, bits, file);
    }
    free(out);
    return 1;
}

static void shot(const char* file) {
    HWND w = NULL;
    RECT rc;
    EnumWindows(find_window, (LPARAM)&w);
    if (!w || !GetClientRect(w, &rc)) { printf("[shot] no window\n"); return; }
    POINT o = { 0, 0 };
    ClientToScreen(w, &o);
    RECT on_screen = { o.x, o.y, o.x + rc.right, o.y + rc.bottom };
    if (shot_surface(file, D3D_PRIMARY_SURFACE, &on_screen) || shot_surface(file, D3D_BACK_SURFACE, NULL))
        return;
    int cw = rc.right, ch = rc.bottom;
    HDC scr = GetDC(NULL), mem = CreateCompatibleDC(scr);
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), cw, ch, 1, 24, BI_RGB } };
    void* bits;
    HBITMAP bmp = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    SelectObject(mem, bmp);
    /* From the screen, the window brought to the front first: DirectDraw's
     * primary-surface blits are on the screen, not in the window's DC. */
    SetForegroundWindow(w);
    BringWindowToTop(w);
    Sleep(300);
    BitBlt(mem, 0, 0, cw, ch, scr, o.x, o.y, SRCCOPY);
    GdiFlush();
    DWORD stride = (cw * 3 + 3) & ~3u, size = stride * ch;
    BITMAPFILEHEADER fh = { 0x4D42, sizeof fh + sizeof bi.bmiHeader + size, 0, 0, sizeof fh + sizeof bi.bmiHeader };
    FILE* f = fopen(file, "wb");
    if (f) {
        fwrite(&fh, sizeof fh, 1, f);
        fwrite(&bi.bmiHeader, sizeof bi.bmiHeader, 1, f);
        fwrite(bits, size, 1, f);
        fclose(f);
        printf("[shot] %dx%d -> %s\n", cw, ch, file);
    }
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, scr);
}

/* A due shot is taken in d3d.ren's present (the engine calls it through
 * the renderer's function table, so it is an indirect call the host can
 * wrap): right after it the back buffer holds the whole frame, where a
 * shot taken at any other moment catches it half drawn (no menu text). */
#define D3D_PRESENT 0x10116A50u
void sub_10116A50(void);
static volatile LONG g_shot_due = -1;
/* D3DDP_DONOTCLIP off. d3d.ren asks Direct3D not to clip most of what it
 * draws (it clips itself, and 1998's hardware had a guard band). The RGB
 * rasteriser's span code then reads and writes past the surface for a
 * triangle that reaches outside it (wild reads and heap corruption inside
 * DrawIndexedPrimitive). So the device's DrawPrimitive and
 * DrawIndexedPrimitive go through these, which clear the flag, by giving
 * the device object a copy of its vtable. */
#define D3D_DEVICE3 0x101461F8u
#define D3DDP_DONOTCLIP 4u
typedef HRESULT (WINAPI *dp_t)(void*, DWORD, DWORD, void*, DWORD, DWORD);
typedef HRESULT (WINAPI *dip_t)(void*, DWORD, DWORD, void*, DWORD, WORD*, DWORD, DWORD);
static void* g_dev_vt[64];
static dp_t g_real_dp;
static dip_t g_real_dip;
static HRESULT WINAPI clip_dp(void* d, DWORD t, DWORD fvf, void* v, DWORD n, DWORD f) {
    return g_real_dp(d, t, fvf, v, n, f & ~D3DDP_DONOTCLIP);
}
static HRESULT WINAPI clip_dip(void* d, DWORD t, DWORD fvf, void* v, DWORD n, WORD* ix, DWORD ni, DWORD f) {
    return g_real_dip(d, t, fvf, v, n, ix, ni, f & ~D3DDP_DONOTCLIP);
}
static void clip_device(void) {
    void*** dev = (void***)(uintptr_t)MEM32(D3D_DEVICE3);
    if (!dev || *dev == g_dev_vt) return;
    memcpy(g_dev_vt, *dev, sizeof g_dev_vt);   /* IDirect3DDevice3: 42 methods */
    g_real_dp = (dp_t)g_dev_vt[28];             /* 0x70 */
    g_real_dip = (dip_t)g_dev_vt[29];           /* 0x74 */
    g_dev_vt[28] = (void*)clip_dp;
    g_dev_vt[29] = (void*)clip_dip;
    *dev = g_dev_vt;
}

/* --fps: frames a second, every 5 s, from the renderer's present. */
static int g_fps;
static void fps_tick(void) {
    static DWORD t0, n;
    DWORD now = GetTickCount();
    if (!t0) t0 = now;
    n++;
    if (now - t0 >= 5000) {
        static d3d6_counts c0;
        d3d6_counts c = g_d3d6_counts;
        long f = c.frames - c0.frames ? c.frames - c0.frames : 1;
        printf("[fps] %.1f  (a frame: %ld draws, %ld triangles, %ld uploads, %ld 2D layers, %.1f ms in d3d6; %ld blits, %.1f ms)\n",
               n * 1000.0 / (now - t0), (c.draws - c0.draws) / f, (c.tris - c0.tris) / f,
               (c.uploads - c0.uploads) / f, (c.layers - c0.layers) / f, (c.us - c0.us) / 1000.0 / f,
               (c.blits - c0.blits) / f, (c.blit_us - c0.blit_us) / 1000.0 / f);
        c0 = c;
        t0 = now;
        n = 0;
    }
}

/* ---- the window: pcrecomp's presenter -------------------------------------
 * The engine's window goes to present_attach at the first frame: F10's menu,
 * F11 and Alt+Enter, its place and size and the ini. gpu3d (through d3d6)
 * draws into it at its size; under the presenter's procedure, ours tells d3d6
 * when the size changed. Headless, there is no window to show. */
present_hooks present_title = {
    .name = "Shogo: Mobile Armor Division", .section = "shogo", .shape_w = 16, .shape_h = 9,
};
static WNDPROC g_game_proc;
static HWND g_wnd;
static int g_headless;   /* --headless */
static LRESULT CALLBACK host_wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_SIZE && wp != SIZE_MINIMIZED) d3d6_resized();
    if (m == WM_ERASEBKGND) return 1;   /* the swap chain covers it */
    return CallWindowProcA(g_game_proc, h, m, wp, lp);
}
static void attach_window(void) {
    static int tried;
    if (tried || g_headless) return;
    HWND w = FindWindowA("LithTech", NULL);
    if (!w) return;
    tried = 1;
    g_wnd = w;
    g_d3d6.hwnd = w;
    RECT wa, r;   /* the first size: 16:9 at 85% of the work area (then the ini's) */
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0);
    int ch = (wa.bottom - wa.top) * 85 / 100;
    if (ch * 16 / 9 > (wa.right - wa.left) * 85 / 100) ch = (wa.right - wa.left) * 85 / 100 * 9 / 16;
    SetRect(&r, 0, 0, ch * 16 / 9, ch);
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    SetWindowLongA(w, GWL_STYLE, WS_OVERLAPPEDWINDOW | (GetWindowLongA(w, GWL_STYLE) & WS_VISIBLE));
    SetWindowPos(w, HWND_NOTOPMOST, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_FRAMECHANGED);
    g_game_proc = (WNDPROC)SetWindowLongPtrA(w, GWLP_WNDPROC, (LONG_PTR)host_wndproc);
    present_attach(w);
    g_gpu3d.vsync = g_present.vsync;
    GetClientRect(w, &r);
    printf("[host] the window: %dx%d (F10 settings, F11 fullscreen)\n", (int)r.right, (int)r.bottom);
}

/* The pad, as the keys of Shogo's default controls (autoexec.cfg's
 * rangebinds), pressed for real (SendInput: the engine reads DirectInput)
 * while the window is in front. Sticks are digital: past half, the key is
 * down. --no-pad turns it off. */
extern int present_pad_on;
static void pad_key(int sc, int down) {   /* a DIK code; 0x80 is an extended key */
    INPUT in;
    memset(&in, 0, sizeof in);
    in.type = INPUT_KEYBOARD;
    in.ki.wScan = (WORD)(sc & 0x7F);
    in.ki.dwFlags = KEYEVENTF_SCANCODE | (sc & 0x80 ? KEYEVENTF_EXTENDEDKEY : 0) | (down ? 0 : KEYEVENTF_KEYUP);
    SendInput(1, &in, sizeof in);
}
static void pad_tick(void) {
    static uint8_t held[256];
    uint8_t want[256] = { 0 };
    present_pad p;
    if (!g_wnd || !present_pad_on || !present_pad_read(&p)) memset(&p, 0, sizeof p);
    unsigned b = p.buttons;
    if (p.ly < -0.5f || b & PRESENT_PAD_UP) want[0xC8] = 1;      /* Forward: Up */
    if (p.ly > 0.5f || b & PRESENT_PAD_DOWN) want[0xD0] = 1;      /* Backward: Down */
    if (p.lx < -0.5f) want[0x33] = 1;                              /* StrafeLeft: , */
    if (p.lx > 0.5f) want[0x34] = 1;                               /* StrafeRight: . */
    if (p.rx < -0.4f || b & PRESENT_PAD_LEFT) want[0xCB] = 1;     /* Left */
    if (p.rx > 0.4f || b & PRESENT_PAD_RIGHT) want[0xCD] = 1;     /* Right */
    if (p.ry < -0.5f) want[0xC9] = 1;                              /* LookUp: PgUp */
    if (p.ry > 0.5f) want[0xD1] = 1;                               /* LookDown: PgDn */
    if (p.rt > 0.3f) want[0x1D] = 1;                               /* Fire: Ctrl */
    if (p.lt > 0.3f) want[0x2A] = 1;                               /* Speed: Shift */
    if (b & PRESENT_PAD_A) want[0x39] = want[0x1C] = 1;            /* Jump: Space; Enter in the menus */
    if (b & PRESENT_PAD_B) want[0x2E] = 1;                         /* Duck: C */
    if (b & PRESENT_PAD_X) want[0x2F] = 1;                         /* VehicleModeToggle: V */
    if (b & PRESENT_PAD_LB) want[0x1A] = 1;                        /* PrevWeapon: [ */
    if (b & PRESENT_PAD_RB) want[0x1B] = 1;                        /* NextWeapon: ] */
    if (b & PRESENT_PAD_START) want[0x01] = 1;                     /* Esc */
    if (b & PRESENT_PAD_BACK) want[0x0F] = 1;                      /* FragCount: Tab */
    for (int k = 0; k < 256; k++)
        if (want[k] != held[k]) pad_key(k, want[k]), held[k] = want[k];
}

/* SHOGO_OBJTAB=1: each frame, walk the client's object-ID table ([client
 * +0xB0], client = [0x48A8A0]; LithTech hash: +8 bucket count, buckets of
 * 0x18 at +0xC, list sentinel at bucket+0xC, links via +4, node at link+8,
 * data at node+0x10) and report the first frame an entry's data is 0 --
 * the state the world-unload crash at 0x0040FEA4 finds. Diagnostic only. */
static void objtab_check(void) {
    static int on = -1, reported;
    static uint32_t frames;
    if (on < 0) on = getenv("SHOGO_OBJTAB") != NULL;
    if (!on || reported > 20) return;
    frames++;
    uint32_t c = MEM32(0x48A8A0);
    if (!c) return;
    uint32_t t = MEM32(c + 0xB0);
    if (!t) return;
    uint32_t nb = MEM32(t + 8), n = 0, zero = 0;
    if (nb == 0 || nb > 4096) { printf("[objtab] frame %u: table %08X bad bucket count %u\n", frames, t, nb); reported++; return; }
    for (uint32_t i = 0; i < nb; i++) {
        uint32_t b = t + 0xC + i * 0x18, s = b + 0xC, l = MEM32(s + 4);
        for (int guard = 0; l != s && guard < 4096; guard++, l = MEM32(l + 4)) {
            if (l < 0x10000) { printf("[objtab] frame %u: bucket %u broken link %08X\n", frames, i, l); reported++; return; }
            uint32_t node = MEM32(l + 8);
            n++;
            if (!node || !MEM32(node + 0x10)) {
                zero++;
                if (reported < 20)
                    printf("[objtab] frame %u t=%lu: bucket %u link %08X node %08X id %04X data 0 (bucket ptr %08X, want %08X)\n",
                           frames, GetTickCount(), i, l, node, node ? MEM16(node + 0x16) : 0, node ? MEM32(node + 0xC) : 0, b);
                reported++;
            }
        }
    }
    if (frames % 600 == 0) printf("[objtab] frame %u: table %08X %u entries, %u empty\n", frames, t, n, zero);
}

static void objtab_selftest(void);
static void hook_present(void) {
    attach_window();
    if (getenv("SHOGO_OBJTAB_SELFTEST")) objtab_selftest();
    pad_tick();
#ifndef SHOGO_SERVER
    sub_10116A50();   /* d3d.ren's present: not in the server's module set */
#endif
    census_present();
    objtab_check();
    if (g_fps) fps_tick();
    LONG i = g_shot_due;
    if (g_d3d6.gpu) {
        /* the GPU picture, at its full size: the next one presented */
        if (i >= 0 && gpu3d_ready()) gpu3d_shot(g_shot_file[i]), InterlockedExchange(&g_shot_due, -1);
        return;
    }
    clip_device();
    if (i >= 0 && shot_surface(g_shot_file[i], D3D_BACK_SURFACE, NULL)) InterlockedExchange(&g_shot_due, -1);
}

/* Hor+. The shell sets each camera's field of view as fovX = 90 degrees and
 * fovY = fovX * height / width of the camera's rectangle (CSHELL
 * 0x1023891E), and the engine projects x by fovX alone and y by fovY alone
 * (--fov-ab: the four combinations of one moment). On a screen wider than
 * 4:3 that keeps the 90 degrees across and loses picture above and below
 * (Vert-). The engine's SetCameraFOV (ILTClient +0x2B8, cdecl: camera, fovX,
 * fovY) gets both widened by the screen's shape over 4:3 instead: fovY back
 * to what the 4:3 game had (a letterboxed cutscene camera's too), and fovX's
 * tangent by the same factor. --classic-fov skips it. */
#define SET_CAMERA_FOV 0x00409C50u
void sub_00409C50(void);
static int g_hor_plus = 1;
static float g_screen_aspect = 4.0f / 3.0f;   /* the engine's screen: --res */
static struct { uint32_t cam; float fx, fy; } g_cams[8];
static struct { uint32_t cam; float fx, fy; } g_fov_out[8];   /* what the rewrite last wrote */
static void hook_fov(void) {
    float* fx = (float*)(uintptr_t)(g_esp + 8);
    float* fy = (float*)(uintptr_t)(g_esp + 12);
    float a = g_screen_aspect;                 /* the screen's width / height */
    uint32_t cam = MEM32(g_esp + 4);
    for (int i = 0; i < 8; i++)                /* for --fov-ab: the game's own values */
        if (!g_cams[i].cam || g_cams[i].cam == cam) { g_cams[i].cam = cam, g_cams[i].fx = *fx, g_cams[i].fy = *fy; break; }
    float fx0 = *fx, fy0 = *fy;
    /* Idempotent by construction: the engine re-sets the camera from the
     * values this hook wrote (fresh objects per menu/ESC cycle), so any
     * "widen whatever arrives" scheme compounds (1.57 -> 1.85 -> 2.11 ->
     * ... -> pi, or wider and wider per ESC). The game's own fovX is always
     * the canonical 90 degrees (radians or degrees): widen ONLY that, and
     * pass every other value through untouched -- already-widened values
     * then stay exactly as they are. */
    int base_rad = fabsf(fx0 - 1.5707964f) < 0.02f && fy0 > 0.05f && fy0 < 3.2f;
    int base_deg = fabsf(fx0 - 90.f) < 1.5f && fy0 > 10.f && fy0 < 200.f;
    if (g_hor_plus && (base_rad || base_deg) && a > 4.0f / 3.0f + 0.01f) {
        float f = base_deg ? 0.0174532925f : 1.0f;   /* degrees -> radians */
        /* The engine mixes its own values with ours (base fx arrives with an
         * already-widened fy): a float we have ever written is ours -- never
         * widen it again, whatever it arrives with. */
        static float written[16];
        static int nw;
        int fx_ours = 0, fy_ours = 0;
        for (int i = 0; i < nw; i++) {
            if (written[i] == fx0) fx_ours = 1;
            if (written[i] == fy0) fy_ours = 1;
        }
        float out_fx = fx0, out_fy = fy0;
        if (!fx_ours) out_fx = 2.0f * atanf(tanf(fx0 * f * 0.5f) * a * 0.75f) / f;
        if (!fy_ours) out_fy = fy0 * a * 0.75f;
        *fx = out_fx;
        *fy = out_fy;
        if (nw < 14) {
            if (!fx_ours) written[nw++] = out_fx;
            if (!fy_ours) written[nw++] = out_fy;
        }
    }
    {
        static int n;
        if (n++ < 40) printf("[fov] camera %08X: %.4f %.4f -> %.4f %.4f\n", cam, fx0, fy0, *fx, *fy);
    }
#ifndef SHOGO_SERVER
    sub_00409C50();   /* Client.exe's SetCameraFOV: not in the server's module set */
#endif
}

/* --fov-ab S FILE: at S seconds the same moment four ways, the cameras'
 * fields set directly: FILE-<fovX>-<fovY>.bmp for fovX 90 or the Hor+ one and
 * fovY the game's own or the 4:3 one (how the projection was worked out). */
static DWORD g_fov_ab;
static char g_fov_ab_file[MAX_PATH];
static void fov_set(float fxk, int fy43) {
    for (int i = 0; i < 8 && g_cams[i].cam; i++) {
        float fx = g_cams[i].fx, fy = g_cams[i].fy, a = g_screen_aspect;
        float wide = 2.0f * atanf(tanf(fx * 0.5f) * a * 0.75f);
        *(float*)(uintptr_t)(g_cams[i].cam + 0x138) = fxk ? wide : fx;   /* where SetCameraFOV keeps them */
        *(float*)(uintptr_t)(g_cams[i].cam + 0x13C) = fy43 ? fy * a * 0.75f : fy;
    }
}
static DWORD WINAPI fov_ab(LPVOID unused) {
    char f[MAX_PATH + 32];
    (void)unused;
    Sleep(g_fov_ab * 1000);
    for (int k = 0; k < 4; k++) {
        fov_set((float)(k & 1), k >> 1);
        Sleep(300);
        _snprintf(f, sizeof f, "%s-%s-%s.bmp", g_fov_ab_file, k & 1 ? "xwide" : "x90", k >> 1 ? "y43" : "ygame");
        gpu3d_shot(f);
        Sleep(300);
    }
    fov_set(g_hor_plus ? 1.0f : 0.0f, g_hor_plus);
    return 0;
}

/* The client object manager's deleting destructor (vtable slot 0, reached by
 * `call [eax]` at 0x0040E3EC when a world is left: after a death, a restart,
 * a load). Its cleanup, sub_0040FDE0, walks the object-ID table ([this+0xB0],
 * the engine hash: buckets of 0x18 from +0xC, list sentinel at bucket+0xC,
 * next/prev at +0/+4, node at +8, data at +0x10) and pushes every entry's
 * object back onto the object pool -- through the entry's data pointer with
 * no NULL check (0x0040FEA4). Now and then (2 of ~12 mission runs) one entry
 * holds no object and the whole game died there. Entries without an object
 * have nothing to give back: unlink them first, say so, and let the original
 * run. Whatever leaves them empty is still to be found (SHOGO_OBJTAB=1 watches
 * the table every frame). */
#define OBJMGR_DTOR 0x0040FD40u
void sub_0040FD40(void);
static void objmgr_drop_empty(uint32_t self) {
    uint32_t t = MEM32(self + 0xB0);
    if (!t) return;
    uint32_t nb = MEM32(t + 8);
    if (nb == 0 || nb > 4096) return;
    for (uint32_t i = 0; i < nb; i++) {
        uint32_t b = t + 0xC + i * 0x18, s = b + 0xC;
        for (uint32_t l = MEM32(s), guard = 0; l != s && l >= 0x10000 && guard < 65536; guard++) {
            uint32_t next = MEM32(l), node = MEM32(l + 8);
            if (!node || !MEM32(node + 0x10)) {
                uint32_t prev = MEM32(l + 4);
                MEM32(prev) = next;
                MEM32(next + 4) = prev;
                MEM32(b + 8) = MEM32(b + 8) - 1;
                printf("[host] object table %08X: entry %08X (id %04X) has no object; dropped before the world unload\n",
                       t, l, node ? MEM16(node + 0x16) : 0xFFFF);
            }
            l = next;
        }
    }
}
/* SHOGO_OBJTAB_SELFTEST=1: on the first frame, a table made by the engine's
 * own hash code (create 0x0041D3A0, insert 0x0041D6B0, set 0x0041D910), with
 * one entry left without an object, goes through objmgr_drop_empty and is
 * then walked by the engine's own iterator (0x0041D920 / 0x0041D970 /
 * 0x0041D900) as sub_0040FDE0 walks it. Prints PASS / FAIL and exits. */
static void objtab_selftest(void) {
    static uint32_t fake_self[0x40];
    static uint16_t keys[8];
    uint32_t a[3], self = (uint32_t)(uintptr_t)fake_self, entries = 0, empty = 0;
    a[0] = 0x64, a[1] = 0;
    native32_call_guest(0x0041D3A0u, 2, a);
    uint32_t t = g_eax;
    fake_self[0xB0 / 4] = t;
    for (int k = 0; k < 6; k++) {
        keys[k] = (uint16_t)(0x100 + k * 37);
        a[0] = t, a[1] = (uint32_t)(uintptr_t)&keys[k], a[2] = 2;
        native32_call_guest(0x0041D6B0u, 3, a);
        uint32_t node = g_eax;
        if (k != 3) { a[0] = node, a[1] = 0x1000 + k; native32_call_guest(0x0041D910u, 2, a); }
    }
    objmgr_drop_empty(self);
    a[0] = t;
    native32_call_guest(0x0041D920u, 1, a);
    static uint32_t it;
    it = g_eax;
    while (it) {
        a[0] = (uint32_t)(uintptr_t)&it;
        native32_call_guest(0x0041D970u, 1, a);
        if (!g_eax) break;
        a[0] = g_eax;
        native32_call_guest(0x0041D900u, 1, a);
        entries++;
        if (!g_eax) empty++;
    }
    printf("[selftest] object table: %u entries walked, %u without an object -> %s\n", entries, empty,
           entries == 5 && empty == 0 ? "PASS" : "FAIL");
    fflush(stdout);
    ExitProcess(entries == 5 && empty == 0 ? 0 : 1);
}

static void hook_objmgr_dtor(void) {
    printf("[host] client object manager %08X: world unload\n", g_ecx);
    if (getenv("SHOGO_OBJTAB_INJECT")) {   /* test: one entry made empty, as the crash found it */
        uint32_t t = MEM32(g_ecx + 0xB0), nb = t ? MEM32(t + 8) : 0;
        for (uint32_t i = 0; i < nb && i < 4096; i++) {
            uint32_t s = t + 0xC + i * 0x18 + 0xC, l = MEM32(s);
            if (l != s) { printf("[host] test: entry %08X emptied\n", l); MEM32(MEM32(l + 8) + 0x10) = 0; break; }
        }
    }
    objmgr_drop_empty(g_ecx);
    sub_0040FD40();
}

/* d3d.ren keeps three vertex arrays at 0x10145338..0x10145340 (plus 0x10145308
 * and 0x10145348) sized by the model's vertex count, regrown by sub_10109F30
 * only when the count exceeds the size remembered at 0x10145304. Its buffer
 * teardown (sub_1010C6C0) frees them and NULLs the pointers, its init
 * (sub_1010C7C0) zeroes every other remembered size -- but neither touches
 * 0x10145304. After a renderer restart (minimizing the window does one) the
 * arrays are never regrown and the first model drawn writes through NULL at
 * 0x1010BFDC: the "crash after minimizing". A bug of the original renderer;
 * the size is forgotten along with the arrays here. */
#define D3D_BUFFERS_FREE 0x1010C6C0u
#define D3D_BUFFERS_INIT 0x1010C7C0u
void sub_1010C6C0(void);
void sub_1010C7C0(void);
static void hook_d3d_buffers_free(void) {
    static int n;
    if (n++ < 8) printf("[host] d3d.ren buffers freed: their size forgotten too\n");
    sub_1010C6C0();
    MEM32(0x10145304) = 0;
}
static void hook_d3d_buffers_init(void) {
    MEM32(0x10145304) = 0;
    sub_1010C7C0();
}

recomp_func_t recomp_lookup_manual(uint32_t va) {
#ifndef SHOGO_SERVER
    if (va == OBJMGR_DTOR) return hook_objmgr_dtor;
    if (va == D3D_BUFFERS_FREE) return hook_d3d_buffers_free;
    if (va == D3D_BUFFERS_INIT) return hook_d3d_buffers_init;
#endif
    return va == D3D_PRESENT ? hook_present : va == SET_CAMERA_FOV ? hook_fov : NULL;
}

static DWORD WINAPI shot_thread(LPVOID unused) {
    (void)unused;
    DWORD t0 = GetTickCount();
    for (int i = 0; i < g_shots; i++) {
        DWORD at = t0 + g_shot_s[i] * 1000, now = GetTickCount();
        if (at > now) Sleep(at - now);
        InterlockedExchange(&g_shot_due, i);
        for (int k = 0; k < 100 && g_shot_due >= 0; k++) Sleep(20);
        if (InterlockedExchange(&g_shot_due, -1) >= 0) shot(g_shot_file[i]);   /* no frame in 2 s */
    }
    return 0;
}

/* --key VK@S: a key press sent to the game window at S seconds (DirectInput
 * reads the real keyboard, so it goes in through SendInput). */
static struct { WORD vk; DWORD at; } g_keys[64];
/* How long a --key is held: across a few frames, since DirectInput is read
 * once a frame, and the software rasteriser draws three or four a second. */
static DWORD g_key_hold = 1000;
static int g_nkeys;

static DWORD WINAPI key_thread(LPVOID unused) {
    (void)unused;
    DWORD t0 = GetTickCount();
    for (int i = 0; i < g_nkeys; i++) {
        DWORD at = t0 + g_keys[i].at, now = GetTickCount();
        if (at > now) Sleep(at - now);
        HWND w = FindWindowA("LithTech", NULL);
        /* The engine's window is the one that reads WM_KEYDOWN, visible or
         * not; the any-visible-window search is only a fallback and on some
         * machines matches an unrelated overlay (UAC_InputIndicatorOverlayWnd)
         * first, which then ate every menu key. */
        if (!w) EnumWindows(find_window, (LPARAM)&w);
        if (g_headless) {
            /* The private desktop has no keyboard: DirectInput reads native32's
             * synthetic one, the menus a posted WM_KEYDOWN. */
            UINT sc = MapVirtualKeyA(g_keys[i].vk, 0);
            DWORD ext = (g_keys[i].vk >= VK_PRIOR && g_keys[i].vk <= VK_DOWN) || g_keys[i].vk == VK_INSERT ||
                        g_keys[i].vk == VK_DELETE;
            LPARAM lp = 1 | ((LPARAM)sc << 16) | (ext ? 1 << 24 : 0);
            if (i == 0 && w) {
                char cls[64] = "", title[64] = "";
                GetClassNameA(w, cls, sizeof cls);
                GetWindowTextA(w, title, sizeof title);
                printf("[key] to window %p class %s \"%s\"\n", (void*)w, cls, title);
            }
            native32_input_key((int)(sc | (ext ? 0x80 : 0)), 1);
            if (w) PostMessageA(w, WM_KEYDOWN, g_keys[i].vk, lp);
            Sleep(g_key_hold);
            native32_input_key((int)(sc | (ext ? 0x80 : 0)), 0);
            if (w) PostMessageA(w, WM_KEYUP, g_keys[i].vk, lp | 0xC0000000);
            printf("[key] 0x%02X at %lu ms (synthetic)\n", g_keys[i].vk, GetTickCount() - t0);
            continue;
        }
        if (w && GetForegroundWindow() != w) {
            /* Windows lets a background process take the foreground only
             * from inside the foreground thread's input queue. */
            DWORD fg = GetWindowThreadProcessId(GetForegroundWindow(), NULL), me = GetCurrentThreadId();
            AttachThreadInput(me, fg, TRUE);
            keybd_event(VK_MENU, 0, 0, 0);
            keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
            SetForegroundWindow(w);
            BringWindowToTop(w);
            AttachThreadInput(me, fg, FALSE);
            Sleep(200);
        }
        INPUT in[2] = { { INPUT_KEYBOARD }, { INPUT_KEYBOARD } };
        in[0].ki.wVk = in[1].ki.wVk = g_keys[i].vk;
        in[0].ki.wScan = in[1].ki.wScan = (WORD)MapVirtualKeyA(g_keys[i].vk, 0);
        /* the arrows, Insert..PageDown: their scancodes are extended ones */
        DWORD ext = (g_keys[i].vk >= VK_PRIOR && g_keys[i].vk <= VK_DOWN) ||
                    g_keys[i].vk == VK_INSERT || g_keys[i].vk == VK_DELETE ? KEYEVENTF_EXTENDEDKEY : 0;
        in[0].ki.dwFlags = KEYEVENTF_SCANCODE | ext;
        in[1].ki.dwFlags = KEYEVENTF_SCANCODE | ext | KEYEVENTF_KEYUP;
        /* Both ways in: the game's actions read DirectInput, its menus read
         * WM_KEYDOWN, which a window that is not in front never gets. */
        LPARAM lp = 1 | ((LPARAM)in[0].ki.wScan << 16) | (ext ? 1 << 24 : 0);
        SendInput(1, &in[0], sizeof(INPUT));
        if (w) PostMessageA(w, WM_KEYDOWN, g_keys[i].vk, lp);
        Sleep(g_key_hold);   /* held across a few frames: DirectInput is polled once a frame */
        SendInput(1, &in[1], sizeof(INPUT));
        if (w) PostMessageA(w, WM_KEYUP, g_keys[i].vk, lp | 0xC0000000);
        printf("[key] 0x%02X at %lu ms%s\n", g_keys[i].vk, GetTickCount() - t0,
               GetForegroundWindow() == w ? "" : " (the window is not in front)");
    }
    return 0;
}

/* --profile S: where the main thread's time goes, from S seconds for 5: its
 * instruction pointer sampled every tick (Sleep(1)) and named from the pdb
 * (DbgHelp), the top 30: a lifted sub_, the runtime, or a Windows DLL. */
static DWORD g_profile_at;
static HANDLE g_main_thread;
static DWORD WINAPI profile(LPVOID unused) {
    enum { N = 4096 };
    static char name[N][64];
    static uint32_t hits[N];
    int n = 0, total = 0;
    (void)unused;
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(GetCurrentProcess(), NULL, TRUE);
    Sleep(g_profile_at * 1000);
    for (DWORD t0 = GetTickCount(); GetTickCount() - t0 < 5000; Sleep(1), total++) {
        CONTEXT c;
        c.ContextFlags = CONTEXT_CONTROL;
        if (SuspendThread(g_main_thread) == (DWORD)-1) break;
        BOOL ok = GetThreadContext(g_main_thread, &c);
        ResumeThread(g_main_thread);
        if (!ok) continue;
        char buf[sizeof(SYMBOL_INFO) + 64], nm[64];
        SYMBOL_INFO* si = (SYMBOL_INFO*)buf;
        DWORD64 off;
        IMAGEHLP_MODULE64 mi;
        memset(buf, 0, sizeof buf);
        si->SizeOfStruct = sizeof(SYMBOL_INFO), si->MaxNameLen = 63;
        mi.SizeOfStruct = sizeof mi;
        if (SymFromAddr(GetCurrentProcess(), c.Eip, &off, si)) _snprintf(nm, sizeof nm, "%s", si->Name);
        else if (SymGetModuleInfo64(GetCurrentProcess(), c.Eip, &mi)) _snprintf(nm, sizeof nm, "%s!?", mi.ModuleName);
        else _snprintf(nm, sizeof nm, "%08lX", c.Eip);
        nm[63] = 0;
        int i;
        for (i = 0; i < n && strcmp(name[i], nm); i++) ;
        if (i == n && n < N) strcpy(name[n++], nm);
        if (i < N) hits[i]++;
    }
    for (int k = 0; k < 30; k++) {
        int b = -1;
        for (int i = 0; i < n; i++) if (hits[i] && (b < 0 || hits[i] > hits[b])) b = i;
        if (b < 0) break;
        printf("[profile] %5.1f%%  %s\n", hits[b] * 100.0 / total, name[b]);
        hits[b] = 0;
    }
    return 0;
}

/* --trace-at S: the native-call trace for one second from S seconds, so a
 * steady state can be read without tracing the whole start-up. */
static DWORD g_trace_at;
static DWORD WINAPI trace_window(LPVOID unused) {
    (void)unused;
    Sleep(g_trace_at * 1000);
    native32_trace_native = 1;
    Sleep(1000);
    native32_trace_native = 0;
    return 0;
}

/* Code Windows' own DLLs build in heap memory and run: Direct3D's RGB
 * rasteriser (d3dim700) jumps into HeapAlloc'd span code, which a 1998
 * process could execute and this /NXCOMPAT host cannot. An execute fault in
 * read-write private memory outside the guest makes that region executable
 * (the UT99 recomp does the same for Galaxy's mixers).
 * ponytail: per title; a native32 option once a third title needs it. */
static LONG WINAPI crash_unhandled(EXCEPTION_POINTERS* ep) { return crash_report(ep); }

/* The guest CRT installs its own unhandled-exception filter at startup: a
 * lifted (guest) address that native code cannot call, and it would replace
 * the host's report. Keep the host's; tell the guest there was none before. */
static void shim_SetUnhandledExceptionFilter(void) { g_eax = 0; g_esp += 4 + 4; }

static LONG CALLBACK heap_code(EXCEPTION_POINTERS* ep) {
    EXCEPTION_RECORD* r = ep->ExceptionRecord;
    MEMORY_BASIC_INFORMATION mbi;
    DWORD old;
    if (r->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || r->NumberParameters < 2 ||
        r->ExceptionInformation[0] != 8)
        return EXCEPTION_CONTINUE_SEARCH;
    void* at = (void*)r->ExceptionInformation[1];
    if (native32_in_guest((uint32_t)(uintptr_t)at) || !VirtualQuery(at, &mbi, sizeof mbi) ||
        mbi.Type != MEM_PRIVATE || mbi.State != MEM_COMMIT || mbi.Protect != PAGE_READWRITE ||
        !VirtualProtect(mbi.BaseAddress, mbi.RegionSize, PAGE_EXECUTE_READWRITE, &old))
        return EXCEPTION_CONTINUE_SEARCH;
    return EXCEPTION_CONTINUE_EXECUTION;
}

static DWORD WINAPI watchdog(LPVOID unused) {
    (void)unused;
    Sleep(g_watchdog_s * 1000);
    fprintf(stderr, "\n[watchdog] %lu s: in sub_%08X (%s), last native call %s, %u indirect calls\n",
            g_watchdog_s, g_cur_func, module_of(g_cur_func), g_cur_import, g_icall_count);
    native32_dump_icalls(8);
    census_report();
    recomp_trace_flush();
    fflush(stderr);
    TerminateProcess(GetCurrentProcess(), 4);
    return 0;
}

int main(int argc, char** argv) {
    const char* game = "game";
    char rebased[MAX_PATH] = "work\\rebased", tail[1024] = "";
    int run = 0;
    setvbuf(stderr, NULL, _IONBF, 0);
    setvbuf(stdout, NULL, _IONBF, 0);
    {
        int rc;
        for (int i = 1; i < argc; i++) g_headless |= !strcmp(argv[i], "--headless");
        /* --headless: on a desktop of its own that is never shown (a test VM,
         * an RDP session): no window reaches anyone's screen, and the picture
         * is drawn offscreen (--res). */
        if (g_headless && (rc = native32_headless()) >= 0) return rc;
    }
    int res_w = 0, res_h = 0;
    present_load_settings();   /* the ini beside the program; the command line wins */
    for (int i = 1; i < argc; i++) {
        int n = recomp_trace_arg(argc, argv, i);
        if (n) { i += n - 1; continue; }
        if (present_arg(argc, argv, &i)) continue;   /* --fullscreen, --windowed, --vsync 0|1, --no-pad */
        if (!strcmp(argv[i], "--run")) run = 1;
        else if (!strcmp(argv[i], "--headless")) ;
        else if (!strcmp(argv[i], "--classic")) g_d3d6.gpu = 0;
        else if (!strcmp(argv[i], "--classic-fov")) g_hor_plus = 0;
        else if (!strcmp(argv[i], "--d3d6-log")) g_d3d6.log = 1;
        else if (!strcmp(argv[i], "--fov-ab") && i + 2 < argc) {
            g_fov_ab = strtoul(argv[++i], NULL, 0);
            GetFullPathNameA(argv[++i], MAX_PATH, g_fov_ab_file, NULL);
        }
        else if (!strcmp(argv[i], "--res") && i + 1 < argc && sscanf(argv[++i], "%dx%d", &res_w, &res_h) == 2) ;
        else if (!strcmp(argv[i], "--msaa") && i + 1 < argc) g_gpu3d.msaa = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--census")) g_census = 1;
        else if (!strcmp(argv[i], "--census-frame") && i + 1 < argc) g_census = 1, g_census_frame_s = strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--fps")) g_fps = 1;
        else if (!strcmp(argv[i], "--game") && i + 1 < argc) game = argv[++i];
        else if (!strcmp(argv[i], "--rebased") && i + 1 < argc) strcpy_s(rebased, sizeof rebased, argv[++i]);
        else if (!strcmp(argv[i], "--watchdog") && i + 1 < argc) g_watchdog_s = strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--shot") && i + 2 < argc && g_shots < 8) {
            g_shot_s[g_shots] = strtoul(argv[++i], NULL, 0);
            GetFullPathNameA(argv[++i], MAX_PATH, g_shot_file[g_shots++], NULL);
        }
        else if (!strcmp(argv[i], "--key") && i + 1 < argc && g_nkeys < 64) {
            char* at = strchr(argv[++i], '@');
            if (!at) { fprintf(stderr, "--key wants VK@seconds\n"); return 1; }
            g_keys[g_nkeys].vk = (WORD)strtoul(argv[i], NULL, 0);
            g_keys[g_nkeys++].at = (DWORD)(atof(at + 1) * 1000);
        }
        else if (!strcmp(argv[i], "--native-trace")) native32_trace_native = 1;
        else if (!strcmp(argv[i], "--trace-at") && i + 1 < argc) g_trace_at = strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--profile") && i + 1 < argc) g_profile_at = strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--callbacks")) native32_trace_callbacks = 1;
        else if (!strcmp(argv[i], "--")) {
            for (i++; i < argc; i++) {
                strcat_s(tail, sizeof tail, " ");
                strcat_s(tail, sizeof tail, argv[i]);
            }
        } else {
            printf("usage: shogo [--run] [--game game] [--rebased work\\rebased] [--watchdog S]\n"
                   "             [--shot S FILE.bmp] [--key VK@S] [--native-trace] [--callbacks]\n"
                   "             [--classic] [--classic-fov] [--headless] [--res WxH] [--msaa N] [--fps]\n"
                   "             [--census] [--census-frame S]\n"
                   "             [-- engine arguments, e.g. +windowed 1]\n");
            recomp_trace_help();
            return argv[i][1] == 'h' || argv[i][2] == 'h' ? 0 : 1;
        }
    }
    GetFullPathNameA(game, MAX_PATH, g_game_dir, NULL);
    /* The engine draws at --res, else (the remaster) the first window's size,
     * Hor+; --classic keeps its 640x480. It takes a windowed size only from
     * DirectDraw's mode list, so d3d6 lists this one. Headless, the picture is that
     * size too, offscreen. Muted runs (PCRECOMP_MUTE) start with no sound. */
    if (!res_w || !res_h) {
        /* The first window's size: 16:9 at 85% of the work area. */
        RECT wa;
        SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0);
        res_h = (wa.bottom - wa.top) * 85 / 100;
        if (res_h * 16 / 9 > (wa.right - wa.left) * 85 / 100) res_h = (wa.right - wa.left) * 85 / 100 * 9 / 16;
        res_h &= ~7, res_w = (res_h * 16 / 9) & ~7;
        if (g_headless) res_w = 1920, res_h = 1080;
        if (!g_d3d6.gpu || res_h < 480) res_w = 640, res_h = 480;
    }
    if (g_headless) g_d3d6.offscreen_w = res_w, g_d3d6.offscreen_h = res_h;
    g_d3d6.mode_w = res_w, g_d3d6.mode_h = res_h;
    g_screen_aspect = (float)res_w / (float)res_h;
    {
        char eng[256];
        _snprintf(eng, sizeof eng - 1, " +windowed 1 +RGBRast 1 +screenwidth %d +screenheight %d%s", res_w, res_h,
                  GetEnvironmentVariableA("PCRECOMP_MUTE", NULL, 0) ? " +soundenable 0" : "");
        eng[sizeof eng - 1] = 0;
        memmove(tail + strlen(eng), tail, strlen(tail) + 1);   /* the command line's own come after: they win */
        memcpy(tail, eng, strlen(eng));
    }
#ifdef SHOGO_SERVER
    /* The server's own command line: -go skips the Shogo Server Wizard when
     * the registry holds its settings (run the wizard once to fill it). */
    _snprintf(g_guest_cmdline, sizeof g_guest_cmdline - 1,
              "\"%s\\ShogoSrv.exe\" -go -rez SHOGO.REZ -rez SOUND.REZ -rez ShogoP.rez"
              " -rez ShogoP2.rez -rez ShogoP3.rez -rez ShogoP4.rez%s", g_game_dir, tail);
#else
    /* What Shogo.exe (the launcher) passes, the 2.2 rezzes last so they win.
     * The launcher builds ++cvar lines (LithTech "set and save") for the
     * sound settings -- without them ClientDE::InitSound never loads the
     * sound drivers (SoftSnd/AM18) and there is no audio at all. */
    _snprintf(g_guest_cmdline, sizeof g_guest_cmdline - 1,
              "\"%s\\Client.exe\" -rez SHOGO.REZ -rez SOUND.REZ -rez ShogoP.rez -rez ShogoP2.rez"
              " -rez ShogoP3.rez -rez ShogoP4.rez"
              " ++3DSoundProviderName \"Microsoft DirectSound3D software emulation\""
              " ++3DSoundProvider 3 ++Sound16Bit 1%s", g_game_dir, tail);
#endif
    SetDllDirectoryA(g_game_dir);

    native32_init();
    {
        ULONG guarantee = 256 * 1024;
        SetThreadStackGuarantee(&guarantee);
    }
    {
        HMODULE mss = LoadLibraryA("mss32.dll");
        FARPROC up = mss ? GetProcAddress(mss, "_AIL_startup@0") : NULL;
        if (up) ((void (WINAPI*)(void))up)();
        patch_mss32_waveout();   /* before any guest sound code runs */
    }
    AddVectoredExceptionHandler(1, heap_code);
    AddVectoredExceptionHandler(0, crash);
    SetUnhandledExceptionFilter(crash_unhandled);
    printf("Shogo recomp host\n  lifted functions in dispatch: %u\n", recomp_dispatch_count);

    for (int i = 0; i < NMODULES; i++) {
        char path[MAX_PATH];
        module_t* m = &g_modules[i];
        _snprintf(path, sizeof path - 1, "%s\\%s", rebased, m->name);
        uint32_t span = native32_map(path, m->base);
        if (!span) { fprintf(stderr, "cannot map %s at 0x%08X\n", path, m->base); return 1; }
        m->stamp = nt_of(m->base)->FileHeader.TimeDateStamp;
        printf("  mapped %-12s 0x%08X-0x%08X\n", m->name, m->base, m->base + span);
    }
    int missing = 0;
    for (int i = 0; i < NMODULES; i++)
        missing += native32_bind(g_modules[i].base, g_shims, (int)(sizeof g_shims / sizeof g_shims[0]));
    if (missing) fprintf(stderr, "warning: %d imports unresolved\n", missing);

    uint32_t entry = g_exe->base + nt_of(g_exe->base)->OptionalHeader.AddressOfEntryPoint;
    printf("  guest %s\n", g_guest_cmdline);
    if (!run) {
        printf("\n(dry run: mapped and bound; --run enters 0x%08X)\n", entry);
        return 0;
    }
    if (!SetCurrentDirectoryA(g_game_dir)) { fprintf(stderr, "cannot enter %s\n", g_game_dir); return 1; }
    if (g_watchdog_s) CloseHandle(CreateThread(NULL, 0, watchdog, NULL, 0, NULL));
    if (g_shots) CloseHandle(CreateThread(NULL, 0, shot_thread, NULL, 0, NULL));
    if (g_trace_at) CloseHandle(CreateThread(NULL, 0, trace_window, NULL, 0, NULL));
    if (g_fov_ab) CloseHandle(CreateThread(NULL, 0, fov_ab, NULL, 0, NULL));
    if (g_profile_at) {
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_main_thread, 0, FALSE,
                        DUPLICATE_SAME_ACCESS);
        CloseHandle(CreateThread(NULL, 0, profile, NULL, 0, NULL));
    }
    if (g_nkeys) CloseHandle(CreateThread(NULL, 0, key_thread, NULL, 0, NULL));
    if (!attach(g_exe)) return 1;
    printf("  entering 0x%08X\n\n", entry);
    native32_call_guest(entry, 0, NULL);
    printf("\nentry returned eax=%08X\n", g_eax);
    return (int)g_eax;
}
