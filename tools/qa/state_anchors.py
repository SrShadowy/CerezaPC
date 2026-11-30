"""tools/qa/state_anchors.py — catálogo de âncoras de estado e descoberta de xrefs.

Usado por extract_symbols.py. Tudo aqui é METADADO: nomes de strings, endereços
virtuais relativos a `main` e call sites ADRP+ADD/LDR. Nenhum código do jogo é
copiado. Os globais próximos aos xrefs são CANDIDATOS, não offsets confirmados:
servem de ponto de partida para watchpoints com o jogo aberto (Fase 4 do ROADMAP).
"""
import struct

# vaddr = offset de arquivo - 0x1000 (docs/re_notes.md; confirmado no boot_trace).
# Espelhado em src/sdk/game_anchors.hpp; tools/qa/anchors_sync.py valida a paridade.
STATE_ANCHOR_STRINGS = {
    "cereza_controller_str": b"CerezaController",
    "cheshire_behavior_str": b"BehaviorBa",
    "save_gamedata_str": b"SAVE:/GameData.dat",
    "save_slotdata_str": b"SAVE:/SlotData_%d.dat",
    "chapter_name_fmt": b"CORE_CHAPTER_NAME_%02d",
    "chapter_fmt": b"CORE_CHAPTER_%02d",
    "chapter_100": b"CORE_CHAPTER_100",
    "map_name_fmt": b"CORE_MAP_NAME_%04d",
    "map_name_compound": b"CORE_MAP_NAME_%02d%02d",
    "map_rub_fmt": b"CORE_MAP_RUB_%04d_%02d",
    "chapter_rub_fmt": b"CORE_CHAPTER_RUB_%02d_%02d",
    "culling_area_name": b"CullingAreaName",
    "culling_area_lower": b"cullingAreaName",
    "display_time": b"DisplayTime",
    "magic_gauge_hud": b"CerezaController_p213_Tutorial_Magic_Gauge_ChaseHud",
    "item_life_behavior": b"BehaviorItem_Life",
    "item_magic_behavior": b"BehaviorItem_MagicPower",
    "item_obtain_hud": b"HUD_ITEMOBTAIN_TEXT_%03d",
    "condition_preset": b"ConditionPreset",
}

# Endereço de função já catalogado em [sdk.graphics] (worker_dispatch_fn); não é string.
STATE_ANCHOR_FIXED = {"save_thread_fn": 0x153F890}

# Chaves de capítulo/mapa cujos xrefs alimentam a descoberta "de fora para dentro".
CHAPTER_MAP_KEYS = ("chapter_name_fmt", "chapter_fmt", "map_name_fmt", "map_name_compound")


def _decode_adrp_any(text_data, pc):
    """Resolve ADRP + ADD / LDR (32 ou 64 bits). Só para candidatos, não para xrefs."""
    if pc < 0 or pc + 8 > len(text_data):
        return None
    ins1, ins2 = struct.unpack_from("<II", text_data, pc)
    if (ins1 & 0x9F000000) != 0x90000000:
        return None
    rd = ins1 & 0x1F
    immhi = (ins1 >> 5) & 0x7FFFF
    immlo = (ins1 >> 29) & 0x3
    imm = (immhi << 2) | immlo
    if imm & (1 << 20):
        imm -= 1 << 21
    page = (pc & ~0xFFF) + (imm << 12)
    if (ins2 & 0xFFC00000) == 0x91000000 and ((ins2 >> 5) & 0x1F) == rd:
        return page + ((ins2 >> 10) & 0xFFF)
    if (ins2 & 0x3BC00000) == 0x39400000 and ((ins2 >> 5) & 0x1F) == rd:
        return page + (((ins2 >> 10) & 0xFFF) << ((ins2 >> 30) & 0x3))
    if (ins2 & 0xFFC00000) == 0xF9400000 and ((ins2 >> 5) & 0x1F) == rd:
        return page + (((ins2 >> 10) & 0xFFF) << ((ins2 >> 30) & 0x3))
    return None


def collect_state_anchors(raw, text_data, text_offset, xref_map):
    """Retorna (anchors, xrefs, candidates) prontos para write_toml."""
    def find_vaddr(needle):
        pos = raw.find(needle)
        if pos < 0:
            return 0
        return pos - text_offset if pos >= text_offset else pos

    anchors = {name: find_vaddr(needle) for name, needle in STATE_ANCHOR_STRINGS.items()}
    anchors.update(STATE_ANCHOR_FIXED)

    xrefs = {
        name: [f"0x{pc:x}" for pc in xref_map.get(anchors[name], [])[:8]]
        for name in CHAPTER_MAP_KEYS
    }

    candidate_set = set()
    for name in CHAPTER_MAP_KEYS:
        for pc in xref_map.get(anchors[name], []):
            for off in range(-0x40, 0x40, 4):
                value = _decode_adrp_any(text_data, pc + off)
                if value and 0x1BD8000 <= value < 0x50F6000:
                    candidate_set.add(value)
    candidates = [f"0x{addr:x}" for addr in sorted(candidate_set)]

    return {
        "anchors": {name: f"0x{va:x}" for name, va in anchors.items()},
        "xrefs": xrefs,
        "candidates": candidates,
    }
