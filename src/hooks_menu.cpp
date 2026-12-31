#include "hooks.hpp"
#include "common.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace dsfix {

static constexpr uintptr_t kEvalAnimTrackSlotOffset = 0x20;
static constexpr uint8_t   kPropAlpha = 3;

static const uint8_t kUuidSoftBlink[16] = {
    0x8d, 0xcb, 0xc6, 0x37, 0xda, 0xa8, 0x4f, 0x39,
    0x9d, 0x32, 0x5f, 0xe1, 0xcf, 0x2b, 0x91, 0x17
};
static const uint8_t kUuidHardBlink[16] = {
    0xf2, 0x9d, 0x6c, 0x49, 0x94, 0x54, 0x4d, 0xb0,
    0x80, 0x91, 0x4b, 0x03, 0x18, 0xaa, 0xe3, 0x70
};
static const uint8_t kUuidBlink1[16] = {
    0xb9, 0xb3, 0xe7, 0x83, 0x5e, 0x16, 0x48, 0xa6,
    0xb0, 0x10, 0x02, 0x98, 0xec, 0x73, 0x17, 0xc2
};

using PFN_EvalAnimTrack = void(*)(void* subTrack, float prevTime, float curTime);
static PFN_EvalAnimTrack oEvalAnimTrack = nullptr;
static uintptr_t g_floatTrackVtblVa = 0;

static SeenCache<4096> g_seenMenuAssets;

static bool IsExplicitTarget(uintptr_t asset, const char** outName) {
    const uint8_t* uuid = reinterpret_cast<const uint8_t*>(asset + 0x08);
    if (g_cfg.fixSoftBlink && memcmp(uuid, kUuidSoftBlink, 16) == 0) {
        if (outName) *outName = "ui_common_softblink_animation";
        return true;
    }
    if (g_cfg.fixHardBlink && memcmp(uuid, kUuidHardBlink, 16) == 0) {
        if (outName) *outName = "ui_common_hardblink_animation";
        return true;
    }
    if (g_cfg.fixBlink1 && memcmp(uuid, kUuidBlink1, 16) == 0) {
        if (outName) *outName = "ui_common_blink1_animation";
        return true;
    }
    uintptr_t namePtr = *reinterpret_cast<const uintptr_t*>(asset + 0x20);
    if (IsValidPtr(namePtr)) {
        const char* s = reinterpret_cast<const char*>(namePtr);
        if (g_cfg.fixSoftBlink && strcmp(s, "ui_common_softblink_animation") == 0) {
            if (outName) *outName = s;
            return true;
        }
        if (g_cfg.fixHardBlink && strcmp(s, "ui_common_hardblink_animation") == 0) {
            if (outName) *outName = s;
            return true;
        }
        if (g_cfg.fixBlink1 && strcmp(s, "ui_common_blink1_animation") == 0) {
            if (outName) *outName = s;
            return true;
        }
    }
    return false;
}

static const char* GetAssetNameSafe(uintptr_t asset) {
    uintptr_t namePtr = *reinterpret_cast<const uintptr_t*>(asset + 0x20);
    return IsValidPtr(namePtr) ? reinterpret_cast<const char*>(namePtr) : "<unnamed>";
}

static void ProcessMenuAsset(uintptr_t asset) {
    const char* explicitName = nullptr;
    bool forceFix = IsExplicitTarget(asset, &explicitName);
    uint8_t loopMode = *reinterpret_cast<const uint8_t*>(asset + 0x28);

    if (!forceFix && !g_cfg.fixAllLoops && !g_cfg.log) return;
    if (!forceFix && loopMode != 1 && !(g_cfg.log && loopMode == 3)) return;

    int32_t resCnt = *reinterpret_cast<const int32_t*>(asset + 0x38);
    uintptr_t resArr = *reinterpret_cast<const uintptr_t*>(asset + 0x40);
    if (resCnt <= 0 || resCnt > 64 || !IsValidPtr(resArr)) return;

    const char* name = explicitName ? explicitName : GetAssetNameSafe(asset);

    for (int32_t i = 0; i < resCnt; ++i) {
        uintptr_t resB = *reinterpret_cast<const uintptr_t*>(resArr + static_cast<size_t>(i) * 8);
        if (!IsValidPtr(resB)) continue;
        int32_t tCnt = *reinterpret_cast<const int32_t*>(resB + 0x68);
        uintptr_t tArr = *reinterpret_cast<const uintptr_t*>(resB + 0x70);
        if (tCnt <= 0 || tCnt > 64 || !IsValidPtr(tArr)) continue;

        for (int32_t j = 0; j < tCnt; ++j) {
            uintptr_t trk = *reinterpret_cast<const uintptr_t*>(tArr + static_cast<size_t>(j) * 8);
            if (!IsValidPtr(trk)) continue;

            uintptr_t trkVt = *reinterpret_cast<const uintptr_t*>(trk);
            if (trkVt != g_floatTrackVtblVa) continue;

            uint8_t propType = *reinterpret_cast<const uint8_t*>(trk + 0x38);
            if (propType != kPropAlpha) continue;

            int32_t kCnt = *reinterpret_cast<const int32_t*>(trk + 0x28);
            uintptr_t kArr = *reinterpret_cast<const uintptr_t*>(trk + 0x30);
            if (kCnt <= 0 || kCnt > 512 || !IsValidPtr(kArr)) continue;

            bool anyCurve = false;
            bool valuesValid = true;
            float minVal = 1e9f;
            float maxVal = -1e9f;
            for (int32_t k = 0; k < kCnt; ++k) {
                uintptr_t kf = *reinterpret_cast<const uintptr_t*>(kArr + static_cast<size_t>(k) * 8);
                if (!IsValidPtr(kf)) { valuesValid = false; break; }
                float v = *reinterpret_cast<const float*>(kf + 0x24);
                if (!std::isfinite(v)) { valuesValid = false; break; }
                uintptr_t cv = *reinterpret_cast<const uintptr_t*>(kf + 0x28);
                if (cv != 0) anyCurve = true;
                if (v < minVal) minVal = v;
                if (v > maxVal) maxVal = v;
            }
            if (!valuesValid) continue;

            if (forceFix) {
                float target = (maxVal > 0.0f && maxVal <= 1.01f) ? maxVal : 1.0f;
                int changed = 0;
                for (int32_t k = 0; k < kCnt; ++k) {
                    uintptr_t kf = *reinterpret_cast<const uintptr_t*>(kArr + static_cast<size_t>(k) * 8);
                    float* pVal = reinterpret_cast<float*>(kf + 0x24);
                    if (*pVal != target) {
                        *pVal = target;
                        changed++;
                    }
                }
                if (changed > 0) {
                    Log("[Menu] Flattened [explicit] '%s' trk%d: %d/%d kfs -> %.3f (was %.3f..%.3f)",
                        name, j, changed, kCnt, target, minVal, maxVal);
                }
            } else if (g_cfg.fixAllLoops && loopMode == 1 && !anyCurve && kCnt >= 3 &&
                       minVal >= g_cfg.minAlpha && maxVal <= 1.01f && (maxVal - minVal) > 0.01f) {
                int changed = 0;
                for (int32_t k = 0; k < kCnt; ++k) {
                    uintptr_t kf = *reinterpret_cast<const uintptr_t*>(kArr + static_cast<size_t>(k) * 8);
                    float* pVal = reinterpret_cast<float*>(kf + 0x24);
                    if (*pVal != maxVal) {
                        *pVal = maxVal;
                        changed++;
                    }
                }
                if (changed > 0) {
                    Log("[Menu] Flattened [auto] '%s' trk%d: %d/%d kfs -> %.3f (was %.3f..%.3f)",
                        name, j, changed, kCnt, maxVal, minVal, maxVal);
                }
            } else if (g_cfg.log && (loopMode == 1 || loopMode == 3) && (maxVal - minVal) > 0.01f) {
                char kbuf[256] = {};
                int kpos = 0;
                for (int32_t k = 0; k < kCnt && k < 12 && kpos < 220; ++k) {
                    uintptr_t kf = *reinterpret_cast<const uintptr_t*>(kArr + static_cast<size_t>(k) * 8);
                    float kt = *reinterpret_cast<const float*>(kf + 0x20);
                    float kv = *reinterpret_cast<const float*>(kf + 0x24);
                    uintptr_t kcptr = *reinterpret_cast<const uintptr_t*>(kf + 0x28);
                    int n = snprintf(kbuf + kpos, sizeof(kbuf) - static_cast<size_t>(kpos),
                                     "(%.1f,%.2f%s)", kt, kv, kcptr ? "c" : "");
                    if (n > 0) kpos += n;
                }
                Log("[Menu] Observed [lm=%u alpha] '%s' trk%d: kCnt=%d curve=%d range=%.3f..%.3f %s",
                    loopMode, name, j, kCnt, anyCurve ? 1 : 0, minVal, maxVal, kbuf);
            }
        }
    }
}

static void Hook_EvalAnimTrack(void* subTrack, float prevTime, float curTime) {
    __try {
        uintptr_t st = reinterpret_cast<uintptr_t>(subTrack);
        if (IsValidPtr(st)) {
            uintptr_t parentInst = *reinterpret_cast<const uintptr_t*>(st + 0x20);
            if (IsValidPtr(parentInst)) {
                uintptr_t wrapper = *reinterpret_cast<const uintptr_t*>(parentInst + 0x50);
                if (IsValidPtr(wrapper)) {
                    uintptr_t asset = *reinterpret_cast<const uintptr_t*>(wrapper + 0x20);
                    if (IsValidPtr(asset)) {
                        uintptr_t key = asset ^ *reinterpret_cast<const uintptr_t*>(asset + 0x08);
                        if (g_seenMenuAssets.MarkSeen(key, "Menu")) {
                            ProcessMenuAsset(asset);
                        }
                    }
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    oEvalAnimTrack(subTrack, prevTime, curTime);
}

bool InstallMenuHooks(const PeImage& exe) {
    if (!g_cfg.fixAllLoops && !g_cfg.fixSoftBlink && !g_cfg.fixHardBlink && !g_cfg.fixBlink1 && !g_cfg.log) {
        Log("[Menu] Disabled by config.");
        return true;
    }

    DecimaClassInfo instInfo, trackInfo;
    if (!exe.ResolveDecimaClass("MenuXPathAnimationInstance", &instInfo)) {
        Log("[Menu] WARN: Could not resolve Decima RTTI 'MenuXPathAnimationInstance'; skipped.");
        return false;
    }
    if (!exe.ResolveDecimaClass("MenuWidgetPropertyAnimationResource", &trackInfo)) {
        Log("[Menu] WARN: Could not resolve Decima RTTI 'MenuWidgetPropertyAnimationResource'; skipped.");
        return false;
    }

    g_floatTrackVtblVa = exe.ImageBase() + trackInfo.vtableRva;
    Log("[Menu] Resolved MenuXPathAnimationInstance vt=0x%llx, MenuWidgetPropertyAnimationResource vt=0x%llx",
        static_cast<unsigned long long>(instInfo.vtableRva),
        static_cast<unsigned long long>(trackInfo.vtableRva));

    return PatchVTableSlot("MenuAnim", exe, instInfo.vtableRva + kEvalAnimTrackSlotOffset,
                           reinterpret_cast<void*>(&Hook_EvalAnimTrack),
                           reinterpret_cast<void**>(&oEvalAnimTrack));
}

} // namespace dsfix
