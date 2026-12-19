// wipe.cpp -> libwipe.so for the modded NBA 2K14 (armeabi-v7a ONLY)
//
// What it does: when a game starts (AI_Init), it works out which team is YOURS
// and clears the OTHER team's five starter slots. Everything is logged to
// logcat under the tag "wipe" so we can see what happened.
//
// EXPERIMENTAL: written from the library's exported symbols and the bytes of
// its starter getter/setter. It has not been run on a device. If the opponent's
// starters do not change, or the game crashes, send me the "wipe" logcat lines.
//
// BUILD (needs Android NDK + a prebuilt armeabi-v7a Dobby, libdobby.a, in ./dobby):
//   ndk-build NDK_PROJECT_PATH=. APP_BUILD_SCRIPT=Android.mk NDK_APPLICATION_MK=Application.mk
//   -> libs/armeabi-v7a/libwipe.so
//
// INSTALL (in the APK):
//   1. Put libwipe.so in lib/armeabi-v7a/ next to libnba2k14.so.
//   2. In smali for com.t2ksports.nba2k14android.MainActivity, right after the
//      System.loadLibrary("photoncloud") call, add:
//          const-string v0, "wipe"
//          invoke-static {v0}, Ljava/lang/System;->loadLibrary(Ljava/lang/String;)V
//      (use a free register if v0 is taken there)
//   3. Rebuild, re-sign, install.
//
// NOTE: this edits the opponent's team data in memory, so back up your save/roster
// first. The change can stick for later games until the roster reloads.

#include <dlfcn.h>
#include <pthread.h>
#include <unistd.h>
#include <android/log.h>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "wipe", __VA_ARGS__)

// Set to 1 to also clear YOUR team's starters. Default: opponent only.
#define WIPE_MY_TEAM_TOO 0

// From the game's own TeamData_GetStarter/SetStarter: the five starter pointers
// sit inside TEAMDATA at word 78, i.e. byte offset 312.
static const int kStarterOffset = 78 * 4;

// Dobby inline hook, linked from libdobby.a (declared here to avoid header mismatch).
extern "C" int DobbyHook(void* address, void* replace, void** origin);

typedef void* (*TeamGetter)();
typedef int   (*FlagFn)(const void* team);
typedef void  (*AiInitFn)(int);

static TeamGetter g_home = nullptr;
static TeamGetter g_away = nullptr;
static FlagFn     g_userFlag = nullptr;
static AiInitFn   g_origAiInit = nullptr;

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
        LOG("team data not available yet; leaving both alone");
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

    int rc = DobbyHook(aiInit, (void*)hookedAiInit, (void**)&g_origAiInit);
    LOG("DobbyHook(AI_Init) -> %d", rc);
    return nullptr;
}

__attribute__((constructor)) static void wipeInit() {
    pthread_t t;
    if (pthread_create(&t, nullptr, installThread, nullptr) == 0) pthread_detach(t);
}
