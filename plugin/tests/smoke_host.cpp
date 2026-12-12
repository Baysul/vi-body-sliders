// Windows smoke test (runs under wine, never inside the game):
//  1. loads lucia-shape.asi with a fake VISE host, ticks it, shuts it down;
//  2. checks that the SEH guards in game.cpp turn bad game addresses into
//     clean failures instead of crashes.
//   smoke_host.exe <lucia-shape.asi> [<fake vise-menu.asi> [full]]
// "full": the fake vise-menu has slider/choice rows and the player switch.
#include "../src/game.hpp"

#include <vise.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>
#include <cstring>

namespace {

int g_fail = 0;
#define CHECK(c)                                                         \
    do {                                                                 \
        if (!(c)) {                                                      \
            ++g_fail;                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);     \
        }                                                                \
    } while (0)

vise_tick_fn g_tick = nullptr;
void* g_tick_user = nullptr;
int g_natives = 0;

void VISE_CALL host_log(void*, vise_log_level_t level, vise_str_view_t m)
{
    std::printf("vise.log[%d] %.*s\n", static_cast<int>(level), static_cast<int>(m.len), m.data);
}

vise_status_t VISE_CALL host_register_tick(void*, vise_tick_fn fn, void* user, vise_handle_t* out)
{
    g_tick = fn;
    g_tick_user = user;
    *out = vise_handle_t{1, 1};
    return VISE_OK;
}

vise_status_t VISE_CALL host_unregister_tick(void*, vise_handle_t)
{
    g_tick = nullptr;
    return VISE_OK;
}

vise_status_t VISE_CALL host_query(void*, vise_str_view_t name, int32_t* present)
{
    *present = (name.len == 11 && std::memcmp(name.data, "script_tick", 11) == 0) ||
               (name.len == 7 && std::memcmp(name.data, "natives", 7) == 0);
    return VISE_OK;
}

vise_status_t VISE_CALL host_register_ui(void*, vise_str_view_t, vise_ui_fn, void*, vise_handle_t*)
{
    return VISE_ERR_NOT_SUPPORTED;
}

vise_status_t VISE_CALL host_unregister_ui(void*, vise_handle_t)
{
    return VISE_ERR_NOT_SUPPORTED;
}

vise_status_t VISE_CALL host_invoke(void*, uint64_t, vise_native_ctx_v1* c)
{
    ++g_natives;
    c->return_count = 0;
    return VISE_ERR_UNAVAILABLE;
}

vise_status_t VISE_CALL host_invoke_if(void*, uint32_t, uint32_t, vise_native_ctx_v1*)
{
    return VISE_ERR_NOT_SUPPORTED;
}

vise_status_t VISE_CALL host_resolve(void*, vise_str_view_t, uint64_t*)
{
    return VISE_ERR_NOT_FOUND;
}

void seh_guards()
{
    // A fake "game" at an address that is not mapped: every call must fail cleanly.
    ls::game::Api api;
    api.base = 0x00007FF000000000ull;
    api.ready = true;
    float v = 1.0f;
    bool present = true;
    CHECK(!ls::game::rig_get(api, 0x00007FF100000000ull, 0xB65F7951u, v, present));
    CHECK(!ls::game::rig_set(api, 0x00007FF100000000ull, 0xB65F7951u, 0.5f));
    uint8_t e8 = 1, e9 = 1;
    uint32_t dofs = 1;
    CHECK(!ls::game::rig_info(api, 0x00007FF100000000ull, e8, e9, dofs));
    const uint64_t h[2] = {1, 2};
    ls::game::PedRig pr;
    CHECK(!ls::game::resolve_ped_rig(api, h, pr));
    CHECK(!ls::game::still_valid(api, ls::game::PedRig{0x00007FF200000000ull, 5, 0x00007FF300000000ull, 0x00007FF400000000ull}));
    char msg[256];
    CHECK(!ls::game::verify_base_record(api, msg, sizeof msg));
    std::printf("verify_base_record on a bad image: %s\n", msg);
    // Outfit pool, catalog, and direct model-outfit helpers on a bad image: clean false, no crash.
    uint64_t out_pairs[4] = {};
    uint32_t out_count = 99;
    CHECK(!ls::game::collection_pairs(api, 0x00010000u, out_pairs, 4, out_count) && out_count == 0);
    uint64_t req_lo = 1;
    uint32_t req_hi = 1;
    CHECK(!ls::game::collection_request(api, 0x00010000u, req_lo, req_hi) && req_lo == 0 && req_hi == 0);
    uint32_t cat = 1;
    CHECK(!ls::game::item_category(api, 0x12345678u, cat) && cat == 0);
    req_lo = 1;
    req_hi = 1;
    CHECK(!ls::game::request_model_outfit(api, 0x95460BFDB3907738ULL, 0x022CF4F6u, req_lo, req_hi) &&
          req_lo == 0 && req_hi == 0);
    // init() in a process without the game image: "not found yet" (0), never -1.
    char why[256];
    ls::game::Api real;
    CHECK(ls::game::init(real, why, sizeof why) == 0);
    std::printf("init without the game: %s\n", why);
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::printf("usage: smoke_host <lucia-shape.asi>\n");
        return 2;
    }
    seh_guards();

    // Optional fake vise-menu.asi (same directory as the plugin), loaded first
    // so the plugin finds it with GetModuleHandleW(L"vise-menu.asi").
    using CountFn = int (*)();
    using LabelFn = const char* (*)(int);
    using PressFn = int (*)(const char*, int);
    CountFn menu_count = nullptr;
    LabelFn menu_label = nullptr;
    PressFn menu_press = nullptr;
    CountFn player_calls = nullptr;
    const bool full = argc >= 4 && std::strcmp(argv[3], "full") == 0;
    if (argc >= 3) {
        HMODULE fm = LoadLibraryA(argv[2]);
        CHECK(fm != nullptr);
        if (fm) {
            menu_count = reinterpret_cast<CountFn>(GetProcAddress(fm, "fake_menu_count"));
            menu_label = reinterpret_cast<LabelFn>(GetProcAddress(fm, "fake_menu_label"));
            menu_press = reinterpret_cast<PressFn>(GetProcAddress(fm, "fake_menu_press"));
            player_calls = reinterpret_cast<CountFn>(GetProcAddress(fm, "fake_player_calls"));
        }
        CHECK(full == (player_calls != nullptr));
    }

    HMODULE m = LoadLibraryA(argv[1]);
    CHECK(m != nullptr);
    if (!m) return 1;
    auto init = reinterpret_cast<vise_plugin_entry_fn>(GetProcAddress(m, "vise_plugin_init"));
    auto shutdown = reinterpret_cast<vise_plugin_shutdown_fn>(GetProcAddress(m, "vise_plugin_shutdown"));
    CHECK(init && shutdown);
    if (!init || !shutdown) return 1;

    vise_host_api_v1 host{};
    host.size = sizeof host;
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    host.log = host_log;
    host.register_tick = host_register_tick;
    host.unregister_tick = host_unregister_tick;
    host.query_capability = host_query;
    host.register_ui = host_register_ui;
    host.unregister_ui = host_unregister_ui;
    host.invoke_native = host_invoke;
    host.invoke_interface = host_invoke_if;
    host.resolve_native_name = host_resolve;

    // Real VISE passes a zeroed info struct (offline_core.cpp `info_ = {}`) and
    // reads `size` back: the plugin must fill it in, not require it.
    vise_plugin_info_v1 info{};
    CHECK(init(&host, &info) == VISE_OK);
    CHECK(info.size == sizeof info);
    CHECK(info.abi_major == VISE_ABI_MAJOR);
    std::printf("plugin: %.*s %.*s\n", static_cast<int>(info.name.len), info.name.data,
                static_cast<int>(info.version.len), info.version.data);
    CHECK(g_tick != nullptr);
    auto run = [&](int frames) {
        for (int i = 0; i < frames && g_tick; ++i) g_tick(g_tick_user, 1.0 / 60.0);
    };
    auto dump = [&](const char* when) {
        if (!menu_count) return;
        std::printf("menu %s:\n", when);
        for (int i = 0; i < menu_count(); ++i) std::printf("  | %s\n", menu_label(i));
    };
    auto has = [&](const char* label) {   // exact label, or prefix when it ends in '/'
        const std::size_t n = std::strlen(label);
        const bool prefix = n && label[n - 1] == '/';
        for (int i = 0; menu_count && i < menu_count(); ++i)
            if (prefix ? std::strncmp(menu_label(i), label, n) == 0 : std::strcmp(menu_label(i), label) == 0) return true;
        return false;
    };
    run(120);
    if (menu_press && full) {
        dump("after start (slider rows)");
        CHECK(has("Play as: Lucia"));
        CHECK(has("Lower body preset: base"));
        CHECK(has("Butt: 0.00"));
        CHECK(has("Bust size: 1.00"));
        CHECK(menu_press("Butt:", 15));
        CHECK(menu_press("Play as", 2));   // Mandy
        run(120);
        dump("after picks");
        CHECK(has("Butt: 0.15"));
        CHECK(has("Play as: Mandy"));      // no game: the pick waits, the row keeps it
        CHECK(has("Status: waiting for the game"));
        CHECK(menu_press("Reset adjustments", 0));
        run(30);
        CHECK(has("Butt: 0.00"));
        CHECK(player_calls() == 0);        // Play as no longer uses vise-menu's player table
    } else if (menu_press) {
        dump("after start");
        CHECK(has("Preset: base  (1/"));
        CHECK(has("Butt +   +0.00"));
        CHECK(has("Play as: Lucia  - next"));   // works without the patched vise-menu too
        CHECK(menu_press("Play as: ", 0));
        // Three quick presses (between frames, as vise-menu delivers them), then a pause.
        for (int i = 0; i < 3; ++i) {
            CHECK(menu_press("Butt +", 0));
            run(1);
        }
        CHECK(menu_press("Hips -", 0));
        CHECK(menu_press("Lower body size +", 0));
        CHECK(menu_press("Preset: ", 0));
        CHECK(menu_press("Preset: ", 0));
        run(60);
        dump("after presses");
        CHECK(has("Butt +   +0.15"));
        CHECK(has("Hips -   -0.05"));
        CHECK(has("Lower body size +   1.10x"));
        CHECK(has("Preset: curvy  (3/"));
        CHECK(has("Play as: Vicki  - next"));   // no game: the pick waits, the row keeps it
        CHECK(menu_press("Preset: previous", 0));
        CHECK(menu_press("Apply shape", 0));
        run(150);   // past the 1.5 s state-save debounce
        CHECK(has("Preset: natural  (2/"));
        CHECK(has("Status: waiting for the game"));   // no game image in the smoke test
        CHECK(menu_press("Reset adjustments", 0));
        run(30);
        CHECK(has("Butt +   +0.00"));
        CHECK(has("Lower body size +   1.00x"));
        dump("after reset + off");
    }
    run(1200);   // 20 s more: menu retry window, file watch, game-image retries
    std::printf("ticks done; native calls made: %d (expected 0: no game image)\n", g_natives);
    CHECK(g_natives == 0);
    shutdown(&host);
    CHECK(g_tick == nullptr);
    FreeLibrary(m);
    std::printf("%s\n", g_fail ? "SMOKE FAILED" : "SMOKE OK");
    return g_fail ? 1 : 0;
}
