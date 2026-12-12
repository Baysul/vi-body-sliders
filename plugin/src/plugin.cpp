// lucia-shape.asi -- VISE plugin (ABI 1.1) that sets the game's own body-shape
// controls on Lucia only, so the game's garment rigs refit her clothes.
// See plugin/RE.md for the runtime mechanism and INSTALL.txt for controls.
//
// Threads: VISE calls on_tick on the game's script thread; every game call
// happens there. vise-menu callbacks may run on the overlay thread or the
// script thread, so they only touch atomics and the constant CmdCtx table.
//
// Menu: with a vise-menu that has the slider calls (our patch in
// ../vise-patch), each setting is one Left/Right row; with the official
// vise-menu, the same settings are -/+ action rows.
//
// Play as: Lucia becomes Vicki or Mandy by wearing her whole look (face,
// hair, nails, default outfit: requested from her ped composition)
// and her body ([character_bases]); she
// stays the player, so her weapons, tools, money, wardrobe and story stay
// hers. Each character keeps her own presets and adjustments. play_as.hpp
// holds the pure logic; the look change is the "look job" below.

#include "game.hpp"
#include "play_as.hpp"
#include "shape_core.hpp"

#include <vise.h>
#include <vise.hpp>
#include <vise_menu_ext.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <iterator>
#include <new>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>

namespace {

constexpr const char* kName = "lucia-shape";
constexpr const char* kVersion = "0.1.1";
constexpr const char* kAuthor = "lucia-shape";
constexpr const char* kPage = "lucia_shape";
using ls::play::kLuciaPersChar;

namespace nh {
constexpr uint64_t GET_PLAYER_PED = 0x2DFE46C8D8A0DAA1ULL;
constexpr uint64_t PLAYER_PED_ID = 0x6471F11FF69D8A77ULL;
constexpr uint64_t GET_PLAYER_CHARACTER_HASH = 0x6BB683FC651CCE47ULL;          // PLAYER::_GET_PLAYER_CHARACTER_HASH
constexpr uint64_t GET_PARTNER_PLAYER_CHARACTER_HASH = 0xD619914E19AA62DDULL;  // PLAYER::_GET_PARTNER_PLAYER_CHARACTER_HASH
constexpr uint64_t GET_PARTNER_PED = 0xDA47D31E9BE29968ULL;                    // PLAYER::_GET_PARTNER_PED
constexpr uint64_t IS_PERSCHAR_ENTITY_READY = 0xCD0642905E055F22ULL;           // PERSCHAR::_IS_PERSISTENT_CHARACTER_ENTITY_READY
constexpr uint64_t QUERY_PERSCHAR_FROM_HASH = 0xCFF4391AEED220A9ULL;           // PERSCHAR::_QUERY_PERSCHAR_INDEX_FROM_HASH
constexpr uint64_t GET_PERSCHAR_PED = 0x9351E011CE38F58EULL;                   // PERSCHAR::_GET_PERSCHAR_PED_INDEX
constexpr uint64_t DOES_ENTITY_EXIST = 0xD1F0E9882BD42914ULL;
constexpr uint64_t GET_ENTITY_MODEL = 0x6DEF2C9A2589560CULL;               // (Entity) -> u64 model hash
constexpr uint64_t IS_ENTITY_DEAD = 0x18AFB44582A4E077ULL;                 // (Entity) -> b
constexpr uint64_t IS_PLAYER_SWITCH_IN_PROGRESS = 0xAD6886E212DF34E0ULL;   // STREAMING::, () -> b
constexpr uint64_t IS_SCREEN_FADED_IN = 0x0430B50DC8065BD9ULL;             // CAMERA::, () -> b
// Play as (verified against game_scarlett_master.exe 1.0.2.1; see RE.md section 6)
constexpr uint64_t REQUEST_OUTFIT_COLLECTION = 0xF3C87E2F9F2FF6B1ULL;      // () -> u32 collection
constexpr uint64_t COPY_PED_OUTFIT_TO_COLLECTION = 0xB50C7619AE6B8700ULL;  // (Ped, u32 coll) -> b (mode 2: all items)
constexpr uint64_t COPY_APPEARANCE_TO_COLLECTION = 0xC4A66B60B1AB2291ULL;  // (Ped, u32 coll) -> b (mode 0: appearance only)
constexpr uint64_t COPY_PED_BASE_OUTFIT_TO_COLL = 0x01905CE10F8F2159ULL;   // (Ped, u32 coll) -> b (mode 1: clothes only)
constexpr uint64_t INSERT_OUTFIT_COLLECTION_ITEM = 0x702229C7017811F7ULL;  // (u32 coll, u64 item|variant<<32) -> b
constexpr uint64_t REMOVE_OUTFIT_COLLECTION_ITEM = 0x015459341C6A1F83ULL;  // (u32 coll, u32 item_hash) -> b
constexpr uint64_t RELEASE_OUTFIT_COLLECTION = 0x8D7FC24751107432ULL;      // (u32 coll) -> void
constexpr uint64_t GET_APPEARANCE_OF_COLLECTION = 0xAFA09F8BEEEE7FB7ULL;   // (u32 coll) -> 12-byte request (2 cells)
constexpr uint64_t HAS_OUTFIT_REQUEST_LOADED = 0xFCB8DFE9665755DBULL;      // (request: u64 lo, u64 hi32) -> b
constexpr uint64_t RELEASE_OUTFIT_REQUEST = 0x73D9CF64D8561193ULL;         // (request: u64 lo, u64 hi32) -> void
constexpr uint64_t APPLY_OUTFIT_REQUEST_TO_PED = 0x33E80177B03DA5B6ULL;    // (Ped, u64 lo, u64 hi32, b false) -> b
constexpr uint64_t FORCE_APPLY_OUTFIT_FROM_COLL = 0x445E49C55E96BD9EULL;   // (u32 coll, u64 0, Ped, u32 0) -> b
constexpr uint64_t GET_EQUIPPED_OUTFIT_FOR_PED = 0xC876053467457493ULL;    // (Ped) -> u32 outfit (0 none)
constexpr uint64_t SET_PRESET_OUTFIT_FOR_PED = 0x047A20AA90AD25A6ULL;      // (Ped, u32 outfit) -> b
constexpr uint64_t PERSCHAR_GET_OUTFIT = 0x8213FCAC2369AA2BULL;            // (u32 perschar) -> u32 outfit override
constexpr uint64_t PERSCHAR_SET_OUTFIT = 0x12E2F421D207632DULL;            // (u32 perschar, u32 outfit) -> void
constexpr uint64_t REQUEST_MODEL = 0x9DB903CF05D701C5ULL;                  // (u64 model) -> void
constexpr uint64_t HAS_MODEL_LOADED = 0x622A2E49ED7C4747ULL;               // (u64 model) -> b
constexpr uint64_t SET_MODEL_AS_NO_LONGER_NEEDED = 0xD742B065B5269106ULL;  // (u64 model) -> void
constexpr uint64_t VISE_LOAD_OUTFIT_COLLECTION = 0x564953454F434C31ULL;    // VISE core: (u32 coll) -> b
}  // namespace nh

constexpr uint32_t kNoCollection = 0xFFFFFFFFu;
bool valid_collection(uint32_t c) { return (c & 0xFFFFu) != 0xFFFFu; }

// ---------------------------------------------------------------- commands
// Menu callbacks only set these; the tick drains them.
constexpr float kNoValue = std::numeric_limits<float>::quiet_NaN();
struct Commands {
    // -/+ rows (official vise-menu)
    std::atomic<int> preset_delta{0};
    std::atomic<int> scale_steps{0};
    std::atomic<int> bust_delta{0};
    std::atomic<int> bust_scale_steps{0};
    std::atomic<int> region_steps[ls::kMaxRegions]{};
    // slider and choice rows (patched vise-menu): the latest value, -1 / NaN when none
    std::atomic<int> preset_set{-1};
    std::atomic<int> bust_set{-1};
    std::atomic<float> scale_set{kNoValue};
    std::atomic<float> bust_scale_set{kNoValue};
    std::atomic<float> region_set[ls::kMaxRegions];
    std::atomic<bool> reset_{false};
    std::atomic<bool> reload{false};
    std::atomic<int> enable_request{-1};   // -1 none, 0 off, 1 on
    std::atomic<int> play_set{-1};         // "Play as" pick, -1 none
    std::atomic<int> play_next{0};         // "Play as: next" presses (-/+ menu)

    Commands() { reset(); }
    void reset()
    {
        preset_delta = 0;
        scale_steps = 0;
        bust_delta = 0;
        bust_scale_steps = 0;
        for (auto& r : region_steps) r = 0;
        preset_set = -1;
        bust_set = -1;
        scale_set = kNoValue;
        bust_scale_set = kNoValue;
        for (auto& r : region_set) r = kNoValue;
        reset_ = false;
        reload = false;
        enable_request = -1;
        play_set = -1;
        play_next = 0;
    }
};
// Static, not in Plugin: vise-menu may run a callback on its overlay thread
// while the plugin is being unloaded, and this outlives `g` (VISE keeps an
// unloaded plugin's image mapped until shutdown).
Commands g_cmd;

enum class Cmd : int {
    PresetNext, PresetPrev, ScaleDown, ScaleUp,
    BustNext, BustPrev, BustScaleDown, BustScaleUp,
    RegionDown, RegionUp, Reset, Reload, Status,
    Preset, BustPreset, Scale, BustScale, Region,   // slider and choice rows
    PlayAs, PlayNext,
    Count
};
struct CmdCtx {
    Cmd cmd;
    int arg;
};

// The menu's `user` pointers point into this constant table, so a callback that
// races a menu rebuild on another thread still reads a valid, unchanging entry.
constexpr int kCmdCount = static_cast<int>(Cmd::Count);
struct CtxTable {
    CmdCtx at[kCmdCount][ls::kMaxRegions];
};
constexpr CtxTable make_ctx_table()
{
    CtxTable t{};
    for (int c = 0; c < kCmdCount; ++c)
        for (int a = 0; a < static_cast<int>(ls::kMaxRegions); ++a) t.at[c][a] = CmdCtx{static_cast<Cmd>(c), a};
    return t;
}
constexpr CtxTable kCtx = make_ctx_table();

void* ctx_of(Cmd c, int arg = 0)
{
    if (arg < 0 || arg >= static_cast<int>(ls::kMaxRegions)) arg = 0;
    return const_cast<CmdCtx*>(&kCtx.at[static_cast<int>(c)][arg]);
}

// One control the plugin has written on the current Lucia ped's rig component.
struct Owned {
    uint32_t control = 0;
    float base = 0.0f;           // the game's own value in crCreatureComponentRig
    float last = 0.0f;           // what we last wrote
};

enum class Status { Starting, Incompatible, NoNatives, WaitingRecord, NotSpawned, Active, Off, StoreError };

// Explicit switches always use the model's default composition. Collections
// round-trip Lucia's clothes, but lose parts of the NPC looks on this build.
enum class Phase { Idle, StreamModel, Build, Load, Wait, Verify };
struct LookJob {
    Phase phase = Phase::Idle;
    uint32_t ticket = 0;
    int target = 0;
    int prev_look = 0;           // g->look before this job (reverted on late failure)
    bool switched = false;       // switch_character(target) already ran for this job
    bool repair = false;
    double t = 0.0;              // time in this phase
    double total = 0.0;
    uint64_t model_req = 0;      // model passed to REQUEST_MODEL (released in job_finish)
    uint32_t coll = kNoCollection;   // the collection being put on Lucia
    bool coll_temp = false;      // released once applied
    uint64_t req[2] = {};        // 12-byte outfit request: req[0]=lo64, req[1]=hi32
    bool owns_req = false;       // true for direct request_model_outfit (release via RELEASE_OUTFIT_REQUEST)
    bool forced = false;         // already tried FORCE_APPLY_OUTFIT_FROM_COLL
    double verify_next = 0.5;    // next Verify poll timestamp
};

struct Plugin {
    const vise_host_api_v1* host = nullptr;
    vise_handle_t tick{};
    bool natives = false;

    // files
    std::wstring dir;            // <asi dir>\lucia-shape
    std::wstring state_path;
    std::wstring presets_path;   // resolved
    FILETIME presets_mtime{};
    uint64_t presets_size = 0;
    bool presets_seen = false;
    double file_check_timer = 0.0;
    bool state_dirty = false;
    double state_save_timer = 0.0;

    ls::Config cfg;
    bool cfg_ok = false;
    ls::State st;
    bool fresh_state = false;    // no state file: sizes start at presets.ini's scale default
    int preset_index = 0;
    int bust_index = -1;         // -1: presets.ini has no [bust_presets]
    ls::Plan plan;
    bool plan_dirty = true;

    // game
    ls::game::Api api;
    int api_state = 0;   // 1 ok, 0 retry, -1 incompatible
    double api_retry = 0.0;
    bool record_ok = false;
    double record_retry = 0.0;
    int record_attempts = 0;

    ls::game::PedRig ped;        // valid only within the tick that resolved it
    bool ped_logged_ready = false;
    bool log_missing_controls = true;
    bool log_apply_summary = false;
    std::string last_miss_why;
    Owned owned[ls::kMaxControls * 2];
    std::size_t owned_count = 0;
    int game_rewrite_streak = 0;
    int miss_frames = 0;
    double storm_log_timer = 0.0;
    Status status = Status::Starting;
    int active_controls = 0;

    // menu
    const vise_menu_ext_v1* menu = nullptr;
    const vise_menu_sliders_v1* sl = nullptr;   // patched vise-menu: slider/choice rows
    bool sliders = false;        // sl is usable: one row per setting
    bool label_rows = false;     // some rows show their value in the label (-/+ fallback rows)
    vise_menu_ext_handle_t submenu = 0;
    vise_menu_ext_handle_t items[64] = {};
    std::size_t item_count = 0;
    vise_menu_ext_handle_t status_item = 0;   // always the last row; re-registered on its own
    // slider mode: the rows whose values the plugin pushes back (0 = not shown)
    vise_menu_ext_handle_t preset_row = 0, bust_row = 0, scale_row = 0, bust_scale_row = 0;
    vise_menu_ext_handle_t region_rows[ls::kMaxRegions] = {};
    bool labels_dirty = true;    // re-register every row
    bool status_dirty = false;   // re-register the status row only
    bool values_dirty = false;   // slider mode: push the current values into the rows
    double labels_wait = 0.0;    // debounce after menu presses (see rebuild_menu)
    double menu_retry = 0.0;
    bool menu_given_up = false;

    // Play as
    ls::play::Switcher sw;
    vise_menu_ext_handle_t play_row = 0;
    int play_shown = 0;          // what the row shows
    int look = 0;                // who Lucia looks like now: a kCharacters index (the last change that worked)
    ls::State other[ls::play::kCharacterCount];   // the other characters' settings (st is look's)
    ls::play::PlayState play;    // [play] in the state file
    bool lucia_trusted = true;   // Lucia wears her own look (false while a saved Play as is not undone yet)
    int startup_look = 0;        // a Play as saved last session, to put back once Lucia is there
    bool needs_lucia = false;   // show the prerequisite on the Play as row
    std::string play_note;       // status-line suffix
    std::vector<uint64_t> identity[ls::play::kCharacterCount];   // their items in the identity categories
    std::vector<uint64_t> tracked;   // identity items seen on Lucia after the last change (the watch)
    uint32_t lucia_coll = kNoCollection;   // Lucia's own look, copied before she first changed
    double watch_timer = 0.0;
    int repairs = 0;                 // repairs in a row that did not stick
    bool watch_off = false;
    uint32_t next_ticket = 1;
    uint32_t last_ticket = 0;        // the last finished change and how it ended
    int32_t last_result = 0;
    LookJob job;
    double clock = 0.0;              // seconds of play_tick
    double last_repair = -1e9;
    bool last_was_repair = false;
};

Plugin* g = nullptr;

// The status line changed. Only that row is re-registered (register_status_row),
// so a press on another row is never lost to a rebuild.
void menu_status_changed()
{
    g->status_dirty = true;
}

// A setting changed. Slider rows already show what the user picked; the plugin
// pushes its own changes (reset, clamping, snapping) into them. The -/+ rows
// carry the value in their labels, so they are rebuilt once presses pause.
void menu_values_changed()
{
    if (g->sliders && !g->label_rows) {
        g->values_dirty = true;
    } else {
        g->labels_dirty = true;
        g->labels_wait = 0.3;
    }
}

// ---------------------------------------------------------------- logging
void say(vise_log_level_t level, const char* fmt, ...)
{
    if (!g || !g->host || !g->host->log) return;
    char buf[640];
    int n = std::snprintf(buf, sizeof buf, "[lucia-shape] ");
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf + n, sizeof buf - n, fmt, ap);
    va_end(ap);
    g->host->log(g->host->ctx, level, vise_str_view_t{buf, std::strlen(buf)});
}

// ---------------------------------------------------------------- files
std::wstring widen(const std::string& s)
{
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string narrow(const std::wstring& w)
{
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

bool read_file(const std::wstring& path, std::string& out)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(h, &size) && size.QuadPart >= 0 && size.QuadPart < (1 << 20);
    if (ok) {
        out.assign(static_cast<std::size_t>(size.QuadPart), '\0');
        DWORD got = 0;
        ok = out.empty() || (ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &got, nullptr) && got == out.size());
    }
    CloseHandle(h);
    return ok;
}

bool write_file_atomic(const std::wstring& path, const std::string& text)
{
    const std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    const bool ok = WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &put, nullptr) && put == text.size();
    CloseHandle(h);
    if (!ok) return false;
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

bool file_stamp(const std::wstring& path, FILETIME& mtime, uint64_t& size)
{
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d)) return false;
    mtime = d.ftLastWriteTime;
    size = (static_cast<uint64_t>(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
    return true;
}

std::wstring module_dir()
{
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&module_dir), &self);
    wchar_t buf[MAX_PATH * 2] = {};
    const DWORD n = GetModuleFileNameW(self, buf, static_cast<DWORD>(std::size(buf)));
    std::wstring p(buf, n);
    const auto slash = p.find_last_of(L"\\/");
    std::wstring dir = slash == std::wstring::npos ? std::wstring(L".") : p.substr(0, slash);
    // VISE loads plugins from a copy in `plugins\.vise-hot\` (so the original
    // can be replaced while the game runs); our files live beside the original.
    const auto up = dir.find_last_of(L"\\/");
    if (up != std::wstring::npos && _wcsicmp(dir.c_str() + up + 1, L".vise-hot") == 0) dir.resize(up);
    return dir;
}

void resolve_presets_path()
{
    std::wstring candidates[3];
    std::size_t n = 0;
    if (!g->st.presets_path.empty()) candidates[n++] = widen(g->st.presets_path);
    candidates[n++] = g->dir + L"\\presets.ini";
    candidates[n++] = g->dir + L"-presets.ini";   // <asi dir>\lucia-shape-presets.ini
    for (std::size_t i = 0; i < n; ++i) {
        if (GetFileAttributesW(candidates[i].c_str()) != INVALID_FILE_ATTRIBUTES) {
            g->presets_path = candidates[i];
            return;
        }
    }
    g->presets_path = candidates[0];
}

void load_state()
{
    std::string text;
    if (!read_file(g->state_path, text)) text.clear();
    if (!text.empty() && ls::parse_state(text, g->st)) {
        say(VISE_LOG_INFO, "state loaded from %s: %s, preset '%s' (scale %.2f), bust '%s' (scale %.2f)",
            narrow(g->state_path).c_str(), g->st.enabled ? "on" : "off", g->st.preset.c_str(), g->st.scale,
            g->st.bust_preset.c_str(), g->st.bust_scale);
    } else {
        g->fresh_state = true;
        say(VISE_LOG_INFO, "no saved state at %s; starting with the first presets (game shape)",
            narrow(g->state_path).c_str());
    }
    for (int i = 1; i < ls::play::kCharacterCount; ++i) {
        g->other[i] = ls::State{};
        if (!text.empty()) (void)ls::parse_state(text, g->other[i], ls::play::kCharacters[i].base);
    }
    if (!text.empty() && ls::play::parse_play(text, g->play) && g->play.as != 0) {
        // The game saved her as she looked then; until the look is put back
        // (or Lucia's own), what she wears is not hers to copy.
        g->startup_look = g->play.as;
        g->lucia_trusted = false;
        say(VISE_LOG_INFO, "Play as: Lucia was %s last time; putting that look back on her once she is there "
                           "(%zu items of her own look saved)",
            ls::play::kCharacters[g->play.as].name, g->play.lucia_look.size());
    }
}

// A character's settings: the active ones (st) or the saved ones.
ls::State& state_of(int i)
{
    return i == g->look ? g->st : g->other[i];
}

// Who Lucia looks like, for the Play as switcher: -1 while it is not known
// (a game saved while she played someone else: her look then may be theirs),
// so that picking Lucia puts her own saved look back.
int look_actual()
{
    return g->look == 0 && !g->lucia_trusted ? -1 : g->look;
}

void save_state()
{
    CreateDirectoryW(g->dir.c_str(), nullptr);
    ls::State lucia = state_of(0);
    lucia.enabled = g->st.enabled;   // the on/off switch and presets path are everyone's
    lucia.presets_path = g->st.presets_path;
    std::string text = ls::format_state(lucia);
    for (int i = 1; i < ls::play::kCharacterCount; ++i) text += ls::format_state(state_of(i), ls::play::kCharacters[i].base);
    text += ls::play::format_play(g->play);
    if (write_file_atomic(g->state_path, text)) {
        g->state_dirty = false;
    } else {
        say(VISE_LOG_WARN, "could not write %s (error %lu)", narrow(g->state_path).c_str(), GetLastError());
        g->state_dirty = false;   // do not retry every frame
    }
}

void sync_state_to_config()
{
    // Preset by name; fall back to the first preset.
    int p = g->st.preset.empty() ? 0 : g->cfg.find_preset(g->st.preset);
    if (p < 0) {
        say(VISE_LOG_WARN, "preset '%s' is not in presets.ini; using '%s'", g->st.preset.c_str(),
            g->cfg.presets.empty() ? "" : g->cfg.presets[0].name.c_str());
        p = 0;
    }
    g->preset_index = p;
    if (!g->cfg.presets.empty()) g->st.preset = g->cfg.presets[static_cast<std::size_t>(p)].name;
    // Bust preset by name; fall back to the first (normally 'base'); none if the file has no [bust_presets].
    if (g->cfg.bust_presets.empty()) {
        g->bust_index = -1;
    } else {
        int b = g->st.bust_preset.empty() ? 0 : g->cfg.find_bust_preset(g->st.bust_preset);
        if (b < 0) {
            say(VISE_LOG_WARN, "bust preset '%s' is not in presets.ini; using '%s'", g->st.bust_preset.c_str(),
                g->cfg.bust_presets[0].name.c_str());
            b = 0;
        }
        g->bust_index = b;
        g->st.bust_preset = g->cfg.bust_presets[static_cast<std::size_t>(b)].name;
    }
    const ls::Settings& s = g->cfg.settings;
    if (g->fresh_state) {
        g->st.scale = g->st.bust_scale = s.scale_default;
        g->fresh_state = false;
    }
    g->st.scale = ls::clamp(g->st.scale, s.scale_min, s.scale_max);
    g->st.bust_scale = ls::clamp(g->st.bust_scale, s.scale_min, s.bust_scale_max);
    for (const auto& r : g->cfg.regions) g->st.set_amount(r.name, ls::clamp(g->st.amount(r.name), s.region_min, s.region_max));
}

void load_config(bool initial)
{
    resolve_presets_path();
    std::string text;
    ls::Config cfg;
    if (!read_file(g->presets_path, text)) {
        if (initial || g->cfg_ok)
            say(VISE_LOG_WARN, "cannot read presets file %s; nothing will be applied until it exists",
                narrow(g->presets_path).c_str());
        g->presets_seen = false;
        return;
    }
    file_stamp(g->presets_path, g->presets_mtime, g->presets_size);
    g->presets_seen = true;
    if (!ls::parse_config(text, cfg)) {
        say(VISE_LOG_WARN, "%s has no usable [presets]; keeping the previous settings", narrow(g->presets_path).c_str());
        return;
    }
    for (const auto& w : cfg.warnings) say(VISE_LOG_WARN, "presets.ini: %s", w.c_str());
    g->cfg = std::move(cfg);
    g->cfg_ok = true;
    sync_state_to_config();
    g->plan_dirty = true;
    g->labels_dirty = true;
    say(VISE_LOG_INFO, "%s %s: %zu presets, %zu bust presets, %zu regions", initial ? "loaded" : "reloaded",
        narrow(g->presets_path).c_str(), g->cfg.presets.size(), g->cfg.bust_presets.size(), g->cfg.regions.size());
}

void watch_presets(double dt)
{
    g->file_check_timer += dt;
    if (g->file_check_timer < 1.0) return;
    g->file_check_timer = 0.0;
    FILETIME t{};
    uint64_t size = 0;
    const bool exists = file_stamp(g->presets_path, t, size);
    if (!g->presets_seen) {
        if (exists || GetFileAttributesW((g->dir + L"\\presets.ini").c_str()) != INVALID_FILE_ATTRIBUTES ||
            GetFileAttributesW((g->dir + L"-presets.ini").c_str()) != INVALID_FILE_ATTRIBUTES)
            load_config(false);
        return;
    }
    if (exists && (CompareFileTime(&t, &g->presets_mtime) != 0 || size != g->presets_size)) load_config(false);
}


// ---------------------------------------------------------------- natives
bool call(uint64_t hash, vise::NativeCall& c)
{
    return g->host->invoke_native(g->host->ctx, hash, &c.ctx) == VISE_OK;
}

bool entity_exists(const vise::NativeHandle& h)
{
    if (!h.valid()) return false;
    vise::NativeCall c;
    c.push_handle(h);
    return call(nh::DOES_ENTITY_EXIST, c) && c.return_bool();
}

vise::NativeHandle player_ped()
{
    vise::NativeCall p;
    p.push_i32(0);
    vise::NativeHandle h{};
    if (call(nh::GET_PLAYER_PED, p)) h = p.return_handle();
    if (!h.valid()) {
        vise::NativeCall q;
        if (call(nh::PLAYER_PED_ID, q)) h = q.return_handle();
    }
    return h;
}

// Optional fallback for shaping Lucia when she is the partner.
bool lucia_perschar_ped(vise::NativeHandle& out)
{
    out = {};
    vise::NativeCall c;
    c.push_u32(kLuciaPersChar);
    if (!call(nh::IS_PERSCHAR_ENTITY_READY, c) || !c.return_bool()) return false;
    vise::NativeCall q;
    q.push_u32(kLuciaPersChar);
    if (!call(nh::QUERY_PERSCHAR_FROM_HASH, q)) return false;
    const vise::NativeHandle pc = q.return_handle();
    if (!pc.valid()) return false;
    vise::NativeCall r;
    r.push_handle(pc);
    if (call(nh::GET_PERSCHAR_PED, r)) out = r.return_handle();
    if (entity_exists(out)) return true;
    out = {};
    return false;
}

uint64_t entity_model(const vise::NativeHandle& h)
{
    vise::NativeCall c;
    c.push_handle(h);
    return call(nh::GET_ENTITY_MODEL, c) ? c.return_u64() : 0;
}

// Resolve once per tick. Shaping can follow Lucia as a partner, but the
// wardrobe and Play as must only operate on the active protagonist.
struct LuciaTarget {
    vise::NativeHandle ped{};
    bool active = false;
};

LuciaTarget find_lucia()
{
    vise::NativeHandle ped{};
    vise::NativeCall c;
    c.push_u32(0);
    if (call(nh::GET_PLAYER_CHARACTER_HASH, c) && c.return_u32() == kLuciaPersChar) {
        ped = player_ped();
        if (entity_exists(ped) && ls::play::is_lucia_player(c.return_u32(), entity_model(ped)))
            return {ped, true};
    }
    if (lucia_perschar_ped(ped)) return {ped, false};
    c.reset();
    if (call(nh::GET_PARTNER_PLAYER_CHARACTER_HASH, c) && c.return_u32() == kLuciaPersChar) {
        vise::NativeCall p;
        if (call(nh::GET_PARTNER_PED, p)) ped = p.return_handle();
        if (entity_exists(ped)) return {ped, false};
    }
    return {};
}

// ---------------------------------------------------------------- applying
Owned* find_owned(uint32_t control)
{
    for (std::size_t i = 0; i < g->owned_count; ++i)
        if (g->owned[i].control == control) return &g->owned[i];
    return nullptr;
}

void drop_owned(std::size_t i)
{
    g->owned[i] = g->owned[--g->owned_count];
}

// Gives a control back to the game: our value is replaced by the game's own
// value in crCreatureComponentRig, unless the game has written since.
void restore_one(uintptr_t rig, const Owned& o)
{
    float cur = 0.0f;
    bool present = false;
    if (!ls::game::rig_get(g->api, rig, o.control, cur, present)) return;
    if (!present || std::bit_cast<uint32_t>(cur) != std::bit_cast<uint32_t>(o.last)) return;   // game owns it again
    ls::game::rig_set(g->api, rig, o.control, o.base);
}

void restore_all(uintptr_t rig)
{
    for (std::size_t i = 0; i < g->owned_count; ++i) restore_one(rig, g->owned[i]);
    g->owned_count = 0;
}

// Which plan entries the plugin writes: those a preset or a region changes.
// When one bust size control is written, all are, because the budget scales
// them together (an unlisted one still takes part with the game's value).
void plan_touched(bool* touched)
{
    bool budgeted = false;
    for (std::size_t i = 0; i < g->plan.count; ++i) {
        const ls::PlanEntry& e = g->plan.entries[i];
        bool t = e.has_preset || e.has_base;
        for (std::size_t r = 0; r < g->plan.region_count && !t; ++r) t = e.terms[r] != 0.0;
        touched[i] = t;
        if (t && e.budgeted) budgeted = true;
    }
    if (budgeted)
        for (std::size_t i = 0; i < g->plan.count; ++i)
            if (g->plan.entries[i].budgeted) touched[i] = true;
}

void rebuild_plan()
{
    double amounts[ls::kMaxRegions] = {};
    for (std::size_t r = 0; r < g->cfg.regions.size() && r < ls::kMaxRegions; ++r) amounts[r] = g->st.amount(g->cfg.regions[r].name);
    // Played characters start from their own body ([character_bases]); Lucia from the game's values.
    const int base = g->look > 0 ? g->cfg.find_base(ls::play::kCharacters[g->look].base) : -1;
    if (g->look > 0 && base < 0)
        say(VISE_LOG_WARN, "presets.ini has no [character_bases] %s; her body starts from Lucia's",
            ls::play::kCharacters[g->look].base);
    ls::build_plan(g->cfg, g->preset_index, g->st.scale, g->bust_index, g->st.bust_scale, amounts, ls::kMaxRegions,
                   g->plan, base);
    if (g->plan.truncated) say(VISE_LOG_WARN, "more than %zu controls requested; extra ones ignored", ls::kMaxControls);
    g->log_missing_controls = true;
    g->log_apply_summary = true;
    g->plan_dirty = false;
}

// One pass over Lucia's crCreatureComponentRig parameter frame. Writes only what differs.
// Two steps because the bust budget needs every size control's value first:
// read the game's values, compute all final values (Plan::finals), then write.
void sync_ped(const ls::game::PedRig& ps)
{
    const uintptr_t rig = ps.rig;
    const std::size_t count = g->plan.count;
    bool touched[ls::kMaxControls] = {};
    plan_touched(touched);
    // Controls we own that the plan no longer changes go back to the game.
    for (std::size_t i = 0; i < g->owned_count;) {
        const int p = g->plan.find(g->owned[i].control);
        if (p < 0 || !touched[p]) {
            restore_one(rig, g->owned[i]);
            drop_owned(i);
        } else {
            ++i;
        }
    }
    bool game_wrote = false;
    int active = 0;
    int wrote = 0;
    int missing = 0;
    char missing_list[256] = {};
    int mn = 0;
    char wrote_list[256] = {};
    int wn = 0;

    // Step 1: the game's value of every control we write. Owned entries are not
    // dropped here (that would move the ones `own` points at); drop_gone does it last.
    double game[ls::kMaxControls] = {};
    float cur_of[ls::kMaxControls] = {};
    bool skip[ls::kMaxControls] = {};      // not written: untouched, absent, or no room
    bool gone[ls::kMaxControls] = {};      // absent from Lucia's rigs: give up ownership
    Owned* own[ls::kMaxControls] = {};
    // Runs on every exit, faults included.
    auto drop_gone = [&] {
        for (std::size_t i = 0; i < count; ++i) {
            if (!gone[i]) continue;
            for (std::size_t k = 0; k < g->owned_count; ++k) {
                if (g->owned[k].control == g->plan.entries[i].control) {
                    drop_owned(k);
                    break;
                }
            }
        }
    };
    for (std::size_t i = 0; i < count; ++i) {
        skip[i] = true;
        if (!touched[i]) continue;
        const uint32_t control = g->plan.entries[i].control;
        float cur = 0.0f;
        bool present = false;
        if (!ls::game::rig_get(g->api, rig, control, cur, present)) {
            g->status = Status::StoreError;
            drop_gone();
            return;
        }
        if (!present) {
            // No active rig on Lucia declares this NUMBER input; skip it so we
            // never stage unused controls into crCreatureComponentRig+0xA8.
            gone[i] = true;
            ++missing;
            if (mn >= 0 && static_cast<std::size_t>(mn) < sizeof missing_list)
                mn += std::snprintf(missing_list + mn, sizeof missing_list - mn, " %08x", control);
            continue;
        }
        Owned* o = find_owned(control);
        if (!o) {
            if (g->owned_count >= std::size(g->owned)) continue;
            o = &g->owned[g->owned_count++];
            *o = Owned{control, cur, cur};   // last = cur until we write: a fault leaves no false rewrite
        } else if (std::bit_cast<uint32_t>(cur) != std::bit_cast<uint32_t>(o->last)) {
            // The game wrote (outfit change, record reapply...): that is its new own value.
            o->base = cur;
            game_wrote = true;
        }
        game[i] = o->base;
        cur_of[i] = cur;
        own[i] = o;
        skip[i] = false;
    }

    // Step 2: final values, with the bust budget over the size controls we write.
    double finals[ls::kMaxControls] = {};
    g->plan.finals(game, finals, skip);

    // Step 3: write what differs.
    for (std::size_t i = 0; i < count; ++i) {
        if (skip[i]) continue;
        const uint32_t control = g->plan.entries[i].control;
        const float want = static_cast<float>(finals[i]);
        if (std::bit_cast<uint32_t>(cur_of[i]) != std::bit_cast<uint32_t>(want)) {
            if (!ls::game::rig_set(g->api, rig, control, want)) {
                g->status = Status::StoreError;
                drop_gone();
                return;
            }
            ++wrote;
            if (wn >= 0 && static_cast<std::size_t>(wn) < sizeof wrote_list && wrote <= 6)
                wn += std::snprintf(wrote_list + wn, sizeof wrote_list - wn, " %08x=%.3f", control, want);
        }
        own[i]->last = want;
        ++active;
    }
    drop_gone();
    if (missing && g->log_missing_controls) {
        say(VISE_LOG_INFO, "%d planned control(s) not in Lucia's active rigs (skipped):%s", missing, missing_list);
        g->log_missing_controls = false;
    } else if (!missing) {
        g->log_missing_controls = false;
    }
    if (g->log_apply_summary) {
        g->log_apply_summary = false;
        say(VISE_LOG_INFO, "applied preset '%s' (scale %.2f), bust '%s' (scale %.2f): %d active, %d written%s%s",
            g->st.preset.c_str(), g->st.scale, g->bust_index >= 0 ? g->st.bust_preset.c_str() : "-", g->st.bust_scale,
            active, wrote, wrote ? ":" : "", wrote_list);
    }
    g->active_controls = active;
    g->status = Status::Active;
    g->game_rewrite_streak = game_wrote ? g->game_rewrite_streak + 1 : 0;
}

void log_attach(const ls::game::PedRig& ps, uint8_t enabled, uint8_t ready, uint32_t dof_count)
{
    // One-time diagnostics: what Lucia's crCreatureComponentRig currently has for her base controls + bubble butt.
    static constexpr uint32_t kProbe[] = {0x0978BF99u, 0x2267FEEBu, 0x525A6395u, 0xB65F7951u, 0xEFC858C0u, 0x5A502AE2u};
    char line[440];
    int n = std::snprintf(line, sizeof line,
                          "attached to Lucia ped %p (ecs %08X, rig %p, e8=%u e9=%u dofs=%u); rig values:",
                          reinterpret_cast<void*>(ps.cped), ps.ecs, reinterpret_cast<void*>(ps.rig),
                          static_cast<unsigned>(enabled), static_cast<unsigned>(ready), dof_count);
    for (uint32_t c : kProbe) {
        float v = 0.0f;
        bool present = false;
        if (n < 0 || static_cast<std::size_t>(n) >= sizeof line) break;
        if (ls::game::rig_get(g->api, ps.rig, c, v, present))
            n += std::snprintf(line + n, sizeof line - n, present ? " %08x=%.3f" : " %08x=absent", c, v);
        else
            n += std::snprintf(line + n, sizeof line - n, " %08x=fault", c);
    }
    say(VISE_LOG_INFO, "%s", line);
}

void apply_tick(double dt, const vise::NativeHandle& h)
{
    if (!g->natives || g->api_state < 0) return;
    if (g->api_state == 0) {
        g->api_retry -= dt;
        if (g->api_retry > 0.0) return;
        g->api_retry = 5.0;
        char why[400];
        g->api_state = ls::game::init(g->api, why, sizeof why);
        if (g->api_state > 0) {
            say(VISE_LOG_INFO, "%s", why);
        } else if (g->api_state < 0) {
            g->status = Status::Incompatible;
            menu_status_changed();
            say(VISE_LOG_ERROR, "%s -- plugin disabled, nothing will be changed", why);
            return;
        } else {
            return;
        }
    }
    if (!g->record_ok) {
        g->record_retry -= dt;
        if (g->record_retry > 0.0) return;
        g->record_retry = 2.0;
        char msg[360];
        const bool ok = ls::game::verify_base_record(g->api, msg, sizeof msg);
        ++g->record_attempts;
        if (ok || g->record_attempts == 1 || g->record_attempts % 30 == 0) say(ok ? VISE_LOG_INFO : VISE_LOG_WARN, "%s", msg);
        if (!ok) {
            if (g->status != Status::WaitingRecord) menu_status_changed();
            g->status = Status::WaitingRecord;
            return;
        }
        g->record_ok = true;
    }
    if (!g->cfg_ok) return;
    if (g->plan_dirty) rebuild_plan();

    ls::game::PedRig ps;
    char miss_why[256] = {};
    bool found = false;
    if (!h.valid()) {
        std::snprintf(miss_why, sizeof miss_why, "Lucia is unavailable");
    } else if (!ls::game::resolve_ped_rig(g->api, &h.lo, ps, miss_why, sizeof miss_why)) {
        // miss_why already populated by resolve_ped_rig
    } else {
        found = true;
    }
    const Status before = g->status;
    const int active_before = g->active_controls;

    if (!found) {
        // Not found this frame (despawned, loading, swap in progress): never
        // touch the old memory. Ownership is kept so that if the same ped
        // comes back, its stored game values are still known. The status only
        // changes after half a second of misses, so a flicker does not spam
        // the log or rebuild the menu.
        ++g->miss_frames;
        if (g->miss_frames == 30) {
            if (g->status == Status::Active) say(VISE_LOG_INFO, "Lucia ped not found; waiting");
            g->status = g->st.enabled ? Status::NotSpawned : Status::Off;
        }
        if (g->miss_frames >= 30 && miss_why[0] && g->last_miss_why != miss_why) {
            g->last_miss_why = miss_why;
            say(VISE_LOG_WARN, "waiting for Lucia: %s", miss_why);
        }
    } else {
        g->miss_frames = 0;
        g->last_miss_why.clear();
        uint8_t enabled = 0, ready = 0;
        uint32_t dof_count = 0;
        const bool info_ok = ls::game::rig_info(g->api, ps.rig, enabled, ready, dof_count);
        const bool rig_ready = info_ok && enabled == 1 && ready == 1;

        if (ps.cped != g->ped.cped || ps.ecs != g->ped.ecs || ps.creature != g->ped.creature || ps.rig != g->ped.rig) {
            // A different ped or rig component instance: nothing of ours is on
            // it, and the old one may be freed, so it is not touched.
            g->owned_count = 0;
            g->ped = ps;
            g->ped_logged_ready = rig_ready;
            g->log_missing_controls = true;
            g->log_apply_summary = true;
            log_attach(ps, enabled, ready, dof_count);
        } else if (!g->ped_logged_ready && rig_ready) {
            g->ped_logged_ready = true;
            g->log_missing_controls = true;
            g->log_apply_summary = true;
            log_attach(ps, enabled, ready, dof_count);
        }

        if (rig_ready) {
            if (g->st.enabled) {
                sync_ped(ps);
            } else {
                if (g->owned_count) {
                    restore_all(ps.rig);
                    say(VISE_LOG_INFO, "off: restored the game's values on Lucia");
                }
                g->status = Status::Off;
            }
        }
    }
    if (g->status == Status::StoreError && before != Status::StoreError)
        say(VISE_LOG_ERROR, "a game call faulted while reading or writing Lucia's values; will retry");
    if (g->status != before || g->active_controls != active_before) menu_status_changed();

    g->storm_log_timer -= dt;
    if (g->game_rewrite_streak > 120 && g->storm_log_timer <= 0.0) {
        g->storm_log_timer = 60.0;
        say(VISE_LOG_WARN, "the game rewrote Lucia's shape values on %d frames in a row; it may be re-applying them "
                           "every frame (a hook would be needed, see RE.md)", g->game_rewrite_streak);
    }
}

// ---------------------------------------------------------------- commands
void drain_commands()
{
    Commands& c = g_cmd;
    bool changed = false;   // a setting changed
    bool pushed = false;    // the plugin changed it, not a slider: the slider rows need the value
    const ls::Settings& s = g->cfg.settings;
    const int en = c.enable_request.exchange(-1);
    if (en >= 0 && (en != 0) != g->st.enabled) {
        g->st.enabled = en != 0;
        say(VISE_LOG_INFO, "%s", g->st.enabled ? "on" : "off (restoring the game's values)");
        changed = true;
    }
    if (c.reload.exchange(false)) {
        load_config(false);
        g->labels_dirty = true;
    }
    if (const int i = c.play_set.exchange(-1); i >= 0) {
        if (i < ls::play::kCharacterCount)
            say(VISE_LOG_INFO, "Play as: selected %s", ls::play::kCharacters[i].name);
        g->sw.pick(i);
        g->startup_look = 0;   // the user's pick wins over last session's
    }
    if (const int n = c.play_next.exchange(0); n > 0) {
        g->sw.pick((g->sw.shown(look_actual()) + n) % ls::play::kCharacterCount);
        g->startup_look = 0;
        g->labels_dirty = true;   // the -/+ row shows the pick in its label
        g->labels_wait = 0.3;
    }
    const int np = g->cfg_ok ? static_cast<int>(g->cfg.presets.size()) : 0;
    const int nb = g->cfg_ok ? static_cast<int>(g->cfg.bust_presets.size()) : 0;
    auto pick_preset = [&](int i) {
        g->preset_index = i;
        g->st.preset = g->cfg.presets[static_cast<std::size_t>(i)].name;
        changed = true;
    };
    auto pick_bust = [&](int i) {
        g->bust_index = i;
        g->st.bust_preset = g->cfg.bust_presets[static_cast<std::size_t>(i)].name;
        changed = true;
    };
    if (const int d = c.preset_delta.exchange(0); d != 0 && np > 0) pick_preset(((g->preset_index + d) % np + np) % np);
    if (const int i = c.preset_set.exchange(-1); i >= 0 && i < np && i != g->preset_index) pick_preset(i);
    if (const int d = c.bust_delta.exchange(0); d != 0 && nb > 0) {
        const int cur = g->bust_index < 0 ? 0 : g->bust_index;   // (windows.h's max macro breaks std::max)
        pick_bust(((cur + d) % nb + nb) % nb);
    }
    if (const int i = c.bust_set.exchange(-1); i >= 0 && i < nb && i != g->bust_index) pick_bust(i);

    // A slider value is clamped and rounded to 4 decimals (the menu adds steps in float).
    auto set_value = [&](double& field, float v, double step, double lo, double hi) {
        if (std::isnan(v)) return;
        const double x = ls::step_value(static_cast<double>(v), step, 0, lo, hi);
        if (x != field) {
            field = x;
            changed = true;
        }
    };
    if (const int d = c.scale_steps.exchange(0); d != 0) {
        g->st.scale = ls::step_value(g->st.scale, s.scale_step, d, s.scale_min, s.scale_max);
        changed = true;
    }
    set_value(g->st.scale, c.scale_set.exchange(kNoValue), s.scale_step, s.scale_min, s.scale_max);
    if (const int d = c.bust_scale_steps.exchange(0); d != 0) {
        g->st.bust_scale = ls::step_value(g->st.bust_scale, s.scale_step, d, s.scale_min, s.bust_scale_max);
        changed = true;
    }
    set_value(g->st.bust_scale, c.bust_scale_set.exchange(kNoValue), s.scale_step, s.scale_min, s.bust_scale_max);
    for (std::size_t r = 0; r < ls::kMaxRegions; ++r) {
        const int d = c.region_steps[r].exchange(0);
        const float v = c.region_set[r].exchange(kNoValue);
        if (r >= g->cfg.regions.size()) continue;
        const auto& name = g->cfg.regions[r].name;
        double a = g->st.amount(name);
        const double before = a;
        if (d != 0) a = ls::step_value(a, s.region_step, d, s.region_min, s.region_max);
        set_value(a, v, s.region_step, s.region_min, s.region_max);
        if (a != before) {
            g->st.set_amount(name, a);
            changed = true;
        }
    }
    if (c.reset_.exchange(false)) {
        g->st.scale = ls::clamp(s.scale_default, s.scale_min, s.scale_max);
        g->st.bust_scale = ls::clamp(s.scale_default, s.scale_min, s.bust_scale_max);
        for (const auto& r : g->cfg.regions) g->st.set_amount(r.name, 0.0);
        say(VISE_LOG_INFO, "adjustments reset (size %.2fx, bust %.2fx, regions 0)", g->st.scale, g->st.bust_scale);
        changed = true;
        pushed = true;
    }
    if (changed) {
        g->plan_dirty = true;
        g->state_dirty = true;
        g->state_save_timer = 1.5;
        // Slider rows already show what was picked; pushing a value back while
        // the user is still pressing would undo the press.
        if (pushed || !g->sliders || g->label_rows) menu_values_changed();
    }
}

// ---------------------------------------------------------------- menu
const vise_menu_ext_v1* resolve_menu()
{
    HMODULE m = GetModuleHandleW(L"vise-menu.asi");
    if (!m) return nullptr;
    auto get = reinterpret_cast<vise_menu_get_ext_v1_fn>(GetProcAddress(m, "vise_menu_get_ext_v1"));
    if (!get) return nullptr;
    const vise_menu_ext_v1* ext = get();
    if (!vise_menu_ext_compatible(ext) || !ext->register_submenu || !ext->register_action || !ext->register_toggle ||
        !ext->unregister_item || !ext->unregister_submenu)
        return nullptr;
    return ext;
}

// The patched vise-menu's slider and choice rows (null with the official one).
const vise_menu_sliders_v1* resolve_sliders()
{
    HMODULE m = GetModuleHandleW(L"vise-menu.asi");
    if (!m) return nullptr;
    auto get = reinterpret_cast<vise_menu_get_sliders_v1_fn>(GetProcAddress(m, "vise_menu_get_sliders_v1"));
    if (!get) return nullptr;
    const vise_menu_sliders_v1* t = get();
    return vise_menu_sliders_compatible(t) ? t : nullptr;
}

void VISE_CALL on_action(void* user)
{
    if (!user) return;
    const CmdCtx& c = *static_cast<const CmdCtx*>(user);
    if (c.arg < 0 || c.arg >= static_cast<int>(ls::kMaxRegions)) return;
    Commands& q = g_cmd;
    switch (c.cmd) {
    case Cmd::PresetNext: q.preset_delta.fetch_add(1); break;
    case Cmd::PresetPrev: q.preset_delta.fetch_sub(1); break;
    case Cmd::ScaleDown: q.scale_steps.fetch_sub(1); break;
    case Cmd::ScaleUp: q.scale_steps.fetch_add(1); break;
    case Cmd::BustNext: q.bust_delta.fetch_add(1); break;
    case Cmd::BustPrev: q.bust_delta.fetch_sub(1); break;
    case Cmd::BustScaleDown: q.bust_scale_steps.fetch_sub(1); break;
    case Cmd::BustScaleUp: q.bust_scale_steps.fetch_add(1); break;
    case Cmd::RegionDown: q.region_steps[c.arg].fetch_sub(1); break;
    case Cmd::RegionUp: q.region_steps[c.arg].fetch_add(1); break;
    case Cmd::Reset: q.reset_.store(true); break;
    case Cmd::Reload: q.reload.store(true); break;
    case Cmd::PlayNext: q.play_next.fetch_add(1); break;
    default: break;
    }
}

void VISE_CALL on_slider(void* user, float value)
{
    if (!user || !std::isfinite(value)) return;
    const CmdCtx& c = *static_cast<const CmdCtx*>(user);
    if (c.arg < 0 || c.arg >= static_cast<int>(ls::kMaxRegions)) return;
    Commands& q = g_cmd;
    switch (c.cmd) {
    case Cmd::Scale: q.scale_set.store(value); break;
    case Cmd::BustScale: q.bust_scale_set.store(value); break;
    case Cmd::Region: q.region_set[c.arg].store(value); break;
    default: break;
    }
}

void VISE_CALL on_choice(void* user, int32_t index)
{
    if (!user || index < 0) return;
    const CmdCtx& c = *static_cast<const CmdCtx*>(user);
    Commands& q = g_cmd;
    switch (c.cmd) {
    case Cmd::Preset: q.preset_set.store(index); break;
    case Cmd::BustPreset: q.bust_set.store(index); break;
    case Cmd::PlayAs: q.play_set.store(index); break;
    default: break;
    }
}

void VISE_CALL on_toggle(void*, int32_t enabled)
{
    g_cmd.enable_request.store(enabled ? 1 : 0);
}

const char* status_text()
{
    switch (g->status) {
    case Status::Starting: return "waiting for the game";
    case Status::Incompatible: return "DISABLED: game build mismatch (see vise.log)";
    case Status::NoNatives: return "DISABLED: VISE natives unavailable";
    case Status::WaitingRecord: return "waiting for the game's shape data";
    case Status::NotSpawned: return "waiting for Lucia";
    case Status::Active: return "active";
    case Status::Off: return "off (game shape)";
    case Status::StoreError: return "error writing values (see vise.log)";
    }
    return "?";
}

// "butt" -> "Butt"
std::string region_title(const std::string& name)
{
    std::string t = name;
    if (!t.empty() && t[0] >= 'a' && t[0] <= 'z') t[0] = static_cast<char>(t[0] - 'a' + 'A');
    return t;
}

// "dancer_thick_thighs" -> "dancer thick thighs"
std::string preset_title(const std::string& name)
{
    std::string t = name;
    for (char& ch : t)
        if (ch == '_') ch = ' ';
    return t;
}

// The status line is always the last row and is re-registered on its own, so
// a status change never rebuilds the rows the user is adjusting.
void register_status_row()
{
    const vise_menu_ext_v1* m = g->menu;
    char label[128];
    char desc[300];
    if (g->status == Status::Active)
        std::snprintf(label, sizeof label, "Status: %s on %s (%d controls)%s", status_text(),
                      ls::play::kCharacters[g->look].name, g->active_controls, g->play_note.c_str());
    else
        std::snprintf(label, sizeof label, "Status: %s%s", status_text(), g->play_note.c_str());
    std::snprintf(desc, sizeof desc, "presets: %s", narrow(g->presets_path).c_str());
    vise_menu_ext_handle_t h = 0;
    if (m->register_action(kPage, label, desc, &on_action, ctx_of(Cmd::Status), &h) != VISE_OK) h = 0;
    if (g->status_item) m->unregister_item(g->status_item);
    g->status_item = h;
    g->status_dirty = false;
}

// Slider mode: show values the plugin changed itself (reset, clamping).
void push_values()
{
    g->values_dirty = false;
    const vise_menu_ext_v1* m = g->menu;
    if (!m || !g->sliders) return;
    // Presets are only changed by their own rows (or a reload, which rebuilds),
    // so only the sliders are pushed: pushing a choice could undo a newer pick.
    const vise_menu_sliders_v1* t = g->sl;
    if (g->scale_row) t->set_slider_value(g->scale_row, static_cast<float>(g->st.scale));
    if (g->bust_scale_row) t->set_slider_value(g->bust_scale_row, static_cast<float>(g->st.bust_scale));
    for (std::size_t r = 0; r < g->cfg.regions.size() && r < ls::kMaxRegions; ++r)
        if (g->region_rows[r])
            t->set_slider_value(g->region_rows[r], static_cast<float>(g->st.amount(g->cfg.regions[r].name)));
}

void rebuild_menu()
{
    if (!g->menu) return;
    const vise_menu_ext_v1* m = g->menu;
    vise_menu_ext_handle_t fresh[64] = {};
    std::size_t n = 0;
    char label[128];
    char desc[256];
    vise_menu_ext_handle_t preset_row = 0, bust_row = 0, scale_row = 0, bust_scale_row = 0;
    vise_menu_ext_handle_t region_rows[ls::kMaxRegions] = {};

    bool label_rows = false;
    auto action = [&](const char* l, const char* d, Cmd c, int arg = 0) {
        if (n < std::size(fresh) && m->register_action(kPage, l, d, &on_action, ctx_of(c, arg), &fresh[n]) == VISE_OK) ++n;
        if (c != Cmd::Reset && c != Cmd::Reload) label_rows = true;   // a -/+ or next/previous row
    };
    // A Left/Right slider when vise-menu has them; 0 when not (the caller adds -/+ rows).
    auto slider = [&](const char* l, const char* d, double v, double lo, double hi, double step, Cmd c,
                      int arg) -> vise_menu_ext_handle_t {
        if (!g->sliders || n >= std::size(fresh)) return 0;
        if (g->sl->register_slider(kPage, l, d, static_cast<float>(v), static_cast<float>(lo), static_cast<float>(hi),
                               static_cast<float>(step), &on_slider, ctx_of(c, arg), &fresh[n]) != VISE_OK)
            return 0;
        return fresh[n++];
    };
    auto choice = [&](const char* l, const char* d, const std::vector<ls::Preset>& list, int index,
                      Cmd c) -> vise_menu_ext_handle_t {
        if (!g->sliders || n >= std::size(fresh) || list.empty() || list.size() > 64) return 0;
        std::vector<std::string> names;
        std::vector<const char*> ptrs;
        names.reserve(list.size());
        for (const auto& p : list) names.push_back(preset_title(p.name));
        for (const auto& s : names) ptrs.push_back(s.c_str());
        if (g->sl->register_choice(kPage, l, d, ptrs.data(), static_cast<uint32_t>(ptrs.size()), index, &on_choice,
                               ctx_of(c), &fresh[n]) != VISE_OK)
            return 0;
        return fresh[n++];
    };

    // There is no label-update call, so the -/+ rows (which show values in
    // their labels) re-register the page on every change. New items are
    // registered before the old ones are dropped, so the page never goes
    // empty and the cursor stays on the same row. A press on an old row that
    // vise-menu queued before this swap finds no item and is lost, which is
    // why rebuilds wait until presses pause (labels_wait). Slider rows show
    // their own values, so they are only rebuilt when presets.ini changes.
    vise_menu_ext_handle_t play_row = 0;
    if (g->natives && n < std::size(fresh)) {
        const char* names[ls::play::kCharacterCount];
        for (int i = 0; i < ls::play::kCharacterCount; ++i) names[i] = ls::play::kCharacters[i].name;
        const int shown = g->sw.shown(look_actual());
        const char* play_desc = g->needs_lucia
            ? "Switch to Lucia first in Self Menu > Protagonist. Then choose a look with Left/Right."
            : "Left/Right changes Lucia's look and outfit. She keeps her inventory and wardrobe. Each look has its own sliders.";
        const char* play_label = g->needs_lucia ? "Play as (need Lucia)" : "Play as";
        if (g->sliders) {
            if (g->sl->register_choice(kPage, play_label, play_desc, names,
                                       static_cast<uint32_t>(ls::play::kCharacterCount), shown, &on_choice,
                                       ctx_of(Cmd::PlayAs), &fresh[n]) == VISE_OK)
                play_row = fresh[n++];
        } else {
            std::snprintf(label, sizeof label, "%s: %s  - next", play_label, names[shown]);
            action(label, play_desc, Cmd::PlayNext);
        }
        g->play_shown = shown;
    }
    if (n < std::size(fresh) &&
        m->register_toggle(kPage, "Apply shape", "Off gives the game's own shape back.", g->st.enabled ? 1 : 0,
                           &on_toggle, nullptr, &fresh[n]) == VISE_OK)
        ++n;
    const ls::Settings& s = g->cfg.settings;
    auto region_rows_of = [&](bool upper) {
        for (std::size_t r = 0; r < g->cfg.regions.size() && r < ls::kMaxRegions; ++r) {
            const ls::Region& reg = g->cfg.regions[r];
            if (reg.upper != upper) continue;
            const std::string title = region_title(reg.name);
            const double a = g->st.amount(reg.name);
            std::snprintf(desc, sizeof desc,
                          "Fine-tunes %s on top of the preset: below 0 smaller, above 0 larger (%.2f..%.2f).",
                          reg.name.c_str(), s.region_min, s.region_max);
            region_rows[r] = slider(title.c_str(), desc, a, s.region_min, s.region_max, s.region_step, Cmd::Region,
                                    static_cast<int>(r));
            if (region_rows[r]) continue;
            std::snprintf(label, sizeof label, "%s -   %+.2f", title.c_str(), a);
            action(label, desc, Cmd::RegionDown, static_cast<int>(r));
            std::snprintf(label, sizeof label, "%s +   %+.2f", title.c_str(), a);
            action(label, desc, Cmd::RegionUp, static_cast<int>(r));
        }
    };
    if (g->cfg_ok && !g->cfg.presets.empty()) {
        // Lower body
        preset_row = choice("Lower body preset",
                            "Left/Right picks a preset from presets.ini. 'base' is the game's own shape.",
                            g->cfg.presets, g->preset_index, Cmd::Preset);
        if (!preset_row) {
            std::snprintf(label, sizeof label, "Preset: %s  (%d/%zu)  - next", preset_title(g->st.preset).c_str(),
                          g->preset_index + 1, g->cfg.presets.size());
            action(label, "Switch to the next preset in presets.ini. 'base' is the game's own shape.", Cmd::PresetNext);
            action("Preset: previous", "Switch to the previous preset in presets.ini.", Cmd::PresetPrev);
        }
        std::snprintf(desc, sizeof desc, "Multiplies the lower body preset, keeping its proportions (%.2fx..%.2fx).",
                      s.scale_min, s.scale_max);
        scale_row = slider("Lower body size", desc, g->st.scale, s.scale_min, s.scale_max, s.scale_step, Cmd::Scale, 0);
        if (!scale_row) {
            std::snprintf(label, sizeof label, "Lower body size -   %.2fx", g->st.scale);
            action(label, desc, Cmd::ScaleDown);
            std::snprintf(label, sizeof label, "Lower body size +   %.2fx", g->st.scale);
            action(label, desc, Cmd::ScaleUp);
        }
        region_rows_of(false);
        // Bust and torso
        if (g->bust_index >= 0) {
            bust_row = choice("Bust preset",
                              "Left/Right picks a bust preset, independent of the lower body. 'base' is the game's own shape.",
                              g->cfg.bust_presets, g->bust_index, Cmd::BustPreset);
            if (!bust_row) {
                std::snprintf(label, sizeof label, "Bust preset: %s  (%d/%zu)  - next",
                              preset_title(g->st.bust_preset).c_str(), g->bust_index + 1, g->cfg.bust_presets.size());
                action(label, "Switch to the next bust preset in presets.ini, independent of the lower body.",
                       Cmd::BustNext);
                action("Bust preset: previous", "Switch to the previous bust preset in presets.ini.", Cmd::BustPrev);
            }
            std::snprintf(desc, sizeof desc,
                          "Multiplies the bust preset's size, keeping its shape (%.2fx..%.2fx; capped so clothes still fit).",
                          s.scale_min, s.bust_scale_max);
            bust_scale_row =
                slider("Bust size", desc, g->st.bust_scale, s.scale_min, s.bust_scale_max, s.scale_step, Cmd::BustScale, 0);
            if (!bust_scale_row) {
                std::snprintf(label, sizeof label, "Bust size -   %.2fx", g->st.bust_scale);
                action(label, desc, Cmd::BustScaleDown);
                std::snprintf(label, sizeof label, "Bust size +   %.2fx", g->st.bust_scale);
                action(label, desc, Cmd::BustScaleUp);
            }
        }
        region_rows_of(true);
        action("Reset adjustments", "Both sizes back to the default and every region to 0 (keeps the presets).",
               Cmd::Reset);
    }
    action("Reload presets.ini", "presets.ini is also reloaded automatically when it changes on disk.", Cmd::Reload);
    register_status_row();

    for (std::size_t i = 0; i < g->item_count; ++i) m->unregister_item(g->items[i]);
    std::memcpy(g->items, fresh, sizeof fresh);
    g->item_count = n;
    g->play_row = play_row;
    g->preset_row = preset_row;
    g->bust_row = bust_row;
    g->scale_row = scale_row;
    g->bust_scale_row = bust_scale_row;
    std::memcpy(g->region_rows, region_rows, sizeof region_rows);
    g->label_rows = label_rows;
    g->labels_dirty = false;
    g->values_dirty = false;
}

void attach_menu(double dt)
{
    if (g->menu || g->menu_given_up) return;
    g->menu_retry += dt;
    const vise_menu_ext_v1* m = resolve_menu();
    if (!m) {
        if (g->menu_retry > 15.0) {
            g->menu_given_up = true;
            say(VISE_LOG_INFO, "vise-menu.asi not found; running without a menu (state file settings apply)");
        }
        return;
    }
    vise_menu_ext_handle_t sub = 0;
    if (m->register_submenu(kPage, "Lucia Shape", "Lucia's body shape through the game's own controls (clothes refit).",
                            &sub) != VISE_OK) {
        g->menu_given_up = true;
        say(VISE_LOG_WARN, "vise-menu refused the submenu; running without a menu");
        return;
    }
    g->menu = m;
    g->sl = resolve_sliders();
    g->sliders = g->sl != nullptr;
    g->submenu = sub;
    g->labels_dirty = true;
    say(VISE_LOG_INFO, "menu mounted under vise-menu > Extensions & Custom Menus > Lucia Shape (%s; Play as: Lucia, "
                       "Vicki, Mandy)",
        g->sliders ? "slider rows" : "-/+ rows: this vise-menu has no slider rows");
}

void detach_menu()
{
    if (!g->menu) return;
    if (resolve_menu() == g->menu) {
        for (std::size_t i = 0; i < g->item_count; ++i) g->menu->unregister_item(g->items[i]);
        if (g->status_item) g->menu->unregister_item(g->status_item);
        g->menu->unregister_submenu(g->submenu);
    }
    g->menu = nullptr;
    g->sl = nullptr;
    g->sliders = false;
    g->play_row = 0;
    g->label_rows = false;
    g->item_count = 0;
    g->status_item = 0;
    g->preset_row = g->bust_row = g->scale_row = g->bust_scale_row = 0;
    for (auto& h : g->region_rows) h = 0;
}

// ---------------------------------------------------------------- play as
using ls::play::kCharacters;
using ls::play::kCharacterCount;

const char* character_name(int i)
{
    return i >= 0 && i < kCharacterCount ? kCharacters[i].name : "?";
}

// The active settings become character `to`'s (each keeps her own presets
// and adjustments; the on/off switch is everyone's). The plan and the menu
// follow on this tick.
void switch_character(int to)
{
    if (to == g->look || to < 0 || to >= kCharacterCount) return;
    const bool enabled = g->st.enabled;
    const std::string path = g->st.presets_path;
    g->other[g->look] = g->st;
    g->st = g->other[to];
    g->st.enabled = enabled;
    g->st.presets_path = path;
    g->look = to;
    if (g->cfg_ok) sync_state_to_config();
    g->plan_dirty = true;
    g->labels_dirty = true;
    g->state_dirty = true;
    g->state_save_timer = 1.5;
    menu_status_changed();
    say(VISE_LOG_INFO, "shape: %s's own settings now (preset '%s' x%.2f, bust '%s' x%.2f)", character_name(to),
        g->st.preset.c_str(), g->st.scale, g->st.bust_preset.c_str(), g->st.bust_scale);
}

// Outfit collections (the game's lists of what a ped wears).
uint32_t coll_new()
{
    vise::NativeCall c;
    return call(nh::REQUEST_OUTFIT_COLLECTION, c) ? c.return_u32() : kNoCollection;
}

void coll_release(uint32_t& coll)
{
    if (valid_collection(coll)) {
        vise::NativeCall c;
        c.push_u32(coll);
        call(nh::RELEASE_OUTFIT_COLLECTION, c);
    }
    coll = kNoCollection;
}

// Copies what `ped` wears into `coll`:
//   Full       (mode 2, COPY_PED_OUTFIT_TO_COLLECTION): all items (appearance + clothes)
//   Appearance (mode 0, COPY_APPEARANCE_TO_COLLECTION): face/hair/skin items only (IsAppearanceSlot == 1)
//   BaseOutfit (mode 1, COPY_PED_BASE_OUTFIT_TO_COLL):  clothes only (IsAppearanceSlot == 0)
enum class CopyMode { Full, Appearance, BaseOutfit };

bool coll_copy(const vise::NativeHandle& ped, uint32_t coll, CopyMode mode)
{
    uint64_t hash = nh::COPY_PED_OUTFIT_TO_COLLECTION;
    if (mode == CopyMode::Appearance) hash = nh::COPY_APPEARANCE_TO_COLLECTION;
    else if (mode == CopyMode::BaseOutfit) hash = nh::COPY_PED_BASE_OUTFIT_TO_COLL;
    vise::NativeCall c;
    c.push_handle(ped);
    c.push_u32(coll);
    return call(hash, c) && c.return_bool();
}

bool coll_insert(uint32_t coll, uint64_t pair)
{
    vise::NativeCall c;
    c.push_u32(coll);
    c.push_u64(pair);
    return call(nh::INSERT_OUTFIT_COLLECTION_ITEM, c) && c.return_bool();
}

bool coll_remove_item(uint32_t coll, uint32_t item_hash)
{
    vise::NativeCall c;
    c.push_u32(coll);
    c.push_u32(item_hash);
    return call(nh::REMOVE_OUTFIT_COLLECTION_ITEM, c) && c.return_bool();
}

void release_outfit_request(uint64_t req[2])
{
    if (req[0] != 0 || (req[1] & 0xFFFFFFFFULL) != 0) {
        vise::NativeCall c;
        c.push_u64(req[0]);
        c.push_u64(req[1] & 0xFFFFFFFFULL);
        call(nh::RELEASE_OUTFIT_REQUEST, c);
    }
    req[0] = req[1] = 0;
}

void request_model(uint64_t model)
{
    vise::NativeCall c;
    c.push_u64(model);
    call(nh::REQUEST_MODEL, c);
}

bool model_loaded(uint64_t model)
{
    vise::NativeCall c;
    c.push_u64(model);
    return call(nh::HAS_MODEL_LOADED, c) && c.return_bool();
}

void release_model(uint64_t& model)
{
    if (model != 0) {
        vise::NativeCall c;
        c.push_u64(model);
        call(nh::SET_MODEL_AS_NO_LONGER_NEEDED, c);
        model = 0;
    }
}

std::vector<uint64_t> coll_items(uint32_t coll)
{
    uint64_t buf[128];
    uint32_t n = 0;
    std::vector<uint64_t> out;
    if (ls::game::collection_pairs(g->api, coll, buf, 128, n)) out.assign(buf, buf + (n < 128 ? n : 128));
    return out;
}

bool coll_alive(uint32_t coll)
{
    uint32_t n = 0;
    return valid_collection(coll) && ls::game::collection_pairs(g->api, coll, nullptr, 0, n);
}

// What `ped` wears now, by outfit items.
std::vector<uint64_t> worn_items(const vise::NativeHandle& ped, CopyMode mode = CopyMode::Full)
{
    uint32_t c = coll_new();
    std::vector<uint64_t> out;
    if (valid_collection(c) && coll_copy(ped, c, mode)) out = coll_items(c);
    coll_release(c);
    return out;
}

// Extracts a ped's identity items (face, hair, eyes, brows, lashes, nails,
// hands, feet, skin): union of mode-0 appearance copy (IsAppearanceSlot == 1)
// and any item in `full_items` whose catalog slot is in kIdentityCategories.
std::vector<uint64_t> extract_identity(const vise::NativeHandle& ped, const std::vector<uint64_t>& full_items)
{
    std::vector<uint64_t> ident = worn_items(ped, CopyMode::Appearance);
    std::vector<uint64_t> by_cat;
    for (uint64_t pair : full_items) {
        uint32_t cat = 0;
        if (ls::game::item_category(g->api, ls::play::pair_item(pair), cat) && ls::play::is_identity_category(cat))
            by_cat.push_back(pair);
    }
    ls::play::merge_unique_pairs(ident, by_cat);
    return ident;
}

uint32_t equipped_outfit(const vise::NativeHandle& ped)
{
    vise::NativeCall c;
    c.push_handle(ped);
    return call(nh::GET_EQUIPPED_OUTFIT_FOR_PED, c) ? c.return_u32() : 0;
}

bool set_preset_outfit(const vise::NativeHandle& ped, uint32_t outfit)
{
    vise::NativeCall c;
    c.push_handle(ped);
    c.push_u32(outfit);
    return call(nh::SET_PRESET_OUTFIT_FOR_PED, c) && c.return_bool();
}

uint32_t lucia_story_outfit()
{
    vise::NativeCall c;
    c.push_u32(kLuciaPersChar);
    return call(nh::PERSCHAR_GET_OUTFIT, c) ? c.return_u32() : 0;
}

void set_lucia_story_outfit(uint32_t outfit)
{
    vise::NativeCall c;
    c.push_u32(kLuciaPersChar);
    c.push_u32(outfit);
    call(nh::PERSCHAR_SET_OUTFIT, c);
}

// Before Lucia first changes: her own look (to go back to) and her story
// outfit overrides, which the game would otherwise use to put her own
// clothes back on her (cleared while she plays someone else).
bool save_lucia_look(const vise::NativeHandle& lucia)
{
    if (!g->lucia_trusted) return !g->play.lucia_look.empty();   // she still wears last session's Play as
    uint32_t c = coll_new();
    // Mode 2 (CopyMode::Full) copies BOTH appearance and clothes + tints/overlays.
    const bool ok = valid_collection(c) && coll_copy(lucia, c, CopyMode::Full);
    std::vector<uint64_t> items = ok ? coll_items(c) : std::vector<uint64_t>{};
    if (items.empty()) {
        coll_release(c);
        return false;
    }
    coll_release(g->lucia_coll);
    g->lucia_coll = c;
    g->play.lucia_look = std::move(items);
    g->play.lucia_story_outfit = ls::play::lucia_outfit_id(lucia_story_outfit());
    g->play.lucia_preset_outfit = equipped_outfit(lucia);
    g->state_dirty = true;
    g->state_save_timer = 0.5;
    say(VISE_LOG_INFO, "Play as: saved Lucia's own look (%zu items; story outfit %08x, preset outfit %08x): %s",
        g->play.lucia_look.size(), g->play.lucia_story_outfit, g->play.lucia_preset_outfit,
        ls::play::format_pairs(g->play.lucia_look).c_str());
    return true;
}

void job_finish(int32_t result)
{
    LookJob& j = g->job;
    if (j.owns_req) release_outfit_request(j.req);
    release_model(j.model_req);
    if (j.coll_temp) coll_release(j.coll);
    g->last_ticket = j.ticket;
    g->last_result = result;
    g->last_was_repair = j.repair;
    j = LookJob{};
    menu_status_changed();
}

void job_fail(const char* fmt, ...)
{
    char why[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(why, sizeof why, fmt, ap);
    va_end(ap);
    say(VISE_LOG_WARN, "Play as: could not %s %s: %s", g->job.repair ? "put back" : "change to",
        g->job.target == 0 ? "Lucia's own look" : character_name(g->job.target), why);
    if (g->job.switched && !g->job.repair && g->look != g->job.prev_look) {
        // Never replace the saved original with a partially applied look.
        if (g->job.prev_look == 0) g->lucia_trusted = false;
        switch_character(g->job.prev_look);
    }
    job_finish(ls::play::kFailed);
}

int32_t change_state(uint32_t ticket)
{
    if (g->job.phase != Phase::Idle && g->job.ticket == ticket) return ls::play::kRunning;
    if (g->last_ticket == ticket) return g->last_result;
    return ls::play::kUnknown;
}

// Starts a change of look; its ticket, or 0 while another one runs.
uint32_t start_change(int target, bool repair, const vise::NativeHandle& lucia)
{
    LookJob& j = g->job;
    if (j.phase != Phase::Idle) return 0;
    j = LookJob{};
    j.ticket = g->next_ticket++;
    if (g->next_ticket == 0) g->next_ticket = 1;
    j.target = target;
    j.prev_look = g->look;
    j.repair = repair;
    if (target == 0) {
        if (!coll_alive(g->lucia_coll)) {
            g->lucia_coll = kNoCollection;
            if (!g->play.lucia_look.empty()) {
                uint32_t c = coll_new();
                std::size_t n = 0;
                if (valid_collection(c)) {
                    // Seed kit metadata ([coll+0x10]) from Lucia's ped first so
                    // ValidateCollection accepts it, then replace with saved pairs.
                    if (coll_copy(lucia, c, CopyMode::Full)) {
                        for (uint64_t existing : coll_items(c))
                            coll_remove_item(c, ls::play::pair_item(existing));
                    }
                    for (uint64_t pair : g->play.lucia_look) n += coll_insert(c, pair) ? 1 : 0;
                }
                if (n == g->play.lucia_look.size()) g->lucia_coll = c;
                else coll_release(c);
                say(VISE_LOG_INFO, "Play as: rebuilt Lucia's own look from the state file (%zu of %zu items)", n,
                    g->play.lucia_look.size());
            }
        }
        if (!valid_collection(g->lucia_coll)) {
            job_fail("no saved Lucia outfit is available");
            return g->last_ticket;
        }
        j.coll = g->lucia_coll;
        j.phase = Phase::Load;
        return j.ticket;
    }
    if (g->look == 0 && !repair && !save_lucia_look(lucia)) {
        job_fail("could not save Lucia's original look");
        return g->last_ticket;
    }
    j.phase = repair ? Phase::Build : Phase::StreamModel;
    return j.ticket;
}

// One step of the running change. `lucia`: her ped; `can`: she may be changed now.
void job_tick(double dt, const vise::NativeHandle& lucia, bool can)
{
    LookJob& j = g->job;
    j.t += dt;
    j.total += dt;
    if (j.total > 30.0) {
        job_fail("it took more than 30 s");
        return;
    }
    if (!can) return;   // no reads, applies or verification on another player
    const ls::play::Character& ch = kCharacters[j.target];
    switch (j.phase) {
    case Phase::Idle:
        return;
    case Phase::StreamModel: {
        if (j.model_req == 0) {
            request_model(ch.hash);
            j.model_req = ch.hash;
        }
        const bool ready = model_loaded(ch.hash);
        if (!ready && j.t < 3.0) return;
        uint64_t lo = 0;
        uint32_t hi = 0;
        if (ls::game::request_model_outfit(g->api, ch.hash, ch.outfit_key, lo, hi)) {
            j.req[0] = lo;
            j.req[1] = hi;
            j.owns_req = true;
            say(VISE_LOG_INFO, "Play as: requested %s's default outfit %08x (key %08x) directly (model %s, loaded=%d, "
                               "req %016llx %08x)",
                ch.name, ch.outfit, ch.outfit_key, ch.model, ready ? 1 : 0,
                static_cast<unsigned long long>(lo), hi);
            j.phase = Phase::Wait;
            j.t = 0.0;
        } else {
            job_fail("the game refused the default outfit (key %08x, loaded=%d)", ch.outfit_key, ready ? 1 : 0);
        }
        return;
    }
    case Phase::Build: {
        // A repair: what Lucia wears now (clothes), with the character's face,
        // hair and skin in place of Lucia's.
        const std::vector<uint64_t>& ident = g->identity[j.target];
        if (ident.empty()) {
            job_fail("no face or hair items are known for %s", ch.name);
            return;
        }
        uint32_t c = coll_new();
        if (!valid_collection(c)) {
            job_fail("the game had no outfit collection free");
            return;
        }
        // Mode 1 (BaseOutfit) copies ONLY clothes (IsAppearanceSlot == 0); fall
        // back to Mode 2 (Full) if refused.
        bool copied = coll_copy(lucia, c, CopyMode::BaseOutfit);
        const char* mode_name = "clothes-only";
        if (!copied) {
            copied = coll_copy(lucia, c, CopyMode::Full);
            mode_name = "full";
        }
        if (!copied) {
            coll_release(c);
            job_fail("what Lucia wears could not be copied");
            return;
        }
        // Strip any remaining item in an identity category (or matching a
        // category carried by `ident`) using exact item removal.
        std::vector<uint32_t> ident_cats;
        for (uint64_t pair : ident) {
            uint32_t cat = 0;
            if (ls::game::item_category(g->api, ls::play::pair_item(pair), cat)) ident_cats.push_back(cat);
        }
        auto is_strip_cat = [&](uint32_t cat) {
            if (ls::play::is_identity_category(cat)) return true;
            for (uint32_t ic : ident_cats)
                if (ic == cat) return true;
            return false;
        };
        std::size_t stripped = 0;
        const std::vector<uint64_t> cur = coll_items(c);
        for (uint64_t pair : cur) {
            uint32_t cat = 0;
            if (ls::game::item_category(g->api, ls::play::pair_item(pair), cat) && is_strip_cat(cat)) {
                if (coll_remove_item(c, ls::play::pair_item(pair))) ++stripped;
            }
        }
        std::size_t inserted = 0;
        for (uint64_t pair : ident) inserted += coll_insert(c, pair) ? 1 : 0;
        say(VISE_LOG_INFO, "Play as: built wardrobe repair for %s (%s: %zu items, %zu stripped, %zu identity inserted)",
            ch.name, mode_name, cur.size(), stripped, inserted);
        // The player catalog can refuse NPC-only parts, including the head.
        // Never apply a partial collection over the player's chosen outfit.
        if (ls::play::items_present(ident, coll_items(c)) != ident.size()) {
            coll_release(c);
            g->watch_off = true;
            job_fail("the wardrobe rejected appearance items, leaving the chosen clothes in place");
            return;
        }
        j.coll = c;
        j.coll_temp = true;
        j.phase = Phase::Load;
        j.t = 0.0;
        return;
    }
    case Phase::Load: {
        if (!coll_alive(j.coll)) {
            job_fail("the look to put on is gone (collection %08x)", j.coll);
            return;
        }
        // Reusing a previously armed collection: skip VISE::_LOAD_OUTFIT_COLLECTION
        // so we never double-arm the same pool slot.
        uint64_t lo = 0;
        uint32_t hi = 0;
        if (ls::game::collection_request(g->api, j.coll, lo, hi)) {
            j.req[0] = lo;
            j.req[1] = hi;
            j.phase = Phase::Wait;
            j.t = 0.0;
            return;
        }
        vise::NativeCall c;
        c.push_u32(j.coll);
        if (!call(nh::VISE_LOAD_OUTFIT_COLLECTION, c)) {
            job_fail("this VISE cannot load outfits (VISE::_LOAD_OUTFIT_COLLECTION needs VISE 0.4.0 or newer)");
            return;
        }
        if (!c.return_bool()) {
            job_fail("the game would not load the look");
            return;
        }
        if (ls::game::collection_request(g->api, j.coll, lo, hi)) {
            j.req[0] = lo;
            j.req[1] = hi;
        } else {
            j.req[0] = j.req[1] = 0;
        }
        j.phase = Phase::Wait;
        j.t = 0.0;
        return;
    }
    case Phase::Wait: {
        if (j.req[0] == 0 && !j.owns_req) {
            uint64_t lo = 0;
            uint32_t hi = 0;
            if (ls::game::collection_request(g->api, j.coll, lo, hi)) {
                j.req[0] = lo;
                j.req[1] = hi;
            } else {
                vise::NativeCall c;
                c.push_u32(j.coll);
                if (call(nh::GET_APPEARANCE_OF_COLLECTION, c)) {
                    const vise::NativeHandle r = c.return_handle();
                    if (r.lo != 0) {
                        j.req[0] = r.lo;
                        j.req[1] = r.hi & 0xFFFFFFFFULL;
                    }
                }
            }
        }
        bool loaded = false;
        if (j.req[0] != 0) {
            vise::NativeCall c;
            c.push_u64(j.req[0]);
            c.push_u64(j.req[1] & 0xFFFFFFFFULL);
            loaded = call(nh::HAS_OUTFIT_REQUEST_LOADED, c) && c.return_bool();
        }
        if (!loaded) {
            if (j.t > 10.0)
                job_fail("the look did not load in 10 s (request %016llx %08llx)",
                         static_cast<unsigned long long>(j.req[0]),
                         static_cast<unsigned long long>(j.req[1] & 0xFFFFFFFFULL));
            return;
        }
        // Leaving Lucia: her story outfit overrides would put her own clothes back on.
        if (j.target != 0 && g->look == 0) {
            if (lucia_story_outfit() != 0) set_lucia_story_outfit(0);
            if (equipped_outfit(lucia) != 0) (void)set_preset_outfit(lucia, 0);
        }
        vise::NativeCall c;
        c.push_handle(lucia);
        c.push_u64(j.req[0]);
        c.push_u64(j.req[1] & 0xFFFFFFFFULL);
        c.push_bool(false);
        bool ok = call(nh::APPLY_OUTFIT_REQUEST_TO_PED, c) && c.return_bool();
        if (!ok) {
            if (valid_collection(j.coll) && !j.forced) {
                j.forced = true;
                vise::NativeCall fc;
                fc.push_u32(j.coll);
                fc.push_u64(0);
                fc.push_handle(lucia);
                fc.push_u32(0);
                ok = call(nh::FORCE_APPLY_OUTFIT_FROM_COLL, fc) && fc.return_bool();
                say(VISE_LOG_INFO, "Play as: apply was refused; tried forced apply for %s: %s",
                    j.target == 0 ? "Lucia" : ch.name, ok ? "taken" : "refused");
            }
            if (!ok) {
                job_fail("the game refused to apply the look");
                return;
            }
        }
        say(VISE_LOG_INFO, "Play as: %s %s on Lucia after %.1f s (applied)", j.repair ? "put back" : "put",
            j.target == 0 ? "her own look" : (std::string(ch.name) + "'s look").c_str(), j.total);
        if (!j.repair && g->look != j.target) {
            switch_character(j.target);   // her body follows on this tick (apply_tick runs next)
            j.switched = true;
        }
        j.phase = Phase::Verify;
        j.t = 0.0;
        j.verify_next = 0.5;
        return;
    }
    case Phase::Verify: {
        if (j.t < j.verify_next) return;
        const std::vector<uint64_t> worn = worn_items(lucia, CopyMode::Full);
        if (j.owns_req) {
            if (!ls::play::has_default_look(ch, worn)) {
                if (j.t < 2.5) {
                    j.verify_next = j.t + 0.25;
                    return;
                }
                job_fail("the default outfit is incomplete after %.1f s (%zu items)", j.t, worn.size());
                return;
            }
            auto& ident = g->identity[j.target];
            ident = extract_identity(lucia, worn);
            g->tracked.clear();
            for (uint64_t pair : ident)
                if (ls::play::items_present({pair}, worn)) g->tracked.push_back(pair);
            say(VISE_LOG_INFO, "Play as: %s's default look active on Lucia (%zu items, %zu face, hair and skin): %s",
                ch.name, worn.size(), ident.size(), ls::play::format_pairs(worn).c_str());
            if (g->tracked.empty())
                say(VISE_LOG_INFO, "Play as: none of %s's face and hair items show in Lucia's outfit list, so they "
                                   "are not watched (a wardrobe change will not put them back)", ch.name);
            g->play.as = j.target;
            g->state_dirty = true;
            g->state_save_timer = 0.5;
            job_finish(ls::play::kDone);
            return;
        }
        const std::vector<uint64_t>& want = j.target == 0 ? g->play.lucia_look : g->identity[j.target];
        const std::size_t have = ls::play::items_present(want, worn);
        if (j.target == 0 && have < want.size()) {
            if (j.t < 2.5) {
                j.verify_next = j.t + 0.25;
                return;
            }
            job_fail("only %zu of %zu original items were restored", have, want.size());
            return;
        }
        say(VISE_LOG_INFO, "Play as: Lucia wears %zu items, %zu of the %zu %s", worn.size(), have, want.size(),
            j.target == 0 ? "of her own look" : "face, hair and skin items wanted");
        if (j.target != 0 && !want.empty() && have < want.size() && !j.forced && valid_collection(j.coll)) {
            j.forced = true;
            vise::NativeCall c;
            c.push_u32(j.coll);
            c.push_u64(0);
            c.push_handle(lucia);
            c.push_u32(0);
            const bool ok = call(nh::FORCE_APPLY_OUTFIT_FROM_COLL, c) && c.return_bool();
            say(VISE_LOG_INFO, "Play as: not all of them took; applying %s's look the other way: %s", ch.name,
                ok ? "taken" : "refused");
            j.t = 0.0;
            j.verify_next = 0.5;
            return;
        }
        g->tracked.clear();
        if (j.target != 0) {
            for (uint64_t pair : want)
                if (ls::play::items_present({pair}, worn)) g->tracked.push_back(pair);
            if (g->tracked.empty())
                say(VISE_LOG_INFO, "Play as: none of %s's face and hair items show in Lucia's outfit list, so they "
                                   "are not watched (a wardrobe change will not put them back)", ch.name);
        } else {
            // Restore the override once the game has finished dressing her.
            if (lucia_story_outfit() != g->play.lucia_story_outfit)
                set_lucia_story_outfit(g->play.lucia_story_outfit);
            g->lucia_trusted = true;
        }
        g->play.as = j.target;
        g->state_dirty = true;
        g->state_save_timer = 0.5;
        job_finish(ls::play::kDone);
        return;
    }
    }
}

// Who Lucia looks like, whether she can change now, and the running change;
// turns "Play as" picks into changes and keeps the look on her.
void play_tick(double dt, const vise::NativeHandle& lucia, bool active)
{
    if (!g->natives || g->api_state <= 0 || !g->record_ok) return;
    g->clock += dt;
    vise::NativeCall s;
    const bool game_switch = call(nh::IS_PLAYER_SWITCH_IN_PROGRESS, s) && s.return_bool();
    bool alive = false;
    if (active) {
        vise::NativeCall d;
        d.push_handle(lucia);
        alive = call(nh::IS_ENTITY_DEAD, d) && !d.return_bool();
    }
    const bool can = active && alive && !game_switch;
    const bool needs_lucia = !active;
    if (g->needs_lucia != needs_lucia) {
        g->needs_lucia = needs_lucia;
        g->labels_dirty = true;
    }
    if (g->startup_look > 0 && can) {
        // The game can create Lucia several seconds before it dresses her.
        // The intro can hold player control until the first movement.
        vise::NativeCall screen;
        if (call(nh::IS_SCREEN_FADED_IN, screen) && screen.return_bool()) {
            g->sw.pick(g->startup_look);
            g->startup_look = 0;
        }
    }
    if (g->job.phase != Phase::Idle) job_tick(dt, lucia, can);

    // The watch: a wardrobe or a mission can dress her in her own face and hair again.
    bool slipped = false;
    if (g->job.phase == Phase::Idle && g->sw.ticket == 0 && g->look > 0 && can && !g->watch_off &&
        !g->tracked.empty()) {
        g->watch_timer -= dt;
        if (g->watch_timer <= 0.0) {
            g->watch_timer = 2.0;
            const std::vector<uint64_t> worn = worn_items(lucia);
            if (!worn.empty() && ls::play::items_present(g->tracked, worn) < g->tracked.size()) {
                if (g->clock - g->last_repair > 60.0) g->repairs = 0;
                if (g->repairs >= 3) {
                    g->watch_off = true;
                    say(VISE_LOG_WARN, "Play as: %s's face and hair slipped 3 times within a minute (a mission or a "
                                       "cutscene dressing Lucia?); no longer putting them back until she is picked "
                                       "again", character_name(g->look));
                } else {
                    slipped = true;
                }
            }
        }
    }

    const int32_t state = g->sw.ticket ? change_state(g->sw.ticket) : ls::play::kUnknown;
    const ls::play::Step st = g->sw.step(dt, look_actual(), can, slipped, state);
    if (st.act == ls::play::Act::Become || st.act == ls::play::Act::Restore) {
        if (st.heal) {
            ++g->repairs;
            g->last_repair = g->clock;
            say(VISE_LOG_INFO, "Play as: the game dressed Lucia in her own face or hair again (a wardrobe or a "
                               "mission); putting %s's back", character_name(st.target));
        } else {
            g->watch_off = false;
            g->repairs = 0;
            say(VISE_LOG_INFO, "Play as: changing to %s", st.target == 0 ? "Lucia" : character_name(st.target));
        }
        const uint32_t ticket = start_change(st.target, st.heal, lucia);
        g->sw.submitted(ticket);
        menu_status_changed();
    }
    if (st.finished) {
        if (st.ok) {
            if (!g->last_was_repair)
                say(VISE_LOG_INFO, "Play as: Lucia is %s now", st.target == 0 ? "herself" : character_name(st.target));
        } else {
            say(VISE_LOG_WARN, "Play as: the change to %s did not finish (see above)", character_name(st.target));
        }
    }
    if (st.gave_up)
        say(VISE_LOG_WARN, "Play as: gave up changing to %s: for %.0f s Lucia could not be changed (not spawned, "
                           "dead, or a character switch running)", character_name(st.target), ls::play::Switcher::kGiveUp);

    // The row follows Lucia when no pick is pending (a failed pick, a reload).
    const int shown = g->sw.shown(look_actual());
    if (shown != g->play_shown) {
        if (g->play_row && g->sl) {
            g->sl->set_choice_index(g->play_row, shown);
            g->play_shown = shown;
        } else if (g->menu && !g->sliders) {
            g->labels_dirty = true;   // the -/+ row carries the name in its label
        }
    }
    std::string note;
    if (g->job.phase != Phase::Idle && !g->job.repair)
        note = g->job.target == 0 ? " | back to Lucia..." : std::string(" | becoming ") + character_name(g->job.target) + "...";
    else if (g->sw.desired >= 0 && !can)
        note = " | Play as waits for Lucia";
    if (note != g->play_note) {
        g->play_note = note;
        menu_status_changed();
    }
}

// ---------------------------------------------------------------- tick
void VISE_CALL on_tick(void*, double dt)
{
    if (!g) return;
    if (!(dt >= 0.0 && dt < 5.0)) dt = 0.0;
    attach_menu(dt);
    drain_commands();
    watch_presets(dt);
    const auto lucia = g->record_ok ? find_lucia() : LuciaTarget{};
    play_tick(dt, lucia.ped, lucia.active);
    apply_tick(dt, lucia.ped);   // shape the same ped on the same tick
    if (g->state_dirty) {
        g->state_save_timer -= dt;
        if (g->state_save_timer <= 0.0) save_state();
    }
    if (g->labels_wait > 0.0) g->labels_wait -= dt;
    if (g->labels_dirty) {
        if (g->labels_wait <= 0.0) rebuild_menu();
    } else if (g->menu) {
        if (g->status_dirty) register_status_row();
        if (g->values_dirty) push_values();
    }
}

}  // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    if (!vise_host_compatible(host)) return VISE_ERR_ABI_MISMATCH;
    // VISE hands over a zeroed info struct (offline_core.cpp: `info_ = {}`) and
    // expects the plugin to fill in `size` itself, so `info->size` is 0 here.
    if (!info || !host->register_tick) return VISE_ERR_INVALID_ARG;
    if (g) return VISE_ERR_ALREADY_REGISTERED;

    info->size = sizeof(vise_plugin_info_v1);
    info->abi_major = VISE_ABI_MAJOR;
    info->abi_minor = VISE_ABI_MINOR;
    info->name = vise_str_view_t{kName, std::strlen(kName)};
    info->version = vise_str_view_t{kVersion, std::strlen(kVersion)};
    info->author = vise_str_view_t{kAuthor, std::strlen(kAuthor)};

    g_cmd.reset();   // presses meant for an earlier instance in this module
    g = new (std::nothrow) Plugin();
    if (!g) return VISE_ERR_OUT_OF_MEMORY;
    g->host = host;

    const vise::Host api(host);
    g->natives = api.has_natives() && host->invoke_native != nullptr;
    if (!api.has_capability("script_tick")) {
        say(VISE_LOG_ERROR, "host has no script tick; plugin idle");
        return VISE_OK;
    }

    g->dir = module_dir() + L"\\lucia-shape";
    g->state_path = g->dir + L"\\lucia-shape-state.ini";
    load_state();
    load_config(true);
    if (!g->natives) {
        g->status = Status::NoNatives;
        say(VISE_LOG_ERROR, "VISE natives are unavailable; the plugin cannot find Lucia and will do nothing");
    }

    const vise_status_t s = host->register_tick(host->ctx, &on_tick, nullptr, &g->tick);
    if (s != VISE_OK) {
        say(VISE_LOG_ERROR, "register_tick failed: %s", vise_status_name(s));
        delete g;
        g = nullptr;
        return s;
    }
    say(VISE_LOG_INFO, "%s %s loaded; files in %s", kName, kVersion, narrow(g->dir).c_str());
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    if (!g) return;
    const vise_host_api_v1* h = host ? host : g->host;
    if (h && h->unregister_tick && vise_handle_valid(g->tick)) h->unregister_tick(h->ctx, g->tick);
    // Give Lucia her own values back if we still know her rig component
    // (SEH-guarded, and restore_one only writes where our value is still in place).
    if (g->api.ready && g->owned_count && ls::game::still_valid(g->api, g->ped)) {
        uint8_t enabled = 0, ready = 0;
        uint32_t dof_count = 0;
        if (ls::game::rig_info(g->api, g->ped.rig, enabled, ready, dof_count) && enabled == 1 && ready == 1)
            restore_all(g->ped.rig);
    }
    if (g->natives) {
        if (g->job.owns_req) release_outfit_request(g->job.req);
        release_model(g->job.model_req);
        if (g->job.coll_temp) coll_release(g->job.coll);
        coll_release(g->lucia_coll);
    }
    if (g->state_dirty) save_state();
    detach_menu();
    say(VISE_LOG_INFO, "unloaded");
    delete g;
    g = nullptr;
}
