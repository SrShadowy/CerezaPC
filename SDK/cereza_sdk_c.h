/* cereza_sdk_c.h — the C entry points of the CerezaPC mini-SDK, for the C side of the port (src/hooks, src/runtime).
 * Each one forwards to the C++ function named beside it (namespace cereza::sdk); the logic, the offsets and the guest
 * addresses stay in src/sdk. Budget: <= 120 lines. */
#ifndef CEREZA_SDK_C_H
#define CEREZA_SDK_C_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* graphics/model_lod.hpp */
int32_t cereza_sdk_model_lod_forced_level(uint32_t game_model_lod, int32_t game_level);   /* model_lod_forced_level */
uint64_t cereza_sdk_model_lod_selector(void);                                              /* find_model_lod_selector */

/* core/time.hpp */
typedef struct CerezaSteadyStep {      /* SteadyFrameStep; start it as {1.0f, 0.0f, 0} */
    float held;
    float candidate;
    uint32_t run;
} CerezaSteadyStep;
typedef struct CerezaTimeProbe {
    float measured_ms;
    float target_period_ms;
    float frame_step;
    float clock_override;
} CerezaTimeProbe;

/* apply_real_time_frame_step */
int cereza_sdk_time_apply_real_step(uint64_t time_manager_vaddr, int fallback_to_one, float requested_step);
int cereza_sdk_time_apply_steady_step(uint64_t time_manager_vaddr, CerezaSteadyStep *state);  /* apply_steady_frame_step */
int cereza_sdk_time_apply_fixed_step(uint64_t time_manager_vaddr, float step);           /* apply_fixed_frame_step */
int cereza_sdk_time_in_30fps_mode(uint32_t fixed_rate_arg, float requested_step);          /* game_in_30fps_mode */
int cereza_sdk_time_clock_override(float *out_value);                                      /* read_game_clock_override */
int cereza_sdk_time_probe(uint64_t time_manager_vaddr, CerezaTimeProbe *out);              /* read_time_probe */

/* core/runtime.hpp — enderecos descobertos/capturados com o jogo aberto */
int cereza_sdk_runtime_init(void);                                              /* runtime_initialize */
void cereza_sdk_runtime_reset(void);                                            /* runtime_reset */
uint64_t cereza_sdk_runtime_resolve(uint32_t address_id);                        /* runtime_resolve */
int cereza_sdk_runtime_ready(uint32_t address_id);                               /* runtime_is_ready */
int cereza_sdk_runtime_capture(uint32_t address_id, uint64_t guest_vaddr);        /* runtime_capture */
uint64_t cereza_sdk_runtime_read_pointer(uint64_t guest_vaddr);                   /* runtime_read_pointer */
int cereza_sdk_runtime_probe(uint64_t guest_vaddr, uint64_t size);                /* runtime_probe */
uint64_t cereza_sdk_runtime_anchor(uint32_t anchor_id);                           /* runtime_anchor */
uint64_t cereza_sdk_runtime_find_signature(uint32_t signature_id);                /* runtime_find_signature */

/* storage/saves.hpp — biblioteca de saves no host */
uint32_t cereza_sdk_save_count(const char *save_dir);                             /* storage_count_slots */
int cereza_sdk_save_area_name(const char *save_dir, uint32_t slot, char *out, uint32_t cap);

/* gameplay/world.hpp — capitulo/mapa ao vivo (enderecos capturados no runtime) */
typedef struct CerezaWorldSnapshot {
    uint32_t chapter;
    uint32_t map_id;
    char map_key[32];
    char chapter_key[32];
    char map_name[64];
    uint8_t chapter_valid;
    uint8_t map_id_valid;
    uint8_t name_valid;
    uint8_t reserved[5];
} CerezaWorldSnapshot;

int cereza_sdk_world_read(CerezaWorldSnapshot *out);                              /* read_world_state */
int cereza_sdk_world_map_key(uint32_t map_id, char *out, uint32_t cap);            /* format_map_key */
int cereza_sdk_world_chapter_key(uint32_t chapter, char *out, uint32_t cap);       /* format_chapter_key */

/* gameplay/state.hpp — vida, itens, condicoes e horas (enderecos capturados na F4) */
typedef struct CerezaGameStateSnapshot {
    float cereza_health;
    float magic_gauge;
    float cheshire_stamina;
    uint32_t cereza_condition;
    uint32_t cheshire_condition;
    uint32_t item_count;
    uint32_t play_time_seconds;
    uint8_t health_valid;
    uint8_t magic_valid;
    uint8_t stamina_valid;
    uint8_t cereza_cond_valid;
    uint8_t cheshire_cond_valid;
    uint8_t items_valid;
    uint8_t play_time_valid;
    uint8_t reserved;
} CerezaGameStateSnapshot;

int cereza_sdk_game_state_read(CerezaGameStateSnapshot *out);                     /* read_game_state */
int cereza_sdk_game_state_play_time(uint32_t seconds, char *out, uint32_t cap);    /* format_play_time */

/* core/probe.hpp — dump numerico CZSP1 para tools/qa/state_probe.py (QA apenas) */
uint64_t cereza_sdk_probe_dump(const char *path, uint64_t guest_vaddr, uint64_t size);

/* Telemetria da pagina "Infos" do launcher (src/sdk/infos_export.cpp) */
/* Escreve logs/infos.txt em key=value. tick() e chamado por frame e grava a cada
 * WT_INFOS_EVERY quadros (padrao 600); so atua se CEREZA_INFOS_FILE estiver definido. */
int cereza_sdk_infos_write(const char *path);
void cereza_sdk_infos_tick(void);

#ifdef __cplusplus
}
#endif

#endif /* CEREZA_SDK_C_H */
