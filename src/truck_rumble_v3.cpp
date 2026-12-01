// TruckSim Realistic Engine Rumble V3
// Native SCS telemetry plugin for ETS2 / ATS that drives XInput rumble.
//
// How a real truck diesel feels, and how it is mapped to the two pad motors:
//
// * An inline-six four-stroke fires three times per crank turn (rpm / 20 Hz, so
//   30-35 Hz at idle). That is far faster than a rumble motor can pulse, so the
//   firing buzz is carried by the motors' own spin, and the felt diesel rhythm
//   (the cab rocking on its mounts, cycle-to-cycle unevenness) is drawn as a
//   slower beat on top of it.
// * Left motor (heavy): the engine block. It never stops while the engine runs:
//   a base level with a beat on top. At idle the beat is deep and slow (chug);
//   as rpm rises it gets faster and shallower and the base grows (drone).
// * Right motor (light): combustion. A clatter that is quiet at idle with a
//   knock right after each beat, and that rises steadily with rpm and load.
// * Load: throttle adds strength; pulling hard without gaining speed (hill,
//   heavy trailer) adds strain; heavy throttle at low rpm that will not rise is
//   lugging: slower, deeper, uneven beats with a hard knock.
// * Coasting with the throttle closed (fuel cut) is lighter and smoother.
// * Engine brake: a fast staccato bark on the right over a steady left.
// * Rev limiter: the governor cuts fuel and the rpm surges, felt on both motors
//   as a hard coordinated chop.
// * Start: starter whirr + compression pulses, a catch thump, then straight into
//   the idle chug (no gap). Stop: beats slow down and fade, then a last rock.
// * Brake press only while the truck is actually moving, plus a small rock when
//   the truck comes to rest. Holding the brake at a standstill adds nothing.
// * Events (gear shift, bumps, stop rock) briefly duck the steady layers.
//
// All tuning values live in an .ini file next to the DLL (same name, .ini).
// The file is created with defaults on first run and reloaded while playing.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <chrono>

#include "scssdk_telemetry.h"
#include "common/scssdk_telemetry_common_configs.h"
#include "common/scssdk_telemetry_truck_common_channels.h"

#define PLUGIN_TAG "TruckHaptics V3: "

// ============================================================================
// XInput, loaded at run time (no import library needed)
// ============================================================================
struct XiVibration { WORD left; WORD right; };
struct XiState { DWORD packet; BYTE pad[12]; };
typedef DWORD (WINAPI *XInputSetStateFn)(DWORD, XiVibration*);
typedef DWORD (WINAPI *XInputGetStateFn)(DWORD, XiState*);

static HMODULE          g_xinput_dll = nullptr;
static XInputSetStateFn g_xi_set = nullptr;
static XInputGetStateFn g_xi_get = nullptr;

static bool load_xinput() {
    if (g_xi_set) return true;
    const char* names[] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" };
    for (const char* n : names) {
        g_xinput_dll = LoadLibraryA(n);
        if (!g_xinput_dll) continue;
        g_xi_set = (XInputSetStateFn)GetProcAddress(g_xinput_dll, "XInputSetState");
        g_xi_get = (XInputGetStateFn)GetProcAddress(g_xinput_dll, "XInputGetState");
        if (g_xi_set && g_xi_get) return true;
        FreeLibrary(g_xinput_dll);
        g_xinput_dll = nullptr; g_xi_set = nullptr; g_xi_get = nullptr;
    }
    return false;
}

// ============================================================================
// Settings (.ini)
// ============================================================================
struct Settings {
    // Output
    float master       = 1.00f;  // overall strength 0..1, set per controller
    int   controller   = -1;     // -1 = first connected pad, 0..3 = fixed pad
    float left_floor   = 0.20f;  // lowest value that still spins the left motor
    float right_floor  = 0.10f;  // same for the right motor
    float steady_cap   = 0.95f;  // budget for steady layers on one motor
    float duck         = 0.35f;  // steady layers drop to this while an event plays
    float duck_release_ms = 150.0f;
    float soft_knee    = 0.85f;  // output is linear below this, compressed above

    // Engine block (left)
    float idle_rpm     = 0.0f;   // 0 = learn it from the truck
    float beat_rate    = 3.0f;   // beats per second at idle
    float beat_max_rate= 9.0f;   // fastest beat (the heavy motor blurs above ~9/s)
    float idle_base    = 0.25f;  // left level between beats at idle (never 0 while running)
    float idle_beat    = 0.50f;  // how far each beat rises above the base at idle
    float high_base    = 0.45f;  // left base at the rev limit
    float high_beat    = 0.12f;  // beat depth at high rpm (smoother)
    float smooth_rpm   = 700.0f; // rpm above idle where the beat has become shallow
    float jitter       = 0.06f;  // beat-to-beat unevenness
    float load         = 0.15f;  // extra base at full throttle
    float load_beat    = 0.15f;  // extra beat depth at full throttle (low/mid rpm)
    float strain       = 0.20f;  // extra when pulling hard but not speeding up (hill)
    float strain_accel = 0.60f;  // m/s^2 of acceleration that counts as "not strained"
    float coast        = 0.55f;  // left strength while coasting with the throttle closed

    // Combustion (right)
    float clatter_idle = 0.14f;
    float clatter_max  = 0.65f;  // at the rev limit
    float clatter_curve= 1.2f;
    float clatter_load = 0.15f;
    float clatter_strain = 0.10f;
    float knock        = 0.18f;  // tick right after each beat at idle
    float knock_ms     = 50.0f;

    // Lugging (heavy throttle, low rpm, rpm not rising)
    float lug_rpm      = 450.0f; // below idle + this counts as low rpm
    float lug_throttle = 0.60f;
    float lug_beat     = 0.35f;  // extra beat depth when lugging
    float lug_knock    = 0.35f;  // extra knock when lugging
    float lug_slow     = 0.30f;  // beats get this share slower when lugging

    // Rev limiter (both motors)
    float limiter_start= 0.95f;  // share of the rpm limit
    float limiter_rate = 6.0f;   // surges per second
    float limiter_left_high  = 0.95f;
    float limiter_left_low   = 0.40f;
    float limiter_right_high = 1.00f;
    float limiter_right_low  = 0.10f;

    // Engine brake / retarder
    int   jake         = 1;
    float jake_rate    = 10.0f;
    float jake_left    = 0.35f;
    float jake_right_high = 0.65f;
    float jake_right_low  = 0.20f;
    float retarder     = 0.06f;  // left per retarder step
    float retarder_max = 0.30f;

    // Start / stop
    float crank_ms     = 800.0f; // longest crank
    float crank_min_ms = 300.0f;
    float crank_rate   = 4.0f;   // compression pulses per second
    float crank_left_low  = 0.25f;
    float crank_left_high = 0.60f;
    float starter_right   = 0.30f;
    float catch_ms     = 200.0f;
    float catch_left   = 1.00f;
    float catch_right  = 0.50f;
    float stop_ms      = 1400.0f;
    float stop_rate    = 1.2f;   // beats per second at the very end
    float stop_thump   = 0.60f;
    float stop_thump_ms= 150.0f;

    // Road (right)
    float road_min         = 0.05f;
    float road_max         = 0.15f;
    float road_full_kmh    = 90.0f;
    float road_grain_min_ms= 60.0f;
    float road_grain_max_ms= 100.0f;
    float road_grain_depth = 0.40f; // random change of +/- this share

    // Brake (left), only while moving
    float brake_min        = 0.20f;
    float brake_max        = 0.45f;
    float brake_ramp_ms    = 150.0f;
    float brake_full_kmh   = 10.0f; // fades out below this speed, 0 at standstill
    float brake_duck_engine= 0.40f; // full brake while moving lowers the engine by this share
    float stop_rock        = 0.50f; // small rock when the truck comes to rest on the brake
    float stop_rock_ms     = 180.0f;

    // Gear shift (both)
    float gear_left        = 0.90f;
    float gear_left_ms     = 120.0f;
    float gear_right       = 0.60f;
    float gear_right_ms    = 60.0f;

    // Bumps (right) from suspension movement
    int   bumps            = 1;
    float bump_threshold   = 0.12f; // m/s of sudden suspension movement to count as a bump
    float bump_full        = 0.50f; // m/s that gives the strongest tick
    float bump_min         = 0.30f;
    float bump_max         = 0.70f;
    float bump_ms          = 80.0f;
    float bump_cooldown_ms = 120.0f;
    float bump_min_kmh     = 3.0f;

    // Debug
    char  solo[32]         = "";    // engine, limiter, jake, brake, startstop, gear, road, bumps
    int   debug_log        = 0;     // 1 = write values to the game log once a second
};

static Settings  g_cfg;
static char      g_ini_path[MAX_PATH] = "";
static FILETIME  g_ini_time = {};
static HMODULE   g_self = nullptr;

static const char* kDefaultIni =
"; TruckSim Realistic Engine Rumble V3 settings\n"
"; This file is reloaded while you play: save it and the change applies within a second.\n"
"; Left motor = heavy and slow (engine block). Right motor = light and fast (combustion).\n"
"\n"
"[output]\n"
"; Overall strength, 0.0 - 1.0. Lower it if your pad is too strong.\n"
"master=1.00\n"
"; -1 = first connected controller, or 0-3 for a fixed one\n"
"controller=-1\n"
"; Smallest value that still spins each motor on your pad (0 - 0.4)\n"
"left_floor=0.20\n"
"right_floor=0.10\n"
"steady_cap=0.95\n"
"; While a gear shift, bump or stop rock plays, steady layers drop to this share\n"
"duck=0.35\n"
"duck_release_ms=150\n"
"soft_knee=0.85\n"
"\n"
"[engine]\n"
"; Left motor. Never stops while the engine runs: a base level with a beat on top.\n"
"; At idle the beat is slow and deep (diesel chug). As rpm rises it gets faster and\n"
"; shallower and the base grows (drone).\n"
"; 0 = learn idle rpm from the truck\n"
"idle_rpm=0\n"
"beat_rate=3.0\n"
"beat_max_rate=9\n"
"idle_base=0.25\n"
"idle_beat=0.50\n"
"high_base=0.45\n"
"high_beat=0.12\n"
"smooth_rpm=700\n"
"jitter=0.06\n"
"; Throttle and hill strain make it work harder\n"
"load=0.15\n"
"load_beat=0.15\n"
"strain=0.20\n"
"strain_accel=0.60\n"
"; Strength while coasting with the throttle closed (fuel cut)\n"
"coast=0.55\n"
"\n"
"[combustion]\n"
"; Right motor. Quiet clatter at idle with a knock after each beat; rises with rpm and load.\n"
"idle=0.14\n"
"max=0.65\n"
"curve=1.2\n"
"load=0.15\n"
"strain=0.10\n"
"knock=0.18\n"
"knock_ms=50\n"
"\n"
"[lugging]\n"
"; Heavy throttle at low rpm that will not rise: slower, deeper, uneven beats and a hard knock\n"
"rpm=450\n"
"throttle=0.60\n"
"beat=0.35\n"
"knock=0.35\n"
"slow=0.30\n"
"\n"
"[limiter]\n"
"; Rev limiter: both motors chop together while the governor holds the revs\n"
"start=0.95\n"
"rate=6\n"
"left_high=0.95\n"
"left_low=0.40\n"
"right_high=1.00\n"
"right_low=0.10\n"
"\n"
"[jakebrake]\n"
"; Engine brake: fast bark on the right over a steady left\n"
"enabled=1\n"
"rate=10\n"
"left=0.35\n"
"right_high=0.65\n"
"right_low=0.20\n"
"; Retarder: steady left hum per step\n"
"retarder=0.06\n"
"retarder_max=0.30\n"
"\n"
"[startstop]\n"
"crank_ms=800\n"
"crank_min_ms=300\n"
"crank_rate=4\n"
"crank_left_low=0.25\n"
"crank_left_high=0.60\n"
"starter_right=0.30\n"
"catch_ms=200\n"
"catch_left=1.00\n"
"catch_right=0.50\n"
"stop_ms=1400\n"
"stop_rate=1.2\n"
"stop_thump=0.60\n"
"stop_thump_ms=150\n"
"\n"
"[road]\n"
"; Right motor grainy texture that grows with speed\n"
"min=0.05\n"
"max=0.15\n"
"full_kmh=90\n"
"grain_min_ms=60\n"
"grain_max_ms=100\n"
"grain_depth=0.40\n"
"\n"
"[brake]\n"
"; Left motor press while braking. Fades out as the truck slows, nothing at a standstill.\n"
"min=0.20\n"
"max=0.45\n"
"ramp_ms=150\n"
"full_kmh=10\n"
"engine_duck=0.40\n"
"; Small rock when the truck comes to rest on the brake\n"
"stop_rock=0.50\n"
"stop_rock_ms=180\n"
"\n"
"[gear]\n"
"; Both motors: clunk on the left, then tick on the right\n"
"left=0.90\n"
"left_ms=120\n"
"right=0.60\n"
"right_ms=60\n"
"\n"
"[bumps]\n"
"; Right motor tick when a wheel's suspension moves suddenly\n"
"enabled=1\n"
"; Raise threshold if you feel ticks on smooth roads, lower it if bumps are missed\n"
"threshold=0.12\n"
"full=0.50\n"
"min=0.30\n"
"max=0.70\n"
"ms=80\n"
"cooldown_ms=120\n"
"min_kmh=3\n"
"\n"
"[debug]\n"
"; Play only one layer: engine, limiter, jake, brake, startstop, gear, road, bumps\n"
"solo=\n"
"; 1 = write live values to the game log (Documents\\Euro Truck Simulator 2\\game.log.txt) once a second\n"
"log=0\n";

static float ini_f(const char* sec, const char* key, float def) {
    char buf[64];
    char defbuf[64];
    snprintf(defbuf, sizeof(defbuf), "%g", def);
    GetPrivateProfileStringA(sec, key, defbuf, buf, sizeof(buf), g_ini_path);
    char* end = nullptr;
    float v = strtof(buf, &end);
    return (end == buf) ? def : v;
}
static int ini_i(const char* sec, const char* key, int def) {
    return (int)GetPrivateProfileIntA(sec, key, def, g_ini_path);
}
static float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

#define RD01(field, sec, key)          s.field = clamp01(ini_f(sec, key, d.field))
#define RDR(field, sec, key, lo, hi)   s.field = clampf(ini_f(sec, key, d.field), lo, hi)

static void load_settings() {
    Settings s;
    Settings d; // defaults
    RD01(master, "output", "master");
    s.controller = ini_i("output", "controller", d.controller);
    RDR(left_floor, "output", "left_floor", 0.0f, 0.6f);
    RDR(right_floor, "output", "right_floor", 0.0f, 0.6f);
    RD01(steady_cap, "output", "steady_cap");
    RD01(duck, "output", "duck");
    RDR(duck_release_ms, "output", "duck_release_ms", 1.0f, 5000.0f);
    RDR(soft_knee, "output", "soft_knee", 0.3f, 1.0f);

    RDR(idle_rpm, "engine", "idle_rpm", 0.0f, 3000.0f);
    RDR(beat_rate, "engine", "beat_rate", 0.5f, 20.0f);
    RDR(beat_max_rate, "engine", "beat_max_rate", 1.0f, 30.0f);
    RD01(idle_base, "engine", "idle_base");
    RD01(idle_beat, "engine", "idle_beat");
    RD01(high_base, "engine", "high_base");
    RD01(high_beat, "engine", "high_beat");
    RDR(smooth_rpm, "engine", "smooth_rpm", 50.0f, 5000.0f);
    RD01(jitter, "engine", "jitter");
    RD01(load, "engine", "load");
    RD01(load_beat, "engine", "load_beat");
    RD01(strain, "engine", "strain");
    RDR(strain_accel, "engine", "strain_accel", 0.05f, 10.0f);
    RD01(coast, "engine", "coast");

    RD01(clatter_idle, "combustion", "idle");
    RD01(clatter_max, "combustion", "max");
    RDR(clatter_curve, "combustion", "curve", 0.3f, 4.0f);
    RD01(clatter_load, "combustion", "load");
    RD01(clatter_strain, "combustion", "strain");
    RD01(knock, "combustion", "knock");
    RDR(knock_ms, "combustion", "knock_ms", 10.0f, 500.0f);

    RDR(lug_rpm, "lugging", "rpm", 0.0f, 3000.0f);
    RD01(lug_throttle, "lugging", "throttle");
    RD01(lug_beat, "lugging", "beat");
    RD01(lug_knock, "lugging", "knock");
    RDR(lug_slow, "lugging", "slow", 0.0f, 0.9f);

    RDR(limiter_start, "limiter", "start", 0.5f, 1.2f);
    RDR(limiter_rate, "limiter", "rate", 1.0f, 30.0f);
    RD01(limiter_left_high, "limiter", "left_high");
    RD01(limiter_left_low, "limiter", "left_low");
    RD01(limiter_right_high, "limiter", "right_high");
    RD01(limiter_right_low, "limiter", "right_low");

    s.jake = ini_i("jakebrake", "enabled", d.jake);
    RDR(jake_rate, "jakebrake", "rate", 1.0f, 30.0f);
    RD01(jake_left, "jakebrake", "left");
    RD01(jake_right_high, "jakebrake", "right_high");
    RD01(jake_right_low, "jakebrake", "right_low");
    RD01(retarder, "jakebrake", "retarder");
    RD01(retarder_max, "jakebrake", "retarder_max");

    RDR(crank_ms, "startstop", "crank_ms", 0.0f, 5000.0f);
    RDR(crank_min_ms, "startstop", "crank_min_ms", 0.0f, s.crank_ms);
    RDR(crank_rate, "startstop", "crank_rate", 0.5f, 20.0f);
    RD01(crank_left_low, "startstop", "crank_left_low");
    RD01(crank_left_high, "startstop", "crank_left_high");
    RD01(starter_right, "startstop", "starter_right");
    RDR(catch_ms, "startstop", "catch_ms", 0.0f, 2000.0f);
    RD01(catch_left, "startstop", "catch_left");
    RD01(catch_right, "startstop", "catch_right");
    RDR(stop_ms, "startstop", "stop_ms", 0.0f, 10000.0f);
    RDR(stop_rate, "startstop", "stop_rate", 0.2f, 20.0f);
    RD01(stop_thump, "startstop", "stop_thump");
    RDR(stop_thump_ms, "startstop", "stop_thump_ms", 0.0f, 2000.0f);

    RD01(road_min, "road", "min");
    RD01(road_max, "road", "max");
    RDR(road_full_kmh, "road", "full_kmh", 1.0f, 300.0f);
    RDR(road_grain_min_ms, "road", "grain_min_ms", 10.0f, 2000.0f);
    RDR(road_grain_max_ms, "road", "grain_max_ms", s.road_grain_min_ms, 2000.0f);
    RD01(road_grain_depth, "road", "grain_depth");

    RD01(brake_min, "brake", "min");
    RD01(brake_max, "brake", "max");
    RDR(brake_ramp_ms, "brake", "ramp_ms", 1.0f, 5000.0f);
    RDR(brake_full_kmh, "brake", "full_kmh", 1.0f, 100.0f);
    RD01(brake_duck_engine, "brake", "engine_duck");
    RD01(stop_rock, "brake", "stop_rock");
    RDR(stop_rock_ms, "brake", "stop_rock_ms", 0.0f, 2000.0f);

    RD01(gear_left, "gear", "left");
    RDR(gear_left_ms, "gear", "left_ms", 0.0f, 2000.0f);
    RD01(gear_right, "gear", "right");
    RDR(gear_right_ms, "gear", "right_ms", 0.0f, 2000.0f);

    s.bumps = ini_i("bumps", "enabled", d.bumps);
    RDR(bump_threshold, "bumps", "threshold", 0.001f, 10.0f);
    RDR(bump_full, "bumps", "full", s.bump_threshold + 0.001f, 20.0f);
    RD01(bump_min, "bumps", "min");
    RD01(bump_max, "bumps", "max");
    RDR(bump_ms, "bumps", "ms", 10.0f, 2000.0f);
    RDR(bump_cooldown_ms, "bumps", "cooldown_ms", 0.0f, 5000.0f);
    RDR(bump_min_kmh, "bumps", "min_kmh", 0.0f, 100.0f);

    GetPrivateProfileStringA("debug", "solo", "", s.solo, sizeof(s.solo), g_ini_path);
    for (char* p = s.solo; *p; ++p) {
        if (*p == ' ' || *p == '\t' || *p == ';') { *p = 0; break; }
        if (*p >= 'A' && *p <= 'Z') *p = (char)(*p - 'A' + 'a');
    }
    s.debug_log = ini_i("debug", "log", d.debug_log);

    g_cfg = s;
}

static bool ini_changed() {
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExA(g_ini_path, GetFileExInfoStandard, &fa)) return false;
    if (CompareFileTime(&fa.ftLastWriteTime, &g_ini_time) != 0) {
        g_ini_time = fa.ftLastWriteTime;
        return true;
    }
    return false;
}

static void init_settings_path() {
    char path[MAX_PATH] = "";
    if (g_self && GetModuleFileNameA(g_self, path, MAX_PATH)) {
        char* dot = strrchr(path, '.');
        char* slash = strrchr(path, '\\');
        if (dot && (!slash || dot > slash)) *dot = 0;
        snprintf(g_ini_path, sizeof(g_ini_path), "%s.ini", path);
    } else {
        snprintf(g_ini_path, sizeof(g_ini_path), "Truck_Controller_rumble.ini");
    }
    if (GetFileAttributesA(g_ini_path) == INVALID_FILE_ATTRIBUTES) {
        FILE* f = fopen(g_ini_path, "wb");
        if (f) { fputs(kDefaultIni, f); fclose(f); }
    }
    ini_changed(); // remember the current file time
    load_settings();
}

// ============================================================================
// Logging
// ============================================================================
static scs_log_t g_log = nullptr;
static void log_msg(const char* msg) {
    if (g_log) g_log(SCS_LOG_TYPE_message, msg);
}

// ============================================================================
// Telemetry state (written by channel callbacks)
// ============================================================================
static const int kMaxWheels = 16;

static float g_rpm        = 0.0f;
static float g_throttle   = 0.0f;   // effective throttle (includes cruise control)
static float g_brake      = 0.0f;   // effective brake
static float g_speed      = 0.0f;   // m/s, negative when reversing
static int   g_gear       = 0;
static bool  g_engine_on  = false;
static bool  g_motor_brake = false; // engine brake switched on
static int   g_retarder   = 0;      // retarder step
static float g_defl[kMaxWheels] = {};
static bool  g_defl_seen[kMaxWheels] = {};

static float g_rpm_limit  = 2500.0f;
static int   g_wheel_count = 0;     // wheels registered for suspension channels

static scs_telemetry_register_for_channel_t    g_reg_channel = nullptr;
static scs_telemetry_unregister_from_channel_t g_unreg_channel = nullptr;

static bool  g_paused = true;

// ============================================================================
// Effect state
// ============================================================================
typedef std::chrono::steady_clock Clock;
static Clock::time_point g_last_tp;
static bool  g_have_last_tp = false;
static double g_time = 0.0;          // seconds of unpaused play

// smoothed inputs
static float g_throttle_f = 0.0f;
static float g_brake_level = 0.0f;
static float g_prev_speed = 0.0f;
static float g_accel_f = 0.0f;       // m/s^2
static float g_prev_rpm = 0.0f;
static float g_rpm_rate_f = 0.0f;    // rpm per second
static float g_lug_f = 0.0f;
static float g_strain_f = 0.0f;
static float g_coast_f = 0.0f;
static float g_idle_est = 600.0f;    // learned idle rpm

// rhythm
static double g_beat_phase = 0.0;    // 0..1 inside the current engine beat
static float  g_beat_gain = 1.0f;    // per-beat unevenness
static float  g_last_beat_rate = 3.0f;
static double g_limiter_phase = 0.0;
static bool   g_limiter_on = false;
static double g_jake_phase = 0.0;

static bool  g_first_frame = true;
static bool  g_engine_was_on = false;
static int   g_last_gear = 0;

enum EngineMode { ENGINE_OFF, ENGINE_STARTING, ENGINE_RUNNING, ENGINE_STOPPING };
static EngineMode g_engine_mode = ENGINE_OFF;
static double g_mode_t = 0.0;        // seconds since the mode began
static double g_catch_t = -1.0;      // start: seconds since the engine caught, <0 = still cranking
static float  g_stop_rate0 = 3.0f;   // beat rate when the engine was switched off
static float  g_stop_level0 = 0.5f;  // left level when the engine was switched off

static double g_gear_t = -1.0;       // seconds since the last shift, <0 = none
static double g_rock_t = -1.0;       // seconds since the truck came to rest, <0 = none
static bool   g_rock_armed = false;

static float  g_road_mult = 1.0f;
static double g_road_timer = 0.0;
static uint32_t g_rng = 0x12345678u;

static double g_bump_t = -1.0;       // seconds since the last bump tick, <0 = none
static float  g_bump_level = 0.0f;
static double g_bump_sample_acc = 0.0;
static float  g_defl_prev[kMaxWheels] = {};
static bool   g_defl_prev_ok[kMaxWheels] = {};
static float  g_defl_vel_base[kMaxWheels] = {};
static float  g_last_spike = 0.0f;   // for the debug log

static float  g_duck_l = 1.0f, g_duck_r = 1.0f;

static int    g_pad = -1;            // controller in use
static double g_pad_scan_t = 1e9;    // seconds since last scan
static WORD   g_sent_l = 0xFFFF, g_sent_r = 0xFFFF;
static double g_ini_check_t = 0.0;
static double g_log_t = 0.0;

static float rand01() {
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5;
    return (g_rng & 0xFFFFFF) / 16777215.0f;
}
static float lerp(float a, float b, float k) { return a + (b - a) * k; }
static float smooth01(float k) { k = clamp01(k); return k * k * (3.0f - 2.0f * k); }
static void  follow(float& v, float target, float dt, float tau) { v += (target - v) * clamp01(dt / tau); }
static void  advance(double& phase, float rate, float dt) { phase += rate * dt; phase -= floor(phase); }

static bool solo_allows(const char* layer) {
    return g_cfg.solo[0] == 0 || strcmp(g_cfg.solo, layer) == 0;
}

// ============================================================================
// Output
// ============================================================================
static void send_vibration(WORD l, WORD r, bool force) {
    if (!g_xi_set || g_pad < 0) return;
    if (!force && l == g_sent_l && r == g_sent_r) return;
    XiVibration v = { l, r };
    g_xi_set((DWORD)g_pad, &v);
    g_sent_l = l; g_sent_r = r;
}

static void stop_all_pads() {
    if (!g_xi_set) return;
    XiVibration v = { 0, 0 };
    for (DWORD i = 0; i < 4; ++i) g_xi_set(i, &v);
    g_sent_l = 0; g_sent_r = 0;
}

static void choose_pad() {
    if (!g_xi_get) { g_pad = -1; return; }
    int wanted = g_cfg.controller;
    int found = -1;
    if (wanted >= 0 && wanted <= 3) {
        found = wanted;
    } else {
        for (int i = 0; i < 4; ++i) {
            XiState st;
            if (g_xi_get((DWORD)i, &st) == ERROR_SUCCESS) { found = i; break; }
        }
    }
    if (found != g_pad) {
        if (g_pad >= 0 && g_xi_set) { XiVibration v = { 0, 0 }; g_xi_set((DWORD)g_pad, &v); }
        g_pad = found;
        g_sent_l = g_sent_r = 0xFFFF;
        char buf[96];
        snprintf(buf, sizeof(buf), PLUGIN_TAG "using controller %d", g_pad);
        log_msg(buf);
    }
}

static float soft_top(float x) {
    float knee = g_cfg.soft_knee;
    if (x <= knee) return x;
    if (knee >= 1.0f) return 1.0f;
    float room = 1.0f - knee;
    return knee + room * (1.0f - expf(-(x - knee) / room));
}

static WORD to_motor(float v, float floor_v) {
    v = clamp01(v);
    if (v < 0.005f) return 0;
    v = floor_v + (1.0f - floor_v) * v;
    return (WORD)(clamp01(v) * 65535.0f + 0.5f);
}

// ============================================================================
// Bumps: sample suspension at ~60 Hz so the result does not depend on FPS
// ============================================================================
static float detect_bump_spike(float dt) {
    g_bump_sample_acc += dt;
    if (g_bump_sample_acc < 1.0 / 60.0) return 0.0f;
    float step = (float)g_bump_sample_acc;
    g_bump_sample_acc = 0.0;

    float spike = 0.0f;
    float k = clamp01(step / 0.25f); // slow follower: load transfer, braking, cornering
    for (int i = 0; i < kMaxWheels; ++i) {
        if (!g_defl_seen[i]) continue;
        float d = g_defl[i];
        if (!g_defl_prev_ok[i]) {
            g_defl_prev[i] = d; g_defl_prev_ok[i] = true; g_defl_vel_base[i] = 0.0f;
            continue;
        }
        float vel = (d - g_defl_prev[i]) / step;
        g_defl_prev[i] = d;
        g_defl_vel_base[i] += (vel - g_defl_vel_base[i]) * k;
        float s = fabsf(vel - g_defl_vel_base[i]);
        if (s > spike) spike = s;
    }
    return spike;
}

static void reset_bump_history() {
    for (int i = 0; i < kMaxWheels; ++i) { g_defl_prev_ok[i] = false; g_defl_vel_base[i] = 0.0f; }
    g_bump_sample_acc = 0.0;
}

// ============================================================================
// Engine model
// ============================================================================
struct EngineOut { float l, r; const char* state; };

// The running engine: base + beat on the left, clatter + knock on the right.
static EngineOut engine_running(float dt, float idle, float kmh) {
    const Settings& c = g_cfg;
    const float thr   = g_throttle_f;
    const float above = fmaxf(0.0f, g_rpm - idle);
    const float span  = fmaxf(500.0f, g_rpm_limit - idle);
    const float rk    = clamp01(above / span);               // 0 idle .. 1 limit
    const float sk    = smooth01(above / c.smooth_rpm);      // 0 chug .. 1 smooth
    const float lug   = g_lug_f, strain = g_strain_f, coast = g_coast_f;

    // rhythm: faster with rpm, slower and uneven when lugging
    float rate = c.beat_rate * fmaxf(g_rpm, 100.0f) / fmaxf(idle, 100.0f);
    rate = clampf(rate, 1.0f, c.beat_max_rate) * (1.0f - c.lug_slow * lug);
    g_last_beat_rate = rate;
    double before = g_beat_phase;
    advance(g_beat_phase, rate, dt);
    if (g_beat_phase < before) {                              // a new beat starts
        float j = c.jitter * (1.0f + 3.0f * lug);
        g_beat_gain = 1.0f + j * (rand01() * 2.0f - 1.0f);
    }
    // the heavy motor needs ~100 ms to show a beat
    const float on_frac = clampf(0.10f * rate, 0.30f, 0.55f);
    const bool  on_beat = g_beat_phase < on_frac;

    // LEFT: engine block
    // strain (hill / heavy trailer) goes half into the base, half into deeper beats
    float base = lerp(c.idle_base, c.high_base, rk) + c.load * thr + 0.5f * c.strain * strain;
    float beat = lerp(c.idle_beat, c.high_beat, sk) + c.load_beat * thr * (1.0f - rk)
               + 0.6f * c.strain * strain + c.lug_beat * lug;
    base *= lerp(1.0f, c.coast, coast);
    beat *= lerp(1.0f, 0.4f, coast);
    float l = base + (on_beat ? beat * g_beat_gain : 0.0f);

    // RIGHT: combustion clatter, knock just after each beat
    float r = lerp(c.clatter_idle, c.clatter_max, powf(rk, c.clatter_curve))
            + c.clatter_load * thr + c.clatter_strain * strain;
    r *= lerp(1.0f, 0.5f, coast);
    float knock_at = on_frac * 0.4f;
    float knock_len = c.knock_ms / 1000.0f * rate;
    if (g_beat_phase >= knock_at && g_beat_phase < knock_at + knock_len)
        r += c.knock * (1.0f - sk) + c.lug_knock * lug;

    const char* state = lug > 0.5f ? "lugging" : strain > 0.5f ? "strain"
                      : coast > 0.5f ? "coast" : above < 150.0f ? "idle" : "running";

    // Engine brake: staccato bark on the right over a steady left
    if (c.jake && g_motor_brake && coast > 0.5f && solo_allows("jake")) {
        advance(g_jake_phase, c.jake_rate, dt);
        float k = lerp(0.6f, 1.0f, rk);
        l = fmaxf(l, c.jake_left * k);
        r = (g_jake_phase < 0.5 ? c.jake_right_high : c.jake_right_low) * k;
        state = "jakebrake";
    }
    if (g_retarder > 0 && kmh > 3.0f)
        l += fminf(c.retarder_max, c.retarder * (float)g_retarder);

    // Rev limiter: governor cuts fuel, revs surge; both motors chop together
    if (g_rpm_limit > 0.0f) {
        float ratio = g_rpm / g_rpm_limit;
        if (!g_limiter_on && ratio >= c.limiter_start) { g_limiter_on = true; g_limiter_phase = 0.0; }
        else if (g_limiter_on && ratio < c.limiter_start - 0.02f) g_limiter_on = false;
    }
    if (g_limiter_on && solo_allows("limiter")) {
        advance(g_limiter_phase, c.limiter_rate, dt);
        bool hi = g_limiter_phase < 0.5;
        l = hi ? c.limiter_left_high : c.limiter_left_low;
        r = hi ? c.limiter_right_high : c.limiter_right_low;
        state = "limiter";
    } else if (!solo_allows("engine")) {
        l = 0.0f; r = 0.0f;
    }
    return { l, r, state };
}

// ============================================================================
// Frame
// ============================================================================
static SCSAPI_VOID on_frame_end(const scs_event_t, const void* const, const scs_context_t) {
    if (g_paused) return;

    Clock::time_point now = Clock::now();
    float dt = g_have_last_tp ? std::chrono::duration<float>(now - g_last_tp).count() : 0.0f;
    g_last_tp = now; g_have_last_tp = true;
    dt = clampf(dt, 0.0f, 0.1f);
    g_time += dt;

    // Settings hot reload and pad scan, about once a second / every 2 s
    g_ini_check_t += dt;
    if (g_ini_check_t >= 1.0) {
        g_ini_check_t = 0.0;
        if (ini_changed()) { load_settings(); g_pad_scan_t = 1e9; log_msg(PLUGIN_TAG "settings reloaded"); }
    }
    g_pad_scan_t += dt;
    if (g_pad_scan_t >= 2.0) { g_pad_scan_t = 0.0; choose_pad(); }

    const Settings& c = g_cfg;
    const float kmh = fabsf(g_speed) * 3.6f;

    // ---- engine mode transitions ----
    if (g_first_frame) {
        g_first_frame = false;
        g_engine_was_on = g_engine_on;
        g_engine_mode = g_engine_on ? ENGINE_RUNNING : ENGINE_OFF;
        g_last_gear = g_gear;
        g_prev_speed = g_speed; g_prev_rpm = g_rpm;
    }
    if (g_engine_on != g_engine_was_on) {
        g_engine_was_on = g_engine_on;
        g_mode_t = 0.0;
        if (g_engine_on) {
            g_engine_mode = ENGINE_STARTING;
            g_catch_t = -1.0;
            log_msg(PLUGIN_TAG "engine ON");
        } else {
            g_engine_mode = ENGINE_STOPPING;
            g_stop_rate0 = g_last_beat_rate;
            log_msg(PLUGIN_TAG "engine OFF");
        }
    }
    g_mode_t += dt;

    // ---- smoothed inputs and engine conditions ----
    follow(g_throttle_f, clamp01(g_throttle), dt, 0.10f);
    if (dt > 0.0f) {
        follow(g_accel_f, (fabsf(g_speed) - fabsf(g_prev_speed)) / dt, dt, 0.50f);
        follow(g_rpm_rate_f, (g_rpm - g_prev_rpm) / dt, dt, 0.30f);
    }
    g_prev_speed = g_speed; g_prev_rpm = g_rpm;

    const bool running = (g_engine_mode == ENGINE_RUNNING);
    if (running && g_throttle_f < 0.03f && (kmh < 1.0f || g_gear == 0) &&
        g_rpm > 300.0f && g_rpm < 1100.0f && fabsf(g_rpm_rate_f) < 80.0f)
        follow(g_idle_est, g_rpm, dt, 1.5f);
    const float idle = c.idle_rpm > 0.0f ? c.idle_rpm : g_idle_est;
    const bool in_gear = g_gear != 0;

    float lug_t = 0.0f, strain_t = 0.0f, coast_t = 0.0f;
    if (running && in_gear && kmh > 2.0f) {
        float low = clamp01((idle + c.lug_rpm - g_rpm) / fmaxf(1.0f, c.lug_rpm * 0.5f));
        float hard = clamp01((g_throttle_f - c.lug_throttle) / 0.3f);
        float stuck = clamp01(1.0f - g_rpm_rate_f / 150.0f);    // rpm not climbing
        lug_t = low * hard * stuck;
        if (g_throttle_f > 0.4f)
            strain_t = g_throttle_f * clamp01(1.0f - g_accel_f / c.strain_accel);
    }
    if (running && in_gear && kmh > 5.0f && g_throttle_f < 0.05f && g_rpm > idle + 150.0f)
        coast_t = 1.0f;
    follow(g_lug_f, lug_t, dt, 0.25f);
    follow(g_strain_f, strain_t, dt, 0.60f);
    follow(g_coast_f, coast_t, dt, 0.25f);

    // ---- brake: only while the truck is moving ----
    const float brake_in = clamp01(g_brake);
    const float moving = clamp01((kmh - 0.5f) / (c.brake_full_kmh - 0.5f));
    const float brake_target = brake_in > 0.05f ? lerp(c.brake_min, c.brake_max, brake_in) * moving : 0.0f;
    follow(g_brake_level, brake_target, dt, c.brake_ramp_ms / 1000.0f);
    float brake = solo_allows("brake") ? g_brake_level : 0.0f;

    // ---- ENGINE (both motors) ----
    EngineOut eng = { 0.0f, 0.0f, "off" };
    if (g_engine_mode == ENGINE_STARTING) {
        // crank until the engine catches (rpm near idle) or the crank time runs out
        double ms = g_mode_t * 1000.0;
        if (g_catch_t < 0.0 && ms >= c.crank_min_ms && (g_rpm >= idle * 0.75f || ms >= c.crank_ms))
            g_catch_t = 0.0;
        if (g_catch_t < 0.0) {
            advance(g_beat_phase, c.crank_rate, dt);
            eng.l = g_beat_phase < 0.4 ? c.crank_left_high : c.crank_left_low;
            eng.r = c.starter_right * (0.85f + 0.15f * (float)sin(g_mode_t * 60.0));
            eng.state = "cranking";
        } else {
            g_catch_t += dt;
            if (g_catch_t * 1000.0 < c.catch_ms) {
                eng.l = c.catch_left; eng.r = c.catch_right; eng.state = "catch";
            } else {
                g_engine_mode = ENGINE_RUNNING;
                g_beat_phase = 0.0;
            }
        }
        if (g_engine_mode == ENGINE_STARTING && !solo_allows("startstop")) { eng.l = 0.0f; eng.r = 0.0f; }
    }
    if (g_engine_mode == ENGINE_RUNNING) {
        if (g_rpm > 100.0f) eng = engine_running(dt, idle, kmh);
        else eng.state = "stalled";
        g_stop_level0 = fmaxf(eng.l, c.idle_base + c.idle_beat * 0.5f);
    } else if (g_engine_mode == ENGINE_STOPPING) {
        // fuel cut: combustion stops at once, the block runs down and rocks to a stop
        double ms = g_mode_t * 1000.0;
        if (ms < c.stop_ms) {
            float k = (float)(ms / c.stop_ms);
            float rate = lerp(fminf(g_stop_rate0, c.beat_rate * 1.5f), c.stop_rate, k);
            advance(g_beat_phase, rate, dt);
            float fade = (1.0f - k);
            float on_frac = clampf(0.12f * rate, 0.3f, 0.6f);
            eng.l = g_stop_level0 * fade * (g_beat_phase < on_frac ? 1.0f : 0.35f);
            eng.r = c.clatter_idle * clamp01(1.0f - (float)ms / 300.0f);
            eng.state = "stopping";
        } else if (ms < c.stop_ms + c.stop_thump_ms) {
            eng.l = c.stop_thump; eng.state = "stop-rock";
        } else {
            g_engine_mode = ENGINE_OFF;
        }
        if (!solo_allows("startstop")) { eng.l = 0.0f; eng.r = 0.0f; }
    }

    // braking while moving lowers the engine a little so the press stands out
    float eng_duck = 1.0f - c.brake_duck_engine * brake_in * moving;
    if (!g_limiter_on) { eng.l *= eng_duck; eng.r *= eng_duck; }

    // ---- RIGHT: road grain ----
    float road = 0.0f;
    g_road_timer -= dt;
    if (g_road_timer <= 0.0) {
        g_road_mult = 1.0f + c.road_grain_depth * (rand01() * 2.0f - 1.0f);
        g_road_timer = (c.road_grain_min_ms + (c.road_grain_max_ms - c.road_grain_min_ms) * rand01()) / 1000.0;
    }
    if (kmh > 1.0f) road = lerp(c.road_min, c.road_max, clamp01(kmh / c.road_full_kmh)) * g_road_mult;
    if (!solo_allows("road")) road = 0.0f;

    // ---- RIGHT: bump ticks ----
    float bump = 0.0f;
    {
        float spike = detect_bump_spike(dt);
        if (spike > 0.0f) g_last_spike = spike > g_last_spike ? spike : g_last_spike;
        bool may_trigger = c.bumps && kmh >= c.bump_min_kmh &&
                           (g_bump_t < 0.0 || g_bump_t * 1000.0 >= c.bump_cooldown_ms);
        if (may_trigger && spike >= c.bump_threshold) {
            float k = clamp01((spike - c.bump_threshold) / (c.bump_full - c.bump_threshold));
            g_bump_level = lerp(c.bump_min, c.bump_max, k);
            g_bump_t = 0.0;
        }
        if (g_bump_t >= 0.0) {
            if (g_bump_t * 1000.0 < c.bump_ms) bump = g_bump_level;
            g_bump_t += dt;
            if (g_bump_t > 10.0) g_bump_t = -1.0;
        }
    }
    if (!solo_allows("bumps")) bump = 0.0f;

    // ---- LEFT: small rock when the truck comes to rest on the brake ----
    float rock = 0.0f;
    if (kmh > 3.0f) g_rock_armed = true;
    if (g_rock_armed && kmh < 0.8f) {
        g_rock_armed = false;
        if (brake_in > 0.1f) g_rock_t = 0.0;
    }
    if (g_rock_t >= 0.0) {
        if (g_rock_t * 1000.0 < c.stop_rock_ms) rock = c.stop_rock;
        else g_rock_t = -1.0;
        if (g_rock_t >= 0.0) g_rock_t += dt;
    }
    if (!solo_allows("brake")) rock = 0.0f;

    // ---- BOTH: gear shift clunk-tick ----
    float gear_l = 0.0f, gear_r = 0.0f;
    if (g_gear != g_last_gear) {
        g_last_gear = g_gear;
        g_gear_t = 0.0;
    }
    if (g_gear_t >= 0.0) {
        double ms = g_gear_t * 1000.0;
        if (ms < c.gear_left_ms) gear_l = c.gear_left;
        else if (ms < c.gear_left_ms + c.gear_right_ms) gear_r = c.gear_right;
        g_gear_t += dt;
        if (ms > c.gear_left_ms + c.gear_right_ms) g_gear_t = -1.0;
    }
    if (!solo_allows("gear")) { gear_l = 0.0f; gear_r = 0.0f; }

    // ---- mixer ----
    float steady_l = fminf(c.steady_cap, eng.l + brake);
    float steady_r = fminf(c.steady_cap, eng.r + road);
    float event_l = fmaxf(gear_l, rock);
    float event_r = fmaxf(gear_r, bump);

    float release = dt * 1000.0f / c.duck_release_ms * (1.0f - c.duck);
    if (event_l > 0.0f) g_duck_l = c.duck; else g_duck_l = fminf(1.0f, g_duck_l + release);
    if (event_r > 0.0f) g_duck_r = c.duck; else g_duck_r = fminf(1.0f, g_duck_r + release);

    float out_l = soft_top(c.master * (steady_l * g_duck_l + event_l));
    float out_r = soft_top(c.master * (steady_r * g_duck_r + event_r));

    send_vibration(to_motor(out_l, c.left_floor), to_motor(out_r, c.right_floor), false);

    // ---- debug log ----
    if (c.debug_log) {
        g_log_t += dt;
        if (g_log_t >= 1.0) {
            g_log_t = 0.0;
            char buf[384];
            snprintf(buf, sizeof(buf),
                PLUGIN_TAG "%s | rpm=%.0f idle=%.0f limit=%.0f kmh=%.0f thr=%.2f brk=%.2f acc=%.2f | lug=%.2f strain=%.2f coast=%.2f | engL=%.2f engR=%.2f brake=%.2f road=%.2f bump=%.2f gear=%.2f/%.2f | spike_max=%.3f | L=%.2f R=%.2f pad=%d",
                eng.state, g_rpm, idle, g_rpm_limit, kmh, g_throttle_f, brake_in, g_accel_f,
                g_lug_f, g_strain_f, g_coast_f, eng.l, eng.r, brake, road, bump, gear_l, gear_r,
                g_last_spike, out_l, out_r, g_pad);
            log_msg(buf);
            g_last_spike = 0.0f;
        }
    }
}

// ============================================================================
// Channel callbacks
// ============================================================================
static SCSAPI_VOID on_float(const scs_string_t, const scs_u32_t, const scs_value_t* const value, const scs_context_t ctx) {
    if (value && value->type == SCS_VALUE_TYPE_float) *static_cast<float*>(ctx) = value->value_float.value;
}
static SCSAPI_VOID on_bool(const scs_string_t, const scs_u32_t, const scs_value_t* const value, const scs_context_t ctx) {
    if (value && value->type == SCS_VALUE_TYPE_bool) *static_cast<bool*>(ctx) = value->value_bool.value != 0;
}
static SCSAPI_VOID on_gear(const scs_string_t, const scs_u32_t, const scs_value_t* const value, const scs_context_t) {
    if (value && value->type == SCS_VALUE_TYPE_s32) g_gear = value->value_s32.value;
}
static SCSAPI_VOID on_retarder(const scs_string_t, const scs_u32_t, const scs_value_t* const value, const scs_context_t) {
    if (value && value->type == SCS_VALUE_TYPE_u32) g_retarder = (int)value->value_u32.value;
}
static SCSAPI_VOID on_deflection(const scs_string_t, const scs_u32_t index, const scs_value_t* const value, const scs_context_t) {
    if (!value || value->type != SCS_VALUE_TYPE_float || index >= (scs_u32_t)kMaxWheels) return;
    g_defl[index] = value->value_float.value;
    g_defl_seen[index] = true;
}

static void register_wheels(int count) {
    if (!g_reg_channel || !g_unreg_channel) return;
    if (count > kMaxWheels) count = kMaxWheels;
    if (count < 0) count = 0;
    for (int i = count; i < g_wheel_count; ++i) {
        g_unreg_channel(SCS_TELEMETRY_TRUCK_CHANNEL_wheel_susp_deflection, (scs_u32_t)i, SCS_VALUE_TYPE_float);
        g_defl_seen[i] = false;
    }
    for (int i = g_wheel_count; i < count; ++i) {
        g_reg_channel(SCS_TELEMETRY_TRUCK_CHANNEL_wheel_susp_deflection, (scs_u32_t)i, SCS_VALUE_TYPE_float,
                      SCS_TELEMETRY_CHANNEL_FLAG_none, on_deflection, nullptr);
    }
    g_wheel_count = count;
    reset_bump_history();
}

// ============================================================================
// Events
// ============================================================================
static SCSAPI_VOID on_configuration(const scs_event_t, const void* const event_info, const scs_context_t) {
    const scs_telemetry_configuration_t* cfg = static_cast<const scs_telemetry_configuration_t*>(event_info);
    if (!cfg || !cfg->id || strcmp(cfg->id, SCS_TELEMETRY_CONFIG_truck) != 0) return;

    int wheels = -1;
    for (const scs_named_value_t* a = cfg->attributes; a && a->name; ++a) {
        if (strcmp(a->name, SCS_TELEMETRY_CONFIG_ATTRIBUTE_rpm_limit) == 0 && a->value.type == SCS_VALUE_TYPE_float) {
            if (a->value.value_float.value > 500.0f) g_rpm_limit = a->value.value_float.value;
        } else if (strcmp(a->name, SCS_TELEMETRY_CONFIG_ATTRIBUTE_wheel_count) == 0 && a->value.type == SCS_VALUE_TYPE_u32) {
            wheels = (int)a->value.value_u32.value;
        }
    }
    if (wheels >= 0) register_wheels(wheels);

    // A new truck or a loaded save: take the engine and gear state as they are,
    // so loading does not play a start/stop or a gear kick.
    g_first_frame = true;

    char buf[128];
    snprintf(buf, sizeof(buf), PLUGIN_TAG "truck config: rpm_limit=%.0f wheels=%d", g_rpm_limit, g_wheel_count);
    log_msg(buf);
}

static SCSAPI_VOID on_pause_start(const scs_event_t event, const void* const, const scs_context_t) {
    if (event == SCS_TELEMETRY_EVENT_paused) {
        g_paused = true;
        send_vibration(0, 0, true);
        log_msg(PLUGIN_TAG "paused (vibration stopped)");
    } else if (event == SCS_TELEMETRY_EVENT_started) {
        g_paused = false;
        g_have_last_tp = false;
        g_gear_t = -1.0;
        g_bump_t = -1.0;
        g_rock_t = -1.0;
        g_rock_armed = false;
        reset_bump_history();
        log_msg(PLUGIN_TAG "started (vibration active)");
    }
}

// ============================================================================
// SDK entry points
// ============================================================================
extern "C" __declspec(dllexport) SCSAPI_RESULT scs_telemetry_init(const scs_u32_t version, const scs_telemetry_init_params_t* const params) {
    if (version < SCS_TELEMETRY_VERSION_1_00) return SCS_RESULT_unsupported;
    const scs_telemetry_init_params_v100_t* const p = static_cast<const scs_telemetry_init_params_v100_t*>(params);

    g_log = p->common.log;
    g_reg_channel = p->register_for_channel;
    g_unreg_channel = p->unregister_from_channel;

    init_settings_path();
    if (!load_xinput()) {
        log_msg(PLUGIN_TAG "ERROR: no XInput DLL found, rumble disabled");
    }

    // Reset state
    g_rpm = g_throttle = g_brake = g_speed = 0.0f;
    g_gear = 0; g_engine_on = false; g_motor_brake = false; g_retarder = 0;
    g_rpm_limit = 2500.0f; g_wheel_count = 0;
    for (int i = 0; i < kMaxWheels; ++i) { g_defl[i] = 0.0f; g_defl_seen[i] = false; }
    g_paused = true; g_have_last_tp = false; g_first_frame = true;
    g_engine_mode = ENGINE_OFF; g_gear_t = -1.0; g_bump_t = -1.0; g_rock_t = -1.0;
    g_duck_l = g_duck_r = 1.0f; g_pad = -1; g_pad_scan_t = 1e9;
    g_rng ^= (uint32_t)GetTickCount();
    reset_bump_history();

    p->register_for_event(SCS_TELEMETRY_EVENT_configuration, on_configuration, nullptr);
    p->register_for_event(SCS_TELEMETRY_EVENT_frame_end,     on_frame_end,     nullptr);
    p->register_for_event(SCS_TELEMETRY_EVENT_paused,        on_pause_start,   nullptr);
    p->register_for_event(SCS_TELEMETRY_EVENT_started,       on_pause_start,   nullptr);

    const scs_u32_t ef = SCS_TELEMETRY_CHANNEL_FLAG_each_frame;
    p->register_for_channel(SCS_TELEMETRY_TRUCK_CHANNEL_engine_rpm,         SCS_U32_NIL, SCS_VALUE_TYPE_float, ef, on_float, &g_rpm);
    p->register_for_channel(SCS_TELEMETRY_TRUCK_CHANNEL_effective_throttle, SCS_U32_NIL, SCS_VALUE_TYPE_float, ef, on_float, &g_throttle);
    p->register_for_channel(SCS_TELEMETRY_TRUCK_CHANNEL_effective_brake,    SCS_U32_NIL, SCS_VALUE_TYPE_float, ef, on_float, &g_brake);
    p->register_for_channel(SCS_TELEMETRY_TRUCK_CHANNEL_speed,              SCS_U32_NIL, SCS_VALUE_TYPE_float, ef, on_float, &g_speed);
    p->register_for_channel(SCS_TELEMETRY_TRUCK_CHANNEL_engine_gear,        SCS_U32_NIL, SCS_VALUE_TYPE_s32,   ef, on_gear, nullptr);
    p->register_for_channel(SCS_TELEMETRY_TRUCK_CHANNEL_engine_enabled,     SCS_U32_NIL, SCS_VALUE_TYPE_bool,  ef, on_bool, &g_engine_on);
    p->register_for_channel(SCS_TELEMETRY_TRUCK_CHANNEL_motor_brake,        SCS_U32_NIL, SCS_VALUE_TYPE_bool,  ef, on_bool, &g_motor_brake);
    p->register_for_channel(SCS_TELEMETRY_TRUCK_CHANNEL_retarder_level,     SCS_U32_NIL, SCS_VALUE_TYPE_u32,   ef, on_retarder, nullptr);

    char buf[MAX_PATH + 64];
    snprintf(buf, sizeof(buf), PLUGIN_TAG "initialised, settings: %s", g_ini_path);
    log_msg(buf);
    return SCS_RESULT_ok;
}

extern "C" __declspec(dllexport) SCSAPI_VOID scs_telemetry_shutdown(void) {
    log_msg(PLUGIN_TAG "shutdown");
    stop_all_pads();
    g_log = nullptr;
    g_reg_channel = nullptr;
    g_unreg_channel = nullptr;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = module;
        DisableThreadLibraryCalls(module);
    }
    return TRUE;
}
