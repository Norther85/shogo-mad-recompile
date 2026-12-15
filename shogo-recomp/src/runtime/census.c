/*
 * --census: what d3d.ren asks of Direct3D, counted.
 *
 * A pass-through layer over the IDirect3D3 the renderer gets, its device and
 * viewports (copies of their vtables) and over IDirectDrawSurface4's Blt,
 * BltFast and Lock (patched in place, ddraw's vtable): the real RGB device
 * with --classic, pcrecomp's d3d6 otherwise. census_report() prints every
 * render state and texture stage state with the values it took, the
 * primitives, vertex formats and flags, the textures' formats and how they
 * were loaded, the clears, and which 2D calls happened inside a scene.
 * --census-frame S prints every call of the first frame after S seconds, in
 * order, to show how 2D and 3D interleave. docs/remaster.md has what it
 * found; it changes nothing the game sees.
 */
#define WIN32_LEAN_AND_MEAN
#define DIRECT3D_VERSION 0x0600
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>
#include <stdio.h>
#include <string.h>
#include "native32.h"

int g_census;                    /* --census */
DWORD g_census_frame_s;          /* --census-frame S */
static DWORD g_t0;
static int g_frame_trace;        /* 1: tracing the current frame */
static int g_in_scene;
#define FT(...) do { if (g_frame_trace) fprintf(stderr, "[frame] " __VA_ARGS__); } while (0)

static struct {
    long calls[42];
    long rs_calls[256]; DWORD rs_vals[256][12]; int rs_n[256];
    long tss_calls[8][32]; DWORD tss_vals[8][32][12]; int tss_n[8][32];
    long prim[8][8];             /* [method: 0 DP 1 DIP 2 DPS 3 DIPS 4 DPVB 5 DIPVB][type] */
    DWORD fvf[16]; long fvf_n[16]; int nfvf;
    DWORD dpflags[16]; int ndpflags;
    long settex[8], settex_null[8];
    struct { DWORD bpp, r, g, b, a, flags, caps, caps2; int ck; long n; } fmt[32]; int nfmt;
    long load, gethandle;
    long clear[8], clear2[8];
    long blt[3][2], bltfast[3][2], lock[3][2];     /* [back/primary/other][outside/inside a scene] */
    long scenes, frames;
} C;

static const char* dev_names[42] = {
    "QueryInterface", "AddRef", "Release", "GetCaps", "GetStats", "AddViewport", "DeleteViewport",
    "NextViewport", "EnumTextureFormats", "BeginScene", "EndScene", "GetDirect3D", "SetCurrentViewport",
    "GetCurrentViewport", "SetRenderTarget", "GetRenderTarget", "Begin", "BeginIndexed", "Vertex", "Index",
    "End", "GetRenderState", "SetRenderState", "GetLightState", "SetLightState", "SetTransform",
    "GetTransform", "MultiplyTransform", "DrawPrimitive", "DrawIndexedPrimitive", "SetClipStatus",
    "GetClipStatus", "DrawPrimitiveStrided", "DrawIndexedPrimitiveStrided", "DrawPrimitiveVB",
    "DrawIndexedPrimitiveVB", "ComputeSphereVisibility", "GetTexture", "SetTexture",
    "GetTextureStageState", "SetTextureStageState", "ValidateDevice",
};

static void val(long* calls, DWORD* vals, int* n, DWORD v) {
    (*calls)++;
    for (int i = 0; i < *n; i++) if (vals[i] == v) return;
    if (*n < 12) vals[(*n)++] = v;
}
static void fvf(DWORD f) {
    for (int i = 0; i < C.nfvf; i++) if (C.fvf[i] == f) { C.fvf_n[i]++; return; }
    if (C.nfvf < 16) { C.fvf[C.nfvf] = f; C.fvf_n[C.nfvf++] = 1; }
}
static void dpflag(DWORD f) {
    for (int i = 0; i < C.ndpflags; i++) if (C.dpflags[i] == f) return;
    if (C.ndpflags < 16) C.dpflags[C.ndpflags++] = f;
}

/* ---- the device ---- */
static IDirect3DDevice3Vtbl g_rdev, g_cdev;
static IDirectDrawSurface4* g_target;

static void tex_format(IDirect3DTexture2* t) {
    static void* seen[4096];
    static int nseen;
    for (int i = 0; i < nseen; i++) if (seen[i] == t) return;
    if (nseen < 4096) seen[nseen++] = t;
    IDirectDrawSurface4* s = NULL;
    if (t->lpVtbl->QueryInterface(t, &IID_IDirectDrawSurface4, (void**)&s) < 0 || !s) return;
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    if (s->lpVtbl->GetSurfaceDesc(s, &d) >= 0) {
        DDPIXELFORMAT* p = &d.ddpfPixelFormat;
        int ck = (d.dwFlags & DDSD_CKSRCBLT) != 0;
        int i;
        for (i = 0; i < C.nfmt; i++)
            if (C.fmt[i].bpp == p->dwRGBBitCount && C.fmt[i].r == p->dwRBitMask && C.fmt[i].a == p->dwRGBAlphaBitMask &&
                C.fmt[i].flags == p->dwFlags && C.fmt[i].ck == ck && C.fmt[i].caps == d.ddsCaps.dwCaps &&
                C.fmt[i].caps2 == d.ddsCaps.dwCaps2)
                break;
        if (i == C.nfmt && C.nfmt < 32) {
            C.fmt[i].bpp = p->dwRGBBitCount; C.fmt[i].r = p->dwRBitMask; C.fmt[i].g = p->dwGBitMask;
            C.fmt[i].b = p->dwBBitMask; C.fmt[i].a = p->dwRGBAlphaBitMask; C.fmt[i].flags = p->dwFlags;
            C.fmt[i].ck = ck; C.fmt[i].caps = d.ddsCaps.dwCaps; C.fmt[i].caps2 = d.ddsCaps.dwCaps2;
            C.nfmt++;
        }
        if (i < C.nfmt) C.fmt[i].n++;
    }
    s->lpVtbl->Release(s);
}

/* IDirect3DTexture2::Load and GetHandle, in d3dim's own vtable. */
typedef HRESULT (WINAPI *tload_t)(IDirect3DTexture2*, IDirect3DTexture2*);
typedef HRESULT (WINAPI *thandle_t)(IDirect3DTexture2*, IDirect3DDevice2*, D3DTEXTUREHANDLE*);
static tload_t g_tload;
static thandle_t g_thandle;
static HRESULT WINAPI c_tload(IDirect3DTexture2* t, IDirect3DTexture2* s) { C.load++; FT("Texture2::Load\n"); return g_tload(t, s); }
static HRESULT WINAPI c_thandle(IDirect3DTexture2* t, IDirect3DDevice2* d, D3DTEXTUREHANDLE* h) { C.gethandle++; return g_thandle(t, d, h); }
static void patch(void** slot, void* mine, void** real) {
    DWORD old;
    if (*slot == mine || *real) return;   /* once: patched over again, it would call itself */
    if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) {
        *real = *slot;
        *slot = mine;
        VirtualProtect(slot, sizeof(void*), old, &old);
    }
}
static void tex_hooks(IDirect3DTexture2* t) {
    void** vt = *(void***)t;
    patch(&vt[3], (void*)c_thandle, (void**)&g_thandle);
    patch(&vt[5], (void*)c_tload, (void**)&g_tload);
}

#define CNT(n) C.calls[n]++
static HRESULT WINAPI c_BeginScene(IDirect3DDevice3* d) {
    CNT(9); C.scenes++; g_in_scene = 1;
    if (!g_frame_trace && g_census_frame_s && GetTickCount() - g_t0 >= g_census_frame_s * 1000 && C.frames >= 0) {
        g_frame_trace = 1;
        g_census_frame_s = 0;
    }
    FT("BeginScene\n");
    return g_rdev.BeginScene(d);
}
static HRESULT WINAPI c_EndScene(IDirect3DDevice3* d) { CNT(10); g_in_scene = 0; FT("EndScene\n"); return g_rdev.EndScene(d); }
static HRESULT WINAPI c_SetRenderState(IDirect3DDevice3* d, D3DRENDERSTATETYPE s, DWORD v) {
    CNT(22);
    if ((unsigned)s < 256) val(&C.rs_calls[s], C.rs_vals[s], &C.rs_n[s], v);
    FT("SetRenderState %d %lX\n", s, v);
    return g_rdev.SetRenderState(d, s, v);
}
static HRESULT WINAPI c_SetTextureStageState(IDirect3DDevice3* d, DWORD st, D3DTEXTURESTAGESTATETYPE t, DWORD v) {
    CNT(40);
    if (st < 8 && (unsigned)t < 32) val(&C.tss_calls[st][t], C.tss_vals[st][t], &C.tss_n[st][t], v);
    FT("SetTextureStageState %lu %d %lX\n", st, t, v);
    return g_rdev.SetTextureStageState(d, st, t, v);
}
static HRESULT WINAPI c_SetTexture(IDirect3DDevice3* d, DWORD st, IDirect3DTexture2* t) {
    CNT(38);
    if (st < 8) { if (t) C.settex[st]++; else C.settex_null[st]++; }
    if (t) { tex_format(t); tex_hooks(t); }
    FT("SetTexture %lu %p\n", st, (void*)t);
    return g_rdev.SetTexture(d, st, t);
}
static HRESULT WINAPI c_DP(IDirect3DDevice3* d, D3DPRIMITIVETYPE t, DWORD f, LPVOID v, DWORD n, DWORD fl) {
    CNT(28); C.prim[0][t & 7]++; fvf(f); dpflag(fl);
    FT("DrawPrimitive type %d fvf %lX n %lu flags %lX\n", t, f, n, fl);
    return g_rdev.DrawPrimitive(d, t, f, v, n, fl);
}
static HRESULT WINAPI c_DIP(IDirect3DDevice3* d, D3DPRIMITIVETYPE t, DWORD f, LPVOID v, DWORD n, LPWORD ix, DWORD ni, DWORD fl) {
    CNT(29); C.prim[1][t & 7]++; fvf(f); dpflag(fl);
    FT("DrawIndexedPrimitive type %d fvf %lX nv %lu ni %lu flags %lX\n", t, f, n, ni, fl);
    return g_rdev.DrawIndexedPrimitive(d, t, f, v, n, ix, ni, fl);
}
static HRESULT WINAPI c_DPS(IDirect3DDevice3* d, D3DPRIMITIVETYPE t, DWORD f, LPD3DDRAWPRIMITIVESTRIDEDDATA v, DWORD n, DWORD fl) {
    CNT(32); C.prim[2][t & 7]++; fvf(f); dpflag(fl); FT("DrawPrimitiveStrided\n");
    return g_rdev.DrawPrimitiveStrided(d, t, f, v, n, fl);
}
static HRESULT WINAPI c_DIPS(IDirect3DDevice3* d, D3DPRIMITIVETYPE t, DWORD f, LPD3DDRAWPRIMITIVESTRIDEDDATA v, DWORD n, LPWORD ix, DWORD ni, DWORD fl) {
    CNT(33); C.prim[3][t & 7]++; fvf(f); dpflag(fl); FT("DrawIndexedPrimitiveStrided\n");
    return g_rdev.DrawIndexedPrimitiveStrided(d, t, f, v, n, ix, ni, fl);
}
static HRESULT WINAPI c_DPVB(IDirect3DDevice3* d, D3DPRIMITIVETYPE t, LPDIRECT3DVERTEXBUFFER vb, DWORD s, DWORD n, DWORD fl) {
    CNT(34); C.prim[4][t & 7]++; dpflag(fl); FT("DrawPrimitiveVB\n");
    return g_rdev.DrawPrimitiveVB(d, t, vb, s, n, fl);
}
static HRESULT WINAPI c_DIPVB(IDirect3DDevice3* d, D3DPRIMITIVETYPE t, LPDIRECT3DVERTEXBUFFER vb, LPWORD ix, DWORD ni, DWORD fl) {
    CNT(35); C.prim[5][t & 7]++; dpflag(fl); FT("DrawIndexedPrimitiveVB\n");
    return g_rdev.DrawIndexedPrimitiveVB(d, t, vb, ix, ni, fl);
}
/* The rest are counted only. */
#define P(n, name, params, args) \
    static HRESULT WINAPI c_##name params { CNT(n); FT(#name "\n"); return g_rdev.name args; }
P(3, GetCaps, (IDirect3DDevice3* d, LPD3DDEVICEDESC a, LPD3DDEVICEDESC b), (d, a, b))
P(4, GetStats, (IDirect3DDevice3* d, LPD3DSTATS a), (d, a))
P(5, AddViewport, (IDirect3DDevice3* d, LPDIRECT3DVIEWPORT3 a), (d, a))
P(6, DeleteViewport, (IDirect3DDevice3* d, LPDIRECT3DVIEWPORT3 a), (d, a))
P(7, NextViewport, (IDirect3DDevice3* d, LPDIRECT3DVIEWPORT3 a, LPDIRECT3DVIEWPORT3* b, DWORD c), (d, a, b, c))
P(8, EnumTextureFormats, (IDirect3DDevice3* d, LPD3DENUMPIXELFORMATSCALLBACK a, LPVOID b), (d, a, b))
P(11, GetDirect3D, (IDirect3DDevice3* d, LPDIRECT3D3* a), (d, a))
P(12, SetCurrentViewport, (IDirect3DDevice3* d, LPDIRECT3DVIEWPORT3 a), (d, a))
P(13, GetCurrentViewport, (IDirect3DDevice3* d, LPDIRECT3DVIEWPORT3* a), (d, a))
P(14, SetRenderTarget, (IDirect3DDevice3* d, LPDIRECTDRAWSURFACE4 a, DWORD b), (d, a, b))
P(15, GetRenderTarget, (IDirect3DDevice3* d, LPDIRECTDRAWSURFACE4* a), (d, a))
P(16, Begin, (IDirect3DDevice3* d, D3DPRIMITIVETYPE a, DWORD b, DWORD c), (d, a, b, c))
P(17, BeginIndexed, (IDirect3DDevice3* d, D3DPRIMITIVETYPE a, DWORD b, LPVOID c, DWORD e, DWORD f), (d, a, b, c, e, f))
P(18, Vertex, (IDirect3DDevice3* d, LPVOID a), (d, a))
P(19, Index, (IDirect3DDevice3* d, WORD a), (d, a))
P(20, End, (IDirect3DDevice3* d, DWORD a), (d, a))
P(21, GetRenderState, (IDirect3DDevice3* d, D3DRENDERSTATETYPE a, LPDWORD b), (d, a, b))
P(23, GetLightState, (IDirect3DDevice3* d, D3DLIGHTSTATETYPE a, LPDWORD b), (d, a, b))
P(24, SetLightState, (IDirect3DDevice3* d, D3DLIGHTSTATETYPE a, DWORD b), (d, a, b))
P(25, SetTransform, (IDirect3DDevice3* d, D3DTRANSFORMSTATETYPE a, LPD3DMATRIX b), (d, a, b))
P(26, GetTransform, (IDirect3DDevice3* d, D3DTRANSFORMSTATETYPE a, LPD3DMATRIX b), (d, a, b))
P(27, MultiplyTransform, (IDirect3DDevice3* d, D3DTRANSFORMSTATETYPE a, LPD3DMATRIX b), (d, a, b))
P(30, SetClipStatus, (IDirect3DDevice3* d, LPD3DCLIPSTATUS a), (d, a))
P(31, GetClipStatus, (IDirect3DDevice3* d, LPD3DCLIPSTATUS a), (d, a))
P(36, ComputeSphereVisibility, (IDirect3DDevice3* d, LPD3DVECTOR a, LPD3DVALUE b, DWORD c, DWORD e, LPDWORD f), (d, a, b, c, e, f))
P(37, GetTexture, (IDirect3DDevice3* d, DWORD a, LPDIRECT3DTEXTURE2* b), (d, a, b))
P(39, GetTextureStageState, (IDirect3DDevice3* d, DWORD a, D3DTEXTURESTAGESTATETYPE b, LPDWORD c), (d, a, b, c))
P(41, ValidateDevice, (IDirect3DDevice3* d, LPDWORD a), (d, a))

/* ---- the 2D: IDirectDrawSurface4 Blt, BltFast, Lock (ddraw's vtable) ---- */
typedef HRESULT (WINAPI *sblt_t)(IDirectDrawSurface4*, LPRECT, IDirectDrawSurface4*, LPRECT, DWORD, LPDDBLTFX);
typedef HRESULT (WINAPI *sfast_t)(IDirectDrawSurface4*, DWORD, DWORD, IDirectDrawSurface4*, LPRECT, DWORD);
typedef HRESULT (WINAPI *slock_t)(IDirectDrawSurface4*, LPRECT, LPDDSURFACEDESC2, DWORD, HANDLE);
static sblt_t g_sblt;
static sfast_t g_sfast;
static slock_t g_slock;
#define D3D_PRIMARY_SURFACE 0x10145AC4u
static int which(IDirectDrawSurface4* s) {
    return s == g_target ? 0 : (uint32_t)(uintptr_t)s == MEM32(D3D_PRIMARY_SURFACE) ? 1 : 2;
}
static const char* wname[3] = { "back", "primary", "other" };
static HRESULT WINAPI c_sblt(IDirectDrawSurface4* s, LPRECT dr, IDirectDrawSurface4* src, LPRECT sr, DWORD f, LPDDBLTFX fx) {
    C.blt[which(s)][g_in_scene]++;
    FT("Blt to %s from %s flags %lX%s\n", wname[which(s)], src ? wname[which(src)] : "-", f,
       dr ? "" : " (whole)");
    return g_sblt(s, dr, src, sr, f, fx);
}
static HRESULT WINAPI c_sfast(IDirectDrawSurface4* s, DWORD x, DWORD y, IDirectDrawSurface4* src, LPRECT sr, DWORD f) {
    C.bltfast[which(s)][g_in_scene]++;
    FT("BltFast to %s at %lu,%lu from %s flags %lX\n", wname[which(s)], x, y, src ? wname[which(src)] : "-", f);
    return g_sfast(s, x, y, src, sr, f);
}
static HRESULT WINAPI c_slock(IDirectDrawSurface4* s, LPRECT r, LPDDSURFACEDESC2 d, DWORD f, HANDLE h) {
    C.lock[which(s)][g_in_scene]++;
    if (which(s) < 2) FT("Lock %s flags %lX\n", wname[which(s)], f);
    return g_slock(s, r, d, f, h);
}

/* ---- viewports ---- */
static IDirect3DViewport3Vtbl g_rvp, g_cvp;
static HRESULT WINAPI c_Clear(IDirect3DViewport3* v, DWORD n, LPD3DRECT r, DWORD f) {
    C.clear[f & 7]++;
    FT("Viewport::Clear n %lu flags %lX\n", n, f);
    return g_rvp.Clear(v, n, r, f);
}
static HRESULT WINAPI c_Clear2(IDirect3DViewport3* v, DWORD n, LPD3DRECT r, DWORD f, D3DCOLOR c, D3DVALUE z, DWORD s) {
    C.clear2[f & 7]++;
    FT("Viewport::Clear2 n %lu flags %lX color %08lX z %g\n", n, f, c, z);
    return g_rvp.Clear2(v, n, r, f, c, z, s);
}
static HRESULT WINAPI c_SetViewport2(IDirect3DViewport3* v, LPD3DVIEWPORT2 p) {
    static int n;
    if (n++ < 8)
        fprintf(stderr, "[census] SetViewport2 %lu,%lu %lux%lu clip %g,%g %gx%g z %g..%g\n", p->dwX, p->dwY,
                p->dwWidth, p->dwHeight, p->dvClipX, p->dvClipY, p->dvClipWidth, p->dvClipHeight, p->dvMinZ, p->dvMaxZ);
    return g_rvp.SetViewport2(v, p);
}

/* ---- IDirect3D3 ---- */
static IDirect3D3Vtbl g_rd3d, g_cd3d;
static HRESULT WINAPI c_CreateDevice(IDirect3D3* d, REFCLSID id, LPDIRECTDRAWSURFACE4 s, LPDIRECT3DDEVICE3* out, LPUNKNOWN u) {
    HRESULT hr = g_rd3d.CreateDevice(d, id, s, out, u);
    fprintf(stderr, "[census] CreateDevice {%08lX-...} on %p: %08lX\n", id->Data1, (void*)s, hr);
    if (hr < 0 || !out || !*out) return hr;
    IDirect3DDevice3* dev = *out;
    g_target = s;
    if (!g_cdev.BeginScene) {
        g_rdev = *dev->lpVtbl;
        g_cdev = g_rdev;
#define S(name) g_cdev.name = c_##name
        S(BeginScene); S(EndScene); S(SetRenderState); S(SetTextureStageState); S(SetTexture);
        g_cdev.DrawPrimitive = c_DP; g_cdev.DrawIndexedPrimitive = c_DIP;
        g_cdev.DrawPrimitiveStrided = c_DPS; g_cdev.DrawIndexedPrimitiveStrided = c_DIPS;
        g_cdev.DrawPrimitiveVB = c_DPVB; g_cdev.DrawIndexedPrimitiveVB = c_DIPVB;
        S(GetCaps); S(GetStats); S(AddViewport); S(DeleteViewport); S(NextViewport); S(EnumTextureFormats);
        S(GetDirect3D); S(SetCurrentViewport); S(GetCurrentViewport); S(SetRenderTarget); S(GetRenderTarget);
        S(Begin); S(BeginIndexed); S(Vertex); S(Index); S(End); S(GetRenderState); S(GetLightState);
        S(SetLightState); S(SetTransform); S(GetTransform); S(MultiplyTransform); S(SetClipStatus);
        S(GetClipStatus); S(ComputeSphereVisibility); S(GetTexture); S(GetTextureStageState); S(ValidateDevice);
#undef S
    }
    *(const IDirect3DDevice3Vtbl**)dev = &g_cdev;
    void** svt = *(void***)s;
    patch(&svt[5], (void*)c_sblt, (void**)&g_sblt);
    patch(&svt[7], (void*)c_sfast, (void**)&g_sfast);
    patch(&svt[25], (void*)c_slock, (void**)&g_slock);
    return hr;
}
static HRESULT WINAPI c_CreateViewport(IDirect3D3* d, LPDIRECT3DVIEWPORT3* out, IUnknown* u) {
    HRESULT hr = g_rd3d.CreateViewport(d, out, u);
    if (hr < 0 || !out || !*out) return hr;
    if (!g_cvp.Clear) {
        g_rvp = *(*out)->lpVtbl;
        g_cvp = g_rvp;
        g_cvp.Clear = c_Clear;
        g_cvp.Clear2 = c_Clear2;
        g_cvp.SetViewport2 = c_SetViewport2;
    }
    *(const IDirect3DViewport3Vtbl**)*out = &g_cvp;
    return hr;
}
static HRESULT CALLBACK enum_dev(GUID* g, LPSTR desc, LPSTR name, LPD3DDEVICEDESC hal, LPD3DDEVICEDESC hel, LPVOID ctx) {
    (void)hal; (void)hel; (void)ctx;
    fprintf(stderr, "[census] device {%08lX} %s (%s)\n", g ? g->Data1 : 0, name, desc);
    return D3DENUMRET_OK;
}
static void wrap_d3d3(IDirect3D3* d) {
    if (!g_cd3d.CreateDevice) {
        g_rd3d = *d->lpVtbl;
        g_cd3d = g_rd3d;
        g_cd3d.CreateDevice = c_CreateDevice;
        g_cd3d.CreateViewport = c_CreateViewport;
        g_rd3d.EnumDevices(d, enum_dev, NULL);
    }
    *(const IDirect3D3Vtbl**)d = &g_cd3d;
}

/* ---- DirectDraw: QueryInterface on IDirectDraw and IDirectDraw4 ---- */
typedef HRESULT (WINAPI *qi_t)(void*, REFIID, void**);
static qi_t g_qi[2];
static HRESULT WINAPI census_qi4(void* s, REFIID r, void** o);
static HRESULT qi(int k, void* self, REFIID r, void** out) {
    HRESULT hr = g_qi[k](self, r, out);
    if (hr >= 0 && out && *out) {
        if (!memcmp(r, &IID_IDirect3D3, sizeof(GUID))) wrap_d3d3((IDirect3D3*)*out);
        else if (!memcmp(r, &IID_IDirect3D2, sizeof(GUID)) || !memcmp(r, &IID_IDirect3D, sizeof(GUID)))
            fprintf(stderr, "[census] an older IDirect3D {%08lX} asked for\n", r->Data1);
    }
    if (hr >= 0 && out && *out && !memcmp(r, &IID_IDirectDraw4, sizeof(GUID))) {
        patch(&(*(void***)*out)[0], (void*)census_qi4, (void**)&g_qi[1]);
    }
    return hr;
}
static HRESULT WINAPI census_qi1(void* s, REFIID r, void** o) { return qi(0, s, r, o); }
static HRESULT WINAPI census_qi4(void* s, REFIID r, void** o) { return qi(1, s, r, o); }

/* From the host's DirectDrawCreate. */
void census_attach(void* dd) {
    if (!g_census) return;
    g_t0 = GetTickCount();
    patch(&(*(void***)dd)[0], (void*)census_qi1, (void**)&g_qi[0]);
}

/* Called from the host's present: one frame traced, then stop. */
void census_present(void) {
    static int left = 3;   /* three frames in a row */
    C.frames++;
    if (g_frame_trace) {
        fprintf(stderr, "[frame] present\n");
        if (--left == 0) g_frame_trace = 0;
    }
}

void census_report(void) {
    if (!g_census) return;
    fprintf(stderr, "\n[census] %ld frames, %ld scenes\n[census] device calls:", C.frames, C.scenes);
    for (int i = 0; i < 42; i++) if (C.calls[i]) fprintf(stderr, " %s x%ld", dev_names[i], C.calls[i]);
    fprintf(stderr, "\n[census] render states (state x calls: values)\n");
    for (int s = 0; s < 256; s++) {
        if (!C.rs_calls[s]) continue;
        fprintf(stderr, "  rs %3d x%-7ld", s, C.rs_calls[s]);
        for (int i = 0; i < C.rs_n[s]; i++) fprintf(stderr, " %lX", C.rs_vals[s][i]);
        fprintf(stderr, "\n");
    }
    fprintf(stderr, "[census] texture stage states (stage type x calls: values)\n");
    for (int st = 0; st < 8; st++)
        for (int t = 0; t < 32; t++) {
            if (!C.tss_calls[st][t]) continue;
            fprintf(stderr, "  tss %d %2d x%-7ld", st, t, C.tss_calls[st][t]);
            for (int i = 0; i < C.tss_n[st][t]; i++) fprintf(stderr, " %lX", C.tss_vals[st][t][i]);
            fprintf(stderr, "\n");
        }
    static const char* m[6] = { "DP", "DIP", "DPStrided", "DIPStrided", "DPVB", "DIPVB" };
    for (int k = 0; k < 6; k++) {
        long any = 0;
        for (int t = 0; t < 8; t++) any += C.prim[k][t];
        if (!any) continue;
        fprintf(stderr, "[census] %s: points %ld lines %ld linestrips %ld tris %ld strips %ld fans %ld\n", m[k],
                C.prim[k][1], C.prim[k][2], C.prim[k][3], C.prim[k][4], C.prim[k][5], C.prim[k][6]);
    }
    fprintf(stderr, "[census] vertex formats:");
    for (int i = 0; i < C.nfvf; i++) fprintf(stderr, " %lX x%ld", C.fvf[i], C.fvf_n[i]);
    fprintf(stderr, "\n[census] draw flags:");
    for (int i = 0; i < C.ndpflags; i++) fprintf(stderr, " %lX", C.dpflags[i]);
    fprintf(stderr, "\n[census] SetTexture by stage:");
    for (int i = 0; i < 8; i++)
        if (C.settex[i] || C.settex_null[i]) fprintf(stderr, " %d: %ld (+%ld NULL)", i, C.settex[i], C.settex_null[i]);
    fprintf(stderr, "\n[census] Texture2::Load x%ld, GetHandle x%ld\n", C.load, C.gethandle);
    for (int i = 0; i < C.nfmt; i++)
        fprintf(stderr, "[census] texture format: %lu-bit flags %lX masks %lX %lX %lX %lX%s caps %lX caps2 %lX: %ld textures\n",
                C.fmt[i].bpp, C.fmt[i].flags, C.fmt[i].r, C.fmt[i].g, C.fmt[i].b, C.fmt[i].a,
                C.fmt[i].ck ? " colour-keyed" : "", C.fmt[i].caps, C.fmt[i].caps2, C.fmt[i].n);
    fprintf(stderr, "[census] clears (flags: n) Clear:");
    for (int i = 0; i < 8; i++) if (C.clear[i]) fprintf(stderr, " %d: %ld", i, C.clear[i]);
    fprintf(stderr, " Clear2:");
    for (int i = 0; i < 8; i++) if (C.clear2[i]) fprintf(stderr, " %d: %ld", i, C.clear2[i]);
    fprintf(stderr, "\n[census] 2D (outside / inside a scene):\n");
    for (int w = 0; w < 3; w++)
        fprintf(stderr, "  to %-7s Blt %ld/%ld  BltFast %ld/%ld  Lock %ld/%ld\n", wname[w], C.blt[w][0], C.blt[w][1],
                C.bltfast[w][0], C.bltfast[w][1], C.lock[w][0], C.lock[w][1]);
}
