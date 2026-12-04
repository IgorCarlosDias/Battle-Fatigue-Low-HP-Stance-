// Battle Fatigue (Low HP Stance) v2.0.0 - Native C++ ASI Plugin (Zero UE4SS)
// Dragon Ball: Sparking! ZERO (Unreal Engine 5.1.1)
//
// 100% Game-Thread driven via direct UFunction::Func swap on KoratCharacterLocomotionComponent.
// Zero UE4SS dependency, zero Lua overhead, zero background threads during gameplay.
// Automatically resolves GUObjectArray, FNamePool, ProcessEvent, and all UProperty offsets
// dynamically at runtime via UE5 reflection.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>

#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

// ============================================================================
// Configuration (loaded from BattleFatigue.ini next to the .asi)
// ============================================================================
struct Config {
    bool   enabled               = true;
    double hpThreshold           = 10000.0;
    double fallbackRatio         = 0.30;
    bool   enablePlayer1         = true;
    bool   enablePlayer2         = true;
    bool   groundOnly            = false;
    double maxIdleSpeed          = 25.0;
    double maxIdleSpeedSq        = 625.0;
    double maxInputMagnitude     = 0.05;
    double maxInputMagSq         = 0.0025;
    double idleDelaySec          = 0.08;
    double airTransitionDelaySec = 0.25;
    bool   enableHotkeys         = true;
    bool   enableDevHotkeys      = false;
    bool   profile               = false;
    bool   logDebug              = false;
};

static Config g_cfg;
static HMODULE g_selfModule = nullptr;
static char g_logPath[MAX_PATH] = {};
static char g_iniPath[MAX_PATH] = {};
static double g_qpcFreqInv = 0.0;
static std::atomic<bool> g_shuttingDown{false};

static double nowSec() {
    LARGE_INTEGER li;
    QueryPerformanceCounter(&li);
    return static_cast<double>(li.QuadPart) * g_qpcFreqInv;
}

static void initLogPath() {
    char tmp[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableA("TEMP", tmp, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        n = GetEnvironmentVariableA("TMP", tmp, MAX_PATH);
    }
    if (n > 0 && n < MAX_PATH - 32) {
        std::snprintf(g_logPath, sizeof(g_logPath), "%s\\BattleFatigueASI.log", tmp);
    } else {
        std::snprintf(g_logPath, sizeof(g_logPath), "BattleFatigueASI.log");
    }
}

static void writeLog(bool force, const char* fmt, ...) {
    if (!force && !g_cfg.logDebug) return;
    FILE* f = std::fopen(g_logPath, "a");
    if (!f) return;

    SYSTEMTIME st;
    GetLocalTime(&st);
    std::fprintf(f, "[%02u:%02u:%02u] ", st.wHour, st.wMinute, st.wSecond);

    va_list args;
    va_start(args, fmt);
    std::vfprintf(f, fmt, args);
    va_end(args);

    std::fputc('\n', f);
    std::fclose(f);
}

static void clearLog() {
    FILE* f = std::fopen(g_logPath, "w");
    if (!f) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    std::fprintf(f, "=== Battle Fatigue v2.1.0 Native ASI Log (%04u-%02u-%02u %02u:%02u:%02u) ===\n",
                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    std::fclose(f);
}

static double getIniDouble(const char* iniPath, const char* key, double defVal) {
    char buf[64] = {};
    char defStr[64] = {};
    std::snprintf(defStr, sizeof(defStr), "%.6f", defVal);
    GetPrivateProfileStringA("BattleFatigue", key, defStr, buf, sizeof(buf), iniPath);
    char* end = nullptr;
    double v = std::strtod(buf, &end);
    return (end != buf) ? v : defVal;
}

static void loadConfig() {
    char modPath[MAX_PATH] = {};
    GetModuleFileNameA(g_selfModule, modPath, MAX_PATH);
    std::string ini(modPath);
    size_t slash = ini.find_last_of("\\/");
    if (slash != std::string::npos) {
        ini = ini.substr(0, slash + 1) + "BattleFatigue.ini";
    } else {
        ini = "BattleFatigue.ini";
    }
    std::snprintf(g_iniPath, sizeof(g_iniPath), "%s", ini.c_str());

    const char* p = g_iniPath;
    g_cfg.enabled               = GetPrivateProfileIntA("BattleFatigue", "enabled", 1, p) != 0;
    g_cfg.hpThreshold           = getIniDouble(p, "hpThreshold", 10000.0);
    g_cfg.fallbackRatio         = getIniDouble(p, "fallbackRatio", 0.30);
    g_cfg.enablePlayer1         = GetPrivateProfileIntA("BattleFatigue", "enablePlayer1", 1, p) != 0;
    g_cfg.enablePlayer2         = GetPrivateProfileIntA("BattleFatigue", "enablePlayer2", 1, p) != 0;
    g_cfg.groundOnly            = GetPrivateProfileIntA("BattleFatigue", "groundOnly", 0, p) != 0;
    g_cfg.maxIdleSpeed          = getIniDouble(p, "maxIdleSpeed", 25.0);
    g_cfg.maxIdleSpeedSq        = g_cfg.maxIdleSpeed * g_cfg.maxIdleSpeed;
    g_cfg.maxInputMagnitude     = getIniDouble(p, "maxInputMagnitude", 0.05);
    g_cfg.maxInputMagSq         = g_cfg.maxInputMagnitude * g_cfg.maxInputMagnitude;
    g_cfg.idleDelaySec          = getIniDouble(p, "idleDelaySec", 0.08);
    g_cfg.airTransitionDelaySec = getIniDouble(p, "airTransitionDelaySec", 0.25);
    g_cfg.enableHotkeys         = GetPrivateProfileIntA("BattleFatigue", "enableHotkeys", 1, p) != 0;
    g_cfg.enableDevHotkeys      = GetPrivateProfileIntA("BattleFatigue", "enableDevHotkeys", 0, p) != 0;
    g_cfg.profile               = GetPrivateProfileIntA("BattleFatigue", "profile", 0, p) != 0;
    g_cfg.logDebug              = GetPrivateProfileIntA("BattleFatigue", "logDebug", 0, p) != 0;
}

static void saveConfig() {
    if (g_iniPath[0] == '\0') return;
    char buf[64] = {};
    const char* p = g_iniPath;
    WritePrivateProfileStringA("BattleFatigue", "enabled", g_cfg.enabled ? "1" : "0", p);
    std::snprintf(buf, sizeof(buf), "%.1f", g_cfg.hpThreshold);
    WritePrivateProfileStringA("BattleFatigue", "hpThreshold", buf, p);
    WritePrivateProfileStringA("BattleFatigue", "enablePlayer1", g_cfg.enablePlayer1 ? "1" : "0", p);
    WritePrivateProfileStringA("BattleFatigue", "enablePlayer2", g_cfg.enablePlayer2 ? "1" : "0", p);
    WritePrivateProfileStringA("BattleFatigue", "groundOnly", g_cfg.groundOnly ? "1" : "0", p);
    std::snprintf(buf, sizeof(buf), "%.2f", g_cfg.idleDelaySec);
    WritePrivateProfileStringA("BattleFatigue", "idleDelaySec", buf, p);
    std::snprintf(buf, sizeof(buf), "%.2f", g_cfg.airTransitionDelaySec);
    WritePrivateProfileStringA("BattleFatigue", "airTransitionDelaySec", buf, p);
    WritePrivateProfileStringA("BattleFatigue", "enableHotkeys", g_cfg.enableHotkeys ? "1" : "0", p);
}

// ============================================================================
// UE 5.1.1 Minimal Reflection & Object Structures (verified from SparkingZERO)
// ============================================================================
struct FName {
    uint32_t ComparisonIndex;
    uint32_t Number;
};

struct UObject {
    void**   VTable;        // +0x00
    int32_t  ObjectFlags;   // +0x08
    int32_t  InternalIndex; // +0x0C
    UObject* ClassPrivate;  // +0x10 (UClass*)
    FName    NamePrivate;   // +0x18
    UObject* OuterPrivate;  // +0x20
};

struct FUObjectItem {
    UObject* Object;
    int32_t  Flags;
    int32_t  ClusterRootIndex;
    int32_t  SerialNumber;
    int32_t  Pad;
};

static_assert(sizeof(FUObjectItem) == 0x18, "FUObjectItem must be 24 bytes");

struct FChunkedFixedUObjectArray {
    FUObjectItem** Objects;
    FUObjectItem*  PreAllocatedObjects;
    int32_t        MaxElements;
    int32_t        NumElements;
    int32_t        MaxChunks;
    int32_t        NumChunks;

    static constexpr int32_t NumElementsPerChunk = 64 * 1024;

    FUObjectItem* getItem(int32_t index) const {
        if (index < 0 || index >= NumElements || !Objects) return nullptr;
        int32_t chunkIdx = index / NumElementsPerChunk;
        int32_t within   = index % NumElementsPerChunk;
        if (chunkIdx >= NumChunks) return nullptr;
        FUObjectItem* chunk = Objects[chunkIdx];
        return chunk ? (chunk + within) : nullptr;
    }

    UObject* getObject(int32_t index) const {
        FUObjectItem* item = getItem(index);
        return item ? item->Object : nullptr;
    }
};

struct FNamePool {
    uint8_t  Lock[8];
    uint32_t CurrentBlock;
    uint32_t CurrentByteCursor;
    uint8_t* Blocks[8192];
};

// Verified UE5.1.1 member offsets from SparkingZERO-Win64-Shipping.exe
constexpr size_t OFF_USTRUCT_SUPERSTRUCT     = 0x40;
constexpr size_t OFF_USTRUCT_CHILDREN        = 0x48;
constexpr size_t OFF_USTRUCT_CHILDPROPERTIES = 0x50;
constexpr size_t OFF_UFIELD_NEXT             = 0x28;

constexpr size_t OFF_FFIELD_CLASSPRIVATE     = 0x08;
constexpr size_t OFF_FFIELD_NEXT             = 0x20;
constexpr size_t OFF_FFIELD_NAMEPRIVATE      = 0x28;
constexpr size_t OFF_FPROPERTY_ELEMENTSIZE   = 0x3C;
constexpr size_t OFF_FPROPERTY_OFFSET        = 0x4C;
constexpr size_t OFF_FBOOLPROP_BYTEOFFSET    = 0x79;
constexpr size_t OFF_FBOOLPROP_BYTEMASK      = 0x7A;
constexpr size_t OFF_FSTRUCTPROP_STRUCT      = 0x78;

constexpr size_t OFF_UFUNC_FUNCTIONFLAGS     = 0xB0;
constexpr size_t OFF_UFUNC_PARMSSIZE         = 0xB6;
constexpr size_t OFF_UFUNC_RETURNVALUEOFFSET = 0xB8;
constexpr size_t OFF_UFUNC_FUNC              = 0xD8;

using ProcessEventFn = void (*)(UObject* obj, UObject* fn, void* params);
using NativeFuncPtr  = void (*)(UObject* context, void* stack, void* result);

static FChunkedFixedUObjectArray* g_objObjects = nullptr;
static FNamePool*                 g_namePool   = nullptr;
static ProcessEventFn             g_processEvent = nullptr;

// ============================================================================
// Pattern Scanning (AOB) on SparkingZERO-Win64-Shipping.exe .text
// ============================================================================
static bool getTextSection(uint8_t*& outStart, size_t& outSize) {
    HMODULE mod = GetModuleHandleA(nullptr);
    if (!mod) return false;
    auto* base = reinterpret_cast<uint8_t*>(mod);
    auto* dos  = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    auto* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (std::memcmp(sec[i].Name, ".text", 5) == 0) {
            outStart = base + sec[i].VirtualAddress;
            outSize  = sec[i].Misc.VirtualSize;
            return true;
        }
    }
    return false;
}

static uint8_t* findPattern(uint8_t* start, size_t size, const uint8_t* pat, const char* mask, size_t offsetStart = 0) {
    size_t len = std::strlen(mask);
    if (size < len + offsetStart) return nullptr;
    for (size_t i = offsetStart; i <= size - len; ++i) {
        bool ok = true;
        for (size_t j = 0; j < len; ++j) {
            if (mask[j] != '?' && start[i + j] != pat[j]) {
                ok = false;
                break;
            }
        }
        if (ok) return start + i;
    }
    return nullptr;
}

static bool resolveEngineGlobals() {
    uint8_t* text = nullptr;
    size_t textSize = 0;
    if (!getTextSection(text, textSize)) return false;

    // 1. GUObjectArray::ObjObjects: 48 8B 05 ?? ?? ?? ?? 48 8B 0C C8 48 8D 04 D1
    {
        static const uint8_t pat[] = {0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x48, 0x8B, 0x0C, 0xC8, 0x48, 0x8D, 0x04, 0xD1};
        uint8_t* hit = findPattern(text, textSize, pat, "xxx????xxxxxxxx");
        if (!hit) return false;
        int32_t disp = *reinterpret_cast<int32_t*>(hit + 3);
        g_objObjects = reinterpret_cast<FChunkedFixedUObjectArray*>(hit + 7 + disp);
    }

    // 2. GNames (FNamePool): 74 09 48 8D 15 ?? ?? ?? ?? EB 16
    {
        static const uint8_t pat[] = {0x74, 0x09, 0x48, 0x8D, 0x15, 0, 0, 0, 0, 0xEB, 0x16};
        uint8_t* hit = findPattern(text, textSize, pat, "xxxxx????xx");
        if (!hit) return false;
        int32_t disp = *reinterpret_cast<int32_t*>(hit + 5);
        g_namePool = reinterpret_cast<FNamePool*>(hit + 9 + disp);
    }

    // 3. UObject::ProcessEvent: prologue + test dword ptr [reg+0xB0], 0x400 within +0x80 bytes
    {
        static const uint8_t pat[] = {
            0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57,
            0x48, 0x81, 0xEC, 0, 0, 0, 0, 0x48, 0x8D, 0x6C, 0x24
        };
        size_t pos = 0;
        while (uint8_t* hit = findPattern(text, textSize, pat, "xxxxxxxxxxxxxxx????xxxx", pos)) {
            pos = static_cast<size_t>(hit - text) + 1;
            // Verify test dword ptr [reg+0xB0], 0x400 inside function header
            for (size_t k = 0x20; k < 0x90 && (hit + k + 10) < (text + textSize); ++k) {
                if (hit[k] == 0xF7 && (hit[k + 1] >= 0x80 && hit[k + 1] <= 0x87) &&
                    hit[k + 2] == 0xB0 && hit[k + 3] == 0x00 && hit[k + 4] == 0x00 && hit[k + 5] == 0x00 &&
                    hit[k + 6] == 0x00 && hit[k + 7] == 0x04 && hit[k + 8] == 0x00 && hit[k + 9] == 0x00) {
                    g_processEvent = reinterpret_cast<ProcessEventFn>(hit);
                    break;
                }
            }
            if (g_processEvent) break;
        }
        if (!g_processEvent) return false;
    }

    return true;
}

// ============================================================================
// Safe FName & UObject Helpers
// ============================================================================
static std::string getNameByIndex(uint32_t compIdx) {
    if (!g_namePool) return {};
    uint32_t blockIdx = compIdx >> 16;
    uint32_t offset   = compIdx & 0xFFFF;
    if (blockIdx >= 8192) return {};
    uint8_t* block = g_namePool->Blocks[blockIdx];
    if (!block) return {};
    uint8_t* entry = block + (offset * 2);
    uint16_t header = *reinterpret_cast<uint16_t*>(entry);
    bool isWide = (header & 1) != 0;
    uint16_t len = header >> 6;
    if (len == 0 || len > 512) return {};
    std::string out;
    out.reserve(len);
    if (!isWide) {
        out.assign(reinterpret_cast<const char*>(entry + 2), len);
    } else {
        const wchar_t* w = reinterpret_cast<const wchar_t*>(entry + 2);
        for (uint16_t i = 0; i < len; ++i) {
            out.push_back((w[i] < 128) ? static_cast<char>(w[i]) : '?');
        }
    }
    return out;
}

static std::string getObjectName(const UObject* obj) {
    if (!obj) return {};
    return getNameByIndex(obj->NamePrivate.ComparisonIndex);
}

static bool isValidObj(const UObject* obj) {
    if (!obj || !g_objObjects) return false;
    int32_t idx = obj->InternalIndex;
    FUObjectItem* item = g_objObjects->getItem(idx);
    if (!item || item->Object != obj) return false;
    // EInternalObjectFlags::Unreachable (1<<27) | PendingKill (1<<29) | Garbage (1<<26)
    constexpr int32_t kInvalidFlags = (1 << 26) | (1 << 27) | (1 << 29);
    return (item->Flags & kInvalidFlags) == 0;
}

static bool isA(const UObject* obj, const UObject* targetClass) {
    if (!obj || !targetClass) return false;
    UObject* cls = obj->ClassPrivate;
    while (cls) {
        if (cls == targetClass) return true;
        cls = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(cls) + OFF_USTRUCT_SUPERSTRUCT);
    }
    return false;
}

static UObject* findClassByName(const char* className) {
    if (!g_objObjects) return nullptr;
    int32_t n = g_objObjects->NumElements;
    for (int32_t i = 0; i < n; ++i) {
        UObject* o = g_objObjects->getObject(i);
        if (!o || !o->ClassPrivate) continue;
        if (getObjectName(o) == className) {
            std::string clsName = getObjectName(o->ClassPrivate);
            if (clsName == "Class" || clsName == "BlueprintGeneratedClass" || clsName == "ScriptStruct") {
                return o;
            }
        }
    }
    return nullptr;
}

static UObject* findDefaultObjectOfClass(UObject* cls) {
    if (!cls || !g_objObjects) return nullptr;
    std::string defName = "Default__" + getObjectName(cls);
    int32_t n = g_objObjects->NumElements;
    for (int32_t i = 0; i < n; ++i) {
        UObject* o = g_objObjects->getObject(i);
        if (!o || o->ClassPrivate != cls) continue;
        if (getObjectName(o) == defName) return o;
    }
    return nullptr;
}

struct PropInfo {
    int32_t  offset      = -1;
    int32_t  elemSize    = 0;
    uint8_t  boolByteOff = 0;
    uint8_t  boolMask    = 0;
    UObject* innerStruct = nullptr;
    std::string typeName;

    bool valid() const { return offset >= 0; }
};

static PropInfo findProperty(UObject* ustruct, const char* propName) {
    PropInfo info;
    UObject* cur = ustruct;
    while (cur) {
        uint8_t* field = *reinterpret_cast<uint8_t**>(reinterpret_cast<uint8_t*>(cur) + OFF_USTRUCT_CHILDPROPERTIES);
        while (field) {
            FName fn = *reinterpret_cast<FName*>(field + OFF_FFIELD_NAMEPRIVATE);
            if (getNameByIndex(fn.ComparisonIndex) == propName) {
                info.offset   = *reinterpret_cast<int32_t*>(field + OFF_FPROPERTY_OFFSET);
                info.elemSize = *reinterpret_cast<int32_t*>(field + OFF_FPROPERTY_ELEMENTSIZE);
                uint8_t* fclass = *reinterpret_cast<uint8_t**>(field + OFF_FFIELD_CLASSPRIVATE);
                if (fclass) {
                    FName cn = *reinterpret_cast<FName*>(fclass); // FFieldClass::Name at +0x00
                    info.typeName = getNameByIndex(cn.ComparisonIndex);
                }
                if (info.typeName == "BoolProperty") {
                    info.boolByteOff = field[OFF_FBOOLPROP_BYTEOFFSET];
                    info.boolMask    = field[OFF_FBOOLPROP_BYTEMASK];
                } else if (info.typeName == "StructProperty") {
                    info.innerStruct = *reinterpret_cast<UObject**>(field + OFF_FSTRUCTPROP_STRUCT);
                }
                return info;
            }
            field = *reinterpret_cast<uint8_t**>(field + OFF_FFIELD_NEXT);
        }
        cur = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(cur) + OFF_USTRUCT_SUPERSTRUCT);
    }
    return info;
}

static UObject* findFunction(UObject* ustruct, const char* funcName) {
    UObject* cur = ustruct;
    while (cur) {
        UObject* child = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(cur) + OFF_USTRUCT_CHILDREN);
        while (child) {
            if (getObjectName(child) == funcName) {
                return child;
            }
            child = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(child) + OFF_UFIELD_NEXT);
        }
        cur = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(cur) + OFF_USTRUCT_SUPERSTRUCT);
    }
    return nullptr;
}

static inline uint8_t readU8(const void* base, int32_t off) {
    return *(reinterpret_cast<const uint8_t*>(base) + off);
}
static inline void writeU8(void* base, int32_t off, uint8_t v) {
    *(reinterpret_cast<uint8_t*>(base) + off) = v;
}
static inline int32_t readI32(const void* base, int32_t off) {
    return *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(base) + off);
}
static inline float readF32(const void* base, int32_t off) {
    return *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(base) + off);
}
static inline double readF64(const void* base, int32_t off) {
    return *reinterpret_cast<const double*>(reinterpret_cast<const uint8_t*>(base) + off);
}
static inline UObject* readPtr(const void* base, int32_t off) {
    return *reinterpret_cast<UObject* const*>(reinterpret_cast<const uint8_t*>(base) + off);
}
static inline bool readBoolProp(const void* base, const PropInfo& p) {
    if (!p.valid()) return false;
    const uint8_t* ptr = reinterpret_cast<const uint8_t*>(base) + p.offset + p.boolByteOff;
    return ((*ptr) & (p.boolMask ? p.boolMask : 1)) != 0;
}
static inline void writeBoolProp(void* base, const PropInfo& p, bool val) {
    if (!p.valid()) return;
    uint8_t* ptr = reinterpret_cast<uint8_t*>(base) + p.offset + p.boolByteOff;
    uint8_t mask = p.boolMask ? p.boolMask : 1;
    if (val) *ptr |= mask;
    else     *ptr &= static_cast<uint8_t>(~mask);
}

static double readScalarProp(const void* base, const PropInfo& p) {
    if (!p.valid()) return 0.0;
    if (p.typeName == "DoubleProperty" || p.elemSize == 8) return readF64(base, p.offset);
    if (p.typeName == "FloatProperty"  || p.elemSize == 4) return static_cast<double>(readF32(base, p.offset));
    return 0.0;
}

static double readFuncScalarRet(UObject* obj, UObject* fn, const PropInfo& retProp) {
    if (!obj || !fn || !g_processEvent) return -1.0;
    uint16_t parmsSize = *reinterpret_cast<uint16_t*>(reinterpret_cast<uint8_t*>(fn) + OFF_UFUNC_PARMSSIZE);
    uint16_t retOff    = *reinterpret_cast<uint16_t*>(reinterpret_cast<uint8_t*>(fn) + OFF_UFUNC_RETURNVALUEOFFSET);
    if (parmsSize > 256 || retOff >= parmsSize) return -1.0;
    alignas(16) uint8_t buf[256] = {};
    g_processEvent(obj, fn, buf);
    if (retProp.typeName == "DoubleProperty") return *reinterpret_cast<double*>(buf + retOff);
    if (retProp.typeName == "FloatProperty")  return static_cast<double>(*reinterpret_cast<float*>(buf + retOff));
    if (retProp.typeName == "IntProperty")    return static_cast<double>(*reinterpret_cast<int32_t*>(buf + retOff));
    if (retProp.typeName == "ByteProperty" || retProp.typeName == "EnumProperty") return static_cast<double>(buf[retOff]);
    if (retProp.typeName == "BoolProperty")   return (buf[retOff] != 0) ? 1.0 : 0.0;
    return static_cast<double>(*reinterpret_cast<float*>(buf + retOff));
}

// ============================================================================
// Resolved Reflection Cache (populated ONCE on init)
// ============================================================================
struct EngineSchema {
    // Classes & CDOs
    UObject* clsLocoComp        = nullptr;
    UObject* clsGameInstance    = nullptr;
    UObject* clsBPLib           = nullptr;
    UObject* clsGameplayStatics = nullptr;
    UObject* cdoBPLib           = nullptr;
    UObject* cdoGameplayStatics = nullptr;

    // Hooked UFunctions
    UObject* fnUpdateCache      = nullptr;
    UObject* fnSetCache         = nullptr;
    NativeFuncPtr origUpdateFn  = nullptr;
    NativeFuncPtr origSetFn     = nullptr;

    // Helper UFunctions
    UObject* fnGetPlayerController = nullptr;
    UObject* fnGetWorld            = nullptr;
    UObject* fnGetBattleLevel      = nullptr;
    UObject* fnGetPlayerPawn       = nullptr;
    UObject* fnIsPlayingBattle     = nullptr;
    UObject* fnIsSettleStatus      = nullptr;
    UObject* fnGetComponentByClass = nullptr;

    // Pawn UFunctions (resolved lazily on first valid pawn)
    bool     pawnSchemaReady       = false;
    UObject* fnGetHP               = nullptr;
    PropInfo retGetHP;
    UObject* fnGetMaxHP            = nullptr;
    PropInfo retGetMaxHP;
    UObject* fnGetChargeLv         = nullptr;
    PropInfo retGetChargeLv;
    UObject* fnGetDetailStatus     = nullptr;
    PropInfo retGetDetailStatus;

    // LocomotionComponent properties
    PropInfo pLocoState;
    PropInfo pStunStatus;
    PropInfo pStunIsFront;
    PropInfo pIsInAir;
    PropInfo pDashUpDown;
    PropInfo pJumpStatus;
    PropInfo pShortDash;
    PropInfo pStepStatus;
    PropInfo pGroundRun;
    PropInfo pInputZ;
    PropInfo pInputVec;
    PropInfo pVelZ;
    PropInfo pSpeed;
    PropInfo pDetailStatus;
    PropInfo pRunningAction;
    int32_t  offActionKey = -1; // FName Key offset inside CurrentRunningAction

    // Pawn & Movement properties
    PropInfo pCharMovement;
    PropInfo pIsFinishDemo;
    PropInfo pMovementMode;
    PropInfo pVelocity;

    // Online / World / Pause properties
    PropInfo pBattleSetting;
    PropInfo pOnlineBattleFlg; // inside BattleSetting
    PropInfo pOnlineObserver;
    PropInfo pBattleStartMode;
    PropInfo pNetDriver;
    PropInfo pDemoNetDriver;
    PropInfo pGameState;
    PropInfo pPersistentLevel;
    PropInfo pWorldSettings;
    PropInfo pPauserPlayerState;
};

static EngineSchema g_schema;

// ============================================================================
// Constants (verified from SparkingZERO-Win64-Shipping.exe)
// ============================================================================
constexpr uint8_t LOCO_STATE_IDLE_MOVE     = 0;
constexpr uint8_t LOCO_STATE_JUMP          = 2;
constexpr uint8_t LOCO_STATE_DASH_UP_DOWN  = 9;
constexpr uint8_t LOCO_STATE_STUN_REACTION = 12;

constexpr uint8_t STUN_STATUS_OFF   = 0;
constexpr uint8_t STUN_STATUS_STAND = 1;

constexpr uint8_t DETAIL_IDLE_MOVE         = 0;
constexpr uint8_t DETAIL_IDLE_STAND_FAR    = 1;
constexpr uint8_t DETAIL_IDLE_STAND_GROUND = 2;
constexpr uint8_t DETAIL_IDLE_STAND_AIR    = 3;
constexpr uint8_t DETAIL_STUN_STAND        = 78;

constexpr uint8_t MOVE_WALKING = 1;
constexpr uint8_t MOVE_FALLING = 3;
constexpr uint8_t MOVE_FLYING  = 5;
constexpr uint8_t MOVE_CUSTOM  = 6;

static const char* const BUSY_ACTION_PATTERNS[] = {
    "chg", "grd", "spm", "ult", "exa", "frmc",
    "rsh", "smb", "kdn", "trw", "atk", "cnt",
    "pry", "dmg", "blw", "dwn", "lta", "hse", "uppf",
    "jmp", "dsh", "stp", "lnd", "fln", "fal", "sfl"
};

static bool isBusyActionKey(const std::string& actKey) {
    if (actKey.empty() || actKey == "None") return false;
    std::string low;
    low.reserve(actKey.size());
    for (char c : actKey) low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    for (const char* pat : BUSY_ACTION_PATTERNS) {
        if (low.find(pat) != std::string::npos) return true;
    }
    return false;
}

// ============================================================================
// Fighter State & Runtime Tracking (100% Game Thread)
// ============================================================================
struct FighterState {
    UObject* pawn           = nullptr;
    UObject* locoComp       = nullptr;
    bool     lowHp          = false;
    bool     eligible       = false;
    bool     weOverrode     = false;
    bool     isFatigued     = false;
    bool     hasLastInAir   = false;
    bool     lastInAir      = false;
    double   busyUntil      = 0.0;
    double   hp             = 0.0;
    double   maxHp          = 0.0;
    int32_t  movMode        = -1;
    int32_t  nativeState    = -1;
    int32_t  nativeStun     = -1;
    int32_t  nativeDetail   = -1;
    uint8_t  dashUpDown     = 0;
    uint8_t  jumpStatus     = 0;
    uint8_t  groundRun      = 0;
    std::string actKey;
    const char* lastReason     = "";
    const char* tickBusyReason = "";

    void reset() { *this = FighterState{}; }
};

static FighterState g_fighters[2];
static UObject*     g_gameInstance  = nullptr;
static std::atomic<UObject*> g_activeWorld{nullptr};
static bool         g_inValidBattle = false;
static const char*  g_battleFail    = "not_run";
static double       g_nextTickClock = 0.0;
static double       g_nextDiscovery = 0.0;

static uint64_t g_hookFiredCount  = 0;
static uint64_t g_updateHookCount = 0;
static uint64_t g_setHookCount    = 0;
static uint64_t g_profCalls       = 0;
static double   g_profTotalSec    = 0.0;
static double   g_profStartClock  = 0.0;

static bool g_f7Down = false;
static bool g_f9Down = false;

static void clearOverride(UObject* lc) {
    if (!lc || !isValidObj(lc)) return;
    if (!g_schema.pLocoState.valid() || !g_schema.pStunStatus.valid()) return;
    if (readU8(lc, g_schema.pLocoState.offset) == LOCO_STATE_STUN_REACTION &&
        readU8(lc, g_schema.pStunStatus.offset) == STUN_STATUS_STAND) {
        writeU8(lc, g_schema.pLocoState.offset, LOCO_STATE_IDLE_MOVE);
        writeU8(lc, g_schema.pStunStatus.offset, STUN_STATUS_OFF);
    }
}

static void clearFatigueSafe(FighterState& st) {
    if (st.locoComp) clearOverride(st.locoComp);
    st.weOverrode = false;
    st.isFatigued = false;
}

// ============================================================================
// Lazy Schema Resolution for Pawn / World / GameState
// ============================================================================
static void ensurePawnSchema(UObject* pawn) {
    if (g_schema.pawnSchemaReady || !pawn || !pawn->ClassPrivate) return;
    UObject* cls = pawn->ClassPrivate;

    g_schema.fnGetHP = findFunction(cls, "GetHPGaugeValue");
    if (g_schema.fnGetHP) g_schema.retGetHP = findProperty(g_schema.fnGetHP, "ReturnValue");

    g_schema.fnGetMaxHP = findFunction(cls, "GetMaxHPGaugeValue");
    if (g_schema.fnGetMaxHP) g_schema.retGetMaxHP = findProperty(g_schema.fnGetMaxHP, "ReturnValue");

    g_schema.fnGetChargeLv = findFunction(cls, "GetChargeLv");
    if (g_schema.fnGetChargeLv) g_schema.retGetChargeLv = findProperty(g_schema.fnGetChargeLv, "ReturnValue");

    g_schema.fnGetDetailStatus = findFunction(cls, "GetCurrentLocomotionDetailStatus");
    if (g_schema.fnGetDetailStatus) g_schema.retGetDetailStatus = findProperty(g_schema.fnGetDetailStatus, "ReturnValue");

    g_schema.fnGetComponentByClass = findFunction(cls, "GetComponentByClass");
    g_schema.pCharMovement = findProperty(cls, "CharacterMovement");
    g_schema.pIsFinishDemo = findProperty(cls, "bIsFinishDemo");

    if (g_schema.pCharMovement.valid()) {
        UObject* mov = readPtr(pawn, g_schema.pCharMovement.offset);
        if (mov && isValidObj(mov) && mov->ClassPrivate) {
            g_schema.pMovementMode = findProperty(mov->ClassPrivate, "MovementMode");
            g_schema.pVelocity     = findProperty(mov->ClassPrivate, "Velocity");
        }
    }

    g_schema.pawnSchemaReady = true;
    writeLog(false, "Pawn schema resolved: GetHP=%p GetMaxHP=%p CharMov=%d MovMode=%d Vel=%d(sz=%d)",
             g_schema.fnGetHP, g_schema.fnGetMaxHP,
             g_schema.pCharMovement.offset, g_schema.pMovementMode.offset,
             g_schema.pVelocity.offset, g_schema.pVelocity.elemSize);
}

static UObject* resolvePawnLocoComp(UObject* pawn) {
    if (!pawn || !isValidObj(pawn) || !g_schema.clsLocoComp) return nullptr;
    if (g_schema.fnGetComponentByClass && g_processEvent) {
        uint16_t retOff = *reinterpret_cast<uint16_t*>(reinterpret_cast<uint8_t*>(g_schema.fnGetComponentByClass) + OFF_UFUNC_RETURNVALUEOFFSET);
        if (retOff + sizeof(UObject*) <= 64) {
            alignas(16) uint8_t buf[64] = {};
            *reinterpret_cast<UObject**>(buf) = g_schema.clsLocoComp;
            g_processEvent(pawn, g_schema.fnGetComponentByClass, buf);
            UObject* ret = *reinterpret_cast<UObject**>(buf + retOff);
            if (ret && isValidObj(ret)) return ret;
        }
    }
    // Fallback: scan GUObjectArray for KoratCharacterLocomotionComponent owned by pawn
    if (!g_objObjects) return nullptr;
    int32_t n = g_objObjects->NumElements;
    for (int32_t i = 0; i < n; ++i) {
        UObject* o = g_objObjects->getObject(i);
        if (!o || !isA(o, g_schema.clsLocoComp)) continue;
        if (o->OuterPrivate == pawn) return o;
    }
    return nullptr;
}

// ============================================================================
// Battle Discovery & Fighter Evaluation (10-20Hz on Game Thread)
// ============================================================================
struct BattleCtx {
    UObject* p1 = nullptr;
    UObject* p2 = nullptr;
};

static UObject* findOuterWorld(UObject* obj) {
    UObject* cur = obj;
    for (int depth = 0; cur && depth < 8; ++depth) {
        if (isValidObj(cur) && cur->ClassPrivate && getObjectName(cur->ClassPrivate) == "World") {
            return cur;
        }
        cur = cur->OuterPrivate;
    }
    return nullptr;
}

static bool getBattle(BattleCtx& out, double now, UObject* hintLoco) {
    if (!g_processEvent) {
        g_battleFail = "no_pe";
        return false;
    }

    // Lazily resolve CDOs & classes that may not be constructed yet at early boot
    if (!g_schema.cdoBPLib || !g_schema.cdoGameplayStatics || !g_schema.clsGameInstance ||
        !g_schema.fnGetPlayerController || !g_schema.fnGetBattleLevel) {
        if (!g_schema.clsGameInstance)    g_schema.clsGameInstance    = findClassByName("SSGameInstance");
        if (!g_schema.clsBPLib)           g_schema.clsBPLib           = findClassByName("SSBlueprintFunctionLibrary");
        if (!g_schema.clsGameplayStatics) g_schema.clsGameplayStatics = findClassByName("GameplayStatics");
        if (!g_schema.cdoBPLib && g_schema.clsBPLib) {
            g_schema.cdoBPLib = findDefaultObjectOfClass(g_schema.clsBPLib);
        }
        if (!g_schema.cdoGameplayStatics && g_schema.clsGameplayStatics) {
            g_schema.cdoGameplayStatics = findDefaultObjectOfClass(g_schema.clsGameplayStatics);
        }
        if (!g_schema.fnGetPlayerController && g_schema.clsGameplayStatics) {
            g_schema.fnGetPlayerController = findFunction(g_schema.clsGameplayStatics, "GetPlayerController");
        }
        if (!g_schema.fnGetBattleLevel && g_schema.clsBPLib) {
            g_schema.fnGetBattleLevel = findFunction(g_schema.clsBPLib, "GetSSBattleLevelScriptActor");
        }
        if (!g_schema.cdoBPLib || !g_schema.cdoGameplayStatics ||
            !g_schema.fnGetPlayerController || !g_schema.fnGetBattleLevel) {
            g_battleFail = "missing_schema";
            return false;
        }
    }

    if (!isValidObj(g_gameInstance)) {
        g_gameInstance = nullptr;
        if (now < g_nextDiscovery) { g_battleFail = "gi_cooldown"; return false; }
        g_nextDiscovery = now + 1.5;
        if (g_objObjects && g_schema.clsGameInstance) {
            int32_t n = g_objObjects->NumElements;
            for (int32_t i = 0; i < n; ++i) {
                UObject* o = g_objObjects->getObject(i);
                if (!o || !isA(o, g_schema.clsGameInstance)) continue;
                if (getObjectName(o).find("Default__") == 0) continue;
                g_gameInstance = o;
                break;
            }
        }
        if (!g_gameInstance) { g_battleFail = "no_gi"; return false; }

        // Resolve online flags on SSGameInstance once
        if (!g_schema.pBattleSetting.valid()) {
            g_schema.pBattleSetting = findProperty(g_gameInstance->ClassPrivate, "BattleSetting");
            if (g_schema.pBattleSetting.valid() && g_schema.pBattleSetting.innerStruct) {
                g_schema.pOnlineBattleFlg = findProperty(g_schema.pBattleSetting.innerStruct, "bOnlineBattleFlg");
            }
            g_schema.pOnlineObserver  = findProperty(g_gameInstance->ClassPrivate, "bOnlineBattleObserver");
            g_schema.pBattleStartMode = findProperty(g_gameInstance->ClassPrivate, "BattleStartMode");
        }
    }

    // Best-effort online / replay guard
    if (g_schema.pBattleSetting.valid() && g_schema.pOnlineBattleFlg.valid()) {
        uint8_t* bs = reinterpret_cast<uint8_t*>(g_gameInstance) + g_schema.pBattleSetting.offset;
        if (readBoolProp(bs, g_schema.pOnlineBattleFlg)) { g_battleFail = "online_flg"; return false; }
    }
    if (g_schema.pOnlineObserver.valid() && readBoolProp(g_gameInstance, g_schema.pOnlineObserver)) {
        g_battleFail = "online_obs";
        return false;
    }
    if (g_schema.pBattleStartMode.valid()) {
        int32_t mode = (g_schema.pBattleStartMode.elemSize == 1)
                       ? static_cast<int32_t>(readU8(g_gameInstance, g_schema.pBattleStartMode.offset))
                       : readI32(g_gameInstance, g_schema.pBattleStartMode.offset);
        if (mode == 3) { g_battleFail = "replay_mode3"; return false; }
    }

    // Resolve UWorld: walk Outer chain from hintLoco first (fast, direct), fallback to GetPlayerController
    UObject* world = findOuterWorld(hintLoco);
    if (!world) {
        UObject* pc = nullptr;
        uint16_t retOff = *reinterpret_cast<uint16_t*>(reinterpret_cast<uint8_t*>(g_schema.fnGetPlayerController) + OFF_UFUNC_RETURNVALUEOFFSET);
        if (retOff + sizeof(UObject*) <= 64) {
            alignas(16) uint8_t buf[64] = {};
            *reinterpret_cast<UObject**>(buf) = g_gameInstance;
            *reinterpret_cast<int32_t*>(buf + 8) = 0;
            g_processEvent(g_schema.cdoGameplayStatics, g_schema.fnGetPlayerController, buf);
            pc = *reinterpret_cast<UObject**>(buf + retOff);
        }
        if (isValidObj(pc)) {
            world = findOuterWorld(pc);
        }
    }
    if (!world) { g_battleFail = "no_world"; return false; }

    if (!g_schema.pGameState.valid()) {
        g_schema.pNetDriver       = findProperty(world->ClassPrivate, "NetDriver");
        g_schema.pDemoNetDriver   = findProperty(world->ClassPrivate, "DemoNetDriver");
        g_schema.pGameState       = findProperty(world->ClassPrivate, "GameState");
        g_schema.pPersistentLevel = findProperty(world->ClassPrivate, "PersistentLevel");
    }
    if (g_schema.pPersistentLevel.valid() && !g_schema.pPauserPlayerState.valid()) {
        UObject* pLvl = readPtr(world, g_schema.pPersistentLevel.offset);
        if (isValidObj(pLvl) && pLvl->ClassPrivate) {
            if (!g_schema.pWorldSettings.valid()) {
                g_schema.pWorldSettings = findProperty(pLvl->ClassPrivate, "WorldSettings");
            }
            if (g_schema.pWorldSettings.valid()) {
                UObject* ws = readPtr(pLvl, g_schema.pWorldSettings.offset);
                if (isValidObj(ws) && ws->ClassPrivate) {
                    g_schema.pPauserPlayerState = findProperty(ws->ClassPrivate, "PauserPlayerState");
                }
            }
        }
    }

    if (g_schema.pNetDriver.valid() && isValidObj(readPtr(world, g_schema.pNetDriver.offset))) { g_battleFail = "net_driver"; return false; }
    if (g_schema.pDemoNetDriver.valid() && isValidObj(readPtr(world, g_schema.pDemoNetDriver.offset))) { g_battleFail = "demo_driver"; return false; }

    UObject* gs = g_schema.pGameState.valid() ? readPtr(world, g_schema.pGameState.offset) : nullptr;
    if (!isValidObj(gs)) { g_battleFail = "no_gs"; return false; }

    if (!g_schema.fnIsPlayingBattle) {
        g_schema.fnIsPlayingBattle = findFunction(gs->ClassPrivate, "IsPlayingBattle");
        g_schema.fnIsSettleStatus  = findFunction(gs->ClassPrivate, "IsSettleStatus");
    }
    if (!g_schema.fnIsPlayingBattle || !g_schema.fnIsSettleStatus) { g_battleFail = "no_gs_fns"; return false; }

    {
        uint8_t retPlay[16] = {};
        uint8_t retSettle[16] = {};
        g_processEvent(gs, g_schema.fnIsPlayingBattle, retPlay);
        g_processEvent(gs, g_schema.fnIsSettleStatus, retSettle);
        if (retPlay[0] == 0) { g_battleFail = "not_playing"; return false; }
        if (retSettle[0] != 0) { g_battleFail = "settle"; return false; }
    }

    // GetSSBattleLevelScriptActor(world)
    UObject* level = nullptr;
    {
        uint16_t retOff = *reinterpret_cast<uint16_t*>(reinterpret_cast<uint8_t*>(g_schema.fnGetBattleLevel) + OFF_UFUNC_RETURNVALUEOFFSET);
        if (retOff + sizeof(UObject*) <= 64) {
            alignas(16) uint8_t buf[64] = {};
            *reinterpret_cast<UObject**>(buf) = world;
            g_processEvent(g_schema.cdoBPLib, g_schema.fnGetBattleLevel, buf);
            level = *reinterpret_cast<UObject**>(buf + retOff);
        }
    }
    if (!isValidObj(level)) { g_battleFail = "no_level"; return false; }

    if (!g_schema.fnGetPlayerPawn) {
        g_schema.fnGetPlayerPawn = findFunction(level->ClassPrivate, "GetPlayerPawn");
    }
    if (!g_schema.fnGetPlayerPawn) { g_battleFail = "no_getpawn_fn"; return false; }

    auto getPawn = [&](int32_t side) -> UObject* {
        uint16_t retOff = *reinterpret_cast<uint16_t*>(reinterpret_cast<uint8_t*>(g_schema.fnGetPlayerPawn) + OFF_UFUNC_RETURNVALUEOFFSET);
        if (retOff + sizeof(UObject*) > 64) return nullptr;
        alignas(16) uint8_t buf[64] = {};
        *reinterpret_cast<int32_t*>(buf) = side;
        g_processEvent(level, g_schema.fnGetPlayerPawn, buf);
        UObject* p = *reinterpret_cast<UObject**>(buf + retOff);
        return isValidObj(p) ? p : nullptr;
    };

    out.p1 = getPawn(0);
    out.p2 = getPawn(1);
    if (!out.p1 && !out.p2) { g_battleFail = "no_pawns"; return false; }
    g_activeWorld.store(world, std::memory_order_release);
    g_battleFail = "ok";
    return true;
}

static bool evaluateFighter(UObject* pawn, int side, double now) {
    FighterState& st = g_fighters[side];
    if (!isValidObj(pawn)) {
        st.lowHp = false;
        st.eligible = false;
        clearFatigueSafe(st);
        return false;
    }

    ensurePawnSchema(pawn);

    if (pawn != st.pawn || !isValidObj(st.locoComp)) {
        st.reset();
        st.pawn = pawn;
        st.locoComp = resolvePawnLocoComp(pawn);
        writeLog(false, "Resolved P%d pawn=%p loco=%p", side + 1, pawn, st.locoComp);
    }

    if (!g_cfg.enabled) {
        st.lowHp = false;
        st.eligible = false;
        st.tickBusyReason = "disabled";
        clearFatigueSafe(st);
        return false;
    }

    // 1. HP Check
    double hp    = readFuncScalarRet(pawn, g_schema.fnGetHP, g_schema.retGetHP);
    double maxHp = readFuncScalarRet(pawn, g_schema.fnGetMaxHP, g_schema.retGetMaxHP);
    if (hp <= 0.0 || maxHp <= 0.0) {
        st.lowHp = false;
        st.eligible = false;
        st.tickBusyReason = "invalidHP";
        clearFatigueSafe(st);
        return false;
    }
    st.hp = hp;
    st.maxHp = maxHp;

    bool isLowHp = (maxHp > g_cfg.hpThreshold)
                   ? (hp <= g_cfg.hpThreshold)
                   : ((hp / maxHp) <= g_cfg.fallbackRatio);
    st.lowHp = isLowHp;

    if (!isLowHp) {
        st.eligible = false;
        st.tickBusyReason = "hpOK";
        if (st.isFatigued || st.weOverrode) clearFatigueSafe(st);
        return false;
    }

    const char* busyReason = nullptr;

    // 2. Ki charge & finish demo
    if (g_schema.fnGetChargeLv) {
        double chg = readFuncScalarRet(pawn, g_schema.fnGetChargeLv, g_schema.retGetChargeLv);
        if (chg > 0.0) busyReason = "charging";
    }
    if (!busyReason && g_schema.pIsFinishDemo.valid() && readBoolProp(pawn, g_schema.pIsFinishDemo)) {
        busyReason = "finishDemo";
    }

    // 3. CharacterMovement MovementMode & 3D Velocity (accept 1, 5, 6; block Falling=3)
    if (!busyReason && g_schema.pCharMovement.valid()) {
        UObject* mov = readPtr(pawn, g_schema.pCharMovement.offset);
        if (isValidObj(mov)) {
            if (!g_schema.pMovementMode.valid() && mov->ClassPrivate) {
                g_schema.pMovementMode = findProperty(mov->ClassPrivate, "MovementMode");
                g_schema.pVelocity     = findProperty(mov->ClassPrivate, "Velocity");
            }
            if (g_schema.pMovementMode.valid()) {
                uint8_t mm = readU8(mov, g_schema.pMovementMode.offset);
                st.movMode = mm;
                if (mm == MOVE_FALLING || (mm != MOVE_WALKING && mm != MOVE_FLYING && mm != MOVE_CUSTOM)) {
                    busyReason = "movMode";
                }
            }
            if (!busyReason && g_schema.pVelocity.valid()) {
                double vx = 0, vy = 0, vz = 0;
                if (g_schema.pVelocity.elemSize == 24) {
                    const double* v = reinterpret_cast<const double*>(reinterpret_cast<const uint8_t*>(mov) + g_schema.pVelocity.offset);
                    vx = v[0]; vy = v[1]; vz = v[2];
                } else if (g_schema.pVelocity.elemSize == 12) {
                    const float* v = reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(mov) + g_schema.pVelocity.offset);
                    vx = v[0]; vy = v[1]; vz = v[2];
                }
                double speedSq = vx * vx + vy * vy + vz * vz;
                if (speedSq > g_cfg.maxIdleSpeedSq) {
                    busyReason = "pawnVel";
                    if (std::fabs(vz) > g_cfg.maxIdleSpeed) {
                        double u = now + g_cfg.airTransitionDelaySec;
                        if (u > st.busyUntil) st.busyUntil = u;
                    }
                }
            }
        }
    }

    // 4. Pawn detail status
    if (!busyReason && g_schema.fnGetDetailStatus) {
        int32_t ds = static_cast<int32_t>(readFuncScalarRet(pawn, g_schema.fnGetDetailStatus, g_schema.retGetDetailStatus));
        bool isIdleDet = (ds == DETAIL_IDLE_MOVE || ds == DETAIL_IDLE_STAND_FAR ||
                          ds == DETAIL_IDLE_STAND_GROUND || ds == DETAIL_IDLE_STAND_AIR);
        bool isOurStun = (st.isFatigued && ds == DETAIL_STUN_STAND);
        if (!isIdleDet && !isOurStun) {
            busyReason = "pawnDetail";
        }
    }

    // 5. CurrentRunningAction on LocomotionComponent
    if (!busyReason && isValidObj(st.locoComp) && g_schema.pRunningAction.valid() && g_schema.offActionKey >= 0) {
        const uint8_t* actStruct = reinterpret_cast<const uint8_t*>(st.locoComp) + g_schema.pRunningAction.offset;
        FName keyName = *reinterpret_cast<const FName*>(actStruct + g_schema.offActionKey);
        st.actKey = getNameByIndex(keyName.ComparisonIndex);
        if (isBusyActionKey(st.actKey)) {
            busyReason = "action";
            std::string low = st.actKey;
            for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (low.find("sfl") != std::string::npos || low.find("jmp") != std::string::npos || low.find("lnd") != std::string::npos) {
                double u = now + g_cfg.airTransitionDelaySec;
                if (u > st.busyUntil) st.busyUntil = u;
            }
        }
    }

    if (busyReason) {
        st.eligible = false;
        st.tickBusyReason = busyReason;
        double delay = (st.movMode == MOVE_FALLING) ? g_cfg.airTransitionDelaySec : g_cfg.idleDelaySec;
        double untilT = now + delay;
        if (untilT > st.busyUntil) st.busyUntil = untilT;
        if (st.isFatigued || st.weOverrode) {
            clearFatigueSafe(st);
            st.lastReason = busyReason;
        }
        return true;
    }

    st.eligible = true;
    st.tickBusyReason = "";
    return true;
}

static void runThrottledTick(double now, UObject* hintLoco) {
    BattleCtx b;
    if (!getBattle(b, now, hintLoco)) {
        if (g_inValidBattle) {
            g_inValidBattle = false;
            g_activeWorld.store(nullptr, std::memory_order_release);
            g_fighters[0].reset();
            g_fighters[1].reset();
        }
        g_nextTickClock = now + 1.0;
        return;
    }

    g_inValidBattle = true;
    bool anyLowHp = false;
    if (g_cfg.enablePlayer1 && b.p1) {
        if (evaluateFighter(b.p1, 0, now)) anyLowHp = true;
    }
    if (g_cfg.enablePlayer2 && b.p2) {
        if (evaluateFighter(b.p2, 1, now)) anyLowHp = true;
    }
    g_nextTickClock = now + (anyLowHp ? 0.05 : 0.10);
}

// ============================================================================
// Diagnostic Dump (F9 when enableDevHotkeys=1)
// ============================================================================
static void dumpDiagnostics() {
    writeLog(true, "========== DIAGNOSTIC SNAPSHOT v2.1.0 [F9-hotkey] ==========");
    writeLog(true, "enabled=%d hookFiredCount=%llu (update=%llu, set=%llu) inValidBattle=%d battleFail=%s",
             g_cfg.enabled ? 1 : 0,
             static_cast<unsigned long long>(g_hookFiredCount),
             static_cast<unsigned long long>(g_updateHookCount),
             static_cast<unsigned long long>(g_setHookCount),
             g_inValidBattle ? 1 : 0,
             g_battleFail);
    writeLog(true, "schema: gi=%p cdoGS=%p cdoBP=%p fnPC=%p fnLvl=%p",
             g_gameInstance, g_schema.cdoGameplayStatics, g_schema.cdoBPLib,
             g_schema.fnGetPlayerController, g_schema.fnGetBattleLevel);
    if (g_cfg.profile) {
        double elapsed = nowSec() - g_profStartClock;
        if (elapsed < 0.0001) elapsed = 0.0001;
        double cps = static_cast<double>(g_profCalls) / elapsed;
        double avgUs = (g_profCalls > 0) ? ((g_profTotalSec / static_cast<double>(g_profCalls)) * 1000000.0) : 0.0;
        writeLog(true, "profile=1 calls=%llu elapsed=%.2fs calls/s=%.1f avg=%.2f us/call",
                 static_cast<unsigned long long>(g_profCalls), elapsed, cps, avgUs);
    }
    for (int s = 0; s < 2; ++s) {
        const FighterState& st = g_fighters[s];
        writeLog(true, "P%d HP=%.0f/%.0f movMode=%d lowHp=%d eligible=%d fatigued=%d act=%s lastReason=%s tickReason=%s ns=%d st=%d det=%d",
                 s + 1, st.hp, st.maxHp, st.movMode,
                 st.lowHp ? 1 : 0, st.eligible ? 1 : 0, st.isFatigued ? 1 : 0,
                 st.actKey.c_str(), st.lastReason, st.tickBusyReason,
                 st.nativeState, st.nativeStun, st.nativeDetail);
    }
    writeLog(true, "============================================================");
}

// ============================================================================
// Hot-Path Pre/Post Evaluation (100% Native C++, Zero Heap Allocations)
// ============================================================================
static int findSideForLoco(UObject* lc) {
    if (g_fighters[0].locoComp == lc) return 0;
    if (g_fighters[1].locoComp == lc) return 1;
    return -1;
}

static void evalAndApplyPostHook(UObject* lc, FighterState& st, double now) {
    if (!g_schema.pLocoState.valid() || !g_schema.pStunStatus.valid()) return;

    uint8_t nState = readU8(lc, g_schema.pLocoState.offset);
    st.nativeState = nState;
    if (nState != LOCO_STATE_IDLE_MOVE) {
        st.isFatigued = false;
        st.weOverrode = false;
        st.lastReason = "nativeState";
        double d = (nState == LOCO_STATE_DASH_UP_DOWN || nState == LOCO_STATE_JUMP)
                   ? g_cfg.airTransitionDelaySec : g_cfg.idleDelaySec;
        if (now + d > st.busyUntil) st.busyUntil = now + d;
        return;
    }

    uint8_t nStun = readU8(lc, g_schema.pStunStatus.offset);
    st.nativeStun = nStun;
    if (nStun != STUN_STATUS_OFF) {
        st.isFatigued = false;
        st.weOverrode = false;
        st.lastReason = "nativeStun";
        if (now + g_cfg.idleDelaySec > st.busyUntil) st.busyUntil = now + g_cfg.idleDelaySec;
        return;
    }

    bool inAir = readBoolProp(lc, g_schema.pIsInAir);
    if (st.hasLastInAir && st.lastInAir != inAir) {
        if (now + g_cfg.airTransitionDelaySec > st.busyUntil) st.busyUntil = now + g_cfg.airTransitionDelaySec;
    }
    st.hasLastInAir = true;
    st.lastInAir = inAir;

    if (g_cfg.groundOnly && inAir) {
        st.isFatigued = false;
        st.weOverrode = false;
        st.lastReason = "inAir";
        return;
    }

    uint8_t dd  = g_schema.pDashUpDown.valid() ? readU8(lc, g_schema.pDashUpDown.offset) : 0;
    uint8_t jp  = g_schema.pJumpStatus.valid() ? readU8(lc, g_schema.pJumpStatus.offset) : 0;
    uint8_t sd  = g_schema.pShortDash.valid()  ? readU8(lc, g_schema.pShortDash.offset)  : 0;
    uint8_t stp = g_schema.pStepStatus.valid() ? readU8(lc, g_schema.pStepStatus.offset) : 0;
    uint8_t gr  = g_schema.pGroundRun.valid()  ? readU8(lc, g_schema.pGroundRun.offset)  : 0;
    st.dashUpDown = dd;
    st.jumpStatus = jp;
    st.groundRun  = gr;

    if (dd != 0 || jp != 0) {
        st.isFatigued = false;
        st.weOverrode = false;
        st.lastReason = (dd != 0) ? "DashUpDown" : "Jump";
        if (now + g_cfg.airTransitionDelaySec > st.busyUntil) st.busyUntil = now + g_cfg.airTransitionDelaySec;
        return;
    }
    if (sd != 0 || stp != 0 || gr != 0) {
        st.isFatigued = false;
        st.weOverrode = false;
        st.lastReason = "subMove";
        if (now + g_cfg.idleDelaySec > st.busyUntil) st.busyUntil = now + g_cfg.idleDelaySec;
        return;
    }

    if (g_schema.pInputZ.valid()) {
        double iz = readScalarProp(lc, g_schema.pInputZ);
        if (std::fabs(iz) > g_cfg.maxInputMagnitude) {
            st.isFatigued = false;
            st.weOverrode = false;
            st.lastReason = "inputZ";
            if (now + g_cfg.airTransitionDelaySec > st.busyUntil) st.busyUntil = now + g_cfg.airTransitionDelaySec;
            return;
        }
    }

    if (g_schema.pInputVec.valid()) {
        double ix = 0.0, iy = 0.0;
        if (g_schema.pInputVec.elemSize == 16) {
            const double* v = reinterpret_cast<const double*>(reinterpret_cast<const uint8_t*>(lc) + g_schema.pInputVec.offset);
            ix = v[0]; iy = v[1];
        } else if (g_schema.pInputVec.elemSize == 8) {
            const float* v = reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(lc) + g_schema.pInputVec.offset);
            ix = v[0]; iy = v[1];
        }
        if ((ix * ix + iy * iy) > g_cfg.maxInputMagSq) {
            st.isFatigued = false;
            st.weOverrode = false;
            st.lastReason = "inputXY";
            if (now + g_cfg.idleDelaySec > st.busyUntil) st.busyUntil = now + g_cfg.idleDelaySec;
            return;
        }
    }

    if (g_schema.pVelZ.valid()) {
        double vz = readScalarProp(lc, g_schema.pVelZ);
        if (std::fabs(vz) > g_cfg.maxIdleSpeed) {
            st.isFatigued = false;
            st.weOverrode = false;
            st.lastReason = "velZ";
            if (now + g_cfg.airTransitionDelaySec > st.busyUntil) st.busyUntil = now + g_cfg.airTransitionDelaySec;
            return;
        }
    }

    if (g_schema.pSpeed.valid()) {
        double spd = readScalarProp(lc, g_schema.pSpeed);
        if (spd > g_cfg.maxIdleSpeed) {
            st.isFatigued = false;
            st.weOverrode = false;
            st.lastReason = "speed";
            if (now + g_cfg.idleDelaySec > st.busyUntil) st.busyUntil = now + g_cfg.idleDelaySec;
            return;
        }
    }

    if (g_schema.pDetailStatus.valid()) {
        uint8_t det = readU8(lc, g_schema.pDetailStatus.offset);
        st.nativeDetail = det;
        bool isIdleDet = (det == DETAIL_IDLE_MOVE || det == DETAIL_IDLE_STAND_FAR ||
                          det == DETAIL_IDLE_STAND_GROUND || det == DETAIL_IDLE_STAND_AIR);
        bool isOurStun = (st.isFatigued && det == DETAIL_STUN_STAND);
        if (!isIdleDet && !isOurStun) {
            st.isFatigued = false;
            st.weOverrode = false;
            st.lastReason = "detail";
            if (now + g_cfg.idleDelaySec > st.busyUntil) st.busyUntil = now + g_cfg.idleDelaySec;
            return;
        }
    }

    if (now < st.busyUntil) {
        st.isFatigued = false;
        st.weOverrode = false;
        st.lastReason = "stabilizing";
        return;
    }

    // Apply visual-only exhausted idle stance!
    writeU8(lc, g_schema.pLocoState.offset, LOCO_STATE_STUN_REACTION);
    writeU8(lc, g_schema.pStunStatus.offset, STUN_STATUS_STAND);
    if (g_schema.pStunIsFront.valid()) {
        writeBoolProp(lc, g_schema.pStunIsFront, true);
    }
    st.weOverrode = true;
    st.lastReason = "";
    st.isFatigued = true;
}

static void handlePostHook(UObject* lc) {
    ++g_hookFiredCount;
    double now = nowSec();
    if (g_profStartClock == 0.0) g_profStartClock = now;

    // Edge-triggered hotkeys on Game Thread
    if (g_cfg.enableHotkeys) {
        bool f7 = (GetAsyncKeyState(VK_F7) & 0x8000) != 0;
        if (f7 && !g_f7Down) {
            g_cfg.enabled = !g_cfg.enabled;
            writeLog(true, "Toggled via F7: enabled=%d", g_cfg.enabled ? 1 : 0);
            if (!g_cfg.enabled) {
                clearFatigueSafe(g_fighters[0]);
                clearFatigueSafe(g_fighters[1]);
                g_fighters[0].eligible = false;
                g_fighters[1].eligible = false;
            }
        }
        g_f7Down = f7;
    }
    if (g_cfg.enableDevHotkeys) {
        bool f9 = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
        if (f9 && !g_f9Down) dumpDiagnostics();
        g_f9Down = f9;
    }

    if (now >= g_nextTickClock) {
        runThrottledTick(now, lc);
    }

    if (g_inValidBattle && g_cfg.enabled &&
        (g_fighters[0].eligible || g_fighters[1].eligible)) {
        int side = findSideForLoco(lc);
        if (side >= 0) {
            FighterState& st = g_fighters[side];
            if (st.eligible) {
                evalAndApplyPostHook(lc, st, now);
            } else {
                st.isFatigued = false;
                st.weOverrode = false;
            }
        }
    }

    if (g_cfg.profile) {
        ++g_profCalls;
        g_profTotalSec += (nowSec() - now);
    }
}

static void handlePreHook(UObject* lc) {
    if (!g_inValidBattle || !g_cfg.enabled) return;
    if (!g_fighters[0].weOverrode && !g_fighters[1].weOverrode) return;
    int side = findSideForLoco(lc);
    if (side >= 0 && g_fighters[side].weOverrode) {
        clearOverride(lc);
        g_fighters[side].weOverrode = false;
    }
}

static void hookUpdateLocomotion(UObject* context, void* stack, void* result) {
    handlePreHook(context);
    if (g_schema.origUpdateFn) g_schema.origUpdateFn(context, stack, result);
    ++g_updateHookCount;
    handlePostHook(context);
}

static void hookSetLocomotion(UObject* context, void* stack, void* result) {
    handlePreHook(context);
    if (g_schema.origSetFn) g_schema.origSetFn(context, stack, result);
    ++g_setHookCount;
    handlePostHook(context);
}

// ============================================================================
// Exclusive Battle Fatigue Pause Menu (Dark Win32 Overlay, Zero DX12 Hooks)
// Appears automatically when Start/Pause is pressed in battle (or via F8).
// ============================================================================
static HWND g_menuHwnd = nullptr;
static bool g_menuManualToggle = false;
static bool g_f8Down = false;
static char g_menuStatus[64] = "Auto-saved to BattleFatigue.ini";

static bool isBattlePaused() {
    UObject* world = g_activeWorld.load(std::memory_order_acquire);
    if (!world || !isValidObj(world)) return false;
    if (!g_schema.pPersistentLevel.valid() || !g_schema.pWorldSettings.valid() || !g_schema.pPauserPlayerState.valid()) {
        return false;
    }
    UObject* pLvl = readPtr(world, g_schema.pPersistentLevel.offset);
    if (!pLvl || !isValidObj(pLvl)) return false;
    UObject* ws = readPtr(pLvl, g_schema.pWorldSettings.offset);
    if (!ws || !isValidObj(ws)) return false;
    UObject* pauser = readPtr(ws, g_schema.pPauserPlayerState.offset);
    return pauser != nullptr;
}

static HWND findGameWindow() {
    struct EnumCtx { DWORD pid; HWND best; };
    EnumCtx ctx{ GetCurrentProcessId(), nullptr };
    EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<EnumCtx*>(lp);
        if (hwnd == g_menuHwnd || !IsWindowVisible(hwnd)) return TRUE;
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != c->pid) return TRUE;
        RECT r{};
        GetClientRect(hwnd, &r);
        if ((r.right - r.left) >= 640 && (r.bottom - r.top) >= 360) {
            c->best = hwnd;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.best;
}

enum MenuBtnId {
    BTN_NONE = 0,
    BTN_ENABLED,
    BTN_HP_MINUS,
    BTN_HP_PLUS,
    BTN_HP_10K,
    BTN_HP_15K,
    BTN_HP_20K,
    BTN_P1,
    BTN_P2,
    BTN_MIDAIR,
    BTN_IDLE_MINUS,
    BTN_IDLE_PLUS,
    BTN_AIR_MINUS,
    BTN_AIR_PLUS,
    BTN_F7,
    BTN_RESET
};

struct MenuHitBox {
    RECT rc;
    MenuBtnId id;
};

static std::vector<MenuHitBox> g_hitBoxes;
static MenuBtnId g_hoverBtn = BTN_NONE;
static HFONT g_fontTitle = nullptr;
static HFONT g_fontBody  = nullptr;
static HFONT g_fontSmall = nullptr;

static void drawRoundedBox(HDC hdc, RECT rc, COLORREF fill, COLORREF border, int radius = 6) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldB = SelectObject(hdc, br);
    HGDIOBJ oldP = SelectObject(hdc, pen);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
    SelectObject(hdc, oldB);
    SelectObject(hdc, oldP);
    DeleteObject(br);
    DeleteObject(pen);
}

static void drawButton(HDC hdc, RECT rc, const char* text, MenuBtnId id, COLORREF fill, COLORREF hoverFill, COLORREF textCol) {
    g_hitBoxes.push_back({ rc, id });
    bool hov = (g_hoverBtn == id);
    drawRoundedBox(hdc, rc, hov ? hoverFill : fill, hov ? RGB(245, 158, 11) : RGB(51, 65, 85), 6);
    SetTextColor(hdc, textCol);
    SelectObject(hdc, g_fontSmall);
    DrawTextA(hdc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void paintMenu(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT client{};
    GetClientRect(hwnd, &client);

    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, client.right, client.bottom);
    HGDIOBJ oldBmp = SelectObject(memDC, bmp);

    g_hitBoxes.clear();
    SetBkMode(memDC, TRANSPARENT);

    // Card background + border
    drawRoundedBox(memDC, client, RGB(16, 21, 34), RGB(56, 72, 102), 10);

    // Header bar + orange/gold accent
    RECT hdr{ 1, 1, client.right - 1, 46 };
    HBRUSH hdrBr = CreateSolidBrush(RGB(24, 32, 52));
    FillRect(memDC, &hdr, hdrBr);
    DeleteObject(hdrBr);

    RECT accent{ 1, 1, client.right - 1, 5 };
    HBRUSH accBr = CreateSolidBrush(RGB(245, 158, 11));
    FillRect(memDC, &accent, accBr);
    DeleteObject(accBr);

    SelectObject(memDC, g_fontTitle);
    SetTextColor(memDC, RGB(248, 250, 252));
    RECT titleRc{ 14, 10, client.right - 14, 42 };
    DrawTextA(memDC, "BATTLE FATIGUE  v2.1", -1, &titleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    int y = 58;
    const int W = client.right;
    const int rowH = 32;

    auto drawToggleRow = [&](const char* label, bool val, MenuBtnId id) {
        SelectObject(memDC, g_fontBody);
        SetTextColor(memDC, RGB(226, 232, 240));
        RECT lr{ 14, y, W - 90, y + rowH };
        DrawTextA(memDC, label, -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        RECT br{ W - 78, y + 4, W - 14, y + rowH - 4 };
        COLORREF bg  = val ? RGB(22, 163, 74) : RGB(71, 85, 105);
        COLORREF hov = val ? RGB(34, 197, 94) : RGB(100, 116, 139);
        drawButton(memDC, br, val ? "ON" : "OFF", id, bg, hov, RGB(255, 255, 255));
        y += rowH + 4;
    };

    auto drawStepperRow = [&](const char* label, const char* valText, MenuBtnId minusId, MenuBtnId plusId) {
        SelectObject(memDC, g_fontBody);
        SetTextColor(memDC, RGB(226, 232, 240));
        RECT lr{ 14, y, W - 155, y + rowH };
        DrawTextA(memDC, label, -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        RECT mRc{ W - 148, y + 4, W - 120, y + rowH - 4 };
        RECT vRc{ W - 118, y + 4, W - 44,  y + rowH - 4 };
        RECT pRc{ W - 42,  y + 4, W - 14,  y + rowH - 4 };
        drawButton(memDC, mRc, "-", minusId, RGB(30, 41, 59), RGB(51, 65, 85), RGB(248, 250, 252));
        SelectObject(memDC, g_fontSmall);
        SetTextColor(memDC, RGB(245, 158, 11));
        DrawTextA(memDC, valText, -1, &vRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        drawButton(memDC, pRc, "+", plusId, RGB(30, 41, 59), RGB(51, 65, 85), RGB(248, 250, 252));
        y += rowH + 4;
    };

    char valBuf[48] = {};

    drawToggleRow("Enable Mod (F7)", g_cfg.enabled, BTN_ENABLED);

    std::snprintf(valBuf, sizeof(valBuf), "%.0f HP", g_cfg.hpThreshold);
    drawStepperRow("HP Threshold", valBuf, BTN_HP_MINUS, BTN_HP_PLUS);

    // Quick HP presets
    {
        int bw = (W - 40) / 3;
        drawButton(memDC, { 14, y, 14 + bw, y + 24 }, "10k (Red)", BTN_HP_10K, RGB(30, 41, 59), RGB(51, 65, 85), RGB(226, 232, 240));
        drawButton(memDC, { 20 + bw, y, 20 + bw * 2, y + 24 }, "15k HP", BTN_HP_15K, RGB(30, 41, 59), RGB(51, 65, 85), RGB(226, 232, 240));
        drawButton(memDC, { 26 + bw * 2, y, W - 14, y + 24 }, "20k HP", BTN_HP_20K, RGB(30, 41, 59), RGB(51, 65, 85), RGB(226, 232, 240));
        y += 32;
    }

    drawToggleRow("Player 1", g_cfg.enablePlayer1, BTN_P1);
    drawToggleRow("Player 2 / CPU", g_cfg.enablePlayer2, BTN_P2);
    drawToggleRow("Mid-Air Stance", !g_cfg.groundOnly, BTN_MIDAIR);

    std::snprintf(valBuf, sizeof(valBuf), "%.2f s", g_cfg.idleDelaySec);
    drawStepperRow("Idle Delay", valBuf, BTN_IDLE_MINUS, BTN_IDLE_PLUS);

    std::snprintf(valBuf, sizeof(valBuf), "%.2f s", g_cfg.airTransitionDelaySec);
    drawStepperRow("Air Delay", valBuf, BTN_AIR_MINUS, BTN_AIR_PLUS);

    drawToggleRow("F7 Live Hotkey", g_cfg.enableHotkeys, BTN_F7);

    y += 4;
    drawButton(memDC, { 14, y, W - 14, y + 28 }, "Reset Defaults", BTN_RESET, RGB(51, 65, 85), RGB(71, 85, 105), RGB(248, 250, 252));
    y += 34;

    SelectObject(memDC, g_fontSmall);
    SetTextColor(memDC, RGB(148, 163, 184));
    RECT stRc{ 14, y, W - 14, y + 20 };
    DrawTextA(memDC, g_menuStatus, -1, &stRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    BitBlt(hdc, 0, 0, client.right, client.bottom, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
    EndPaint(hwnd, &ps);
}

static MenuBtnId hitTestMenu(int x, int y) {
    POINT pt{ x, y };
    for (const auto& hb : g_hitBoxes) {
        if (PtInRect(&hb.rc, pt)) return hb.id;
    }
    return BTN_NONE;
}

static void handleMenuClick(MenuBtnId id) {
    if (id == BTN_NONE) return;
    switch (id) {
        case BTN_ENABLED:    g_cfg.enabled = !g_cfg.enabled; break;
        case BTN_HP_MINUS:   g_cfg.hpThreshold = (g_cfg.hpThreshold > 1000.0) ? (g_cfg.hpThreshold - 1000.0) : 1000.0; break;
        case BTN_HP_PLUS:    g_cfg.hpThreshold = (g_cfg.hpThreshold < 50000.0) ? (g_cfg.hpThreshold + 1000.0) : 50000.0; break;
        case BTN_HP_10K:     g_cfg.hpThreshold = 10000.0; break;
        case BTN_HP_15K:     g_cfg.hpThreshold = 15000.0; break;
        case BTN_HP_20K:     g_cfg.hpThreshold = 20000.0; break;
        case BTN_P1:         g_cfg.enablePlayer1 = !g_cfg.enablePlayer1; break;
        case BTN_P2:         g_cfg.enablePlayer2 = !g_cfg.enablePlayer2; break;
        case BTN_MIDAIR:     g_cfg.groundOnly = !g_cfg.groundOnly; break;
        case BTN_IDLE_MINUS: g_cfg.idleDelaySec = (g_cfg.idleDelaySec > 0.02) ? (g_cfg.idleDelaySec - 0.02) : 0.0; break;
        case BTN_IDLE_PLUS:  g_cfg.idleDelaySec = (g_cfg.idleDelaySec < 0.38) ? (g_cfg.idleDelaySec + 0.02) : 0.40; break;
        case BTN_AIR_MINUS:  g_cfg.airTransitionDelaySec = (g_cfg.airTransitionDelaySec > 0.10) ? (g_cfg.airTransitionDelaySec - 0.05) : 0.05; break;
        case BTN_AIR_PLUS:   g_cfg.airTransitionDelaySec = (g_cfg.airTransitionDelaySec < 0.55) ? (g_cfg.airTransitionDelaySec + 0.05) : 0.60; break;
        case BTN_F7:         g_cfg.enableHotkeys = !g_cfg.enableHotkeys; break;
        case BTN_RESET:
            g_cfg.enabled = true;
            g_cfg.hpThreshold = 10000.0;
            g_cfg.enablePlayer1 = true;
            g_cfg.enablePlayer2 = true;
            g_cfg.groundOnly = false;
            g_cfg.idleDelaySec = 0.08;
            g_cfg.airTransitionDelaySec = 0.25;
            g_cfg.enableHotkeys = true;
            break;
        default: return;
    }
    saveConfig();
    std::snprintf(g_menuStatus, sizeof(g_menuStatus), "Saved! (F8 = toggle menu)");
    if (g_menuHwnd) InvalidateRect(g_menuHwnd, nullptr, FALSE);
}

static LRESULT CALLBACK menuWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE; // Click buttons without stealing focus from Sparking! ZERO
        case WM_PAINT:
            paintMenu(hwnd);
            return 0;
        case WM_MOUSEMOVE: {
            MenuBtnId h = hitTestMenu(static_cast<int>(static_cast<short>(LOWORD(lp))),
                                      static_cast<int>(static_cast<short>(HIWORD(lp))));
            if (h != g_hoverBtn) {
                g_hoverBtn = h;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            MenuBtnId id = hitTestMenu(static_cast<int>(static_cast<short>(LOWORD(lp))),
                                       static_cast<int>(static_cast<short>(HIWORD(lp))));
            handleMenuClick(id);
            return 0;
        }
        case WM_TIMER: {
            if (g_shuttingDown.load(std::memory_order_acquire)) {
                DestroyWindow(hwnd);
                return 0;
            }
            bool f8 = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
            if (f8 && !g_f8Down) g_menuManualToggle = !g_menuManualToggle;
            g_f8Down = f8;

            HWND gameHwnd = findGameWindow();
            bool gameFocused = (gameHwnd != nullptr && GetForegroundWindow() == gameHwnd);
            bool shouldShow = gameFocused && (isBattlePaused() || g_menuManualToggle);
            bool isVis = IsWindowVisible(hwnd) != FALSE;

            if (shouldShow) {
                RECT gr{};
                GetWindowRect(gameHwnd, &gr);
                const int panelW = 310;
                const int panelH = 445;
                int px = gr.right - panelW - 28;
                int py = gr.top + 85;
                SetWindowPos(hwnd, HWND_TOPMOST, px, py, panelW, panelH,
                             SWP_NOACTIVATE | (isVis ? 0 : SWP_SHOWWINDOW));
                if (!isVis) InvalidateRect(hwnd, nullptr, FALSE);
            } else if (isVis) {
                ShowWindow(hwnd, SW_HIDE);
            }
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcA(hwnd, msg, wp, lp);
    }
}

static DWORD WINAPI uiThread(LPVOID) {
    WNDCLASSEXA wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = menuWndProc;
    wc.hInstance     = g_selfModule;
    wc.hCursor       = LoadCursorA(nullptr, IDC_ARROW);
    wc.lpszClassName = "BattleFatiguePauseMenuWnd";
    RegisterClassExA(&wc);

    g_fontTitle = CreateFontA(19, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    g_fontBody  = CreateFontA(16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    g_fontSmall = CreateFontA(14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");

    g_menuHwnd = CreateWindowExA(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, "Battle Fatigue Settings",
        WS_POPUP | WS_CLIPCHILDREN,
        100, 100, 310, 445,
        nullptr, nullptr, g_selfModule, nullptr);

    if (!g_menuHwnd) return 1;
    SetTimer(g_menuHwnd, 1, 80, nullptr);

    MSG msg{};
    while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    if (g_fontTitle) DeleteObject(g_fontTitle);
    if (g_fontBody)  DeleteObject(g_fontBody);
    if (g_fontSmall) DeleteObject(g_fontSmall);
    return 0;
}

// ============================================================================
// Initialization Thread (runs once at boot, then exits cleanly)
// ============================================================================
static DWORD WINAPI initThread(LPVOID) {
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    g_qpcFreqInv = 1.0 / static_cast<double>(freq.QuadPart);

    initLogPath();
    loadConfig();
    clearLog();

    writeLog(true, "BattleFatigue v2.1.0 Native ASI starting...");

    if (!resolveEngineGlobals()) {
        writeLog(true, "ERROR: Failed to resolve UE5 globals (GUObjectArray=%p, FNamePool=%p, ProcessEvent=%p)",
                 g_objObjects, g_namePool, reinterpret_cast<void*>(g_processEvent));
        return 1;
    }

    // Validate FNamePool (index 0 must be "None")
    for (int i = 0; i < 120; ++i) {
        if (getNameByIndex(0) == "None" && g_objObjects->NumElements > 10000) break;
        Sleep(250);
    }
    if (getNameByIndex(0) != "None") {
        writeLog(true, "ERROR: FNamePool validation failed (index 0 != 'None')");
        return 1;
    }
    writeLog(true, "Engine globals OK: ObjObjects=%p (Num=%d) NamePool=%p ProcessEvent=%p",
             g_objObjects, g_objObjects->NumElements, g_namePool, reinterpret_cast<void*>(g_processEvent));

    // Wait until KoratCharacterLocomotionComponent is fully linked (ChildProperties + SetLocomotionParameterCache ready)
    for (int attempt = 0; attempt < 240; ++attempt) {
        g_schema.clsLocoComp = findClassByName("KoratCharacterLocomotionComponent");
        if (g_schema.clsLocoComp) {
            PropInfo pTest = findProperty(g_schema.clsLocoComp, "LocomotionStateCache");
            UObject* fnTest = findFunction(g_schema.clsLocoComp, "SetLocomotionParameterCache");
            if (pTest.valid() && fnTest != nullptr) {
                break;
            }
        }
        Sleep(250);
    }
    if (!g_schema.clsLocoComp) {
        writeLog(true, "ERROR: KoratCharacterLocomotionComponent class not found");
        return 1;
    }

    // Resolve classes & CDOs
    g_schema.clsGameInstance    = findClassByName("SSGameInstance");
    g_schema.clsBPLib           = findClassByName("SSBlueprintFunctionLibrary");
    g_schema.clsGameplayStatics = findClassByName("GameplayStatics");
    g_schema.cdoBPLib           = findDefaultObjectOfClass(g_schema.clsBPLib);
    g_schema.cdoGameplayStatics = findDefaultObjectOfClass(g_schema.clsGameplayStatics);

    if (g_schema.clsGameplayStatics) {
        g_schema.fnGetPlayerController = findFunction(g_schema.clsGameplayStatics, "GetPlayerController");
    }
    if (g_schema.clsBPLib) {
        g_schema.fnGetBattleLevel = findFunction(g_schema.clsBPLib, "GetSSBattleLevelScriptActor");
    }

    // Resolve all LocomotionComponent properties ONCE
    UObject* lc = g_schema.clsLocoComp;
    g_schema.pLocoState     = findProperty(lc, "LocomotionStateCache");
    g_schema.pStunStatus    = findProperty(lc, "StunReactionStatusCache");
    g_schema.pStunIsFront   = findProperty(lc, "StunReactionIsFrontCache");
    g_schema.pIsInAir       = findProperty(lc, "IsInAirCache");
    g_schema.pDashUpDown    = findProperty(lc, "DashUpDownStatusCache");
    g_schema.pJumpStatus    = findProperty(lc, "JumpStatusCache");
    g_schema.pShortDash     = findProperty(lc, "ShortDashStatusCache");
    g_schema.pStepStatus    = findProperty(lc, "StepStatusCache");
    g_schema.pGroundRun     = findProperty(lc, "GroundRunningState");
    g_schema.pInputZ        = findProperty(lc, "InputZCache");
    g_schema.pInputVec      = findProperty(lc, "InputVectorCache");
    g_schema.pVelZ          = findProperty(lc, "VelocityZCache");
    g_schema.pSpeed         = findProperty(lc, "SpeedCache");
    g_schema.pDetailStatus  = findProperty(lc, "CurrentLocomotionDetailStatus");
    g_schema.pRunningAction = findProperty(lc, "CurrentRunningAction");
    if (g_schema.pRunningAction.valid() && g_schema.pRunningAction.innerStruct) {
        PropInfo keyProp = findProperty(g_schema.pRunningAction.innerStruct, "Key");
        if (keyProp.valid()) g_schema.offActionKey = keyProp.offset;
    }

    writeLog(true, "LocoComp props: State=%d Stun=%d Front=%d Air=%d DD=%d JP=%d SD=%d STP=%d GR=%d InZ=%d InVec=%d(sz=%d) VelZ=%d Spd=%d Det=%d Act=%d(+%d)",
             g_schema.pLocoState.offset, g_schema.pStunStatus.offset, g_schema.pStunIsFront.offset,
             g_schema.pIsInAir.offset, g_schema.pDashUpDown.offset, g_schema.pJumpStatus.offset,
             g_schema.pShortDash.offset, g_schema.pStepStatus.offset, g_schema.pGroundRun.offset,
             g_schema.pInputZ.offset, g_schema.pInputVec.offset, g_schema.pInputVec.elemSize,
             g_schema.pVelZ.offset, g_schema.pSpeed.offset, g_schema.pDetailStatus.offset,
             g_schema.pRunningAction.offset, g_schema.offActionKey);

    // Install zero-overhead UFunction::Func hooks on SetLocomotionParameterCache & UpdateLocomotionParameterCache
    g_schema.fnUpdateCache = findFunction(lc, "UpdateLocomotionParameterCache");
    g_schema.fnSetCache    = findFunction(lc, "SetLocomotionParameterCache");

    int hooked = 0;
    if (g_schema.fnUpdateCache) {
        auto** slot = reinterpret_cast<PVOID*>(reinterpret_cast<uint8_t*>(g_schema.fnUpdateCache) + OFF_UFUNC_FUNC);
        g_schema.origUpdateFn = reinterpret_cast<NativeFuncPtr>(
            InterlockedExchangePointer(slot, reinterpret_cast<PVOID>(&hookUpdateLocomotion)));
        ++hooked;
        writeLog(true, "Hooked UpdateLocomotionParameterCache (%p, orig=%p)",
                 g_schema.fnUpdateCache, reinterpret_cast<void*>(g_schema.origUpdateFn));
    }
    if (g_schema.fnSetCache) {
        auto** slot = reinterpret_cast<PVOID*>(reinterpret_cast<uint8_t*>(g_schema.fnSetCache) + OFF_UFUNC_FUNC);
        g_schema.origSetFn = reinterpret_cast<NativeFuncPtr>(
            InterlockedExchangePointer(slot, reinterpret_cast<PVOID>(&hookSetLocomotion)));
        ++hooked;
        writeLog(true, "Hooked SetLocomotionParameterCache (%p, orig=%p)",
                 g_schema.fnSetCache, reinterpret_cast<void*>(g_schema.origSetFn));
    }

    writeLog(true, "BattleFatigue v2.1.0 Native ASI ready! (hooks=%d, enabled=%d, hpThreshold=%.0f)",
             hooked, g_cfg.enabled ? 1 : 0, g_cfg.hpThreshold);

    HANDLE hUi = CreateThread(nullptr, 0, uiThread, nullptr, 0, nullptr);
    if (hUi) CloseHandle(hUi);
    return 0;
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_selfModule = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
        HANDLE h = CreateThread(nullptr, 0, initThread, nullptr, 0, nullptr);
        if (h) CloseHandle(h);
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        g_shuttingDown.store(true, std::memory_order_release);
        // Restore original UFunction::Func pointers cleanly on unload
        if (g_schema.fnUpdateCache && g_schema.origUpdateFn) {
            auto** slot = reinterpret_cast<PVOID*>(reinterpret_cast<uint8_t*>(g_schema.fnUpdateCache) + OFF_UFUNC_FUNC);
            InterlockedExchangePointer(slot, reinterpret_cast<PVOID>(g_schema.origUpdateFn));
        }
        if (g_schema.fnSetCache && g_schema.origSetFn) {
            auto** slot = reinterpret_cast<PVOID*>(reinterpret_cast<uint8_t*>(g_schema.fnSetCache) + OFF_UFUNC_FUNC);
            InterlockedExchangePointer(slot, reinterpret_cast<PVOID>(g_schema.origSetFn));
        }
    }
    return TRUE;
}
