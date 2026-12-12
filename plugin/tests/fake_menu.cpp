// A stand-in vise-menu.asi for the wine smoke test: implements the menu
// extension table and lets the test press items by label. Built with
// /DFAKE_FULL it also has the patched vise-menu's slider/choice rows and
// player-switch table (those rows are labelled "<label>: <value>").
#include <vise_menu_ext.h>

#include <cstdio>
#include <cstring>

namespace {

struct Item {
    vise_menu_ext_handle_t h = 0;
    bool toggle = false;
    char label[96] = {};
    vise_menu_action_fn action = nullptr;
    vise_menu_toggle_fn tog = nullptr;
    void* user = nullptr;
#ifdef FAKE_FULL
    char base[64] = {};
    vise_menu_slider_fn slider = nullptr;
    vise_menu_choice_fn choice = nullptr;
    char options[8][24] = {};
    int option_count = 0;
#endif
};

Item g_items[512];
int g_count = 0;
vise_menu_ext_handle_t g_next = 1;
int g_submenus = 0;

vise_status_t VISE_CALL reg_sub(const char*, const char*, const char*, vise_menu_ext_handle_t* out)
{
    ++g_submenus;
    *out = g_next++;
    return VISE_OK;
}

vise_status_t VISE_CALL unreg_sub(vise_menu_ext_handle_t)
{
    --g_submenus;
    return VISE_OK;
}

vise_status_t add(const char* label, bool toggle, vise_menu_action_fn a, vise_menu_toggle_fn t, void* user,
                  vise_menu_ext_handle_t* out)
{
    if (g_count >= 512) return VISE_ERR_OUT_OF_MEMORY;
    Item& it = g_items[g_count++];
    it = Item{};
    it.h = g_next++;
    it.toggle = toggle;
    std::snprintf(it.label, sizeof it.label, "%s", label);
    it.action = a;
    it.tog = t;
    it.user = user;
    *out = it.h;
    return VISE_OK;
}

vise_status_t VISE_CALL reg_action(const char*, const char* label, const char*, vise_menu_action_fn fn, void* user,
                                   vise_menu_ext_handle_t* out)
{
    return add(label, false, fn, nullptr, user, out);
}

vise_status_t VISE_CALL reg_toggle(const char*, const char* label, const char*, int32_t, vise_menu_toggle_fn fn,
                                   void* user, vise_menu_ext_handle_t* out)
{
    return add(label, true, nullptr, fn, user, out);
}

vise_status_t VISE_CALL unreg_item(vise_menu_ext_handle_t h)
{
    for (int i = 0; i < g_count; ++i) {
        if (g_items[i].h == h) {
            for (int j = i + 1; j < g_count; ++j) g_items[j - 1] = g_items[j];
            --g_count;
            return VISE_OK;
        }
    }
    return VISE_ERR_NOT_FOUND;
}

vise_status_t VISE_CALL set_toggle(vise_menu_ext_handle_t, int32_t)
{
    return VISE_OK;
}

int32_t VISE_CALL is_open(void)
{
    return 0;
}

const vise_menu_ext_v1 kTable = {
    sizeof(vise_menu_ext_v1), VISE_MENU_EXT_ABI_MAJOR, VISE_MENU_EXT_ABI_MINOR, reg_sub, unreg_sub, reg_action,
    reg_toggle, unreg_item, set_toggle, is_open,
};

#ifdef FAKE_FULL
Item* find(vise_menu_ext_handle_t h)
{
    for (int i = 0; i < g_count; ++i)
        if (g_items[i].h == h) return &g_items[i];
    return nullptr;
}

void show_slider(Item& it, float v)
{
    std::snprintf(it.label, sizeof it.label, "%s: %.2f", it.base, v);
}

void show_choice(Item& it, int i)
{
    if (i < 0 || i >= it.option_count) i = 0;
    std::snprintf(it.label, sizeof it.label, "%s: %s", it.base, it.options[i]);
}

vise_status_t VISE_CALL reg_slider(const char*, const char* label, const char*, float v, float lo, float hi, float step,
                                   vise_menu_slider_fn fn, void* user, vise_menu_ext_handle_t* out)
{
    if (!(lo < hi) || !(step > 0)) return VISE_ERR_INVALID_ARG;
    const vise_status_t s = add(label, false, nullptr, nullptr, user, out);
    if (s != VISE_OK) return s;
    Item& it = g_items[g_count - 1];
    std::snprintf(it.base, sizeof it.base, "%s", label);
    it.slider = fn;
    show_slider(it, v);
    return VISE_OK;
}

vise_status_t VISE_CALL set_slider(vise_menu_ext_handle_t h, float v)
{
    Item* it = find(h);
    if (!it || !it->slider) return VISE_ERR_NOT_FOUND;
    show_slider(*it, v);
    return VISE_OK;
}

vise_status_t VISE_CALL reg_choice(const char*, const char* label, const char*, const char* const* options,
                                   uint32_t count, int32_t index, vise_menu_choice_fn fn, void* user,
                                   vise_menu_ext_handle_t* out)
{
    if (count == 0 || count > 64) return VISE_ERR_INVALID_ARG;
    const vise_status_t s = add(label, false, nullptr, nullptr, user, out);
    if (s != VISE_OK) return s;
    Item& it = g_items[g_count - 1];
    std::snprintf(it.base, sizeof it.base, "%s", label);
    it.choice = fn;
    it.option_count = count > 8 ? 8 : static_cast<int>(count);
    for (int i = 0; i < it.option_count; ++i) std::snprintf(it.options[i], sizeof it.options[i], "%s", options[i]);
    show_choice(it, index);
    return VISE_OK;
}

vise_status_t VISE_CALL set_choice(vise_menu_ext_handle_t h, int32_t i)
{
    Item* it = find(h);
    if (!it || !it->choice) return VISE_ERR_NOT_FOUND;
    show_choice(*it, i);
    return VISE_OK;
}

const vise_menu_sliders_v1 kSliders = {
    sizeof(vise_menu_sliders_v1), VISE_MENU_SLIDERS_ABI_MAJOR, VISE_MENU_SLIDERS_ABI_MINOR,
    reg_slider, set_slider, reg_choice, set_choice,
};

int g_player_calls = 0;
uint32_t g_ticket = 0;

uint32_t VISE_CALL become(uint64_t, const char*, uint32_t)
{
    ++g_player_calls;
    return ++g_ticket;
}

uint32_t VISE_CALL restore(uint32_t)
{
    ++g_player_calls;
    return ++g_ticket;
}

int32_t VISE_CALL request_state(uint32_t)
{
    return VISE_MENU_PLAYER_RUNNING;
}

int32_t VISE_CALL morphed(void)
{
    return 0;
}

const vise_menu_player_v1 kPlayer = {
    sizeof(vise_menu_player_v1), VISE_MENU_PLAYER_ABI_MAJOR, VISE_MENU_PLAYER_ABI_MINOR,
    become, restore, request_state, morphed,
};
#endif

}  // namespace

extern "C" __declspec(dllexport) const vise_menu_ext_v1* VISE_CALL vise_menu_get_ext_v1(void)
{
    return &kTable;
}

#ifdef FAKE_FULL
extern "C" __declspec(dllexport) const vise_menu_sliders_v1* VISE_CALL vise_menu_get_sliders_v1(void)
{
    return &kSliders;
}

extern "C" __declspec(dllexport) const vise_menu_player_v1* VISE_CALL vise_menu_get_player_v1(void)
{
    return &kPlayer;
}

// Player-switch requests made (the smoke host has no game: expected 0).
extern "C" __declspec(dllexport) int fake_player_calls(void)
{
    return g_player_calls;
}
#endif

extern "C" __declspec(dllexport) int fake_menu_count(void)
{
    return g_count;
}

extern "C" __declspec(dllexport) const char* fake_menu_label(int i)
{
    return (i >= 0 && i < g_count) ? g_items[i].label : "";
}

extern "C" __declspec(dllexport) int fake_menu_submenus(void)
{
    return g_submenus;
}

// Presses the first item whose label starts with `prefix`: toggles get
// `value`, sliders `value`/100, choices option `value` (as Left/Right would).
extern "C" __declspec(dllexport) int fake_menu_press(const char* prefix, int value)
{
    for (int i = 0; i < g_count; ++i) {
        Item& it = g_items[i];
        if (std::strncmp(it.label, prefix, std::strlen(prefix)) != 0) continue;
#ifdef FAKE_FULL
        if (it.slider) {
            show_slider(it, value / 100.0f);
            it.slider(it.user, value / 100.0f);
            return 1;
        }
        if (it.choice) {
            show_choice(it, value);
            it.choice(it.user, value);
            return 1;
        }
#endif
        if (it.toggle) it.tog(it.user, value);
        else it.action(it.user);
        return 1;
    }
    return 0;
}
