#include "common.hpp"
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <cctype>

namespace dsfix {

Config    g_cfg;
HINSTANCE g_selfModule    = nullptr;
uintptr_t g_exeBase       = 0;
char      g_dllDir[MAX_PATH]  = {};
char      g_logPath[MAX_PATH] = {};
HANDLE    g_shutdownEvent = nullptr;

static SRWLOCK g_logLock = SRWLOCK_INIT;

static char* Trim(char* s) {
    while (*s && isspace(static_cast<unsigned char>(*s))) ++s;
    size_t len = strlen(s);
    while (len > 0 && isspace(static_cast<unsigned char>(s[len - 1]))) {
        s[--len] = '\0';
    }
    return s;
}

static bool EqualsIgnoreCase(const char* a, const char* b) {
    while (*a && *b) {
        if (tolower(static_cast<unsigned char>(*a)) != tolower(static_cast<unsigned char>(*b)))
            return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

static bool ParseBool(const char* v, bool fallback) {
    if (!v || !*v) return fallback;
    if (EqualsIgnoreCase(v, "1") || EqualsIgnoreCase(v, "true") || EqualsIgnoreCase(v, "yes") || EqualsIgnoreCase(v, "on"))
        return true;
    if (EqualsIgnoreCase(v, "0") || EqualsIgnoreCase(v, "false") || EqualsIgnoreCase(v, "no") || EqualsIgnoreCase(v, "off"))
        return false;
    return fallback;
}

static float ParseFloatClamped(const char* v, float fallback, float lo, float hi) {
    if (!v || !*v) return fallback;
    char* end = nullptr;
    double d = strtod(v, &end);
    if (end == v) return fallback;
    float f = static_cast<float>(d);
    if (f < lo) f = lo;
    if (f > hi) f = hi;
    return f;
}

static uint32_t ParseDlssPreset(const char* s) {
    if (!s || !s[0]) return 11;
    if (EqualsIgnoreCase(s, "default")) return 0;
    if (s[1] == '\0') {
        if (s[0] >= 'a' && s[0] <= 'm') return static_cast<uint32_t>(s[0] - 'a' + 1);
        if (s[0] >= 'A' && s[0] <= 'M') return static_cast<uint32_t>(s[0] - 'A' + 1);
    }
    char* end = nullptr;
    long v = strtol(s, &end, 10);
    if (end != s && v >= 0 && v <= 15) return static_cast<uint32_t>(v);
    return 11;
}

static void ApplyIniKeyValue(const char* key, const char* val) {
    // System 1
    if (EqualsIgnoreCase(key, "FixAllAlphaFlickerLoops")) g_cfg.fixAllLoops = ParseBool(val, g_cfg.fixAllLoops);
    else if (EqualsIgnoreCase(key, "MinFlickerAlpha"))    g_cfg.minAlpha = ParseFloatClamped(val, g_cfg.minAlpha, 0.0f, 1.0f);
    else if (EqualsIgnoreCase(key, "FixSoftBlink"))       g_cfg.fixSoftBlink = ParseBool(val, g_cfg.fixSoftBlink);
    else if (EqualsIgnoreCase(key, "FixHardBlink"))       g_cfg.fixHardBlink = ParseBool(val, g_cfg.fixHardBlink);
    else if (EqualsIgnoreCase(key, "FixBlink1"))          g_cfg.fixBlink1 = ParseBool(val, g_cfg.fixBlink1);
    // System 2
    else if (EqualsIgnoreCase(key, "FixHudBlinkers"))       g_cfg.fixHudBlinkers = ParseBool(val, g_cfg.fixHudBlinkers);
    else if (EqualsIgnoreCase(key, "FixHudStrobeBursts"))   g_cfg.fixHudStrobeBursts = ParseBool(val, g_cfg.fixHudStrobeBursts);
    else if (EqualsIgnoreCase(key, "FixHudNonLoopStrobes")) g_cfg.fixHudNonLoopStrobes = ParseBool(val, g_cfg.fixHudNonLoopStrobes);
    else if (EqualsIgnoreCase(key, "HudMaxBlinkFrames"))    g_cfg.hudMaxBlinkFrames = ParseFloatClamped(val, g_cfg.hudMaxBlinkFrames, 0.5f, 60.0f);
    else if (EqualsIgnoreCase(key, "HudMinFlickerAlpha"))   g_cfg.hudMinFlickerAlpha = ParseFloatClamped(val, g_cfg.hudMinFlickerAlpha, 0.0f, 1.0f);
    // System 3
    else if (EqualsIgnoreCase(key, "SoftenFlickerLights"))     g_cfg.softenFlickerLights = ParseBool(val, g_cfg.softenFlickerLights);
    else if (EqualsIgnoreCase(key, "FlickerLightForceSmooth")) g_cfg.flickerLightForceSmooth = ParseBool(val, g_cfg.flickerLightForceSmooth);
    else if (EqualsIgnoreCase(key, "FlickerLightSteady"))      g_cfg.flickerLightSteady = ParseBool(val, g_cfg.flickerLightSteady);
    else if (EqualsIgnoreCase(key, "FlickerLightMaxFreq"))     g_cfg.flickerLightMaxFreq = ParseFloatClamped(val, g_cfg.flickerLightMaxFreq, 0.0f, 60.0f);
    else if (EqualsIgnoreCase(key, "FlickerLightJitterScale")) g_cfg.flickerLightJitterScale = ParseFloatClamped(val, g_cfg.flickerLightJitterScale, 0.0f, 1.0f);
    // System 4
    else if (EqualsIgnoreCase(key, "DlssTweaks"))                g_cfg.dlssTweaks = ParseBool(val, g_cfg.dlssTweaks);
    else if (EqualsIgnoreCase(key, "DlssPreset"))                g_cfg.dlssPreset = ParseDlssPreset(val);
    else if (EqualsIgnoreCase(key, "DlssAutoExposure"))          g_cfg.dlssAutoExposure = ParseBool(val, g_cfg.dlssAutoExposure);
    else if (EqualsIgnoreCase(key, "DlssDisableDoSharpening"))   g_cfg.dlssDisableDoSharpening = ParseBool(val, g_cfg.dlssDisableDoSharpening);
    else if (EqualsIgnoreCase(key, "DlssForceNeutralSharpness")) g_cfg.dlssForceNeutralSharpness = ParseBool(val, g_cfg.dlssForceNeutralSharpness);
    else if (EqualsIgnoreCase(key, "DlssForceDLAA"))             g_cfg.dlssForceDLAA = ParseBool(val, g_cfg.dlssForceDLAA);
    // General
    else if (EqualsIgnoreCase(key, "Log")) g_cfg.log = ParseBool(val, g_cfg.log);
    else if (EqualsIgnoreCase(key, "ChainLoadDll")) {
        strncpy_s(g_cfg.chainLoadDll, sizeof(g_cfg.chainLoadDll), val, _TRUNCATE);
    }
}

static void ParseIniFile(const char* iniPath) {
    HANDLE hf = CreateFileA(iniPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return;

    DWORD size = GetFileSize(hf, nullptr);
    if (size == INVALID_FILE_SIZE || size == 0 || size > 65536) {
        CloseHandle(hf);
        return;
    }

    char buf[65537] = {};
    DWORD read = 0;
    BOOL ok = ReadFile(hf, buf, size, &read, nullptr);
    CloseHandle(hf);
    if (!ok || read == 0) return;
    buf[read] = '\0';

    char* p = buf;
    // Tolerate UTF-8 BOM (EF BB BF) which breaks GetPrivateProfileIntA!
    if (read >= 3 &&
        static_cast<uint8_t>(p[0]) == 0xEF &&
        static_cast<uint8_t>(p[1]) == 0xBB &&
        static_cast<uint8_t>(p[2]) == 0xBF) {
        p += 3;
    }

    bool inSection = true; // allow top-level keys if section omitted
    while (*p) {
        char* line = p;
        while (*p && *p != '\r' && *p != '\n') ++p;
        while (*p == '\r' || *p == '\n') *p++ = '\0';

        line = Trim(line);
        if (!*line || line[0] == ';' || line[0] == '#') continue;

        if (line[0] == '[') {
            char* end = strchr(line, ']');
            if (!end) continue;
            *end = '\0';
            char* sec = Trim(line + 1);
            inSection = EqualsIgnoreCase(sec, kModName) ||
                        EqualsIgnoreCase(sec, "DeathStrandingUIFlickerFix");
            continue;
        }
        if (!inSection) continue;

        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char* key = Trim(line);
        char* val = Trim(eq + 1);
        ApplyIniKeyValue(key, val);
    }
}

void InitPathsAndConfig(HMODULE self) {
    g_selfModule = self;
    GetModuleFileNameA(self, g_dllDir, MAX_PATH);
    char* slash = strrchr(g_dllDir, '\\');
    if (slash) *(slash + 1) = '\0';

    char iniPath[MAX_PATH] = {};
    snprintf(iniPath, MAX_PATH, "%sds_uiflicker_fix.ini", g_dllDir);
    snprintf(g_logPath, MAX_PATH, "%sds_uiflicker_fix.log", g_dllDir);

    ParseIniFile(iniPath);
}

void LogInit(bool truncate) {
    if (!g_cfg.log) return;
    if (truncate) {
        AcquireSRWLockExclusive(&g_logLock);
        DeleteFileA(g_logPath);
        ReleaseSRWLockExclusive(&g_logLock);
    }
}

void Log(const char* fmt, ...) {
    if (!g_cfg.log) return;
    char msg[1024];
    SYSTEMTIME st;
    GetLocalTime(&st);
    int n = snprintf(msg, sizeof(msg), "[%02u:%02u:%02u.%03u] ",
                     st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    if (n < 0) n = 0;

    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(msg + n, sizeof(msg) - static_cast<size_t>(n) - 2, fmt, ap);
    va_end(ap);
    if (m < 0) m = 0;
    size_t total = static_cast<size_t>(n + m);
    if (total > sizeof(msg) - 3) total = sizeof(msg) - 3;
    msg[total++] = '\r';
    msg[total++] = '\n';

    AcquireSRWLockExclusive(&g_logLock);
    HANDLE hf = CreateFileA(g_logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hf, msg, static_cast<DWORD>(total), &written, nullptr);
        CloseHandle(hf);
    }
    ReleaseSRWLockExclusive(&g_logLock);
}

bool SafeReadPtr(uintptr_t addr, uintptr_t* out) {
    if (!out || !IsValidPtr(addr)) return false;
    __try {
        *out = *reinterpret_cast<const uintptr_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadU32(uintptr_t addr, uint32_t* out) {
    if (!out || !IsValidPtr(addr)) return false;
    __try {
        *out = *reinterpret_cast<const uint32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

} // namespace dsfix
