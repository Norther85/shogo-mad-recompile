/*
 * audio_where: where does a process's sound go, and does it reach the jack?
 *  1. every active output device, which default roles it holds (console,
 *     multimedia, communications) and every audio session on it with its
 *     process, volume, mute and peak -- once per second;
 *  2. a loopback recording of the default output (the final mix Windows
 *     sends to the device, after every app's volume): its peak per second,
 *     and the whole thing as a WAV file.
 * If a process's session peaks but the loopback is silent, Windows drops it
 * between the session and the device; if both peak, the sound reaches the
 * device and anything missing is past it.
 *
 *   audio_where [--fix exe-name] [seconds=10] [out.wav]
 * Build: tools\cl32.bat tools\audio_where.c /Fe:tools\audio_where.exe ole32.lib
 */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmreg.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

static const GUID MY_IID_IAudioSessionManager2 = {0x77AA99A0,0x1BD6,0x484F,{0x8B,0xC7,0x2C,0x65,0x4C,0x9A,0x9B,0x6F}};
static const GUID MY_IID_IAudioSessionControl2 = {0xBFB7FF88,0x7239,0x4FC9,{0x8F,0xA2,0x07,0xC9,0x50,0xBE,0x9C,0x6D}};
static const GUID MY_IID_IAudioMeterInformation = {0xC02216F6,0x8C67,0x4B5B,{0x9D,0x00,0xD0,0x08,0xE7,0x3E,0x00,0x64}};
static const GUID MY_IID_ISimpleAudioVolume     = {0x87CE5498,0x68D6,0x44E5,{0x92,0x15,0x6D,0xA4,0x7E,0xF8,0x83,0xD8}};
static const GUID MY_IID_IChannelAudioVolume   = {0x1C158861,0xB533,0x4B30,{0xB1,0xCF,0xE8,0x53,0xE5,0x1C,0x59,0xB8}};
static const GUID MY_IID_IMMDeviceEnumerator    = {0xA95664D2,0x9614,0x4F35,{0xA7,0x46,0xDE,0x8D,0xB6,0x36,0x17,0xE6}};
static const GUID MY_CLSID_MMDeviceEnumerator   = {0xBCDE0395,0xE52F,0x467C,{0x8E,0x3D,0xC4,0x57,0x92,0x91,0x69,0x2E}};
static const GUID MY_IID_IAudioClient           = {0x1CB9AD4C,0xDBFA,0x4C32,{0xB1,0x78,0xC2,0xF5,0x68,0xA7,0x03,0xB2}};
static const GUID MY_IID_IAudioCaptureClient    = {0xC8ADBD64,0xE71E,0x48A0,{0xA4,0xDE,0x18,0x5C,0x39,0x5C,0xD3,0x17}};
static const GUID MY_FLOAT = {0x00000003,0x0000,0x0010,{0x80,0x00,0x00,0xAA,0x00,0x38,0x9B,0x71}};

static void proc_name(DWORD pid, char* out, int n) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    DWORD len = (DWORD)n;
    out[0] = 0;
    if (h) { QueryFullProcessImageNameA(h, 0, out, &len); CloseHandle(h); }
    char* b = strrchr(out, '\\');
    if (b) memmove(out, b + 1, strlen(b));
    if (!out[0]) snprintf(out, n, pid ? "pid %lu" : "system", pid);
}

static void dev_name(IMMDevice* d, wchar_t* out, int n) {
    IPropertyStore* ps = NULL;
    out[0] = 0;
    if (SUCCEEDED(IMMDevice_OpenPropertyStore(d, STGM_READ, &ps))) {
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(IPropertyStore_GetValue(ps, &PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR)
            lstrcpynW(out, v.pwszVal, n);
        PropVariantClear(&v);
        IPropertyStore_Release(ps);
    }
}

static const char* g_fix;   /* --fix NAME: set NAME's channel volumes to 100% */
#define MAXDEV 16
static IMMDevice* g_dev[MAXDEV];
static IAudioSessionManager2* g_sm[MAXDEV];
static int g_ndev;

static void sessions(int d) {
    IAudioSessionEnumerator* se = NULL;
    int n = 0;
    if (FAILED(IAudioSessionManager2_GetSessionEnumerator(g_sm[d], &se))) return;
    IAudioSessionEnumerator_GetCount(se, &n);
    for (int i = 0; i < n; i++) {
        IAudioSessionControl* c = NULL;
        IAudioSessionControl2* c2 = NULL;
        if (FAILED(IAudioSessionEnumerator_GetSession(se, i, &c))) continue;
        IAudioSessionControl_QueryInterface(c, &MY_IID_IAudioSessionControl2, (void**)&c2);
        DWORD pid = 0;
        if (c2) IAudioSessionControl2_GetProcessId(c2, &pid);
        AudioSessionState st = AudioSessionStateInactive;
        IAudioSessionControl_GetState(c, &st);
        IAudioMeterInformation* m = NULL;
        ISimpleAudioVolume* v = NULL;
        float peak = 0, vol = 0;
        BOOL mute = 0;
        IAudioSessionControl_QueryInterface(c, &MY_IID_IAudioMeterInformation, (void**)&m);
        IAudioSessionControl_QueryInterface(c, &MY_IID_ISimpleAudioVolume, (void**)&v);
        if (m) IAudioMeterInformation_GetPeakValue(m, &peak), IAudioMeterInformation_Release(m);
        if (v) ISimpleAudioVolume_GetMasterVolume(v, &vol), ISimpleAudioVolume_GetMute(v, &mute), ISimpleAudioVolume_Release(v);
        if (st == AudioSessionStateActive && pid) {
            char name[MAX_PATH];
            proc_name(pid, name, sizeof name);
            printf("   [dev %d] %-14s peak=%.3f vol=%3.0f%%%s", d, name, peak, vol * 100, mute ? " MUTED" : "");
            IChannelAudioVolume* cv = NULL;
            if (SUCCEEDED(IAudioSessionControl_QueryInterface(c, &MY_IID_IChannelAudioVolume, (void**)&cv)) && cv) {
                UINT32 nc = 0;
                IChannelAudioVolume_GetChannelCount(cv, &nc);
                printf(" channels:");
                for (UINT32 k = 0; k < nc && k < 8; k++) { float x = 0; IChannelAudioVolume_GetChannelVolume(cv, k, &x); printf(" %.0f%%", x * 100); }
                if (g_fix && strstr(name, g_fix)) {
                    float to = getenv("AW_VALUE") ? (float)atof(getenv("AW_VALUE")) : 1.0f;   /* AW_VALUE=0: recreate the silent state */
                    for (UINT32 k = 0; k < nc && k < 8; k++) IChannelAudioVolume_SetChannelVolume(cv, k, to, NULL);
                    printf(" -> all set to %.0f%%", to * 100);
                }
                IChannelAudioVolume_Release(cv);
            }
            printf("\n");
        }
        if (c2) IAudioSessionControl2_Release(c2);
        IAudioSessionControl_Release(c);
    }
    IAudioSessionEnumerator_Release(se);
}

int main(int argc, char** argv) {
    if (argc > 2 && !strcmp(argv[1], "--fix")) g_fix = argv[2], argv += 2, argc -= 2;
    int secs = argc > 1 ? atoi(argv[1]) : 10;
    const char* wav = argc > 2 ? argv[2] : NULL;
    setvbuf(stdout, NULL, _IONBF, 0);
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = NULL;
    if (FAILED(CoCreateInstance(&MY_CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &MY_IID_IMMDeviceEnumerator, (void**)&en)))
        return 1;
    wchar_t defid[3][256] = {{0}};
    for (int r = 0; r < 3; r++) {
        IMMDevice* d = NULL;
        LPWSTR id = NULL;
        if (SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, eRender, (ERole)r, &d)) &&
            SUCCEEDED(IMMDevice_GetId(d, &id)))
            lstrcpynW(defid[r], id, 256), CoTaskMemFree(id);
        if (d) IMMDevice_Release(d);
    }
    IMMDeviceCollection* col = NULL;
    UINT nd = 0;
    IMMDeviceEnumerator_EnumAudioEndpoints(en, eRender, DEVICE_STATE_ACTIVE, &col);
    IMMDeviceCollection_GetCount(col, &nd);
    for (UINT i = 0; i < nd && g_ndev < MAXDEV; i++) {
        IMMDevice* d = NULL;
        LPWSTR id = NULL;
        wchar_t nm[256];
        IMMDeviceCollection_Item(col, i, &d);
        IMMDevice_GetId(d, &id);
        dev_name(d, nm, 256);
        printf("dev %d: %ls%s%s%s\n", g_ndev, nm, !lstrcmpW(id, defid[0]) ? "  [default]" : "",
               !lstrcmpW(id, defid[1]) ? "  [default multimedia]" : "", !lstrcmpW(id, defid[2]) ? "  [default communications]" : "");
        CoTaskMemFree(id);
        if (FAILED(IMMDevice_Activate(d, &MY_IID_IAudioSessionManager2, CLSCTX_ALL, NULL, (void**)&g_sm[g_ndev]))) g_sm[g_ndev] = NULL;
        g_dev[g_ndev++] = d;
    }

    /* the loopback of the default (console) output */
    IMMDevice* def = NULL;
    IAudioClient* ac = NULL;
    IAudioCaptureClient* cc = NULL;
    WAVEFORMATEX* fmt = NULL;
    IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, eRender, eConsole, &def);
    if (FAILED(IMMDevice_Activate(def, &MY_IID_IAudioClient, CLSCTX_ALL, NULL, (void**)&ac)) ||
        FAILED(IAudioClient_GetMixFormat(ac, &fmt)) ||
        FAILED(IAudioClient_Initialize(ac, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 10000000, 0, fmt, NULL)) ||
        FAILED(IAudioClient_GetService(ac, &MY_IID_IAudioCaptureClient, (void**)&cc))) {
        printf("loopback capture failed\n");
        return 1;
    }
    int isfloat = fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
                  (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && IsEqualGUID(&((WAVEFORMATEXTENSIBLE*)fmt)->SubFormat, &MY_FLOAT));
    printf("loopback of the default output: %lu Hz, %u ch, %u bit%s\n", fmt->nSamplesPerSec, fmt->nChannels,
           fmt->wBitsPerSample, isfloat ? " float" : "");
    FILE* f = wav ? fopen(wav, "wb") : NULL;
    unsigned long data = 0;
    if (f) { char hdr[44] = {0}; fwrite(hdr, 1, 44, f); }
    IAudioClient_Start(ac);
    for (int s = 0; s < secs; s++) {
        float peak = 0;
        double sum = 0;
        unsigned long frames = 0;
        DWORD t0 = GetTickCount();
        while (GetTickCount() - t0 < 1000) {
            Sleep(10);
            UINT32 n = 0;
            while (SUCCEEDED(IAudioCaptureClient_GetNextPacketSize(cc, &n)) && n) {
                BYTE* p; UINT32 got; DWORD fl;
                if (FAILED(IAudioCaptureClient_GetBuffer(cc, &p, &got, &fl, NULL, NULL))) break;
                if (!(fl & AUDCLNT_BUFFERFLAGS_SILENT) && isfloat) {
                    float* x = (float*)p;
                    for (UINT32 k = 0; k < got * fmt->nChannels; k++) {
                        float a = fabsf(x[k]);
                        if (a > peak) peak = a;
                        sum += (double)x[k] * x[k];
                    }
                }
                if (f && isfloat) {   /* as 16-bit PCM */
                    float* x = (float*)p;
                    for (UINT32 k = 0; k < got * fmt->nChannels; k++) {
                        float a = (fl & AUDCLNT_BUFFERFLAGS_SILENT) ? 0 : x[k];
                        short v = (short)(a > 1 ? 32767 : a < -1 ? -32768 : a * 32767);
                        fwrite(&v, 2, 1, f);
                        data += 2;
                    }
                }
                frames += got;
                IAudioCaptureClient_ReleaseBuffer(cc, got);
            }
        }
        double rms = frames ? sqrt(sum / (frames * fmt->nChannels)) : 0;
        printf("t=%2ds  OUTPUT MIX peak=%.3f rms=%.4f (%lu frames)\n", s, peak, rms, frames);
        for (int d = 0; d < g_ndev; d++) if (g_sm[d]) sessions(d);
    }
    IAudioClient_Stop(ac);
    if (f) {
        unsigned long riff = 36 + data, sr = fmt->nSamplesPerSec, br = sr * fmt->nChannels * 2, sixteen = 16;
        unsigned short pcm = 1, ch = fmt->nChannels, ba = (unsigned short)(ch * 2), bits = 16;
        fseek(f, 0, SEEK_SET);
        fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
        fwrite(&sixteen, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f);
        fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
        fclose(f);
        printf("wrote %s\n", wav);
    }
    return 0;
}
