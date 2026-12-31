#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstddef>

namespace dsfix {

constexpr const char* kModName    = "DSDC-FlickerFix";
constexpr const char* kModVersion = "1.0.0";

struct Config {
    // System 1: Menu / Text UI Animation
    bool  fixAllLoops        = true;
    float minAlpha           = 0.15f;
    bool  fixSoftBlink       = true;
    bool  fixHardBlink       = true;
    bool  fixBlink1          = false;

    // System 2: HUD Blinker Animation
    bool  fixHudBlinkers       = true;
    bool  fixHudStrobeBursts   = true;
    bool  fixHudNonLoopStrobes = false;
    float hudMaxBlinkFrames    = 2.0f;
    float hudMinFlickerAlpha   = 0.05f;

    // System 3: 3D FlickerLight Softening (opt-in via config)
    bool  softenFlickerLights     = false;
    bool  flickerLightForceSmooth = true;
    bool  flickerLightSteady      = false;
    float flickerLightMaxFreq     = 0.5f;
    float flickerLightJitterScale = 0.0f;

    // System 4: DLSS Modern Parameter Override (opt-in via config)
    bool     dlssTweaks                = false;
    bool     dlssAutoExposure          = true;
    bool     dlssDisableDoSharpening   = true;
    bool     dlssForceNeutralSharpness = false;
    bool     dlssForceDLAA             = false;
    uint32_t dlssPreset                = 11; // 11 = Transformer Preset K

    // General / Diagnostics
    bool log = false;
    char chainLoadDll[MAX_PATH] = {};
};

extern Config    g_cfg;
extern HINSTANCE g_selfModule;
extern uintptr_t g_exeBase;
extern char      g_dllDir[MAX_PATH];
extern char      g_logPath[MAX_PATH];
extern HANDLE    g_shutdownEvent;

// Paths & Config (safe to call from DllMain - uses pure Win32 file I/O, UTF-8 BOM tolerant)
void InitPathsAndConfig(HMODULE self);

// Thread-safe SRWLOCK logger (no-op when g_cfg.log == false)
void LogInit(bool truncate);
void Log(const char* fmt, ...);

// Pointer & memory safety helpers
inline bool IsValidPtr(uintptr_t p) {
    return p >= 0x10000ULL && p < 0x0000800000000000ULL;
}

bool SafeReadPtr(uintptr_t addr, uintptr_t* out);
bool SafeReadU32(uintptr_t addr, uint32_t* out);

// Lock-free power-of-2 open-addressing seen-pointer cache with overflow warning
template <size_t N>
class SeenCache {
    static_assert((N & (N - 1)) == 0, "SeenCache size must be power of two");
public:
    bool MarkSeen(uintptr_t key, const char* warnLabel) {
        if (key == 0) return false;
        size_t idx = ((key >> 3) * 11400714819323198485ULL) & (N - 1);
        for (size_t probe = 0; probe < 32; ++probe) {
            size_t slot = (idx + probe) & (N - 1);
            uintptr_t cur = static_cast<uintptr_t>(
                InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(&m_table[slot]), 0, 0));
            if (cur == key) return false;
            if (cur == 0) {
                if (InterlockedCompareExchange64(
                        reinterpret_cast<volatile LONG64*>(&m_table[slot]),
                        static_cast<LONG64>(key), 0) == 0) {
                    return true;
                }
                cur = static_cast<uintptr_t>(m_table[slot]);
                if (cur == key) return false;
            }
        }
        if (InterlockedCompareExchange(&m_warnedFull, 1, 0) == 0 && warnLabel) {
            Log("WARN: [%s] SeenCache (%zu slots) probe limit hit; skipping duplicates gracefully.", warnLabel, N);
        }
        return false;
    }

    void Clear() {
        for (size_t i = 0; i < N; ++i) m_table[i] = 0;
        m_warnedFull = 0;
    }

private:
    volatile uintptr_t m_table[N] = {};
    volatile LONG      m_warnedFull = 0;
};

} // namespace dsfix
