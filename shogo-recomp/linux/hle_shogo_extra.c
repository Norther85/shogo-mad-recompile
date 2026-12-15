/*
 * hle_shogo_extra.c - Win32 imports ShogoSrv.exe binds that runtime/win32hle
 * does not answer (yet). Mostly MFC 4.x housekeeping for a console window no
 * one sees on a headless Linux box: window properties, scroll bars, mapping
 * modes, the clipboard format MFC registers at start. Each answer is what a
 * window with nothing on screen would give; none of it reaches game logic.
 *
 * Registered after win32hle's own modules, so a name win32hle learns later
 * wins and these drop out on their own. Candidates to upstream into
 * pcrecomp/runtime/win32hle once they've proven themselves here.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include "win32hle.h"

static recomp_func_t find_fn(const win32hle_shim *t, const char *name) {
    for (; t->name; t++) if (!strcmp(t->name, name)) return t->fn;
    return NULL;
}

/* ---- user32 ------------------------------------------------------------- */
static void u_RegisterClipboardFormatA(void) {
    static uint32_t next = 0xC100;
    RET(next++, 1);
}
static void u_CharNextA(void) {
    uint32_t p = A32(0);
    RET(p && *(const char *)hle_ptr(p) ? p + 1 : p, 1);
}
static void u_GetMessagePos(void)  { int x = 0, y = 0; hle_input_position(&x, &y); RET(((uint32_t)(y & 0xFFFF) << 16) | (uint32_t)(x & 0xFFFF), 0); }
static void u_GetMessageTime(void) { RET(hle_ticks_ms(), 0); }

/* Window properties: (hwnd, name or atom) -> value. */
#define MAX_PROPS 256
static struct { uint32_t hwnd, atom; char name[64]; uint32_t value; int used; } g_prop[MAX_PROPS];
static int prop_find(uint32_t hwnd, uint32_t key, int make) {
    const char *nm = key >= 0x10000u ? (const char *)hle_ptr(key) : NULL;
    int free_slot = -1;
    for (int i = 0; i < MAX_PROPS; i++) {
        if (!g_prop[i].used) { if (free_slot < 0) free_slot = i; continue; }
        if (g_prop[i].hwnd != hwnd) continue;
        if (nm ? !strcasecmp(g_prop[i].name, nm) : g_prop[i].atom == key) return i;
    }
    if (!make || free_slot < 0) return -1;
    g_prop[free_slot].used = 1, g_prop[free_slot].hwnd = hwnd, g_prop[free_slot].atom = nm ? 0 : key;
    snprintf(g_prop[free_slot].name, sizeof g_prop[0].name, "%s", nm ? nm : "");
    return free_slot;
}
static void u_SetPropA(void)    { int i = prop_find(A32(0), A32(1), 1); if (i < 0) RET(0, 3); g_prop[i].value = A32(2); RET(1, 3); }
static void u_GetPropA(void)    { int i = prop_find(A32(0), A32(1), 0); RET(i < 0 ? 0 : g_prop[i].value, 2); }
static void u_RemovePropA(void) { int i = prop_find(A32(0), A32(1), 0); if (i < 0) RET(0, 2); g_prop[i].used = 0; RET(g_prop[i].value, 2); }

static void u_IsChild(void) {
    uint32_t parent = A32(0), w = A32(1);
    for (int depth = 0; w && depth < 64; depth++) {
        w = hle_window_parent(w);
        if (w == parent) RET(1, 2);
    }
    RET(0, 2);
}
static void u_IsIconic(void)            { RET(0, 1); }
static void u_IsWindowUnicode(void)     { RET(0, 1); }
static void u_GetClassLongA(void)       { RET(0, 2); }
static void u_GetLastActivePopup(void)  { RET(A32(0), 1); }
static void u_GetKeyboardLayout(void)   { RET(0x04090409u, 1); }
static void u_MapVirtualKeyExA(void)    { RET(0, 3); }
static void u_UnregisterClassA(void)    { RET(1, 2); }
static void u_ShowOwnedPopups(void)     { RET(1, 2); }
static void u_HideCaret(void)           { RET(1, 1); }
static void u_ShowCaret(void)           { RET(1, 1); }
static void u_SetScrollPos(void)        { RET(0, 4); }
static void u_SetScrollRange(void)      { RET(1, 5); }
static void u_SetScrollInfo(void)       { RET(0, 3); }
static void u_GetScrollPos(void)        { RET(0, 2); }
static void u_ShowScrollBar(void)       { RET(1, 3); }
static void u_ScrollWindow(void)        { RET(1, 5); }
static void u_DrawFocusRect(void)       { RET(1, 2); }
static void u_GrayStringA(void)         { RET(1, 9); }
static void u_TabbedTextOutA(void)      { RET(0, 8); }
static void u_CopyAcceleratorTableA(void) { RET(0, 3); }
static void u_SetMenuItemBitmaps(void)  { RET(1, 5); }
static void u_GetMenuCheckMarkDimensions(void) { RET(0x000D000Du, 0); }
static void u_GetNextDlgGroupItem(void) { RET(A32(1), 3); }
static void u_ExcludeUpdateRgn(void)    { RET(1 /* NULLREGION */, 2); }

/* SystemParametersInfoA: the work area; anything else is "not supported". */
static void u_SystemParametersInfoA(void) {
    uint32_t action = A32(0), out = A32(2);
    if (action == 0x30 /* SPI_GETWORKAREA */ && out) {
        MEM32(out) = 0, MEM32(out + 4) = 0, MEM32(out + 8) = 1024, MEM32(out + 12) = 768;
        RET(1, 4);
    }
    RET(0, 4);
}

/* Dialog units: the base 6x13 of MS Sans Serif 8. */
static void u_MapDialogRect(void) {
    uint32_t r = A32(1);
    if (!r) RET(0, 2);
    MEM32(r)      = (uint32_t)((int32_t)MEM32(r) * 6 / 4);
    MEM32(r + 4)  = (uint32_t)((int32_t)MEM32(r + 4) * 13 / 8);
    MEM32(r + 8)  = (uint32_t)((int32_t)MEM32(r + 8) * 6 / 4);
    MEM32(r + 12) = (uint32_t)((int32_t)MEM32(r + 12) * 13 / 8);
    RET(1, 2);
}

#define WM_SETTEXT 0x000C
#define WM_GETTEXT 0x000D
static void u_GetDlgItemInt(void) {                     /* (dlg, id, &ok, signed) */
    uint32_t item = hle_dialog_item(A32(0), A32(1)), ok = A32(2);
    uint32_t mark = hle_scratch_mark(), buf = hle_scratch(64);
    int got = item ? (int)hle_send(item, WM_GETTEXT, 64, buf) : 0;
    char *end = NULL;
    long v = got > 0 ? strtol((const char *)hle_ptr(buf), &end, 10) : 0;
    int good = got > 0 && end && end != (const char *)hle_ptr(buf) && (A32(3) || v >= 0);
    hle_scratch_release(mark);
    if (ok) MEM32(ok) = (uint32_t)good;
    RET(good ? (uint32_t)v : 0, 4);
}
static void u_SetDlgItemInt(void) {                     /* (dlg, id, value, signed) */
    uint32_t item = hle_dialog_item(A32(0), A32(1));
    if (!item) RET(0, 4);
    char s[16];
    if (A32(3)) snprintf(s, sizeof s, "%d", (int32_t)A32(2)); else snprintf(s, sizeof s, "%u", A32(2));
    uint32_t mark = hle_scratch_mark();
    hle_send(item, WM_SETTEXT, 0, hle_scratch_copy(s, (uint32_t)strlen(s) + 1));
    hle_scratch_release(mark);
    RET(1, 4);
}

/* DefDlgProcA on a window that is not one of win32hle's dialogs (MFC routes
 * its own dialog classes here): what DefWindowProcA does. Same 4 args. */
static recomp_func_t g_DefWindowProcA, g_GetDC;
static void u_DefDlgProcA(void)  { g_DefWindowProcA(); }
static void u_GetWindowDC(void)  { g_GetDC(); }

/* ---- gdi32: mapping modes and clipping on a surface nobody sees --------- */
static void put_xy(uint32_t p, int32_t x, int32_t y) { if (p) MEM32(p) = (uint32_t)x, MEM32(p + 4) = (uint32_t)y; }
static void g_SetMapMode(void)         { RET(1 /* MM_TEXT */, 2); }
static void g_GetMapMode(void)         { RET(1, 1); }
static void g_SetViewportExtEx(void)   { put_xy(A32(3), 1, 1); RET(1, 4); }
static void g_SetWindowExtEx(void)     { put_xy(A32(3), 1, 1); RET(1, 4); }
static void g_ScaleViewportExtEx(void) { put_xy(A32(5), 1, 1); RET(1, 6); }
static void g_ScaleWindowExtEx(void)   { put_xy(A32(5), 1, 1); RET(1, 6); }
static void g_OffsetViewportOrgEx(void){ put_xy(A32(3), 0, 0); RET(1, 4); }
static void g_GetViewportExtEx(void)   { put_xy(A32(1), 1, 1); RET(1, 2); }
static void g_GetWindowExtEx(void)     { put_xy(A32(1), 1, 1); RET(1, 2); }
static void g_LPtoDP(void)             { RET(1, 3); }
static void g_PtVisible(void)          { RET(1, 3); }
static void g_RectVisible(void)        { RET(1, 2); }
static void g_IntersectClipRect(void)  { RET(2 /* SIMPLEREGION */, 5); }
static void g_Escape(void)             { RET(0, 5); }
static void g_GetClipBox(void) {
    uint32_t r = A32(1);
    if (r) MEM32(r) = 0, MEM32(r + 4) = 0, MEM32(r + 8) = 640, MEM32(r + 12) = 480;
    RET(2, 2);
}
static void g_ExtTextOutA(void)        { RET(1, 8); }
static void g_CreateDIBitmap(void)     { fprintf(stderr, "[gdi] CreateDIBitmap: none on a headless host\n"); RET(0, 6); }

/* ---- kernel32 ----------------------------------------------------------- */
static void k_GetProfileStringA(void) {                 /* (app, key, default, out, size) -- win.ini */
    const char *def = ASTR(2) ? ASTR(2) : "";
    char *out = ASTR(3);
    uint32_t n = A32(4);
    if (!out || !n) RET(0, 5);
    snprintf(out, n, "%s", def);
    RET((uint32_t)strlen(out), 5);
}
static void k_TerminateThread(void) {
    fprintf(stderr, "[kernel32] TerminateThread(0x%X): left to finish on its own\n", A32(0));
    RET(1, 2);
}

/* ---- ole32 / oleaut32 --------------------------------------------------- */
static void o_CoRegisterMessageFilter(void) { if (A32(1)) MEM32(A32(1)) = 0; RET(0, 2); }
static void o_CoTaskMemAlloc(void)          { RETP(A32(0) ? hle_alloc(A32(0)) : NULL, 1); }
static void o_CoTaskMemFree(void)           { if (A32(0)) hle_free(APTR(0)); RETV(1); }
static void o_CoFreeUnusedLibraries(void)   { RETV(0); }
static void o_OleFlushClipboard(void)       { RET(0, 0); }
static void o_OleIsCurrentClipboard(void)   { RET(1 /* S_FALSE */, 1); }
static void o_CLSIDFromProgID(void)         { RET(0x800401F3u /* CO_E_CLASSSTRING */, 2); }
static void o_CoGetClassObject(void)        { if (A32(4)) MEM32(A32(4)) = 0; RET(0x80040154u /* REGDB_E_CLASSNOTREG */, 5); }
static void bstr(const void *src, uint32_t bytes) {
    uint8_t *b = (uint8_t *)hle_alloc(4 + bytes + 2);
    if (!b) { g_eax = 0; return; }
    *(uint32_t *)b = bytes;
    if (src) memcpy(b + 4, src, bytes);
    g_eax = hle_va(b + 4);
}
static void a_SysAllocStringLen(void)     { bstr(APTR(0), 2 * A32(1));                  g_esp += 4 + 8; }
static void a_SysAllocStringByteLen(void) { bstr(APTR(0), A32(1));                      g_esp += 4 + 8; }
static void a_SysStringLen(void)          { RET(A32(0) ? MEM32(A32(0) - 4) / 2 : 0, 1); }
static void a_OleCreateFontIndirect(void) { if (A32(2)) MEM32(A32(2)) = 0; RET(0x80004001u /* E_NOTIMPL */, 3); }

/* ---- wsock32 accept (ordinal 1): win32hle's SOCKET is fd + 0x1000 -------- */
static void w_accept(void) {                            /* (s, addr, &addrlen) */
    int fd = A32(0) >= 0x1000u ? (int)(A32(0) - 0x1000u) : -1;
    struct sockaddr_in sa;
    socklen_t len = sizeof sa;
    int c = fd >= 0 ? accept(fd, (struct sockaddr *)&sa, &len) : -1;
    if (c < 0 || c >= 0x10000) { if (c >= 0) close(c); RET(0xFFFFFFFFu, 3); }
    if (A32(1) && A32(2) && MEM32(A32(2)) >= 16) {
        uint8_t *o = (uint8_t *)APTR(1);
        memset(o, 0, 16);
        o[0] = 2; /* AF_INET, little-endian sin_family */
        memcpy(o + 2, &sa.sin_port, 2), memcpy(o + 4, &sa.sin_addr, 4);
        MEM32(A32(2)) = 16;
    }
    RET(0x1000u + (uint32_t)c, 3);
}

static const win32hle_shim g_extra[] = {
    { "RegisterClipboardFormatA", u_RegisterClipboardFormatA },
    { "CharNextA", u_CharNextA },
    { "GetMessagePos", u_GetMessagePos }, { "GetMessageTime", u_GetMessageTime },
    { "SetPropA", u_SetPropA }, { "GetPropA", u_GetPropA }, { "RemovePropA", u_RemovePropA },
    { "IsChild", u_IsChild }, { "IsIconic", u_IsIconic }, { "IsWindowUnicode", u_IsWindowUnicode },
    { "GetClassLongA", u_GetClassLongA }, { "GetLastActivePopup", u_GetLastActivePopup },
    { "GetKeyboardLayout", u_GetKeyboardLayout }, { "MapVirtualKeyExA", u_MapVirtualKeyExA },
    { "UnregisterClassA", u_UnregisterClassA }, { "ShowOwnedPopups", u_ShowOwnedPopups },
    { "HideCaret", u_HideCaret }, { "ShowCaret", u_ShowCaret },
    { "SetScrollPos", u_SetScrollPos }, { "SetScrollRange", u_SetScrollRange }, { "SetScrollInfo", u_SetScrollInfo },
    { "GetScrollPos", u_GetScrollPos }, { "ShowScrollBar", u_ShowScrollBar }, { "ScrollWindow", u_ScrollWindow },
    { "DrawFocusRect", u_DrawFocusRect }, { "GrayStringA", u_GrayStringA }, { "TabbedTextOutA", u_TabbedTextOutA },
    { "CopyAcceleratorTableA", u_CopyAcceleratorTableA }, { "SetMenuItemBitmaps", u_SetMenuItemBitmaps },
    { "GetMenuCheckMarkDimensions", u_GetMenuCheckMarkDimensions }, { "GetNextDlgGroupItem", u_GetNextDlgGroupItem },
    { "ExcludeUpdateRgn", u_ExcludeUpdateRgn }, { "SystemParametersInfoA", u_SystemParametersInfoA },
    { "MapDialogRect", u_MapDialogRect }, { "GetDlgItemInt", u_GetDlgItemInt }, { "SetDlgItemInt", u_SetDlgItemInt },
    { "DefDlgProcA", u_DefDlgProcA }, { "GetWindowDC", u_GetWindowDC },
    { "SetMapMode", g_SetMapMode }, { "GetMapMode", g_GetMapMode },
    { "SetViewportExtEx", g_SetViewportExtEx }, { "SetWindowExtEx", g_SetWindowExtEx },
    { "ScaleViewportExtEx", g_ScaleViewportExtEx }, { "ScaleWindowExtEx", g_ScaleWindowExtEx },
    { "OffsetViewportOrgEx", g_OffsetViewportOrgEx }, { "GetViewportExtEx", g_GetViewportExtEx },
    { "GetWindowExtEx", g_GetWindowExtEx }, { "LPtoDP", g_LPtoDP }, { "PtVisible", g_PtVisible },
    { "RectVisible", g_RectVisible }, { "IntersectClipRect", g_IntersectClipRect }, { "Escape", g_Escape },
    { "GetClipBox", g_GetClipBox }, { "ExtTextOutA", g_ExtTextOutA }, { "CreateDIBitmap", g_CreateDIBitmap },
    { "GetProfileStringA", k_GetProfileStringA }, { "TerminateThread", k_TerminateThread },
    { "CoRegisterMessageFilter", o_CoRegisterMessageFilter }, { "CoTaskMemAlloc", o_CoTaskMemAlloc },
    { "CoTaskMemFree", o_CoTaskMemFree }, { "CoFreeUnusedLibraries", o_CoFreeUnusedLibraries },
    { "OleFlushClipboard", o_OleFlushClipboard }, { "OleIsCurrentClipboard", o_OleIsCurrentClipboard },
    { "CLSIDFromProgID", o_CLSIDFromProgID }, { "CoGetClassObject", o_CoGetClassObject },
    { "oleaut32.dll#4", a_SysAllocStringLen }, { "SysAllocStringLen", a_SysAllocStringLen },
    { "oleaut32.dll#150", a_SysAllocStringByteLen }, { "SysAllocStringByteLen", a_SysAllocStringByteLen },
    { "oleaut32.dll#7", a_SysStringLen }, { "SysStringLen", a_SysStringLen },
    { "oleaut32.dll#420", a_OleCreateFontIndirect }, { "OleCreateFontIndirect", a_OleCreateFontIndirect },
    { "wsock32.dll#1", w_accept }, { "accept", w_accept },
    { NULL, NULL },
};

/* After win32hle's modules: only names nobody answered get these. */
void shogo_register_extra(void) {
    g_DefWindowProcA = find_fn(win32hle_user32, "DefWindowProcA");
    g_GetDC = find_fn(win32hle_gdidc, "GetDC");
    if (!g_DefWindowProcA || !g_GetDC) { fprintf(stderr, "win32hle lacks DefWindowProcA/GetDC\n"); exit(70); }
    for (const win32hle_shim *s = g_extra; s->name; s++) {
        if (hle_resolve(s->name)) continue;
        win32hle_shim one[2] = { *s, { NULL, NULL } };
        win32hle_register(one);
    }
}
