#include "hooks.hpp"
#include "common.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace dsfix {

struct FlickerLightOffsets {
    uint32_t lightFieldPtr     = 0x238;
    uint32_t jitterFactor      = 0x20;
    uint32_t sineWave          = 0x24;
    uint32_t minIntensity      = 0x28;
    uint32_t maxIntensity      = 0x2c;
    uint32_t sineFrequency     = 0x30;
    uint32_t sineAmplitude     = 0x34;
    uint32_t sineBase          = 0x38;
    uint32_t smoothInterpolate = 0x3c;
};

static uintptr_t           g_flickerLightVtblVa = 0;
static FlickerLightOffsets g_flOff;

using PFN_LightInit = void(*)(void* lightRes, void* light, uint32_t flags);
static constexpr size_t kMaxLightHooks = 16;
static PFN_LightInit g_origLightInit[kMaxLightHooks] = {};

static void SoftenLightIfFlicker(void* light) {
    if (!g_cfg.softenFlickerLights && !g_cfg.flickerLightSteady) return;
    __try {
        uintptr_t l = reinterpret_cast<uintptr_t>(light);
        if (!IsValidPtr(l)) return;
        uintptr_t fl = *reinterpret_cast<const uintptr_t*>(l + g_flOff.lightFieldPtr);
        if (!IsValidPtr(fl)) return;
        if (*reinterpret_cast<const uintptr_t*>(fl) != g_flickerLightVtblVa) return;

        float*   pJit  = reinterpret_cast<float*>(fl + g_flOff.jitterFactor);
        uint8_t* pSw   = reinterpret_cast<uint8_t*>(fl + g_flOff.sineWave);
        float*   pMin  = reinterpret_cast<float*>(fl + g_flOff.minIntensity);
        float*   pMax  = reinterpret_cast<float*>(fl + g_flOff.maxIntensity);
        float*   pFreq = reinterpret_cast<float*>(fl + g_flOff.sineFrequency);
        float*   pAmp  = reinterpret_cast<float*>(fl + g_flOff.sineAmplitude);
        float*   pBase = reinterpret_cast<float*>(fl + g_flOff.sineBase);
        uint8_t* pSm   = reinterpret_cast<uint8_t*>(fl + g_flOff.smoothInterpolate);

        if (!std::isfinite(*pJit) || !std::isfinite(*pFreq) || !std::isfinite(*pMin) || !std::isfinite(*pMax))
            return;

        float oldJit = *pJit, oldFreq = *pFreq, oldMin = *pMin, oldMax = *pMax;
        uint8_t oldSm = *pSm, oldSw = *pSw;

        if (g_cfg.flickerLightSteady) {
            *pJit  = 0.0f;
            *pSw   = 0;
            *pMin  = 1.0f;
            *pMax  = 1.0f;
            *pAmp  = 0.0f;
            *pBase = 1.0f;
            *pSm   = 1;
        } else {
            *pJit = oldJit * g_cfg.flickerLightJitterScale;
            if (*pFreq > g_cfg.flickerLightMaxFreq) *pFreq = g_cfg.flickerLightMaxFreq;
            if (g_cfg.flickerLightForceSmooth) *pSm = 1;
        }

        if (g_cfg.log) {
            Log("[FlickerLight] Softened fl=%p sw=%u jit=%.2f->%.2f freq=%.2f->%.2f sm=%u->%u range=%.2f..%.2f",
                reinterpret_cast<void*>(fl), oldSw, oldJit, *pJit, oldFreq, *pFreq, oldSm, *pSm, oldMin, oldMax);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

template <size_t Idx>
static void Hook_LightInit(void* res, void* light, uint32_t flags) {
    g_origLightInit[Idx](res, light, flags);
    SoftenLightIfFlicker(light);
}

static PFN_LightInit kLightHookTable[kMaxLightHooks] = {
    &Hook_LightInit<0>,  &Hook_LightInit<1>,  &Hook_LightInit<2>,  &Hook_LightInit<3>,
    &Hook_LightInit<4>,  &Hook_LightInit<5>,  &Hook_LightInit<6>,  &Hook_LightInit<7>,
    &Hook_LightInit<8>,  &Hook_LightInit<9>,  &Hook_LightInit<10>, &Hook_LightInit<11>,
    &Hook_LightInit<12>, &Hook_LightInit<13>, &Hook_LightInit<14>, &Hook_LightInit<15>,
};

static bool ExtractLightFieldOffset(const PeImage& exe, uintptr_t leaRefRva, uint32_t* outOffset) {
    // Pattern shortly after `lea rcx, [rip + FlickerLightRTTI]` inside Light::InitFromResource:
    //   mov rcx, qword ptr [rbx/r.. + disp32]   ; 48 8B (88..8F) disp32
    const uint8_t* code = exe.RvaToPtr(leaRefRva, 0x80);
    if (!code) return false;
    for (size_t i = 0; i + 7 <= 0x80; ++i) {
        if (code[i] == 0x48 && code[i + 1] == 0x8B && (code[i + 2] >= 0x88 && code[i + 2] <= 0x8F)) {
            uint32_t disp = 0;
            memcpy(&disp, code + i + 3, 4);
            if (disp >= 0x100 && disp <= 0x800) {
                *outOffset = disp;
                return true;
            }
        }
    }
    return false;
}

bool InstallLightHooks(const PeImage& exe) {
    if (!g_cfg.softenFlickerLights && !g_cfg.flickerLightSteady) {
        Log("[FlickerLight] Disabled by config.");
        return true;
    }

    DecimaClassInfo flInfo;
    if (!exe.ResolveDecimaClass("FlickerLight", &flInfo)) {
        Log("[FlickerLight] WARN: Could not resolve Decima RTTI 'FlickerLight'; skipped.");
        return false;
    }
    g_flickerLightVtblVa = exe.ImageBase() + flInfo.vtableRva;

    // Resolve all field offsets directly from Decima RTTI property table
    if (flInfo.propTableRva) {
        exe.FindRttiPropertyOffset(flInfo.propTableRva, "JitterFactor",      &g_flOff.jitterFactor);
        exe.FindRttiPropertyOffset(flInfo.propTableRva, "SineWave",          &g_flOff.sineWave);
        exe.FindRttiPropertyOffset(flInfo.propTableRva, "MinIntensity",      &g_flOff.minIntensity);
        exe.FindRttiPropertyOffset(flInfo.propTableRva, "MaxIntensity",      &g_flOff.maxIntensity);
        exe.FindRttiPropertyOffset(flInfo.propTableRva, "SineFrequency",     &g_flOff.sineFrequency);
        exe.FindRttiPropertyOffset(flInfo.propTableRva, "SineAmplitude",     &g_flOff.sineAmplitude);
        exe.FindRttiPropertyOffset(flInfo.propTableRva, "SineBase",          &g_flOff.sineBase);
        exe.FindRttiPropertyOffset(flInfo.propTableRva, "SmoothInterpolate", &g_flOff.smoothInterpolate);
    }

    // Locate Light::InitFromResource via `lea rcx, [rip + FlickerLightRTTI]`
    auto refs = exe.FindRipLeaRefs(flInfo.rttiRva);
    uintptr_t rootInitFn = 0;
    uintptr_t rootLeaRef = 0;
    for (uintptr_t r : refs) {
        uintptr_t fb = 0, fe = 0;
        if (!exe.FindFunctionBounds(r, &fb, &fe)) continue;
        auto slots = exe.FindVTableSlotsForFunc(fb);
        if (!slots.empty()) {
            rootInitFn = fb;
            rootLeaRef = r;
            break;
        }
    }
    if (!rootInitFn) {
        Log("[FlickerLight] WARN: Could not locate Light::InitFromResource from RTTI xref; skipped.");
        return false;
    }

    uint32_t extractedPtrOff = 0;
    if (ExtractLightFieldOffset(exe, rootLeaRef, &extractedPtrOff)) {
        g_flOff.lightFieldPtr = extractedPtrOff;
    }

    Log("[FlickerLight] Resolved vt=0x%llx rootInit=0x%llx fieldOff=0x%x (jit=0x%x sw=0x%x min=0x%x max=0x%x freq=0x%x amp=0x%x base=0x%x sm=0x%x)",
        static_cast<unsigned long long>(flInfo.vtableRva),
        static_cast<unsigned long long>(rootInitFn),
        g_flOff.lightFieldPtr, g_flOff.jitterFactor, g_flOff.sineWave,
        g_flOff.minIntensity, g_flOff.maxIntensity, g_flOff.sineFrequency,
        g_flOff.sineAmplitude, g_flOff.sineBase, g_flOff.smoothInterpolate);

    // BFS walk over direct E8 callers (depth <= 3) to hook Light::InitFromResource and all subclass overrides
    std::vector<uintptr_t> visited;
    std::vector<uintptr_t> slotsToHook;
    std::vector<std::pair<uintptr_t, int>> queue;
    queue.push_back({ rootInitFn, 0 });
    visited.push_back(rootInitFn);

    while (!queue.empty()) {
        auto cur = queue.front();
        queue.erase(queue.begin());

        auto slots = exe.FindVTableSlotsForFunc(cur.first);
        for (uintptr_t s : slots) {
            if (std::find(slotsToHook.begin(), slotsToHook.end(), s) == slotsToHook.end()) {
                slotsToHook.push_back(s);
            }
        }

        if (cur.second >= 3) continue;
        auto callers = exe.FindDirectCallers(cur.first);
        for (uintptr_t caller : callers) {
            if (std::find(visited.begin(), visited.end(), caller) == visited.end()) {
                visited.push_back(caller);
                queue.push_back({ caller, cur.second + 1 });
            }
        }
    }

    size_t hooked = 0;
    for (size_t i = 0; i < slotsToHook.size() && hooked < kMaxLightHooks; ++i) {
        char label[32] = {};
        snprintf(label, sizeof(label), "LightInit%zu", hooked);
        if (PatchVTableSlot(label, exe, slotsToHook[i],
                            reinterpret_cast<void*>(kLightHookTable[hooked]),
                            reinterpret_cast<void**>(&g_origLightInit[hooked]))) {
            hooked++;
        }
    }
    if (slotsToHook.size() > kMaxLightHooks) {
        Log("[FlickerLight] WARN: Found %zu slots, capped at %zu.", slotsToHook.size(), kMaxLightHooks);
    }
    return hooked > 0;
}

} // namespace dsfix
