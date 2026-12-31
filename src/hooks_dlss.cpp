#include "hooks.hpp"
#include "common.hpp"
#include <cstring>

namespace dsfix {

// NVSDK_NGX_Parameter MSVC vtable layout (verified against DeathStranding.exe):
//   +0x18: Set(const char*, int)
//   +0x20: Set(const char*, unsigned int)
//   +0x30: Set(const char*, float)
//   +0x40: Get(const char*, void**)
//   +0x58: Get(const char*, int*)
//   +0x60: Get(const char*, unsigned int*)
using PFN_NgxCreateFeature   = uint32_t(*)(void* cmdList, uint32_t featureId, void* params, void** outHandle);
using PFN_NgxEvaluateFeature = uint32_t(*)(void* cmdList, const void* handle, void* params, void* callback);
using PFN_NgxGetParams       = uint32_t(*)(void** outParams);
using PFN_NgxGetVoidPtr      = uint32_t(*)(void* self, const char* name, void** outPtr);
using PFN_NgxOptSettingsCb   = uint32_t(*)(void* params);
using PFN_NgxGetI            = uint32_t(*)(void* self, const char* name, int32_t* outVal);
using PFN_NgxGetUI           = uint32_t(*)(void* self, const char* name, uint32_t* outVal);
using PFN_NgxSetI            = void(*)(void* self, const char* name, int32_t val);
using PFN_NgxSetUI           = void(*)(void* self, const char* name, uint32_t val);
using PFN_NgxSetF            = void(*)(void* self, const char* name, float val);

static uintptr_t g_ngxGetCapParamsPtrRva    = 0;
static uintptr_t g_ngxGetParamsPtrRva       = 0;
static uintptr_t g_ngxCreateFeaturePtrRva   = 0;
static uintptr_t g_ngxEvaluateFeaturePtrRva = 0;

static PFN_NgxGetParams     oNgxGetCapParams    = nullptr;
static PFN_NgxGetParams     oNgxGetParams       = nullptr;
static PFN_NgxGetVoidPtr    oNgxGetVoidPtr      = nullptr;
static PFN_NgxOptSettingsCb oNgxOptSettingsCb   = nullptr;
static PFN_NgxCreateFeature oNgxCreateFeature   = nullptr;
static PFN_NgxEvaluateFeature oNgxEvaluateFeature = nullptr;

static volatile LONG g_dlssEvalLogged   = 0;
static volatile LONG g_dlssDlaaLogged   = 0;
static volatile LONG g_ngxGetCapHooked  = 0;
static volatile LONG g_ngxGetParamsHooked = 0;
static volatile LONG g_ngxParamVtHooked = 0;
static volatile LONG g_ngxCreateHooked  = 0;
static volatile LONG g_ngxEvalHooked    = 0;
static HANDLE        g_watcherThread    = nullptr;

static inline bool NgxSucceeded(uint32_t res) {
    return (res & 0xFFF00000U) != 0xBAD00000U;
}

static uint32_t Hook_NgxOptSettingsCb(void* params) {
    uint32_t res = oNgxOptSettingsCb(params);
    if (g_cfg.dlssForceDLAA && NgxSucceeded(res) && IsValidPtr(reinterpret_cast<uintptr_t>(params))) {
        __try {
            void** vt = *reinterpret_cast<void***>(params);
            if (IsValidPtr(reinterpret_cast<uintptr_t>(vt))) {
                auto setUI = reinterpret_cast<PFN_NgxSetUI>(vt[0x20 / 8]);
                auto getUI = reinterpret_cast<PFN_NgxGetUI>(vt[0x60 / 8]);
                uint32_t w = 0, h = 0;
                getUI(params, "Width", &w);
                getUI(params, "Height", &h);
                if (w > 0 && h > 0) {
                    setUI(params, "OutWidth", w);
                    setUI(params, "OutHeight", h);
                    setUI(params, "DLSS.Get.Dynamic.Max.Render.Width", w);
                    setUI(params, "DLSS.Get.Dynamic.Max.Render.Height", h);
                    setUI(params, "DLSS.Get.Dynamic.Min.Render.Width", w);
                    setUI(params, "DLSS.Get.Dynamic.Min.Render.Height", h);
                    if (g_cfg.log && InterlockedCompareExchange(&g_dlssDlaaLogged, 1, 0) == 0) {
                        Log("[DLSS] DLAA override: forced %ux%u -> %ux%u (native)", w, h, w, h);
                    }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return res;
}

static uint32_t Hook_NgxGetVoidPtr(void* self, const char* name, void** outPtr) {
    uint32_t res = oNgxGetVoidPtr(self, name, outPtr);
    if (g_cfg.dlssForceDLAA && NgxSucceeded(res) && name && outPtr && *outPtr) {
        __try {
            if (strcmp(name, "DLSSOptimalSettingsCallback") == 0 &&
                *outPtr != reinterpret_cast<void*>(&Hook_NgxOptSettingsCb)) {
                oNgxOptSettingsCb = reinterpret_cast<PFN_NgxOptSettingsCb>(*outPtr);
                *outPtr = reinterpret_cast<void*>(&Hook_NgxOptSettingsCb);
                Log("[DLSS] Wrapped DLSSOptimalSettingsCallback=%p", reinterpret_cast<void*>(oNgxOptSettingsCb));
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return res;
}

static void HookNgxParamVTable(void* params) {
    if (!g_cfg.dlssForceDLAA || !IsValidPtr(reinterpret_cast<uintptr_t>(params))) return;
    if (InterlockedCompareExchange(&g_ngxParamVtHooked, 1, 0) != 0) return;
    __try {
        void** vt = *reinterpret_cast<void***>(params);
        if (!IsValidPtr(reinterpret_cast<uintptr_t>(vt))) return;
        void** pSlot = &vt[0x40 / 8];
        if (*pSlot == reinterpret_cast<void*>(&Hook_NgxGetVoidPtr)) return;
        DWORD oldProt = 0;
        if (VirtualProtect(pSlot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
            oNgxGetVoidPtr = reinterpret_cast<PFN_NgxGetVoidPtr>(*pSlot);
            *pSlot = reinterpret_cast<void*>(&Hook_NgxGetVoidPtr);
            VirtualProtect(pSlot, sizeof(void*), oldProt, &oldProt);
            Log("[DLSS] Hooked NGX_Parameter::GetVoidPointer: %p -> %p",
                reinterpret_cast<void*>(oNgxGetVoidPtr), reinterpret_cast<void*>(&Hook_NgxGetVoidPtr));
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static uint32_t Hook_NgxGetCapParams(void** outParams) {
    uint32_t res = oNgxGetCapParams(outParams);
    if (NgxSucceeded(res) && outParams && *outParams) HookNgxParamVTable(*outParams);
    return res;
}

static uint32_t Hook_NgxGetParams(void** outParams) {
    uint32_t res = oNgxGetParams(outParams);
    if (NgxSucceeded(res) && outParams && *outParams) HookNgxParamVTable(*outParams);
    return res;
}

static uint32_t Hook_NgxCreateFeature(void* cmdList, uint32_t featureId, void* params, void** outHandle) {
    // featureId 1 = NVSDK_NGX_Feature_SuperSampling (DLSS)
    if (g_cfg.dlssTweaks && featureId == 1 && IsValidPtr(reinterpret_cast<uintptr_t>(params))) {
        __try {
            void** vt = *reinterpret_cast<void***>(params);
            if (IsValidPtr(reinterpret_cast<uintptr_t>(vt))) {
                auto setI  = reinterpret_cast<PFN_NgxSetI>(vt[0x18 / 8]);
                auto setUI = reinterpret_cast<PFN_NgxSetUI>(vt[0x20 / 8]);
                auto getI  = reinterpret_cast<PFN_NgxGetI>(vt[0x58 / 8]);

                int32_t oldFlags = 0x2b;
                bool readDynamically = NgxSucceeded(getI(params, "DLSS.Feature.Create.Flags", &oldFlags));
                if (!readDynamically) oldFlags = 0x2b;

                int32_t newFlags = oldFlags;
                if (g_cfg.dlssDisableDoSharpening) newFlags &= ~0x20; // clear deprecated DoSharpening
                if (g_cfg.dlssAutoExposure)        newFlags |=  0x40; // enable AutoExposure
                setI(params, "DLSS.Feature.Create.Flags", newFlags);

                if (g_cfg.dlssPreset > 0) {
                    setUI(params, "DLSS.Hint.Render.Preset.DLAA",             g_cfg.dlssPreset);
                    setUI(params, "DLSS.Hint.Render.Preset.Quality",          g_cfg.dlssPreset);
                    setUI(params, "DLSS.Hint.Render.Preset.Balanced",         g_cfg.dlssPreset);
                    setUI(params, "DLSS.Hint.Render.Preset.Performance",      g_cfg.dlssPreset);
                    setUI(params, "DLSS.Hint.Render.Preset.UltraPerformance", g_cfg.dlssPreset);
                    setUI(params, "DLSS.Hint.Render.Preset.UltraQuality",     g_cfg.dlssPreset);
                }

                Log("[DLSS] CreateFeature(SuperSampling): flags=0x%x->0x%x (%s) preset=%u (AutoExp=%d NoSharp=%d)",
                    static_cast<unsigned>(oldFlags),
                    static_cast<unsigned>(newFlags),
                    readDynamically ? "dynamic" : "fallback",
                    g_cfg.dlssPreset,
                    g_cfg.dlssAutoExposure ? 1 : 0,
                    g_cfg.dlssDisableDoSharpening ? 1 : 0);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            Log("[DLSS] WARN: exception while overriding CreateFeature params");
        }
    }
    return oNgxCreateFeature(cmdList, featureId, params, outHandle);
}

static uint32_t Hook_NgxEvaluateFeature(void* cmdList, const void* handle, void* params, void* callback) {
    if (g_cfg.dlssTweaks && g_cfg.dlssForceNeutralSharpness && IsValidPtr(reinterpret_cast<uintptr_t>(params))) {
        __try {
            void** vt = *reinterpret_cast<void***>(params);
            if (IsValidPtr(reinterpret_cast<uintptr_t>(vt))) {
                auto setF = reinterpret_cast<PFN_NgxSetF>(vt[0x30 / 8]);
                setF(params, "Sharpness", 0.0f);
                if (g_cfg.log && InterlockedCompareExchange(&g_dlssEvalLogged, 1, 0) == 0) {
                    Log("[DLSS] EvaluateFeature: forced Sharpness=0.0");
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return oNgxEvaluateFeature(cmdList, handle, params, callback);
}

static bool TrySwapNgxGlobal(const char* label, uintptr_t rva, void* hookFn, void** outOrig, volatile LONG* outFlag) {
    if (!rva || *outFlag) return true;
    volatile LONG64* slot = reinterpret_cast<volatile LONG64*>(g_exeBase + rva);
    LONG64 cur = *slot;
    if (cur == 0 || cur == reinterpret_cast<LONG64>(hookFn)) return false;

    *outOrig = reinterpret_cast<void*>(cur);
    if (InterlockedCompareExchange64(slot, reinterpret_cast<LONG64>(hookFn), cur) == cur) {
        InterlockedExchange(outFlag, 1);
        Log("[DLSS] Hooked %s[0x%llx]: %p -> %p",
            label, static_cast<unsigned long long>(rva),
            reinterpret_cast<void*>(cur), hookFn);
        return true;
    }
    return false;
}

static bool TryInstallNgxHooks() {
    if (!g_cfg.dlssTweaks || !g_exeBase) return true;
    __try {
        if (g_cfg.dlssForceDLAA) {
            TrySwapNgxGlobal("g_GetCapParams", g_ngxGetCapParamsPtrRva,
                             reinterpret_cast<void*>(&Hook_NgxGetCapParams),
                             reinterpret_cast<void**>(&oNgxGetCapParams), &g_ngxGetCapHooked);
            TrySwapNgxGlobal("g_GetParams", g_ngxGetParamsPtrRva,
                             reinterpret_cast<void*>(&Hook_NgxGetParams),
                             reinterpret_cast<void**>(&oNgxGetParams), &g_ngxGetParamsHooked);
        }
        TrySwapNgxGlobal("g_CreateFeature", g_ngxCreateFeaturePtrRva,
                         reinterpret_cast<void*>(&Hook_NgxCreateFeature),
                         reinterpret_cast<void**>(&oNgxCreateFeature), &g_ngxCreateHooked);
        if (g_cfg.dlssForceNeutralSharpness) {
            TrySwapNgxGlobal("g_EvaluateFeature", g_ngxEvaluateFeaturePtrRva,
                             reinterpret_cast<void*>(&Hook_NgxEvaluateFeature),
                             reinterpret_cast<void**>(&oNgxEvaluateFeature), &g_ngxEvalHooked);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}

    bool doneCreate = !g_ngxCreateFeaturePtrRva || (g_ngxCreateHooked != 0);
    bool doneEval   = !g_cfg.dlssForceNeutralSharpness || !g_ngxEvaluateFeaturePtrRva || (g_ngxEvalHooked != 0);
    bool doneDlaa   = !g_cfg.dlssForceDLAA ||
                      ((!g_ngxGetCapParamsPtrRva || g_ngxGetCapHooked != 0) &&
                       (!g_ngxGetParamsPtrRva    || g_ngxGetParamsHooked != 0));
    return doneCreate && doneEval && doneDlaa;
}

static DWORD WINAPI NgxHookWatcherThread(LPVOID) {
    // Poll gently until NGX SDK populates static function pointers, or shutdown event fires.
    // On non-NVIDIA GPUs (AMD/Intel) or when DLSS is disabled, NGX pointers stay NULL and
    // this exits cleanly without touching any graphics API or loading NVIDIA DLLs.
    for (int i = 0; i < 1800; ++i) {
        if (TryInstallNgxHooks()) return 0;
        DWORD delay = (i < 1500) ? 10 : 100; // 10ms for ~15s, then 100ms for ~30s
        if (g_shutdownEvent && WaitForSingleObject(g_shutdownEvent, delay) == WAIT_OBJECT_0) {
            return 0;
        }
        if (!g_shutdownEvent) Sleep(delay);
    }
    Log("[DLSS] INFO: NGX pointers were not populated (DLSS disabled or non-NVIDIA GPU); DLSS tweaks inactive.");
    return 0;
}

bool InstallDlssHooks(const PeImage& exe) {
    if (!g_cfg.dlssTweaks) {
        Log("[DLSS] Disabled by config.");
        return true;
    }

    exe.ResolveNgxGlobalPtr("NVSDK_NGX_D3D12_CreateFeature",   &g_ngxCreateFeaturePtrRva);
    if (g_cfg.dlssForceNeutralSharpness) {
        exe.ResolveNgxGlobalPtr("NVSDK_NGX_D3D12_EvaluateFeature", &g_ngxEvaluateFeaturePtrRva);
    }
    if (g_cfg.dlssForceDLAA) {
        exe.ResolveNgxGlobalPtr("NVSDK_NGX_D3D12_GetCapabilityParameters", &g_ngxGetCapParamsPtrRva);
        exe.ResolveNgxGlobalPtr("NVSDK_NGX_D3D12_GetParameters",           &g_ngxGetParamsPtrRva);
    }

    Log("[DLSS] Resolved NGX globals: Create=0x%llx Eval=0x%llx GetCap=0x%llx GetParams=0x%llx",
        static_cast<unsigned long long>(g_ngxCreateFeaturePtrRva),
        static_cast<unsigned long long>(g_ngxEvaluateFeaturePtrRva),
        static_cast<unsigned long long>(g_ngxGetCapParamsPtrRva),
        static_cast<unsigned long long>(g_ngxGetParamsPtrRva));

    if (!g_ngxCreateFeaturePtrRva && !g_ngxEvaluateFeaturePtrRva) {
        Log("[DLSS] WARN: Could not locate NGX static SDK globals; skipped.");
        return false;
    }

    if (TryInstallNgxHooks()) return true;
    g_watcherThread = CreateThread(nullptr, 0, NgxHookWatcherThread, nullptr, 0, nullptr);
    return true;
}

void ShutdownDlssHooks() {
    if (g_watcherThread) {
        WaitForSingleObject(g_watcherThread, 500);
        CloseHandle(g_watcherThread);
        g_watcherThread = nullptr;
    }
}

} // namespace dsfix
