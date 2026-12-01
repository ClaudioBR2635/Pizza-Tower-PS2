/* SPDX-License-Identifier: GPL-3.0-or-later
 * Stubs: extensões nativas (Steamworks, gameframe), áudio legado,
 * partículas e funções de console. Devolvem valores neutros. */
#include "bi.h"

static int32_t g_next_handle = 1;

BI(stub_zero) { UNUSED_ARGS; R_REAL(0); }
BI(stub_false) { UNUSED_ARGS; R_BOOL(0); }
BI(stub_one) { UNUSED_ARGS; R_REAL(1); }
BI(stub_undef) { UNUSED_ARGS; return v_undef(); }
BI(stub_handle) { UNUSED_ARGS; R_REAL(g_next_handle++); }
BI(stub_str) { UNUSED_ARGS; return v_str(""); }
BI(stub_minus1) { UNUSED_ARGS; R_REAL(-1); }

const BuiltinEntry bi_stub_tab[] = {
    /* áudio legado */
    REGN("audio_play_sound", stub_handle), REGN("audio_stop_sound", stub_zero), REGN("audio_stop_all", stub_zero),
    REGN("audio_pause_sound", stub_zero), REGN("audio_resume_sound", stub_zero), REGN("audio_pause_all", stub_zero),
    REGN("audio_resume_all", stub_zero), REGN("audio_sound_gain", stub_zero), REGN("audio_sound_get_gain", stub_one),
    REGN("audio_set_master_gain", stub_zero), REGN("audio_sound_set_track_position", stub_zero),
    REGN("audio_sound_get_track_position", stub_zero), REGN("audio_get_listener_count", stub_one),
    REGN("audio_get_listener_info", stub_undef),
    /* Steamworks */
    REGN("steam_initialised", stub_false), REGN("steam_stats_ready", stub_false), REGN("steam_update", stub_zero),
    REGN("steam_get_achievement", stub_false), REGN("steam_set_achievement", stub_zero),
    REGN("steam_is_screenshot_requested", stub_false), REGN("steam_send_screenshot", stub_zero),
    REGN("steam_utils_is_steam_running_on_steam_deck", stub_false),
    /* gameframe (janela sem borda do PC) */
    REGN("gameframe_set_shadow", stub_zero), REGN("gameframe_get_shadow", stub_false),
    REGN("gameframe_syscommand_raw", stub_zero), REGN("gameframe_mouse_in_window_raw", stub_false),
    REGN("gameframe_is_natively_minimized_raw", stub_false), REGN("gameframe_init_raw_raw", stub_zero),
    REGN("gameframe_get_monitors_2", stub_zero), REGN("gameframe_get_monitors_1_raw", stub_zero),
    REGN("gameframe_get_double_click_time_raw", stub_zero), REGN("gameframe_check_native_extension", stub_false),
    /* Switch */
    REGN("switch_get_operation_mode", stub_zero), REGN("switch_controller_support_show", stub_zero),
    REGN("switch_controller_support_set_singleplayer_only", stub_zero),
    REGN("switch_controller_support_set_player_min", stub_zero),
    REGN("switch_controller_support_set_player_max", stub_zero),
    REGN("switch_controller_support_get_selected_id", stub_minus1),
    REGN("switch_controller_set_supported_styles", stub_zero), REGN("switch_controller_joycon_set_holdtype", stub_zero),
    /* partículas (M3) */
    REGN("part_system_create", stub_handle), REGN("part_system_destroy", stub_zero), REGN("part_system_depth", stub_zero),
    REGN("part_type_create", stub_handle), REGN("part_type_destroy", stub_zero), REGN("part_type_sprite", stub_zero),
    REGN("part_type_scale", stub_zero), REGN("part_type_life", stub_zero), REGN("part_type_speed", stub_zero),
    REGN("part_emitter_create", stub_handle), REGN("part_emitter_destroy", stub_zero),
    REGN("part_emitter_region", stub_zero), REGN("part_emitter_burst", stub_zero),
    REGN("part_particles_clear", stub_zero),
    /* tiles legados */
    REGN("layer_tile_visible", stub_zero), REGN("layer_tile_get_x", stub_zero), REGN("layer_tile_get_y", stub_zero),
    REGN("layer_tile_get_region", stub_undef), REGN("layer_tile_get_xscale", stub_one),
    REGN("layer_tile_get_yscale", stub_one), REGN("layer_tile_destroy", stub_zero),
    /* diversos */
    REGN("screen_save", stub_zero), 
    REGN("sprite_add", stub_minus1), REGN("sprite_delete", stub_zero), REGN("sprite_duplicate", stub_minus1),
    { NULL, NULL }
};
