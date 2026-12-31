#include "../src/scanner.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static int g_failures = 0;

static void ExpectEq(const char* name, uintptr_t got, uintptr_t expected) {
    bool ok = (got == expected);
    if (!ok) g_failures++;
    printf("  [%s] %-42s got=0x%llx expected=0x%llx\n",
           ok ? "PASS" : "FAIL", name,
           static_cast<unsigned long long>(got),
           static_cast<unsigned long long>(expected));
}

int main(int argc, char** argv) {
    const char* exePath = (argc > 1) ? argv[1] : "DeathStranding.exe";
    printf("Testing dynamic resolvers against: %s\n", exePath);

    FILE* f = nullptr;
    fopen_s(&f, exePath, "rb");
    if (!f) {
        fprintf(stderr, "ERROR: Failed to open %s\n", exePath);
        return 1;
    }
    _fseeki64(f, 0, SEEK_END);
    long long fsize = _ftelli64(f);
    _fseeki64(f, 0, SEEK_SET);
    if (fsize <= 0) {
        fclose(f);
        fprintf(stderr, "ERROR: Invalid file size\n");
        return 1;
    }
    std::vector<uint8_t> buf(static_cast<size_t>(fsize));
    size_t nread = fread(buf.data(), 1, buf.size(), f);
    fclose(f);
    if (nread != buf.size()) {
        fprintf(stderr, "ERROR: Short read (%zu / %zu)\n", nread, buf.size());
        return 1;
    }

    dsfix::PeImage exe;
    if (!exe.InitFromFileBuffer(buf.data(), buf.size())) {
        fprintf(stderr, "ERROR: Failed to parse PE headers\n");
        return 1;
    }

    ULONGLONG t0 = GetTickCount64();

    // System 1: Menu / Text UI Animation
    printf("\n[System 1: Menu / Text UI]\n");
    dsfix::DecimaClassInfo menuInst, floatTrk;
    exe.ResolveDecimaClass("MenuXPathAnimationInstance", &menuInst);
    exe.ResolveDecimaClass("MenuWidgetPropertyAnimationResource", &floatTrk);
    ExpectEq("MenuXPathAnimationInstance vtable", menuInst.vtableRva, 0x3bc1428);
    ExpectEq("EvalAnimTrack slot (+0x20)", menuInst.vtableRva + 0x20, 0x3bc1448);
    ExpectEq("FloatTrack vtable", floatTrk.vtableRva, 0x3bc1050);

    // System 2: HUD Blinkers
    printf("\n[System 2: HUD Blinkers]\n");
    dsfix::DecimaClassInfo elem, line, vert;
    exe.ResolveDecimaClass("DSUIHUDElementBlinkerAnimation", &elem);
    exe.ResolveDecimaClass("DSUIHUDPolygonLineBlinkerAnimation", &line);
    exe.ResolveDecimaClass("DSUIHUDPolygonVertexBlinkerAnimation", &vert);
    ExpectEq("ElemBlinker vtable", elem.vtableRva, 0x3e5fe58);
    ExpectEq("LineBlinker vtable", line.vtableRva, 0x3e606c0);
    ExpectEq("VertBlinker vtable", vert.vtableRva, 0x3e60668);

    // System 3: FlickerLight + property table + call-graph walk
    printf("\n[System 3: FlickerLight]\n");
    dsfix::DecimaClassInfo fl;
    exe.ResolveDecimaClass("FlickerLight", &fl);
    ExpectEq("FlickerLight rtti", fl.rttiRva, 0x49f9f60);
    ExpectEq("FlickerLight vtable", fl.vtableRva, 0x3beae70);
    ExpectEq("FlickerLight propTable", fl.propTableRva, 0x49f9540);
    uint32_t off = 0;
    exe.FindRttiPropertyOffset(fl.propTableRva, "JitterFactor", &off);      ExpectEq("prop JitterFactor", off, 0x20);
    exe.FindRttiPropertyOffset(fl.propTableRva, "SineWave", &off);          ExpectEq("prop SineWave", off, 0x24);
    exe.FindRttiPropertyOffset(fl.propTableRva, "MinIntensity", &off);      ExpectEq("prop MinIntensity", off, 0x28);
    exe.FindRttiPropertyOffset(fl.propTableRva, "MaxIntensity", &off);      ExpectEq("prop MaxIntensity", off, 0x2c);
    exe.FindRttiPropertyOffset(fl.propTableRva, "SineFrequency", &off);     ExpectEq("prop SineFrequency", off, 0x30);
    exe.FindRttiPropertyOffset(fl.propTableRva, "SineAmplitude", &off);     ExpectEq("prop SineAmplitude", off, 0x34);
    exe.FindRttiPropertyOffset(fl.propTableRva, "SineBase", &off);          ExpectEq("prop SineBase", off, 0x38);
    exe.FindRttiPropertyOffset(fl.propTableRva, "SmoothInterpolate", &off); ExpectEq("prop SmoothInterpolate", off, 0x3c);

    auto refs = exe.FindRipLeaRefs(fl.rttiRva);
    uintptr_t rootInit = 0;
    for (uintptr_t r : refs) {
        uintptr_t fb = 0, fe = 0;
        if (exe.FindFunctionBounds(r, &fb, &fe) && !exe.FindVTableSlotsForFunc(fb).empty()) {
            rootInit = fb;
            break;
        }
    }
    ExpectEq("Light::InitFromResource", rootInit, 0x1c90890);

    std::vector<uintptr_t> visited, slots;
    std::vector<std::pair<uintptr_t, int>> q;
    if (rootInit) {
        q.push_back({ rootInit, 0 });
        visited.push_back(rootInit);
    }
    while (!q.empty()) {
        auto cur = q.front(); q.erase(q.begin());
        for (uintptr_t s : exe.FindVTableSlotsForFunc(cur.first)) {
            if (std::find(slots.begin(), slots.end(), s) == slots.end()) slots.push_back(s);
        }
        if (cur.second >= 3) continue;
        for (uintptr_t c : exe.FindDirectCallers(cur.first)) {
            if (std::find(visited.begin(), visited.end(), c) == visited.end()) {
                visited.push_back(c);
                q.push_back({ c, cur.second + 1 });
            }
        }
    }
    std::sort(slots.begin(), slots.end());
    ExpectEq("LightInit slot count", slots.size(), 5);
    if (slots.size() == 5) {
        ExpectEq("LightInit slot[0]", slots[0], 0x3beb178);
        ExpectEq("LightInit slot[1]", slots[1], 0x3beb4a0);
        ExpectEq("LightInit slot[2]", slots[2], 0x3bfdba0);
        ExpectEq("LightInit slot[3]", slots[3], 0x3c08808);
        ExpectEq("LightInit slot[4]", slots[4], 0x3c096e0);
    }

    // System 4: DLSS / NGX globals
    printf("\n[System 4: DLSS / NGX]\n");
    uintptr_t ngx = 0;
    exe.ResolveNgxGlobalPtr("NVSDK_NGX_D3D12_GetCapabilityParameters", &ngx); ExpectEq("g_GetCapabilityParameters", ngx, 0x7e478c8);
    ngx = 0; exe.ResolveNgxGlobalPtr("NVSDK_NGX_D3D12_GetParameters", &ngx);   ExpectEq("g_GetParameters", ngx, 0x7e478a0);
    ngx = 0; exe.ResolveNgxGlobalPtr("NVSDK_NGX_D3D12_CreateFeature", &ngx);   ExpectEq("g_CreateFeature", ngx, 0x7e478a8);
    ngx = 0; exe.ResolveNgxGlobalPtr("NVSDK_NGX_D3D12_EvaluateFeature", &ngx); ExpectEq("g_EvaluateFeature", ngx, 0x7e478b0);

    ULONGLONG dt = GetTickCount64() - t0;
    printf("\nElapsed: %llu ms | Failures: %d\n", static_cast<unsigned long long>(dt), g_failures);
    return g_failures == 0 ? 0 : 1;
}
