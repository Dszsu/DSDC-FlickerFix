#include "hooks.hpp"
#include "common.hpp"
#include <cmath>
#include <cstdio>

namespace dsfix {

static constexpr uintptr_t kHudBlinkerUpdateSlotOffset = 0x28;

using PFN_HudBlinkerUpdate = void(*)(void* obj);
static PFN_HudBlinkerUpdate oElemBlinkerUpdate = nullptr;
static PFN_HudBlinkerUpdate oLineBlinkerUpdate = nullptr;
static PFN_HudBlinkerUpdate oVertBlinkerUpdate = nullptr;

// Separate caches so non-looping curves can NEVER saturate looping curves
static SeenCache<65536> g_seenHudLoopCurves;
static SeenCache<65536> g_seenHudNonLoopCurves;

static bool SmoothStrobeBurstsInCurve(const char* kind, const char* tag, uintptr_t cv, uintptr_t ka, int32_t kc,
                                      uint8_t objLoop, uint8_t entryLoop, int32_t dur, float tEnd) {
    if (kc < 3 || kc > 64) return false;
    bool jitter[64] = {};
    bool anyJitter = false;
    for (int32_t i = 1; i < kc - 1; ++i) {
        float t0 = *reinterpret_cast<const float*>(ka + static_cast<size_t>(i - 1) * 24);
        float t1 = *reinterpret_cast<const float*>(ka + static_cast<size_t>(i) * 24);
        float t2 = *reinterpret_cast<const float*>(ka + static_cast<size_t>(i + 1) * 24);
        float v0 = *reinterpret_cast<const float*>(ka + static_cast<size_t>(i - 1) * 24 + 4);
        float v1 = *reinterpret_cast<const float*>(ka + static_cast<size_t>(i) * 24 + 4);
        float v2 = *reinterpret_cast<const float*>(ka + static_cast<size_t>(i + 1) * 24 + 4);
        if (!std::isfinite(t0) || !std::isfinite(t1) || !std::isfinite(t2) ||
            !std::isfinite(v0) || !std::isfinite(v1) || !std::isfinite(v2)) {
            return false;
        }
        float dt1 = t1 - t0;
        float dt2 = t2 - t1;
        float dv1 = v1 - v0;
        float dv2 = v2 - v1;
        if (dt1 > 0.0f && dt1 <= 1.5f && dt2 > 0.0f && dt2 <= 1.5f &&
            (dv1 >= 0.095f || dv1 <= -0.095f) && (dv2 >= 0.095f || dv2 <= -0.095f) &&
            (dv1 * dv2) < 0.0f) {
            jitter[i - 1] = true;
            jitter[i]     = true;
            jitter[i + 1] = true;
            anyJitter = true;
        }
    }
    if (!anyJitter) return false;

    int smoothedRuns = 0;
    int32_t i = 0;
    while (i < kc) {
        if (!jitter[i]) { ++i; continue; }
        int32_t j = i;
        float runMax = -1e9f;
        while (j < kc && jitter[j]) {
            float v = *reinterpret_cast<const float*>(ka + static_cast<size_t>(j) * 24 + 4);
            if (v > runMax) runMax = v;
            ++j;
        }
        float fillVal = (runMax <= 0.25f) ? 0.0f : runMax;
        for (int32_t k = i; k < j; ++k) {
            float* kf = reinterpret_cast<float*>(ka + static_cast<size_t>(k) * 24);
            kf[1] = fillVal;
            kf[2] = 0.0f;
            kf[3] = 0.0f;
        }
        smoothedRuns++;
        i = j;
    }
    Log("[HUD:%s] Smoothed  [%s] cv=%p lp=%u/%u dur=%d kc=%d tEnd=%.2f runs=%d",
        kind, tag, reinterpret_cast<void*>(cv), objLoop, entryLoop, dur, kc, tEnd, smoothedRuns);
    return true;
}

static void ProcessHudCurve(const char* kind, uintptr_t cv, uint8_t objLoop, uint8_t entryLoop, int32_t dur) {
    if (!IsValidPtr(cv)) return;
    bool isLoop = (objLoop != 0 || entryLoop != 0);
    if (!isLoop && !g_cfg.fixHudNonLoopStrobes) return;

    int32_t kc = *reinterpret_cast<const int32_t*>(cv + 0x20);
    uintptr_t ka = *reinterpret_cast<const uintptr_t*>(cv + 0x28);
    if (kc < 2 || kc > 64 || !IsValidPtr(ka)) return;

    uintptr_t key = cv ^ (ka << 1);
    if (isLoop) {
        if (!g_seenHudLoopCurves.MarkSeen(key, "HUD:Loop")) return;
    } else {
        if (!g_seenHudNonLoopCurves.MarkSeen(key, "HUD:NonLoop")) return;
    }

    float tEnd = *reinterpret_cast<const float*>(ka + static_cast<size_t>(kc - 1) * 24);
    if (!std::isfinite(tEnd)) return;

    float minVal = 1e9f;
    float maxVal = -1e9f;
    for (int32_t i = 0; i < kc; ++i) {
        float v = *reinterpret_cast<const float*>(ka + static_cast<size_t>(i) * 24 + 4);
        if (!std::isfinite(v)) return;
        if (v < minVal) minVal = v;
        if (v > maxVal) maxVal = v;
    }

    if ((maxVal - minVal) <= 0.01f) return;

    // Rule 1: Short looping alpha flicker (e.g. T-zoom [0.60..1.00], prompt glow [0.17..0.20])
    if (isLoop && g_cfg.fixHudBlinkers && tEnd <= g_cfg.hudMaxBlinkFrames &&
        minVal >= g_cfg.hudMinFlickerAlpha && maxVal <= 1.01f) {
        for (int32_t i = 0; i < kc; ++i) {
            float* kf = reinterpret_cast<float*>(ka + static_cast<size_t>(i) * 24);
            kf[1] = maxVal;
            kf[2] = 0.0f;
            kf[3] = 0.0f;
        }
        Log("[HUD:%s] Flattened [short] cv=%p lp=%u/%u dur=%d kc=%d tEnd=%.2f (%.3f..%.3f -> %.3f)",
            kind, reinterpret_cast<void*>(cv), objLoop, entryLoop, dur, kc, tEnd, minVal, maxVal, maxVal);
        return;
    }

    // Rule 2: Rapid 1-frame 30 Hz strobe bursts inside looping curves
    if (isLoop && g_cfg.fixHudBlinkers && g_cfg.fixHudStrobeBursts && maxVal <= 1.01f) {
        if (SmoothStrobeBurstsInCurve(kind, "burst", cv, ka, kc, objLoop, entryLoop, dur, tEnd)) return;
    }

    // Rule 3: Optional rapid strobe bursts inside non-looping curves
    if (!isLoop && g_cfg.fixHudNonLoopStrobes && maxVal <= 1.01f) {
        if (SmoothStrobeBurstsInCurve(kind, "nl-burst", cv, ka, kc, objLoop, entryLoop, dur, tEnd)) return;
    }

    if (isLoop && g_cfg.log) {
        char kbuf[320] = {};
        int kpos = 0;
        for (int32_t i = 0; i < kc && i < 16 && kpos < 280; ++i) {
            float kt = *reinterpret_cast<const float*>(ka + static_cast<size_t>(i) * 24);
            float kv = *reinterpret_cast<const float*>(ka + static_cast<size_t>(i) * 24 + 4);
            int n = snprintf(kbuf + kpos, sizeof(kbuf) - static_cast<size_t>(kpos), "(%.1f,%.2f)", kt, kv);
            if (n > 0) kpos += n;
        }
        Log("[HUD:%s] Observed  cv=%p lp=%u/%u dur=%d kc=%d tEnd=%.2f range=%.3f..%.3f %s",
            kind, reinterpret_cast<void*>(cv), objLoop, entryLoop, dur, kc, tEnd, minVal, maxVal, kbuf);
    }
}

static void InspectHudBlinker(const char* kind, void* obj) {
    if (!g_cfg.fixHudBlinkers && !g_cfg.fixHudNonLoopStrobes && !g_cfg.log) return;
    __try {
        uintptr_t p = reinterpret_cast<uintptr_t>(obj);
        if (!IsValidPtr(p)) return;
        uint8_t objLoop = *reinterpret_cast<const uint8_t*>(p + 0x81);
        int32_t dur     = *reinterpret_cast<const int32_t*>(p + 0x84);
        int32_t cnt     = *reinterpret_cast<const int32_t*>(p + 0x70);
        uintptr_t arr   = *reinterpret_cast<const uintptr_t*>(p + 0x78);
        if (cnt <= 0 || cnt > 32 || !IsValidPtr(arr)) return;
        for (int32_t i = 0; i < cnt; ++i) {
            uintptr_t ent = arr + static_cast<size_t>(i) * 0x18;
            uintptr_t cv = *reinterpret_cast<const uintptr_t*>(ent);
            uint8_t entryLoop = *reinterpret_cast<const uint8_t*>(ent + 0x10);
            if (!cv) continue;
            ProcessHudCurve(kind, cv, objLoop, entryLoop, dur);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static void Hook_ElemBlinkerUpdate(void* obj) {
    InspectHudBlinker("Elem", obj);
    oElemBlinkerUpdate(obj);
}
static void Hook_LineBlinkerUpdate(void* obj) {
    InspectHudBlinker("Line", obj);
    oLineBlinkerUpdate(obj);
}
static void Hook_VertBlinkerUpdate(void* obj) {
    InspectHudBlinker("Vert", obj);
    oVertBlinkerUpdate(obj);
}

bool InstallHudHooks(const PeImage& exe) {
    if (!g_cfg.fixHudBlinkers && !g_cfg.fixHudNonLoopStrobes && !g_cfg.log) {
        Log("[HUD] Disabled by config.");
        return true;
    }

    struct Target {
        const char* className;
        const char* label;
        void*       hookFn;
        void**      outOrig;
    };

    Target targets[] = {
        { "DSUIHUDElementBlinkerAnimation",       "HudElemBlink", reinterpret_cast<void*>(&Hook_ElemBlinkerUpdate), reinterpret_cast<void**>(&oElemBlinkerUpdate) },
        { "DSUIHUDPolygonLineBlinkerAnimation",   "HudLineBlink", reinterpret_cast<void*>(&Hook_LineBlinkerUpdate), reinterpret_cast<void**>(&oLineBlinkerUpdate) },
        { "DSUIHUDPolygonVertexBlinkerAnimation", "HudVertBlink", reinterpret_cast<void*>(&Hook_VertBlinkerUpdate), reinterpret_cast<void**>(&oVertBlinkerUpdate) },
    };

    bool anyOk = false;
    for (const auto& t : targets) {
        DecimaClassInfo info;
        if (!exe.ResolveDecimaClass(t.className, &info)) {
            Log("[HUD] WARN: Could not resolve Decima RTTI '%s'; skipped.", t.className);
            continue;
        }
        if (PatchVTableSlot(t.label, exe, info.vtableRva + kHudBlinkerUpdateSlotOffset, t.hookFn, t.outOrig)) {
            anyOk = true;
        }
    }
    return anyOk;
}

} // namespace dsfix
