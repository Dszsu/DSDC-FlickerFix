#include "dxgi_proxy.hpp"
#include "common.hpp"
#include "hooks.hpp"
#include <cstdio>
#include <cstring>

namespace dsfix {

using PFN_CreateDXGIFactory              = HRESULT(WINAPI*)(REFIID, void**);
using PFN_CreateDXGIFactory1             = HRESULT(WINAPI*)(REFIID, void**);
using PFN_CreateDXGIFactory2             = HRESULT(WINAPI*)(UINT, REFIID, void**);
using PFN_DXGIGetDebugInterface1         = HRESULT(WINAPI*)(UINT, REFIID, void**);
using PFN_DXGIDeclareAdapterRemovalSupport = HRESULT(WINAPI*)();

static INIT_ONCE g_dxgiInitOnce = INIT_ONCE_STATIC_INIT;
static INIT_ONCE g_modInitOnce  = INIT_ONCE_STATIC_INIT;
static HMODULE   g_realDxgi     = nullptr;

static PFN_CreateDXGIFactory               oCreateDXGIFactory              = nullptr;
static PFN_CreateDXGIFactory1              oCreateDXGIFactory1             = nullptr;
static PFN_CreateDXGIFactory2              oCreateDXGIFactory2             = nullptr;
static PFN_DXGIGetDebugInterface1          oDXGIGetDebugInterface1         = nullptr;
static PFN_DXGIDeclareAdapterRemovalSupport oDXGIDeclareAdapterRemovalSupport = nullptr;

static BOOL CALLBACK LoadRealDxgiCallback(PINIT_ONCE, PVOID, PVOID*) {
    HMODULE mod = nullptr;

    // Optional chain-load support (e.g., ReShade / Special K renamed to dxgi_chain.dll)
    if (g_cfg.chainLoadDll[0] != '\0') {
        char chainPath[MAX_PATH] = {};
        if (strchr(g_cfg.chainLoadDll, '\\') || strchr(g_cfg.chainLoadDll, ':')) {
            strncpy_s(chainPath, sizeof(chainPath), g_cfg.chainLoadDll, _TRUNCATE);
        } else {
            snprintf(chainPath, sizeof(chainPath), "%s%s", g_dllDir, g_cfg.chainLoadDll);
        }
        mod = LoadLibraryA(chainPath);
        if (mod) {
            Log("[Proxy] Chain-loaded DXGI module: %s", chainPath);
        } else {
            Log("[Proxy] WARN: ChainLoadDll '%s' failed (%lu); falling back to System32\\dxgi.dll",
                chainPath, GetLastError());
        }
    }

    if (!mod) {
        char sysDir[MAX_PATH] = {};
        GetSystemDirectoryA(sysDir, MAX_PATH);
        char fullPath[MAX_PATH] = {};
        snprintf(fullPath, sizeof(fullPath), "%s\\dxgi.dll", sysDir);
        mod = LoadLibraryA(fullPath);
    }

    if (!mod) return TRUE;

    oCreateDXGIFactory               = reinterpret_cast<PFN_CreateDXGIFactory>(GetProcAddress(mod, "CreateDXGIFactory"));
    oCreateDXGIFactory1              = reinterpret_cast<PFN_CreateDXGIFactory1>(GetProcAddress(mod, "CreateDXGIFactory1"));
    oCreateDXGIFactory2              = reinterpret_cast<PFN_CreateDXGIFactory2>(GetProcAddress(mod, "CreateDXGIFactory2"));
    oDXGIGetDebugInterface1          = reinterpret_cast<PFN_DXGIGetDebugInterface1>(GetProcAddress(mod, "DXGIGetDebugInterface1"));
    oDXGIDeclareAdapterRemovalSupport = reinterpret_cast<PFN_DXGIDeclareAdapterRemovalSupport>(GetProcAddress(mod, "DXGIDeclareAdapterRemovalSupport"));
    g_realDxgi = mod;
    return TRUE;
}

static BOOL CALLBACK InitModCallback(PINIT_ONCE, PVOID, PVOID*) {
    InstallAllHooks();
    return TRUE;
}

void EnsureRealDxgi() {
    InitOnceExecuteOnce(&g_dxgiInitOnce, LoadRealDxgiCallback, nullptr, nullptr);
}

void EnsureModInitialized() {
    InitOnceExecuteOnce(&g_modInitOnce, InitModCallback, nullptr, nullptr);
}

} // namespace dsfix

extern "C" {

HRESULT WINAPI Proxy_CreateDXGIFactory(REFIID riid, void** ppFactory) {
    dsfix::EnsureRealDxgi();
    dsfix::EnsureModInitialized();
    return dsfix::oCreateDXGIFactory ? dsfix::oCreateDXGIFactory(riid, ppFactory) : E_FAIL;
}

HRESULT WINAPI Proxy_CreateDXGIFactory1(REFIID riid, void** ppFactory) {
    dsfix::EnsureRealDxgi();
    dsfix::EnsureModInitialized();
    return dsfix::oCreateDXGIFactory1 ? dsfix::oCreateDXGIFactory1(riid, ppFactory) : E_FAIL;
}

HRESULT WINAPI Proxy_CreateDXGIFactory2(UINT flags, REFIID riid, void** ppFactory) {
    dsfix::EnsureRealDxgi();
    dsfix::EnsureModInitialized();
    return dsfix::oCreateDXGIFactory2 ? dsfix::oCreateDXGIFactory2(flags, riid, ppFactory) : E_FAIL;
}

HRESULT WINAPI Proxy_DXGIGetDebugInterface1(UINT flags, REFIID riid, void** ppDebug) {
    dsfix::EnsureRealDxgi();
    dsfix::EnsureModInitialized();
    return dsfix::oDXGIGetDebugInterface1 ? dsfix::oDXGIGetDebugInterface1(flags, riid, ppDebug) : E_FAIL;
}

HRESULT WINAPI Proxy_DXGIDeclareAdapterRemovalSupport() {
    dsfix::EnsureRealDxgi();
    dsfix::EnsureModInitialized();
    return dsfix::oDXGIDeclareAdapterRemovalSupport ? dsfix::oDXGIDeclareAdapterRemovalSupport() : E_FAIL;
}

} // extern "C"
