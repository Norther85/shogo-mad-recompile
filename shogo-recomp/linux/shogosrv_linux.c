/*
 * shogosrv_linux.c - the Shogo dedicated server (ShogoSrv.exe 2.2, lifted) as
 * a native Linux program: no Wine, no emulator, no display.
 *
 * Same lifted C as build/shogosrv.exe on Windows (run_lift.py ShogoSrv.exe
 * server.dll CSHELL.DLL CRES.DLL OBJECT.LTO SRES.DLL --dispatch-suffix
 * _server), hosted on pcrecomp's runtime/win32hle instead of native32: every
 * Win32 import is answered in C on POSIX. Built 64-bit "based" (the guest's
 * 4 GB is one mapping at RECOMP_MEM_BASE), so a stock x86-64 distro needs no
 * i386 libraries and no SDL.
 *
 * What this file adds over the generic win32hle host (host.c):
 *   - the six guest modules mapped at the bases tools/rebase.py gave them,
 *     with their DllMains run in import order (LoadLibraryA of one of them,
 *     by name or by a temp copy of a rez DLL matched on its PE timestamp);
 *   - GetProcAddress into those modules' export tables;
 *   - DirectPlay (DPLAYX ordinals 1, 2, 4) answered as "no DirectPlay", as
 *     the Windows host does: TCP/IP runs on LithTech's own winsock code;
 *   - WININET answered as "offline" (the 1999 web registration is dead);
 *   - MessageBoxA to the log instead of a dialog nobody can click;
 *   - the MFC profile (the Server Wizard's settings) in a registry file.
 *
 *   shogosrv-linux --game DIR --rebased DIR [--reg FILE] [-- guest args]
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include <limits.h>
#include <sys/stat.h>
#include "win32hle.h"
#include "pe_loader.h"

/* ---- the guest modules: same bases as tools/rebase.py -------------------- */
typedef struct {
    const char *name;
    uint32_t    base;
    int         attached;
    uint32_t    stamp;
} module_t;

static module_t g_modules[] = {
    { "ShogoSrv.exe", 0x00400000u },
    { "server.dll",   0x10000000u },
    { "CSHELL.DLL",   0x10200000u },
    { "CRES.DLL",     0x10300000u },
    { "OBJECT.LTO",   0x10400000u },
    { "SRES.DLL",     0x10600000u },
};
#define NMODULES ((int)(sizeof g_modules / sizeof g_modules[0]))
static module_t *g_exe = &g_modules[0];

static char g_guest_dir[300];     /* the game folder as the guest sees it: C:\SHOGO */
static char g_cmdline[2048];
static int  g_verbose;

/* ---- PE helpers over mapped guest memory -------------------------------- */
static uint8_t  *gp(uint32_t va) { return (uint8_t *)hle_ptr(va); }
static uint32_t  rd32(uint32_t va) { uint32_t v; memcpy(&v, gp(va), 4); return v; }
static uint16_t  rd16(uint32_t va) { uint16_t v; memcpy(&v, gp(va), 2); return v; }
static uint32_t  nt_of(uint32_t base) { return base + rd32(base + 0x3C); }
static uint32_t  opt_of(uint32_t base) { return nt_of(base) + 24; }
static uint32_t  dir_rva(uint32_t base, int i, uint32_t *size) {
    uint32_t d = opt_of(base) + 96 + 8u * (uint32_t)i;
    if (size) *size = rd32(d + 4);
    return rd32(d);
}

static uint32_t pe_export(uint32_t base, uint32_t name_or_ord) {
    uint32_t esize, ed = dir_rva(base, 0, &esize);
    if (!ed) return 0;
    ed += base;
    uint32_t ord_base = rd32(ed + 16), nfun = rd32(ed + 20), nnam = rd32(ed + 24);
    uint32_t afun = base + rd32(ed + 28), anam = base + rd32(ed + 32), aord = base + rd32(ed + 36);
    uint32_t idx = 0xFFFFFFFFu;
    if (name_or_ord < 0x10000u) {
        idx = name_or_ord - ord_base;
    } else {
        const char *want = (const char *)gp(name_or_ord);
        for (uint32_t i = 0; i < nnam; i++)
            if (!strcmp((const char *)gp(base + rd32(anam + 4 * i)), want)) { idx = rd16(aord + 2 * i); break; }
    }
    if (idx >= nfun) return 0;
    uint32_t rva = rd32(afun + 4 * idx);
    return rva ? base + rva : 0;
}

static module_t *module_by_base(uint32_t h) {
    for (int i = 0; i < NMODULES; i++) if (g_modules[i].base == h) return &g_modules[i];
    return NULL;
}
static module_t *module_by_name(const char *path) {
    const char *p = path;
    for (const char *s = path; *s; s++) if (*s == '\\' || *s == '/' || *s == ':') p = s + 1;
    for (int i = 0; i < NMODULES; i++) if (!strcasecmp(p, g_modules[i].name)) return &g_modules[i];
    return NULL;
}
/* A temp copy of a rez DLL (server.dll writes CSHELL/OBJECT/... out of the
 * rez and loads that): its PE timestamp says which lifted module it is. */
static module_t *module_by_file(const char *guest) {
    char host[PATH_MAX];
    if (!hle_host_path(guest, host, sizeof host)) return NULL;
    FILE *f = fopen(host, "rb");
    if (!f) return NULL;
    uint8_t hdr[4096];
    size_t got = fread(hdr, 1, sizeof hdr, f);
    fclose(f);
    if (got < 0x200 || hdr[0] != 'M' || hdr[1] != 'Z') return NULL;
    uint32_t lfa; memcpy(&lfa, hdr + 0x3C, 4);
    if (lfa + 0x100 > got) return NULL;
    uint32_t stamp; memcpy(&stamp, hdr + lfa + 8, 4);
    for (int i = 0; i < NMODULES; i++) if (g_modules[i].stamp == stamp) return &g_modules[i];
    fprintf(stderr, "[load] %s: a PE we did not lift (stamp 0x%08X)\n", guest, stamp);
    return NULL;
}

static int attach(module_t *m) {
    if (m->attached) return 1;
    m->attached = 1;
    uint32_t isz, imp = dir_rva(m->base, 1, &isz);
    for (uint32_t d = imp ? m->base + imp : 0; d && rd32(d + 12); d += 20) {
        module_t *dep = module_by_name((const char *)gp(m->base + rd32(d + 12)));
        if (dep && !attach(dep)) return 0;
    }
    uint16_t chars = rd16(nt_of(m->base) + 4 + 18);
    uint32_t entry = rd32(opt_of(m->base) + 16);
    if ((chars & 0x2000) && entry) {                       /* IMAGE_FILE_DLL */
        uint32_t args[3] = { m->base, 1 /* DLL_PROCESS_ATTACH */, 0 };
        fprintf(stderr, "[load] %s: DllMain\n", m->name);
        if (!hle_call_guest(m->base + entry, 3, args)) {
            fprintf(stderr, "[load] %s: DllMain failed\n", m->name);
            return 0;
        }
    }
    return 1;
}

/* ---- the loader's shims, ahead of module.c's ---------------------------- */
static recomp_func_t orig_LoadLibraryA, orig_GetProcAddress, orig_FreeLibrary;

static void s_LoadLibraryA(void) {
    const char *name = ASTR(0);
    module_t *m = name ? module_by_name(name) : NULL;
    if (!m && name) m = module_by_file(name);
    if (m) {
        fprintf(stderr, "[load] %s -> %s\n", name, m->name);
        RET(attach(m) ? m->base : 0, 1);
    }
    orig_LoadLibraryA();
}
static void s_FreeLibrary(void) {
    if (module_by_base(A32(0))) RET(1, 1);
    orig_FreeLibrary();
}
static void s_GetProcAddress(void) {
    module_t *m = module_by_base(A32(0));
    if (!m) { orig_GetProcAddress(); return; }
    uint32_t va = pe_export(m->base, A32(1));
    if (!va && A32(1) >= 0x10000u)
        fprintf(stderr, "[load] GetProcAddress(%s, %s): no such export\n", m->name, ASTR(1));
    RET(va, 2);
}
static void s_GetCommandLineA(void) {
    static uint32_t va;
    if (!va) va = hle_guest_strdup(g_cmdline);
    RET(va, 0);
}

/* MB_OK=0 .. ; answer the button a server operator would press: OK / Yes. */
static void s_MessageBoxA(void) {
    const char *text = ASTR(1), *cap = ASTR(2);
    uint32_t type = A32(3) & 0xF;
    fprintf(stderr, "[msgbox] %s: %s\n", cap ? cap : "", text ? text : "");
    RET(type == 4 || type == 3 ? 6 /* IDYES */ : 1 /* IDOK */, 4);
}

/* DirectPlay: none. LithTech then hosts TCP/IP on its own winsock driver. */
static void s_DirectPlayCreate(void)       { fprintf(stderr, "[dplay] DirectPlayCreate -> E_FAIL\n");      RET(0x80004005u, 3); }
static void s_DirectPlayEnumerateA(void)   { fprintf(stderr, "[dplay] DirectPlayEnumerateA -> DP_OK\n");   RET(0, 2); }
static void s_DirectPlayLobbyCreateA(void) { fprintf(stderr, "[dplay] DirectPlayLobbyCreateA -> E_FAIL\n"); RET(0x80004005u, 5); }

/* WININET: offline. ShogoSrv's "web registration" (srv_send.txt) fails soft. */
static void s_InternetOpenA(void)       { if (g_verbose) fprintf(stderr, "[wininet] InternetOpenA -> offline\n"); hle_set_last_error(12007); RET(0, 5); }
static void s_InternetOpenUrlA(void)    { fprintf(stderr, "[wininet] InternetOpenUrlA(%s) -> offline\n", ASTR(1) ? ASTR(1) : ""); hle_set_last_error(12007); RET(0, 6); }
static void s_InternetReadFile(void)    { if (A32(3)) MEM32(A32(3)) = 0; RET(0, 4); }
static void s_InternetCloseHandle(void) { RET(1, 1); }

/* SendMessageA, watched: the text ShogoSrv puts in its list boxes and edit
 * controls is its console (and the wizard's choices). Mirrored to stdout,
 * then win32hle's SendMessageA does the work. */
static recomp_func_t orig_SendMessageA, orig_SendDlgItemMessageA;
static int g_console = 1;
static void mirror_text(uint32_t msg, uint32_t lparam) {
    if (!g_console || lparam < 0x10000u) return;
    const char *what = NULL;
    switch (msg) {
    case 0x0180: what = "list"; break;      /* LB_ADDSTRING */
    case 0x0181: what = "list"; break;      /* LB_INSERTSTRING */
    case 0x0143: what = "combo"; break;     /* CB_ADDSTRING */
    case 0x00C2: what = "edit"; break;      /* EM_REPLACESEL */
    default: return;
    }
    const char *t = (const char *)hle_ptr(lparam);
    if (!*t) return;
    if (g_verbose || !strcmp(what, "edit") || !strcmp(what, "list")) {
        size_t n = strlen(t);
        while (n && (t[n - 1] == '\n' || t[n - 1] == '\r')) n--;
        printf("[%s] %.*s\n", what, (int)n, t);
    }
}
static void s_SendMessageA(void)      { mirror_text(A32(1), A32(3)); orig_SendMessageA(); }
static void s_SendDlgItemMessageA(void) { mirror_text(A32(2), A32(4)); orig_SendDlgItemMessageA(); }

/* ---- GameSpy answers from the port that was asked ------------------------
 * ShogoSrv takes a GameSpy \status\ query on its query socket (port + 149,
 * 28037) but sends the answer through the game socket (27888) -- the
 * original does the same; a 1998 server browser took any source port.
 * Docker's port publishing (and any NAT that tracks the query's flow) only
 * lets back what comes from the port it forwarded to, so the answers were
 * lost: no reply to a query from outside the container. A datagram the
 * guest sends to an address:port that one of its *other* sockets heard from
 * in the last 2 seconds now leaves through that socket. Game traffic, which
 * arrives and leaves on the same socket, is untouched.
 * SHOGO_QUERY_ORIGINAL_PORT=1 keeps the original behaviour. */
static recomp_func_t g_real_recvfrom, g_real_sendto;
static struct { uint32_t sock, addr; uint16_t port; time_t t; } g_heard[32];
static int g_heard_next, g_qr_off = -1;
static void s_recvfrom(void) {               /* (s, buf, len, flags, from, &fromlen) */
    uint32_t s = A32(0), from = A32(4);
    g_real_recvfrom();
    if (g_eax != 0xFFFFFFFFu && g_eax > 0 && from) {
        const uint8_t *a = hle_ptr(from);
        if (a[0] == 2 && a[1] == 0) {        /* AF_INET */
            int k = g_heard_next++ % 32;
            g_heard[k].sock = s;
            g_heard[k].port = (uint16_t)(a[2] << 8 | a[3]);
            memcpy(&g_heard[k].addr, a + 4, 4);
            g_heard[k].t = time(NULL);
        }
    }
}
static void s_sendto(void) {                 /* (s, buf, len, flags, to, tolen) */
    if (g_qr_off < 0) g_qr_off = getenv("SHOGO_QUERY_ORIGINAL_PORT") != NULL;
    uint32_t s = A32(0), to = A32(4);
    if (!g_qr_off && to) {
        const uint8_t *a = hle_ptr(to);
        uint32_t addr;
        uint16_t port = (uint16_t)(a[2] << 8 | a[3]);
        memcpy(&addr, a + 4, 4);
        time_t now = time(NULL);
        for (int k = 0; k < 32; k++)
            if (g_heard[k].t && now - g_heard[k].t <= 2 && g_heard[k].addr == addr && g_heard[k].port == port) {
                if (g_heard[k].sock != s) {
                    static int n;
                    if (n++ < 3) fprintf(stderr, "[net] answer to %u.%u.%u.%u:%u sent from the socket it asked (GameSpy query)\n",
                                         a[4], a[5], a[6], a[7], port);
                    MEM32(g_esp + 4) = g_heard[k].sock;
                }
                break;
            }
    }
    g_real_sendto();
}

static const win32hle_shim g_shogo_shims[] = {
    { "wsock32.dll#17",      s_recvfrom },
    { "recvfrom",            s_recvfrom },
    { "wsock32.dll#20",      s_sendto },
    { "sendto",              s_sendto },
    { "SendMessageA",        s_SendMessageA },
    { "SendDlgItemMessageA", s_SendDlgItemMessageA },
    { "LoadLibraryA",        s_LoadLibraryA },
    { "FreeLibrary",         s_FreeLibrary },
    { "GetProcAddress",      s_GetProcAddress },
    { "GetCommandLineA",     s_GetCommandLineA },
    { "MessageBoxA",         s_MessageBoxA },
    { "dplayx.dll#1",        s_DirectPlayCreate },
    { "dplayx.dll#2",        s_DirectPlayEnumerateA },
    { "dplayx.dll#4",        s_DirectPlayLobbyCreateA },
    { "InternetOpenA",       s_InternetOpenA },
    { "InternetOpenUrlA",    s_InternetOpenUrlA },
    { "InternetReadFile",    s_InternetReadFile },
    { "InternetCloseHandle", s_InternetCloseHandle },
    { NULL, NULL },
};

/* The bind's resolver: a name nobody answers becomes a self-naming stub
 * (it stops the run when called), and is listed. */
static int g_nstub;
static uint32_t resolve_listing(const char *name) {
    uint32_t va = hle_resolve(name);
    if (va) return va;
    if (g_verbose || g_nstub < 400) fprintf(stderr, "  [stub] %s\n", name);
    g_nstub++;
    return hle_resolve_or_stub(name);
}

void shogo_register_extra(void);

static recomp_func_t shim_in(const win32hle_shim *t, const char *name) {
    for (; t->name; t++) if (!strcmp(t->name, name)) return t->fn;
    fprintf(stderr, "no %s in the module table\n", name);
    exit(70);
}

/* ---- guest EH landing pads (recomp_types.h RECOMP_EH_FRAME) -------------
 * The bookkeeping half of native32's eh32.c, portable, as runtime/native32/
 * ntposix.c has it: each lifted body that installs an MSVC EH frame pushes a
 * setjmp landing pad. win32hle does not dispatch guest C++ throws yet
 * (RaiseException ends the run, naming the code), so these are only ever
 * pushed and popped -- except by a guest longjmp, which recomp_eh_owner /
 * recomp_eh_resume serve. */
static __thread recomp_ehframe_t *t_frames;
void recomp_eh_push(recomp_ehframe_t *f) { f->prev = t_frames; t_frames = f; }
void recomp_eh_pop(recomp_ehframe_t *f) {
    for (recomp_ehframe_t *p = t_frames; p; p = p->prev)
        if (p == f) { t_frames = f->prev; return; }
}
recomp_ehframe_t *recomp_eh_owner(uint32_t esp) {
    for (recomp_ehframe_t *f = t_frames; f; f = f->prev) if (f->entry_esp > esp) return f;
    return NULL;
}
void recomp_eh_resume(recomp_ehframe_t *f, uint32_t resume) {
    t_frames = f;
    f->resume = resume;
    g_cur_func = f->func;
    longjmp(f->jb, 1);
}

/* ---- diagnostics the lifted code calls --------------------------------- */
void recomp_not_lifted(uint32_t va) {
    fprintf(stderr, "\n[not-lifted] sub_%08X (called from 0x%08X)\n", va, g_cur_func);
    fflush(stderr);
    _exit(2);
}

/* The message pump with no display: win32hle's GetMessage ends a loop whose
 * queue is empty when no pump is installed (its selftests); a server waits
 * for its timers and sockets instead. win32hle's own wait sleeps 1 ms between
 * polls and polls the sockets (WSAAsyncSelect) itself. */
static void headless_pump(void) {}

static void on_signal(int sig) {
    fprintf(stderr, "\n[host] signal %d: shutting down\n", sig);
    _exit(128 + sig);
}

/* ---- main --------------------------------------------------------------- */
static void usage(const char *argv0) {
    fprintf(stderr,
        "usage: %s [--game DIR] [--rebased DIR] [--root DIR] [--reg FILE] [--dry-run] [-v]\n"
        "          [-- ShogoSrv arguments, e.g. -config myserver.cfg]\n"
        "  --game     the Shogo 2.2 install (SHOGO.REZ, server.dll, ShogoSrv.cfg...)   [./game]\n"
        "  --rebased  the relocated modules tools/rebase.py wrote                     [./rebased]\n"
        "  --root     the guest's C: drive (WINDOWS\\TEMP is made in it)               [./root]\n"
        "  --reg      the registry file (the Server Wizard's settings)                 [./shogosrv.reg]\n"
        "Guest default arguments: -go -rez SHOGO.REZ -rez SOUND.REZ -rez ShogoP.rez ... ShogoP4.rez\n",
        argv0);
}

int main(int argc, char **argv) {
    const char *game = "game", *rebased = "rebased", *root = "root", *reg = "shogosrv.reg";
    int dry = 0;
    char tail[1024] = "";
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--game") && i + 1 < argc) game = argv[++i];
        else if (!strcmp(argv[i], "--rebased") && i + 1 < argc) rebased = argv[++i];
        else if (!strcmp(argv[i], "--root") && i + 1 < argc) root = argv[++i];
        else if (!strcmp(argv[i], "--reg") && i + 1 < argc) reg = argv[++i];
        else if (!strcmp(argv[i], "--dry-run")) dry = 1;
        else if (!strcmp(argv[i], "-v")) g_verbose = 1;
        else if (!strcmp(argv[i], "--trace")) win32hle_trace = 1;
        else if (!strcmp(argv[i], "--")) {
            for (i++; i < argc; i++) {
                size_t n = strlen(tail);
                snprintf(tail + n, sizeof tail - n, " %s", argv[i]);
            }
        } else { usage(argv[0]); return !strcmp(argv[i], "--help") || !strcmp(argv[i], "-h") ? 0 : 64; }
    }

    /* The guest's C: is `root`; the game folder appears in it as C:\SHOGO. */
    char rootabs[PATH_MAX], gameabs[PATH_MAX], link[PATH_MAX + 16], tmp[PATH_MAX + 32];
    mkdir(root, 0755);
    if (!realpath(root, rootabs) || !realpath(game, gameabs)) {
        fprintf(stderr, "cannot find %s or %s\n", root, game);
        return 66;
    }
    snprintf(tmp, sizeof tmp, "%s/WINDOWS", rootabs); mkdir(tmp, 0755);
    snprintf(tmp, sizeof tmp, "%s/WINDOWS/TEMP", rootabs); mkdir(tmp, 0755);
    snprintf(link, sizeof link, "%s/SHOGO", rootabs);
    {
        char cur[PATH_MAX];
        ssize_t n = readlink(link, cur, sizeof cur - 1);
        if (n < 0 || (cur[n] = 0, strcmp(cur, gameabs))) {
            unlink(link);
            if (symlink(gameabs, link) != 0) { perror(link); return 73; }
        }
    }
    hle_set_drive('C', rootabs);
    snprintf(g_guest_dir, sizeof g_guest_dir, "C:\\SHOGO");

    snprintf(g_cmdline, sizeof g_cmdline,
             "\"%s\\ShogoSrv.exe\" -go -rez SHOGO.REZ -rez SOUND.REZ -rez ShogoP.rez"
             " -rez ShogoP2.rez -rez ShogoP3.rez -rez ShogoP4.rez%s", g_guest_dir, tail);

    /* Shims: Shogo's first (the first registered name wins), then win32hle's
     * headless set -- no dsound/ddraw/dinput/bink: the server makes none. */
    orig_LoadLibraryA   = shim_in(win32hle_module, "LoadLibraryA");
    orig_GetProcAddress = shim_in(win32hle_module, "GetProcAddress");
    orig_FreeLibrary    = shim_in(win32hle_module, "FreeLibrary");
    orig_SendMessageA   = shim_in(win32hle_user32, "SendMessageA");
    orig_SendDlgItemMessageA = shim_in(win32hle_user32, "SendDlgItemMessageA");
    g_real_recvfrom = shim_in(win32hle_wsock32, "wsock32.dll#17");
    g_real_sendto = shim_in(win32hle_wsock32, "wsock32.dll#20");
    win32hle_register(g_shogo_shims);
    win32hle_register(win32hle_kernel32);
    win32hle_register(win32hle_kernel32_ext);
    win32hle_register(win32hle_kernel32_crt);
    win32hle_register(win32hle_module);
    win32hle_register(win32hle_gdidc);
    win32hle_register(win32hle_gdi32);
    win32hle_register(win32hle_user32);
    win32hle_register(win32hle_winmm);
    win32hle_register(win32hle_wsock32);
    win32hle_register(win32hle_ole32);
    win32hle_register(win32hle_storage);
    win32hle_register(win32hle_advapi32);
    shogo_register_extra();     /* hle_shogo_extra.c: what win32hle has no answer for */
    hle_set_command_line(g_cmdline);
    hle_reg_load(reg);

    printf("Shogo dedicated server (lifted ShogoSrv.exe 2.2) on win32hle\n"
           "  lifted functions in dispatch: %u\n", recomp_dispatch_count);
    for (int i = 0; i < NMODULES; i++) {
        module_t *m = &g_modules[i];
        char path[PATH_MAX + 64];
        pe_image img;
        snprintf(path, sizeof path, "%s/%s", rebased, m->name);
        if (recomp_pe_map(path, &img) != 0) { fprintf(stderr, "cannot map %s\n", path); return 66; }
        if (img.base != m->base) {
            fprintf(stderr, "%s mapped at 0x%08X, lifted for 0x%08X: run tools/rebase.py\n", path, img.base, m->base);
            return 65;
        }
        m->stamp = img.stamp;
        char guest[400];
        snprintf(guest, sizeof guest, "%s\\%s", g_guest_dir, m->name);
        hle_module_add(guest, img.base, img.resource_rva, img.resource_size, m == g_exe);
        printf("  mapped %-12s 0x%08X-0x%08X\n", m->name, img.base, img.base + img.span);
    }
    int missing = 0;
    for (int i = 0; i < NMODULES; i++) {
        pe_image img = { 0 };
        img.base = img.image_base = g_modules[i].base;
        img.import_rva = dir_rva(g_modules[i].base, 1, NULL);
        missing += recomp_pe_bind(&img, resolve_listing);
    }
    printf("  guest %s\n  imports left as self-naming stubs: %d\n", g_cmdline, g_nstub + missing);
    if (dry) { printf("\n(dry run: mapped and bound)\n"); return 0; }

    char gamehost[PATH_MAX + 16];
    snprintf(gamehost, sizeof gamehost, "%s/SHOGO", rootabs);
    if (chdir(gamehost) != 0) { perror(gamehost); return 66; }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);

    hle_set_pump_hook(headless_pump);
    hle_mark_main_thread();
    if (!attach(g_exe)) return 1;
    uint32_t entry = g_exe->base + rd32(opt_of(g_exe->base) + 16);
    printf("  entering 0x%08X\n\n", entry);
    uint32_t rc = hle_call_guest(entry, 0, NULL);
    printf("\nentry returned eax=%08X\n", rc);
    return (int)rc;
}
