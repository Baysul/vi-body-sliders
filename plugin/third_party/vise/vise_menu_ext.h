/*
 * vise-menu C11 extension ABI v1.1, copied from VISE
 * (plugins/vise-menu/src/plugin_menu_registry.hpp and
 * sdk/examples/custom_menu_plugin.cpp, commit 4a1ef8aeae1eb469cccce3335b045006b5866a70).
 * MIT License, Copyright (c) 2026 letilav0 -- see LICENSE in this directory.
 *
 * vise-menu exports `const vise_menu_ext_v1* vise_menu_get_ext_v1(void)`.
 * There is no label-update call: a plugin changes a label by registering a
 * new item and unregistering the old one. Small pages are rebuilt from the
 * registry every frame (menu_ui.cpp ensure_page_loaded), so new labels show
 * at once.
 *
 * vise_menu_sliders_v1 (below) is not upstream VISE: it comes from
 * ../../../vise-patch/vise-0.4.0-menu-sliders.patch, exported as
 * `vise_menu_get_sliders_v1`. The official vise-menu does not export it, and
 * the plugin then uses -/+ action rows. Play as works with either menu.
 * The smoke test also simulates the older player-switch table to verify
 * that the plugin never uses it.
 */
#ifndef LUCIA_SHAPE_VISE_MENU_EXT_H
#define LUCIA_SHAPE_VISE_MENU_EXT_H

#include "vise.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VISE_MENU_EXT_ABI_MAJOR 1
#define VISE_MENU_EXT_ABI_MINOR 1

typedef uint64_t vise_menu_ext_handle_t;

typedef void (VISE_CALL *vise_menu_action_fn)(void* user);
typedef void (VISE_CALL *vise_menu_toggle_fn)(void* user, int32_t enabled);

typedef struct vise_menu_ext_v1 {
    uint32_t size;
    uint16_t abi_major;
    uint16_t abi_minor;

    vise_status_t (VISE_CALL *register_submenu)(
        const char* page_id, const char* title, const char* description,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *unregister_submenu)(vise_menu_ext_handle_t handle);

    vise_status_t (VISE_CALL *register_action)(
        const char* page_id, const char* label, const char* description,
        vise_menu_action_fn fn, void* user, vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *register_toggle)(
        const char* page_id, const char* label, const char* description,
        int32_t initial_value, vise_menu_toggle_fn fn, void* user,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *unregister_item)(vise_menu_ext_handle_t handle);

    vise_status_t (VISE_CALL *set_toggle_state)(vise_menu_ext_handle_t handle, int32_t enabled);

    /* Appended in menu extension ABI 1.1. */
    int32_t (VISE_CALL *is_menu_open)(void);
} vise_menu_ext_v1;

typedef const vise_menu_ext_v1* (VISE_CALL *vise_menu_get_ext_v1_fn)(void);

static inline int vise_menu_ext_compatible(const vise_menu_ext_v1* ext)
{
    /* A 1.0 table (no is_menu_open) is still usable for everything else. */
    if (!ext || ext->size < offsetof(vise_menu_ext_v1, is_menu_open))
        return 0;
    if (ext->abi_major != VISE_MENU_EXT_ABI_MAJOR)
        return 0;
    return 1;
}

/* ---- patched vise-menu only: slider and choice rows ------------------------
 * Items share the registry above (pages are its submenus; unregister_item
 * removes them). Left/Right adjusts the row at once; `fn` then runs on the
 * game script thread, like actions. */
#define VISE_MENU_SLIDERS_ABI_MAJOR 1
#define VISE_MENU_SLIDERS_ABI_MINOR 0

typedef void (VISE_CALL *vise_menu_slider_fn)(void* user, float value);
typedef void (VISE_CALL *vise_menu_choice_fn)(void* user, int32_t index);

typedef struct vise_menu_sliders_v1 {
    uint32_t size;
    uint16_t abi_major;
    uint16_t abi_minor;

    /* min < max, step > 0 */
    vise_status_t (VISE_CALL *register_slider)(
        const char* page_id, const char* label, const char* description,
        float initial_value, float min_value, float max_value, float step,
        vise_menu_slider_fn fn, void* user, vise_menu_ext_handle_t* out_handle);

    /* Shows a value the plugin set itself (fn is not called). */
    vise_status_t (VISE_CALL *set_slider_value)(vise_menu_ext_handle_t handle, float value);

    /* 1..64 options */
    vise_status_t (VISE_CALL *register_choice)(
        const char* page_id, const char* label, const char* description,
        const char* const* options, uint32_t option_count, int32_t initial_index,
        vise_menu_choice_fn fn, void* user, vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *set_choice_index)(vise_menu_ext_handle_t handle, int32_t index);
} vise_menu_sliders_v1;

typedef const vise_menu_sliders_v1* (VISE_CALL *vise_menu_get_sliders_v1_fn)(void);

static inline int vise_menu_sliders_compatible(const vise_menu_sliders_v1* t)
{
    return t && t->size >= sizeof(vise_menu_sliders_v1) && t->abi_major == VISE_MENU_SLIDERS_ABI_MAJOR &&
           t->register_slider && t->set_slider_value && t->register_choice && t->set_choice_index;
}

/*
 * Legacy player switch (smoke test only),
 * exported as `vise_menu_get_player_v1`. Switches the local player to a new
 * ped of a model through vise-menu's own model changer, keeping the story
 * character hidden for the way back. Calls only queue or read; vise-menu does
 * the work on its script tick. One request runs at a time: a new one replaces
 * a queued one and is refused (ticket 0) while one runs.
 */
#define VISE_MENU_PLAYER_ABI_MAJOR 1
#define VISE_MENU_PLAYER_ABI_MINOR 0

#define VISE_MENU_PLAYER_SEAMLESS 0x1u   /* spawn out of sight, swap in place in one tick */

#define VISE_MENU_PLAYER_UNKNOWN 0       /* no such ticket (or a newer one replaced it) */
#define VISE_MENU_PLAYER_QUEUED 1
#define VISE_MENU_PLAYER_RUNNING 2
#define VISE_MENU_PLAYER_DONE 3          /* the player is now that model / the story character */
#define VISE_MENU_PLAYER_FAILED 4        /* see vise-menu's toast and vise.log */

typedef struct vise_menu_player_v1 {
    uint32_t size;
    uint16_t abi_major;
    uint16_t abi_minor;

    /* Become a new ped of `model_hash64` (64-bit model hash). Returns a ticket, 0 if refused. */
    uint32_t (VISE_CALL *become_model)(uint64_t model_hash64, const char* label, uint32_t flags);

    /* Back to the story character hidden by become_model. Returns a ticket, 0 if refused. */
    uint32_t (VISE_CALL *restore_protagonist)(uint32_t flags);

    /* VISE_MENU_PLAYER_* state of a ticket. */
    int32_t (VISE_CALL *request_state)(uint32_t ticket);

    /* 1 while the player is a ped made by the model changer and the story character is hidden. */
    int32_t (VISE_CALL *is_morphed)(void);
} vise_menu_player_v1;

typedef const vise_menu_player_v1* (VISE_CALL *vise_menu_get_player_v1_fn)(void);

static inline int vise_menu_player_compatible(const vise_menu_player_v1* t)
{
    return t && t->size >= sizeof(vise_menu_player_v1) && t->abi_major == VISE_MENU_PLAYER_ABI_MAJOR &&
           t->become_model && t->restore_protagonist && t->request_state && t->is_morphed;
}

#ifdef __cplusplus
}
#endif

#endif
