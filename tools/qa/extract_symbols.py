#!/usr/bin/env python3
"""tools/qa/extract_symbols.py — Extrator estático de símbolos e offsets para CerezaPC SDK."""
import hashlib
from pathlib import Path
import re
import struct
import sys

ROOT_DIR = Path(__file__).resolve().parent.parent.parent
TARGETS_DIR = ROOT_DIR / "targets" / "exefs"
MAIN_ELF = TARGETS_DIR / "main.elf"
OUT_TOML = ROOT_DIR / "SDK" / "symbols.toml"

MAIN_BASE = 0x7100000000
TEXT_OFFSET = 0x1000

# O seletor de LOD de modelos (docs/re_notes.md, "LOD de modelos"): as 8 primeiras instruções, únicas no .text.
# Escrita em symbols.toml (model_lod_selector_sig), de onde o lifter (recomp_eh.py) a lê; src/sdk/offsets.hpp a espelha.
MODEL_LOD_SELECTOR_SIG = "eb2bb96de923016df91b00f9fd7b02a9fd830091f85f04a9f65705a9f44f06a9"
MODEL_MANAGER_FORCED_LOD_OFF = 0x350

# O catalogo de ancoras e a descoberta de xrefs vivem em tools/qa/state_anchors.py.
sys.path.insert(0, str(Path(__file__).resolve().parent))
from state_anchors import collect_state_anchors  # noqa: E402


def u32_at(data, off):
    return struct.unpack_from("<I", data, off)[0]


def extract_symbols(elf_path: Path) -> dict:
    raw = elf_path.read_bytes()
    sha256 = hashlib.sha256(raw).hexdigest()

    # Identificar segmentos pelo cabeçalho de programa
    phoff = struct.unpack_from("<Q", raw, 0x20)[0]
    phentsize = struct.unpack_from("<H", raw, 0x36)[0]
    phnum = struct.unpack_from("<H", raw, 0x38)[0]

    segments = []
    for i in range(phnum):
        p = phoff + i * phentsize
        t = u32_at(raw, p)
        if t == 1:  # PT_LOAD
            off, va, fsz, msz = struct.unpack_from("<QQQQ", raw, p + 8)
            segments.append((off, va, fsz, msz))

    text_seg_len = 0x1583f70
    rodata_seg_len = 0x653ef0
    data_seg_len = 0x18e810

    # Busca por padrões de string
    def find_vaddr(s: bytes) -> int:
        pos = raw.find(s)
        if pos == -1:
            return 0
        return pos - TEXT_OFFSET if pos >= TEXT_OFFSET else pos

    camera_offset_va = find_vaddr(b"CameraOffset")
    draw_fps_va = find_vaddr(b"DrawFrameRateType")
    motion_fps_va = find_vaddr(b"MotionFrameRateType")
    graphic_mode_va = find_vaddr(b"GraphicMode")
    cereza_ctrl_va = find_vaddr(b"CerezaController")
    behavior_ba_va = find_vaddr(b"BehaviorBa")
    save_gamedata_va = find_vaddr(b"SAVE:/GameData")
    save_slotdata_va = find_vaddr(b"SAVE:/SlotData_")
    pause_mgr_va = find_vaddr(b"PauseManager")
    challenge_mgr_va = find_vaddr(b"ChallengeBattleManager")

    # Mapeamento dos call sites por ADRP + ADD
    text_data = raw[TEXT_OFFSET : TEXT_OFFSET + text_seg_len]

    def decode_adrp_pair(pc):
        ins1, ins2 = struct.unpack_from("<II", text_data, pc)
        if (ins1 & 0x9F000000) != 0x90000000:
            return None
        rd1 = ins1 & 0x1F
        immhi = (ins1 >> 5) & 0x7FFFF
        immlo = (ins1 >> 29) & 0x3
        imm = (immhi << 2) | immlo
        if imm & (1 << 20):
            imm -= (1 << 21)
        page = (pc & ~0xFFF) + (imm << 12)
        if (ins2 & 0xFFC00000) == 0x91000000 and ((ins2 >> 5) & 0x1F) == rd1:
            return page + ((ins2 >> 10) & 0xFFF)
        if (ins2 & 0x3BC00000) == 0x39400000 and ((ins2 >> 5) & 0x1F) == rd1:
            size = (ins2 >> 30) & 0x3
            return page + (((ins2 >> 10) & 0xFFF) << size)
        return None

    # Um unico passe sobre o .text resolve todos os pares ADRP+ADD/LDR. As buscas
    # antigas (find_xrefs) e as novas (ancoras de estado) compartilham esse mapa.
    xref_map = {}
    for pc in range(0, len(text_data) - 8, 4):
        resolved = decode_adrp_pair(pc)
        if resolved is not None:
            xref_map.setdefault(resolved, []).append(pc)

    def find_xrefs(target_va):
        return xref_map.get(target_va, []) if target_va else []

    def find_bl_callers(target_va):
        refs = []
        for i in range(0, len(text_data), 4):
            ins = struct.unpack_from("<I", text_data, i)[0]
            if (ins & 0xFC000000) == 0x94000000:
                imm26 = ins & 0x3FFFFFF
                if imm26 & (1 << 25):
                    imm26 -= (1 << 26)
                if i + (imm26 << 2) == target_va:
                    refs.append(i)
        return refs

    # Localização dinâmica do subsistema de tempo via caller de GetSystemTick (PLT 0x1582ef0)
    frame_clock_update_fn = 0
    time_manager_obj = 0
    clock_override_addr = 0
    tick_freq_addr = 0
    for bl_pc in find_bl_callers(0x1582EF0):
        if 0x1400000 <= bl_pc < 0x1500000:
            for back in range(bl_pc - 4, max(0, bl_pc - 0x60), -4):
                ins = struct.unpack_from("<I", text_data, back)[0]
                if ins == 0xD65F03C0:  # RET da função anterior
                    frame_clock_update_fn = back + 4
                    break
            if frame_clock_update_fn:
                break

    if frame_clock_update_fn:
        for caller_pc in find_bl_callers(frame_clock_update_fn):
            for back in range(caller_pc - 8, max(0, caller_pc - 0x20), -4):
                val = decode_adrp_pair(back)
                if val and val >= 0x1D66810:
                    time_manager_obj = val
                    break
            if time_manager_obj:
                break
        for scan in range(frame_clock_update_fn, min(len(text_data) - 8, frame_clock_update_fn + 0x120), 4):
            val = decode_adrp_pair(scan)
            if not val:
                continue
            if 0x1BD8000 <= val < 0x1D66810 and clock_override_addr == 0:
                clock_override_addr = val
            elif val >= 0x1D66810 and tick_freq_addr == 0:
                tick_freq_addr = val

    # Estado do modo 30 fps (bit 23): lido logo após a chamada do frame clock (ldr w, [página do TimeManager] + movz 0x5000)
    state_flags_addr = 0
    for caller_pc in find_bl_callers(frame_clock_update_fn) if frame_clock_update_fn else []:
        for pc in range(caller_pc + 4, min(len(text_data) - 8, caller_pc + 0x34), 4):
            w0, w1 = struct.unpack_from("<II", text_data, pc)
            if (w0 & 0xFFC00000) == 0xB9400000 and (w1 & 0xFFFFFFE0) == 0x52AA0000 and time_manager_obj:
                state_flags_addr = (time_manager_obj & ~0xFFF) + ((w0 >> 10) & 0xFFF) * 4
                break
        if state_flags_addr:
            break

    # LOD de modelos: o seletor pela assinatura; o gerente de modelos pelo reset do laço principal a cada quadro
    # (adrp + ldr xN, [global]; mov wT, #-1; str wT, [xN, #0x350])
    sig = bytes.fromhex(MODEL_LOD_SELECTOR_SIG)
    model_lod_selector_fn = text_data.find(sig)
    if model_lod_selector_fn < 0 or model_lod_selector_fn % 4 or text_data.find(sig, model_lod_selector_fn + 1) >= 0:
        model_lod_selector_fn = 0
    model_manager_ptr = 0
    str_imm = (MODEL_MANAGER_FORCED_LOD_OFF >> 2) << 10
    for pc in range(8, len(text_data) - 4, 4):
        ins = struct.unpack_from("<I", text_data, pc)[0]
        if (ins & 0xFFFFFC00) != (0xB9000000 | str_imm):
            continue
        rt, rn = ins & 0x1F, (ins >> 5) & 0x1F
        if struct.unpack_from("<I", text_data, pc - 4)[0] != (0x12800000 | rt):
            continue
        for back in range(pc - 8, max(0, pc - 0x18), -4):
            val = decode_adrp_pair(back)
            ldr = struct.unpack_from("<I", text_data, back + 4)[0]
            if val and val >= 0x1D66810 and (ldr & 0xFFC00000) == 0xF9400000 and (ldr & 0x1F) == rn:
                model_manager_ptr = val
                break
        if model_manager_ptr:
            break

    # Um unico passe (xref_map) alimenta as buscas antigas e o catalogo de ancoras.
    state_anchors = collect_state_anchors(raw, text_data, TEXT_OFFSET, xref_map)

    return {
        "state_anchors": state_anchors,
        "metadata": {
            "sha256": sha256,
            "build_id": "a1ce2940d813acaba84073fdcc103d09caf93ded",
            "main_base": f"0x{MAIN_BASE:x}",
            "text_range": f"0x0-0x{text_seg_len:x}",
            "rodata_range": f"0x1584000-0x{0x1584000 + rodata_seg_len:x}",
            "data_range": f"0x1bd8000-0x{0x1bd8000 + data_seg_len:x}",
        },
        "camera": {
            "camera_offset_str": f"0x{camera_offset_va:x}",
            "camera_xrefs": [f"0x{r:x}" for r in find_xrefs(camera_offset_va)[:3]],
        },
        "time": {
            "draw_fps_type_str": f"0x{draw_fps_va:x}",
            "motion_fps_type_str": f"0x{motion_fps_va:x}",
            "fps_config_fn": f"0x{find_xrefs(draw_fps_va)[0]:x}" if find_xrefs(draw_fps_va) else "0x0",
            "frame_clock_update_fn": f"0x{frame_clock_update_fn:x}",
            "time_manager_obj": f"0x{time_manager_obj:x}",
            "frame_step_addr": f"0x{(time_manager_obj + 0x110) if time_manager_obj else 0:x}",
            "target_period_ms_addr": f"0x{(time_manager_obj + 0x11c) if time_manager_obj else 0:x}",
            "measured_ms_addr": f"0x{(time_manager_obj + 0x120) if time_manager_obj else 0:x}",
            "clock_override_addr": f"0x{clock_override_addr:x}",
            "tick_freq_addr": f"0x{tick_freq_addr:x}",
            "state_flags_addr": f"0x{state_flags_addr:x}",
        },
        "gameplay": {
            "cereza_controller_str": f"0x{cereza_ctrl_va:x}",
            "cereza_init_fn": f"0x{find_xrefs(cereza_ctrl_va)[0]:x}" if find_xrefs(cereza_ctrl_va) else "0x0",
            "cheshire_behavior_str": f"0x{behavior_ba_va:x}",
            "pause_manager_str": f"0x{pause_mgr_va:x}",
            "challenge_battle_str": f"0x{challenge_mgr_va:x}",
        },
        "graphics": {
            "graphic_mode_str": f"0x{graphic_mode_va:x}",
            "graphic_config_fn": f"0x{find_xrefs(graphic_mode_va)[0]:x}" if find_xrefs(graphic_mode_va) else "0x0",
            "model_lod_selector_fn": f"0x{model_lod_selector_fn:x}",
            "model_lod_selector_sig": MODEL_LOD_SELECTOR_SIG,
            "model_manager_ptr": f"0x{model_manager_ptr:x}",
            "model_manager_forced_lod_off": f"0x{MODEL_MANAGER_FORCED_LOD_OFF:x}",
        },
        "storage": {
            "save_gamedata_str": f"0x{save_gamedata_va:x}",
            "save_slotdata_str": f"0x{save_slotdata_va:x}",
            "save_xrefs": [f"0x{r:x}" for r in find_xrefs(save_gamedata_va)[:4]],
        },
    }


def write_toml(symbols: dict, out_path: Path):
    lines = [
        "# symbols.toml — CerezaPC (Bayonetta Origins) Static Symbol Map",
        "# Gerado automaticamente via tools/qa/extract_symbols.py",
        "",
        "[metadata]",
        f'sha256 = "{symbols["metadata"]["sha256"]}"',
        f'build_id = "{symbols["metadata"]["build_id"]}"',
        f'main_base = {symbols["metadata"]["main_base"]}',
        f'text_range = "{symbols["metadata"]["text_range"]}"',
        f'rodata_range = "{symbols["metadata"]["rodata_range"]}"',
        f'data_range = "{symbols["metadata"]["data_range"]}"',
        "",
        "[sdk.camera]",
        f'camera_offset_str = {symbols["camera"]["camera_offset_str"]}',
        f'camera_xrefs = {symbols["camera"]["camera_xrefs"]}',
        "",
        "[sdk.time]",
        f'draw_fps_type_str = {symbols["time"]["draw_fps_type_str"]}',
        f'motion_fps_type_str = {symbols["time"]["motion_fps_type_str"]}',
        f'fps_config_fn = {symbols["time"]["fps_config_fn"]}',
        f'frame_clock_update_fn = {symbols["time"]["frame_clock_update_fn"]}',
        f'time_manager_obj = {symbols["time"]["time_manager_obj"]}',
        f'frame_step_addr = {symbols["time"]["frame_step_addr"]}',
        f'target_period_ms_addr = {symbols["time"]["target_period_ms_addr"]}',
        f'measured_ms_addr = {symbols["time"]["measured_ms_addr"]}',
        f'clock_override_addr = {symbols["time"]["clock_override_addr"]}',
        f'tick_freq_addr = {symbols["time"]["tick_freq_addr"]}',
        f'state_flags_addr = {symbols["time"]["state_flags_addr"]}',
        "",
        "[sdk.gameplay]",
        f'cereza_controller_str = {symbols["gameplay"]["cereza_controller_str"]}',
        f'cereza_init_fn = {symbols["gameplay"]["cereza_init_fn"]}',
        f'cheshire_behavior_str = {symbols["gameplay"]["cheshire_behavior_str"]}',
        f'pause_manager_str = {symbols["gameplay"]["pause_manager_str"]}',
        f'challenge_battle_str = {symbols["gameplay"]["challenge_battle_str"]}',
        "",
        "[sdk.graphics]",
        f'graphic_mode_str = {symbols["graphics"]["graphic_mode_str"]}',
        f'graphic_config_fn = {symbols["graphics"]["graphic_config_fn"]}',
        f'model_lod_selector_fn = {symbols["graphics"]["model_lod_selector_fn"]}',
        f'model_lod_selector_sig = "{symbols["graphics"]["model_lod_selector_sig"]}"',
        f'model_manager_ptr = {symbols["graphics"]["model_manager_ptr"]}',
        f'model_manager_forced_lod_off = {symbols["graphics"]["model_manager_forced_lod_off"]}',
        "nvn_device_init_fn = 0x15555e4",
        "nvn_program_init_fn = 0x155ea9c",
        "nvn_shader_validate_fn = 0x155ed98",
        "renderer_bootstrap_fn = 0xffb430",
        "pipeline_setup_fn = 0x10450e0",
        "worker_dispatch_fn = 0x153f890",
        "",
        "[sdk.graphics.nvn_pnames]",
        "anisotropy_max = 0x13",
        "mipmap_levels_max = 0x14",
        "shader_code_major_max = 0x2e",
        "shader_code_major_min = 0x2f",
        "shader_code_minor_max = 0x30",
        "shader_code_minor_min = 0x31",
        "",
        "[sdk.storage]",
        f'save_gamedata_str = {symbols["storage"]["save_gamedata_str"]}',
        f'save_slotdata_str = {symbols["storage"]["save_slotdata_str"]}',
        f'save_xrefs = {symbols["storage"]["save_xrefs"]}',
        "",
        "[sdk.state_anchors]",
        "# Metadados (nomes/enderecos), nao codigo do jogo. vaddr = offset de arquivo - 0x1000.",
        "# Espelhados em src/sdk/game_anchors.hpp; tools/qa/anchors_sync.py valida a paridade.",
        *[f"{key} = {value}" for key, value in symbols["state_anchors"]["anchors"].items()],
        "",
        "[sdk.state_anchors.xrefs]",
        "# Call sites ADRP+ADD/LDR que referenciam as chaves de capitulo/mapa.",
        *[f"{key} = {value}" for key, value in symbols["state_anchors"]["xrefs"].items()],
        "",
        "[sdk.state_anchors.candidates]",
        "# CANDIDATOS ESTATICOS REFUTADOS em 2026-11-29: inalterados em duas execucoes reais",
        "# do jogo (frame-marks 1200->2880 e 1260->1980). Sao ponteiros/tabelas, nao estado.",
        "# Mantidos so como registro da tentativa; NAO usar como enderecos de vida/itens.",
        "# Ver docs/re_notes.md secao 9 e tools/qa/state_confirm.py.",
        f'world_state_globals = {symbols["state_anchors"]["candidates"]}',
        "",
    ]
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(lines), encoding="utf-8")
    print(f"✅ Símbolos exportados com sucesso para {out_path}!")


def main():
    if not MAIN_ELF.exists():
        print(f"❌ Erro: {MAIN_ELF} não encontrado. Execute tools/extract/nso2elf.py primeiro.")
        sys.exit(1)

    print(f"🔍 Extraindo símbolos e referências de {MAIN_ELF}...")
    symbols = extract_symbols(MAIN_ELF)
    write_toml(symbols, OUT_TOML)


if __name__ == "__main__":
    main()
