/* SPDX-License-Identifier: GPL-3.0-or-later
 * Funções da extensão fmod_gms usada pelo jogo. Só traduzem argumentos para a interface
 * aud_* da plataforma (FMOD Studio do usuário no PC, mini-engine no PS3).
 * Assinaturas deduzidas dos pontos de chamada no bytecode (docs/audio.md). */
#include "bi.h"
#include "../platform/platform.h"

BI(fmod_init) { R_REAL(aud_init(argc > 0 ? AI(argc, argv, 0) : 256)); }
BI(fmod_destroy) { UNUSED_ARGS; aud_shutdown(); return v_undef(); }
BI(fmod_update) { UNUSED_ARGS; aud_update(); return v_undef(); }
BI(fmod_bank_load) { R_BOOL(aud_bank_load(AS(argc, argv, 0))); }
BI(fmod_bank_load_sample_data) { R_BOOL(aud_bank_load_samples(AS(argc, argv, 0))); }
BI(fmod_set_num_listeners) { aud_set_num_listeners(AI(argc, argv, 0)); return v_undef(); }
/* (índice, x, y) */
BI(fmod_set_listener_attributes) { aud_set_listener(AI(argc, argv, 0), AR(argc, argv, 1), AR(argc, argv, 2)); return v_undef(); }
/* (nome, valor, ignorar velocidade de seek) */
BI(fmod_set_parameter) { aud_set_global_param(AS(argc, argv, 0), AR(argc, argv, 1), AB(argc, argv, 2)); return v_undef(); }
BI(fmod_get_parameter) { R_REAL(aud_get_global_param(AS(argc, argv, 0))); }
BI(fmod_event_one_shot) { aud_event_oneshot(AS(argc, argv, 0), 0, 0, 0); return v_undef(); }
/* (caminho, x, y) */
BI(fmod_event_one_shot_3d) { aud_event_oneshot(AS(argc, argv, 0), argc >= 3, AR(argc, argv, 1), AR(argc, argv, 2)); return v_undef(); }
BI(fmod_event_create_instance) { R_REAL(aud_event_create(AS(argc, argv, 0))); }
BI(fmod_event_get_length) { R_REAL(aud_event_length(AS(argc, argv, 0))); }
/* instância inválida (ex.: o jogo passa uma string por engano em um ponto) vira 0 */
static int inst_arg(int argc, Value* argv) { return (argc > 0 && v_is_number(argv[0])) ? AI(argc, argv, 0) : 0; }
BI(fmod_event_instance_play) { aud_inst_start(inst_arg(argc, argv)); return v_undef(); }
/* (instância, imediato) */
BI(fmod_event_instance_stop) { aud_inst_stop(inst_arg(argc, argv), argc >= 2 ? AB(argc, argv, 1) : 1); return v_undef(); }
BI(fmod_event_instance_release) { aud_inst_release(inst_arg(argc, argv)); return v_undef(); }
BI(fmod_event_instance_is_playing) { R_BOOL(aud_inst_playing(inst_arg(argc, argv))); }
/* (instância, nome, valor, ignorar seek) */
BI(fmod_event_instance_set_parameter) {
    aud_inst_set_param(inst_arg(argc, argv), AS(argc, argv, 1), AR(argc, argv, 2), AB(argc, argv, 3));
    return v_undef();
}
BI(fmod_event_instance_get_parameter) { R_REAL(aud_inst_get_param(inst_arg(argc, argv), AS(argc, argv, 1))); }
BI(fmod_event_instance_set_paused) { aud_inst_set_paused(inst_arg(argc, argv), AB(argc, argv, 1)); return v_undef(); }
BI(fmod_event_instance_get_paused) { R_BOOL(aud_inst_get_paused(inst_arg(argc, argv))); }
BI(fmod_event_instance_set_paused_all) { aud_inst_set_paused_all(AB(argc, argv, 0)); return v_undef(); }
/* (instância, x, y) */
BI(fmod_event_instance_set_3d_attributes) { aud_inst_set_3d(inst_arg(argc, argv), AR(argc, argv, 1), AR(argc, argv, 2)); return v_undef(); }
BI(fmod_event_instance_set_timeline_pos) { aud_inst_set_timeline(inst_arg(argc, argv), AI(argc, argv, 1)); return v_undef(); }
BI(fmod_event_instance_get_timeline_pos) { R_REAL(aud_inst_get_timeline(inst_arg(argc, argv))); }

const BuiltinEntry bi_audio_tab[] = {
    REG(fmod_init), REG(fmod_destroy), REG(fmod_update), REG(fmod_bank_load), REG(fmod_bank_load_sample_data),
    REG(fmod_set_num_listeners), REG(fmod_set_listener_attributes), REG(fmod_set_parameter), REG(fmod_get_parameter),
    REG(fmod_event_one_shot), REG(fmod_event_one_shot_3d), REG(fmod_event_create_instance), REG(fmod_event_get_length),
    REG(fmod_event_instance_play), REG(fmod_event_instance_stop), REG(fmod_event_instance_release),
    REG(fmod_event_instance_is_playing), REG(fmod_event_instance_set_parameter), REG(fmod_event_instance_get_parameter),
    REG(fmod_event_instance_set_paused), REG(fmod_event_instance_get_paused), REG(fmod_event_instance_set_paused_all),
    REG(fmod_event_instance_set_3d_attributes), REG(fmod_event_instance_set_timeline_pos),
    REG(fmod_event_instance_get_timeline_pos),
    { 0, 0 }
};
