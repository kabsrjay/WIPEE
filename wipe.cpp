// wipe.cpp -> libwipe.so for the modded NBA 2K14 (armeabi-v7a ONLY)
//
// What it does: when a game starts (AI_Init), it works out which team is YOURS
// and clears the OTHER team's five starter slots. Everything is logged to
// logcat under the tag "wipe".
//
// No hooking library needed: it patches the first 8 bytes of AI_Init itself.
// It only does that if those bytes match the ones found in your APK
// (push {r4-r8,sl,lr} / sub sp,sp,#0x5c); otherwise it leaves the game alone.
//
// EXPERIMENTAL: written from the library's exported symbols and the bytes of
// its starter getter/setter. It has not been run on a device.
//
// Back up your save/roster first: this edits the opponent's team data in memory.

#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>
#include <android/log.h>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "wipe", __VA_ARGS__)

// Set to 1 to also clear YOUR team's starters. Default: opponent only.
#define WIPE_MY_TEAM_TOO 0

// The five starter pointers sit inside TEAMDATA at word 78 (byte offset 312).
static const int kStarterOffset = 78 * 4;

// First two instructions of AI_Init in this APK (neither depends on the PC).
static const uint32_t kExpect0   = 0xe92d45f0;  // push {r4-r8, sl, lr}
static const uint32_t kExpect1   = 0xe24dd05c;  // sub  sp, sp, #0x5c
static const uint32_t kLdrPcNext = 0xe51ff004;  // ldr  pc, [pc, #-4]  (jump to the next word)

typedef void* (*TeamGetter)();
typedef int   (*FlagFn)(const void* team);
typedef void  (*AiInitFn)(int);

static TeamGetter g_home = nullptr;
static TeamGetter g_away = nullptr;
static FlagFn     g_userFlag = nullptr;
static AiInitFn   g_origAiInit = nullptr;

static bool installHook(void* target, void* hook, void** origOut) {
    uint32_t* t = (uint32_t*)target;
    if ((uintptr_t)target & 3) { LOG("target is not ARM-mode; not hooking"); return false; }
    if (t[0] != kExpect0 || t[1] != kExpect1) {
        LOG("unexpected first instructions %08x %08x; not hooking", t[0], t[1]);
        return false;
    }

    // Trampoline: the two copied instructions, then jump back to target+8.
    uint32_t* tramp = (uint32_t*)mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC,
                                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (tramp == (uint32_t*)MAP_FAILED) { LOG("mmap failed"); return false; }
    tramp[0] = t[0];
    tramp[1] = t[1];
    tramp[2] = kLdrPcNext;
    tramp[3] = (uint32_t)((uintptr_t)target + 8);
    __builtin___clear_cache((char*)tramp, (char*)(tramp + 4));
    *origOut = (void*)tramp;

    // Overwrite the start of AI_Init with a jump to our hook.
    uintptr_t page  = (uintptr_t)sysconf(_SC_PAGESIZE);
    uintptr_t start = (uintptr_t)target & ~(page - 1);
    uintptr_t end   = ((uintptr_t)target + 8 + page - 1) & ~(page - 1);
    if (mprotect((void*)start, end - start, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        LOG("mprotect failed");
        return false;
    }
    t[1] = (uint32_t)(uintptr_t)hook;
    t[0] = kLdrPcNext;
    __builtin___clear_cache((char*)t, (char*)(t + 2));
    mprotect((void*)start, end - start, PROT_READ | PROT_EXEC);
    return true;
}

static void clearStarters(void* team, const char* who) {
    void** s = (void**)((char*)team + kStarterOffset);
    LOG("%s starters before: %p %p %p %p %p", who, s[0], s[1], s[2], s[3], s[4]);
    for (int i = 0; i < 5; i++) s[i] = nullptr;
    LOG("%s starters cleared", who);
}

static void hookedAiInit(int arg) {
    void* home = g_home ? g_home() : nullptr;
    void* away = g_away ? g_away() : nullptr;

    if (home && away && g_userFlag) {
        int homeIsUser = g_userFlag(home) != 0;
        int awayIsUser = g_userFlag(away) != 0;
        LOG("AI_Init: home=%p(user=%d) away=%p(user=%d)", home, homeIsUser, away, awayIsUser);

        if (homeIsUser && !awayIsUser) {
            clearStarters(away, "away (opponent)");
            if (WIPE_MY_TEAM_TOO) clearStarters(home, "home (you)");
        } else if (awayIsUser && !homeIsUser) {
            clearStarters(home, "home (opponent)");
            if (WIPE_MY_TEAM_TOO) clearStarters(away, "away (you)");
        } else {
            LOG("could not tell which team is yours; leaving both alone");
        }
    } else {
        LOG("team data not available; leaving both alone");
    }

    if (g_origAiInit) g_origAiInit(arg);
}

static void* installThread(void*) {
    void* lib = nullptr;
    for (int i = 0; i < 600 && !lib; i++) {          // wait up to ~60s for the game library
        lib = dlopen("libnba2k14.so", RTLD_NOW | RTLD_NOLOAD);
        if (!lib) usleep(100 * 1000);
    }
    if (!lib) { LOG("libnba2k14.so never loaded"); return nullptr; }

    g_home     = (TeamGetter)dlsym(lib, "_Z20GameData_GetHomeTeamv");
    g_away     = (TeamGetter)dlsym(lib, "_Z20GameData_GetAwayTeamv");
    g_userFlag = (FlagFn)dlsym(lib, "_Z32GameMode_GetUserSelectedTeamFlagPK8TEAMDATA");
    void* aiInit = dlsym(lib, "_Z7AI_Init6__bool");
    LOG("symbols: home=%p away=%p flag=%p AI_Init=%p", (void*)g_home, (void*)g_away, (void*)g_userFlag, aiInit);

    if (!g_home || !g_away || !g_userFlag || !aiInit) { LOG("missing symbol; not hooking"); return nullptr; }

    bool ok = installHook(aiInit, (void*)hookedAiInit, (void**)&g_origAiInit);
    LOG("hook on AI_Init: %s", ok ? "installed" : "FAILED");
    return nullptr;
}

__attribute__((constructor)) static void wipeInit() {
    pthread_t t;
    if (pthread_create(&t, nullptr, installThread, nullptr) == 0) pthread_detach(t);
}
