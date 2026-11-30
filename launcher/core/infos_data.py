#!/usr/bin/env python3
"""launcher/core/infos_data.py — dados da página "Infos" (somente stdlib).

Fica separado da UI (launcher/ui/tabs/infos.py) para ser testável sem PyQt6 e
para manter "um assunto por arquivo". Lê: telemetria key=value escrita pelo SDK,
os SlotData_*.dat de userdata/save e o catálogo de metadados SDK/symbols.toml.
Nenhum save, dump ou telemetria é versionado: ficam em logs/ e userdata/.

    python3 launcher/core/infos_data.py --selftest
"""
import os
import re
import sys
from datetime import datetime
from pathlib import Path

AREA_NAME_OFF = 0x8DC
AREA_NAME_CAP = 32

_LIVE_FIELDS = (
    ("Cereza health", "cereza_health"),
    ("Magic gauge", "magic_gauge"),
    ("Cheshire stamina", "cheshire_stamina"),
    ("Cereza condition", "cereza_condition"),
    ("Cheshire condition", "cheshire_condition"),
    ("Items", "item_count"),
    ("Play time", "play_time_hms"),
    ("Chapter / phase", "world_chapter"),
    ("Map ID", "world_map_id"),
    ("Map key", "world_map_key"),
    ("Chapter key", "world_chapter_key"),
    ("Map name", "world_map_name"),
)


def read_telemetry(path):
    """key=value -> dict; linhas '#' e malformadas são ignoradas."""
    data = {}
    if not path:
        return data
    file = Path(path)
    if not file.is_file():
        return data
    for line in file.read_text(encoding="utf-8", errors="replace").splitlines():
        line = line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, value = line.split("=", 1)
        data[key.strip()] = value.strip()
    return data


def save_dir(root):
    """O runtime usa WT_USERDATA (padrão ../userdata); a pasta de saves é <raiz>/save."""
    env = os.environ.get("WT_USERDATA")
    base = Path(env) if env else Path(root).parent / "userdata"
    return base / "save"


def read_saves(root):
    """Enumera SlotData_N.dat e lê o nome da área no offset 0x8DC (docs/sdk_game_state_analysis.md)."""
    result = []
    directory = save_dir(root)
    for file in sorted(directory.glob("SlotData_*.dat")):
        match = re.fullmatch(r"SlotData_(\d+)\.dat", file.name)
        if not match:
            continue
        try:
            with open(file, "rb") as handle:
                handle.seek(AREA_NAME_OFF)
                raw = handle.read(AREA_NAME_CAP)
            size = file.stat().st_size
        except OSError:
            continue
        text = raw.split(b"\0", 1)[0].decode("ascii", errors="replace")
        if not text or any(not 0x20 <= ord(ch) <= 0x7E for ch in text):
            text = ""
        result.append({"slot": int(match.group(1)), "size": size, "area": text or ""})
    return result


def read_catalog(root):
    """Conta âncoras, xrefs e candidatos em SDK/symbols.toml (metadados, sem abrir o dump)."""
    counts = {"anchors": 0, "xrefs": 0, "candidates": 0}
    path = Path(root) / "SDK" / "symbols.toml"
    if not path.is_file():
        return counts
    section = ""
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        stripped = line.strip()
        if stripped.startswith("[") and stripped.endswith("]"):
            section = stripped[1:-1]
            continue
        if not stripped or stripped.startswith("#"):
            continue
        if section == "sdk.state_anchors":
            counts["anchors"] += 1
        elif section == "sdk.state_anchors.xrefs":
            counts["xrefs"] += 1
        elif section == "sdk.state_anchors.candidates":
            counts["candidates"] += len(re.findall(r"0x[0-9A-Fa-f]+", stripped))
    return counts


def _value(data, key):
    if data.get(f"{key}_valid") != "1":
        return "—"
    return data.get(key) or "—"


def build_sections(root, telemetry_path, is_running):
    """[(título, [(rótulo, valor), ...]), ...] prontos para a UI renderizar."""
    data = read_telemetry(telemetry_path)
    saves = read_saves(root)
    catalog = read_catalog(root)
    sections = []

    live = []
    if not data:
        live.append(("Status", "Game closed or telemetry disabled"))
        live.append(("Hint", "Start the game from the launcher; values appear after the first tick."))
    else:
        for label, key in _LIVE_FIELDS:
            live.append((label, _value(data, key)))
    sections.append(("Live state", live))

    save_rows = [("Slots found", str(len(saves)))]
    for entry in saves:
        save_rows.append((f"Slot {entry['slot']}", f"{entry['area'] or '—'}  ({entry['size']} bytes)"))
    if not saves:
        save_rows.append(("Hint", "No SlotData_*.dat in userdata/save yet."))
    sections.append(("Saves", save_rows))

    resolved = sum(1 for key, value in data.items() if key.startswith("addr_") and value not in ("", "0"))
    runtime_rows = [
        ("Readable addresses", data.get("runtime_ready_count", "—")),
        ("Resolved / captured", str(resolved) if data else "—"),
        ("State anchors", str(catalog["anchors"])),
        ("Chapter / map xrefs", str(catalog["xrefs"])),
        ("Globals candidates", str(catalog["candidates"])),
    ]
    sections.append(("Runtime and discovery", runtime_rows))

    stamp = data.get("updated_unix", "")
    when = "—"
    if stamp.isdigit():
        try:
            when = datetime.fromtimestamp(int(stamp)).strftime("%Y-%m-%d %H:%M:%S")
        except (ValueError, OSError, OverflowError):
            when = "—"
    sections.append(("Source", [
        ("Game process", "Running" if is_running else "Closed"),
        ("Telemetry file", str(telemetry_path) if telemetry_path else "—"),
        ("Last update", when),
    ]))
    return sections


def selftest():
    import shutil

    temp = Path("/tmp/opencode/infos_data_qa")
    shutil.rmtree(temp, ignore_errors=True)
    (temp / "save").mkdir(parents=True)

    for slot, area in ((0, "START"), (5, "TO_FOREST_QA")):
        blob = bytearray(27440)
        blob[AREA_NAME_OFF:AREA_NAME_OFF + len(area) + 1] = area.encode() + b"\0"
        (temp / "save" / f"SlotData_{slot}.dat").write_bytes(blob)

    telemetry = temp / "infos.txt"
    telemetry.write_text(
        "# CerezaPC Infos telemetry (key=value)\n"
        "updated_unix=1700000000\n"
        "cereza_health_valid=1\ncereza_health=87.500000\n"
        "item_count_valid=1\nitem_count=12\n"
        "magic_gauge_valid=0\nmagic_gauge=0.000000\n"
        "play_time_hms_valid=1\nplay_time_hms=12:34:56\n"
        "world_map_name_valid=1\nworld_map_name=TO_FOREST\n"
        "runtime_ready_count=3\n"
        "addr_cereza_health=7105039eb0\naddr_item_count=0\n",
        encoding="utf-8",
    )

    os.environ["WT_USERDATA"] = str(temp)
    try:
        data = read_telemetry(telemetry)
        assert data["cereza_health"] == "87.500000", "parse da telemetria"
        saves = read_saves(Path("/tmp/opencode"))
        assert len(saves) == 2 and saves[1]["area"] == "TO_FOREST_QA", "parse dos saves"
        sections = build_sections(Path(__file__).resolve().parents[2], telemetry, True)
        assert len(sections) == 4, "secoes"
        live = dict(sections[0][1])
        assert live["Cereza health"] == "87.500000", "campo valido"
        assert live["Magic gauge"] == "—", "campo invalido nao deve aparecer"
        assert live["Items"] == "12", "itens"
        assert dict(sections[1][1])["Slots found"] == "2", "contagem de slots"
        assert dict(sections[2][1])["Resolved / captured"] == "1", "enderecos resolvidos"
        assert sections[3][1][0][1] == "Running", "estado do processo"
        assert read_catalog(Path(__file__).resolve().parents[2])["anchors"] == 20, "catalogo"
    finally:
        os.environ.pop("WT_USERDATA", None)
        shutil.rmtree(temp, ignore_errors=True)
    print("infos_data selftest: OK (telemetria, saves, seções, catálogo)")
    return 0


if __name__ == "__main__":
    sys.exit(selftest() if "--selftest" in sys.argv else 0)
