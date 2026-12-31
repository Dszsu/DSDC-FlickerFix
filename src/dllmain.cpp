#include "common.hpp"
#include "hooks.hpp"

namespace dsfix {

bool PatchVTableSlot(const char* label, const PeImage& exe, uintptr_t slotRva, void* hookFn, void** outOrig) {
    if (!exe.IsValid() || !g_exeBase || !hookFn || !outOrig) return false;
    if (!exe.IsRdataVa(exe.ImageBase() + slotRva)) {
        Log("WARN: [%s] slot RVA 0x%llx is not in .rdata; skipped.",
            label, static_cast<unsigned long long>(slotRva));
        return false;
    }

    void** pSlot = reinterpret_cast<void**>(g_exeBase + slotRva);
    uintptr_t curVa = 0;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(pSlot), &curVa)) {
        Log("WARN: [%s] slot RVA 0x%llx unreadable; skipped.",
            label, static_cast<unsigned long long>(slotRva));
        return false;
    }
    if (!exe.IsCodeVa(curVa)) {
        Log("WARN: [%s] slot RVA 0x%llx points to non-code %p; skipped.",
            label, static_cast<unsigned long long>(slotRva), reinterpret_cast<void*>(curVa));
        return false;
    }
    if (curVa == reinterpret_cast<uintptr_t>(hookFn)) return true;

    DWORD oldProt = 0;
    if (!VirtualProtect(pSlot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
        Log("ERROR: [%s] VirtualProtect failed (%lu)", label, GetLastError());
        return false;
    }
    *outOrig = reinterpret_cast<void*>(curVa);
    InterlockedExchangePointer(reinterpret_cast<volatile PVOID*>(pSlot), hookFn);
    VirtualProtect(pSlot, sizeof(void*), oldProt, &oldProt);

    Log("Hooked [%s] vtSlot[0x%llx]: %p -> %p",
        label, static_cast<unsigned long long>(slotRva), *outOrig, hookFn);
    return true;
}

void InstallAllHooks() {
    g_exeBase = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    if (!g_exeBase) return;

    LogInit(true);
    Log("=== %s v%s initialized (pid=%lu) ===", kModName, kModVersion, GetCurrentProcessId());
    Log("Config: AllLoops=%d MinAlpha=%.2f Soft=%d Hard=%d Blink1=%d | Hud=%d Bursts=%d NonLoop=%d MaxF=%.1f HudMin=%.2f | Lights=%d Steady=%d Smooth=%d MaxFreq=%.2f Jit=%.2f | Dlss=%d Preset=%u AutoExp=%d NoSharp=%d NeutSharp=%d DLAA=%d",
        g_cfg.fixAllLoops ? 1 : 0, g_cfg.minAlpha,
        g_cfg.fixSoftBlink ? 1 : 0, g_cfg.fixHardBlink ? 1 : 0, g_cfg.fixBlink1 ? 1 : 0,
        g_cfg.fixHudBlinkers ? 1 : 0, g_cfg.fixHudStrobeBursts ? 1 : 0, g_cfg.fixHudNonLoopStrobes ? 1 : 0,
        g_cfg.hudMaxBlinkFrames, g_cfg.hudMinFlickerAlpha,
        g_cfg.softenFlickerLights ? 1 : 0, g_cfg.flickerLightSteady ? 1 : 0,
        g_cfg.flickerLightForceSmooth ? 1 : 0, g_cfg.flickerLightMaxFreq, g_cfg.flickerLightJitterScale,
        g_cfg.dlssTweaks ? 1 : 0, g_cfg.dlssPreset,
        g_cfg.dlssAutoExposure ? 1 : 0, g_cfg.dlssDisableDoSharpening ? 1 : 0,
        g_cfg.dlssForceNeutralSharpness ? 1 : 0, g_cfg.dlssForceDLAA ? 1 : 0);

    ULONGLONG t0 = GetTickCount64();

    PeImage exe;
    if (!exe.InitFromLoadedModule(g_exeBase)) {
        Log("WARN: Could not parse host executable PE headers; acting as transparent DXGI proxy.");
        return;
    }

    // Fast Decima sanity check so we never accidentally hook a non-DS host process (e.g., launcher/helper)
    if (exe.FindStringRvas("MenuXPathAnimationInstance").empty() &&
        exe.FindStringRvas("FlickerLight").empty()) {
        Log("INFO: Host process does not appear to be Death Stranding (Decima markers absent); acting as transparent DXGI proxy.");
        return;
    }

    bool okMenu   = InstallMenuHooks(exe);
    bool okHud    = InstallHudHooks(exe);
    bool okLights = InstallLightHooks(exe);
    bool okDlss   = InstallDlssHooks(exe);

    ULONGLONG dt = GetTickCount64() - t0;
    Log("Init complete in %llu ms (Menu=%d Hud=%d Lights=%d Dlss=%d).",
        static_cast<unsigned long long>(dt),
        okMenu ? 1 : 0, okHud ? 1 : 0, okLights ? 1 : 0, okDlss ? 1 : 0);
}

void ShutdownAllHooks() {
    ShutdownDlssHooks();
}

} // namespace dsfix

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID lpReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hInst);
        dsfix::g_shutdownEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
        dsfix::InitPathsAndConfig(hInst);
        // Heavy scanning, logging, and LoadLibrary are intentionally deferred to the
        // first DXGI proxy call (outside the OS loader lock) for maximum stability.
    } else if (reason == DLL_PROCESS_DETACH) {
        if (dsfix::g_shutdownEvent) {
            SetEvent(dsfix::g_shutdownEvent);
        }
        if (lpReserved == nullptr) {
            dsfix::ShutdownAllHooks();
        }
        if (dsfix::g_shutdownEvent) {
            CloseHandle(dsfix::g_shutdownEvent);
            dsfix::g_shutdownEvent = nullptr;
        }
    }
    return TRUE;
}
