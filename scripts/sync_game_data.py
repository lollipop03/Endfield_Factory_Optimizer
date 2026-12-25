#!/usr/bin/env python3
"""Sync data/facilities.json, data/items.json, data/recipes.json, and
data/lang/<lang>.json from JamboChen/endfield-calc (v1.5 items/recipes/locales)
and rmxlinux/EndfieldData (FactoryBuildingTable, logistics tables, power pole
tables, I18nTextTable_*).

Usage:
  python3 scripts/sync_game_data.py                # fetch upstream & update data/*.json + data/lang/*.json
  python3 scripts/sync_game_data.py --sync-lang    # fetch upstream locales for existing data/*.json only
  python3 scripts/sync_game_data.py --sync-images  # fetch upstream facility PNG icons into web/public/images/facilities/
  python3 scripts/sync_game_data.py --check        # validate existing data/*.json, data/lang/*.json, and facility images
"""

from __future__ import annotations

import argparse
import json
import re
import sys
import urllib.error
import urllib.request
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parent.parent
DATA_DIR = REPO_ROOT / "data"
LANG_DIR = DATA_DIR / "lang"
FACILITY_IMAGES_DIR = REPO_ROOT / "web" / "public" / "images" / "facilities"

ENDFIELD_CALC_RAW = "https://raw.githubusercontent.com/JamboChen/endfield-calc/master/"
ENDFIELD_DATA_RAW = "https://raw.githubusercontent.com/rmxlinux/EndfieldData/main/TableCfg/"
ENKAD_ITEMICON_RAW = "https://enkad.enka.network/img/itemicon/"

# (output locale code / endfield-calc locale dir, EndfieldData I18nTextTable suffix)
SUPPORTED_LOCALES: tuple[tuple[str, str], ...] = (
    ("en", "EN"),
    ("ko", "KR"),
    ("ja", "JP"),
    ("zh-Hans", "CN"),
    ("zh-Hant", "TC"),
)

# Ordered list of AIC factory, fluid/gas, power, hub, and bus buildings from FactoryBuildingTable.
# Existing facility IDs stay in their original order first for stable diffs and familiar sidebar layout.
BUILDING_ORDER = [
    # Existing production units (14)
    "furnance_1",
    "grinder_1",
    "shaper_1",
    "winder_1",
    "component_mc_1",
    "seedcollector_1",
    "planter_1",
    "filling_powder_mc_1",
    "tools_assebling_mc_1",
    "dismantler_1",
    "liquid_cleaner_1",
    "mix_pool_1",
    "thickener_1",
    "xiranite_oven_1",
    # New v1.5 production / fluid / gas units (7)
    "liquid_purifier_1",
    "mix_pool_2",
    "transmuter_1",
    "transmuter_2",
    "gas_reactor_1",
    "vaporizer_1",
    "magic_balancer_1",
    # Fluid & gas supply, storage, conduits, utility (11)
    "pump_1",
    "pump_2",
    "gas_pump_1",
    "liquid_storager_1",
    "gas_storager_1",
    "udpipe_loader_1",
    "udpipe_loader_2",
    "udpipe_unloader_1",
    "udpipe_unloader_2",
    "dumper_1",
    "squirter_1",
    # Depot IO, storage, hubs, power, Wolong bus (10)
    "loader_1",
    "unloader_1",
    "storager_1",
    "sp_hub_1",
    "sp_sub_hub_1",
    "power_diffuser_1",
    "power_diffuser_2",
    "power_station_1",
    "log_hongs_bus_source",
    "log_hongs_bus",
]

# 1x1 logistics modules (from FactoryItem2LogisticIdTable + Router/Connector/Valve tables).
LOGISTICS_ORDER = [
    ("ITEM_LOG_CONNECTOR", "item_log_connector", "Belt Bridge", "conveyor", [], []),
    (
        "ITEM_LOG_CONVERGER",
        "item_log_converger",
        "Converger",
        "conveyor",
        [{"x": 0, "y": 0, "dx": -1, "dy": 0}, {"x": 0, "y": 0, "dx": 1, "dy": 0}, {"x": 0, "y": 0, "dx": 0, "dy": -1}],
        [{"x": 0, "y": 0, "dx": 0, "dy": 1}],
    ),
    (
        "ITEM_LOG_SPLITTER",
        "item_log_splitter",
        "Splitter",
        "conveyor",
        [{"x": 0, "y": 0, "dx": 0, "dy": -1}],
        [{"x": 0, "y": 0, "dx": -1, "dy": 0}, {"x": 0, "y": 0, "dx": 1, "dy": 0}, {"x": 0, "y": 0, "dx": 0, "dy": 1}],
    ),
    (
        "ITEM_LOG_CONDITIONER",
        "item_log_conditioner",
        "Item Control Port",
        "conveyor",
        [{"x": 0, "y": 0, "dx": 0, "dy": -1}],
        [{"x": 0, "y": 0, "dx": 0, "dy": 1}],
    ),
    ("ITEM_LOG_PIPE_CONNECTOR", "item_log_pipe_connector", "Pipe Bridge", "pipe", [], []),
    (
        "ITEM_LOG_PIPE_CONVERGER",
        "item_log_pipe_converger",
        "Pipe Converger",
        "pipe",
        [{"x": 0, "y": 0, "dx": -1, "dy": 0}, {"x": 0, "y": 0, "dx": 1, "dy": 0}, {"x": 0, "y": 0, "dx": 0, "dy": -1}],
        [{"x": 0, "y": 0, "dx": 0, "dy": 1}],
    ),
    (
        "ITEM_LOG_PIPE_SPLITTER",
        "item_log_pipe_splitter",
        "Pipe Splitter",
        "pipe",
        [{"x": 0, "y": 0, "dx": 0, "dy": -1}],
        [{"x": 0, "y": 0, "dx": -1, "dy": 0}, {"x": 0, "y": 0, "dx": 1, "dy": 0}, {"x": 0, "y": 0, "dx": 0, "dy": 1}],
    ),
    (
        "ITEM_LOG_PIPE_CONDITIONER",
        "item_log_pipe_conditioner",
        "Pipe Control Port",
        "pipe",
        [{"x": 0, "y": 0, "dx": 0, "dy": -1}],
        [{"x": 0, "y": 0, "dx": 0, "dy": 1}],
    ),
]


def fetch_text(url: str) -> str:
    with urllib.request.urlopen(url, timeout=30) as resp:
        return resp.read().decode("utf-8")


def fetch_json(url: str) -> Any:
    return json.loads(fetch_text(url))


def parse_ts_array(ts_src: str, var_name: str) -> list[dict[str, Any]]:
    src = re.sub(r"//[^\n]*", "", ts_src)
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    m = re.search(rf"export const {var_name}\s*:\s*[^=]+=\s*(\[.*\])\s*;", src, flags=re.S)
    if not m:
        raise ValueError(f"Could not parse array '{var_name}'")
    body = m.group(1)
    body = re.sub(r"\b(?:ItemId|RecipeId|FacilityId|DomainId)\.([A-Z0-9_]+)\b", r'"\1"', body)
    body = re.sub(r"([{\[,]\s*)([a-zA-Z_][a-zA-Z0-9_]*)(\s*:)", r'\1"\2"\3', body)
    body = re.sub(r",\s*([}\]])", r"\1", body)
    return json.loads(body)


def flow_dir(rot_y: float) -> tuple[int, int]:
    deg = int(round(rot_y)) % 360
    mapping = {0: (0, -1), 90: (1, 0), 180: (0, 1), 270: (-1, 0)}
    if deg not in mapping:
        raise ValueError(f"Unexpected port rotation.y: {rot_y}")
    return mapping[deg]


def convert_ports(
    raw_ports: list[dict[str, Any]], depth: int, is_output: bool
) -> tuple[list[dict[str, int]], list[dict[str, int]]]:
    belt: list[dict[str, int]] = []
    pipe: list[dict[str, int]] = []
    for p in raw_ports:
        pos = p["trans"]["position"]
        fdx, fdy = flow_dir(p["trans"]["rotation"]["y"])
        dx, dy = (fdx, fdy) if is_output else (-fdx, -fdy)
        entry = {"x": int(pos["x"]), "y": depth - 1 - int(pos["z"]), "dx": dx, "dy": dy}
        if p.get("isPipe"):
            pipe.append(entry)
        else:
            belt.append(entry)
    # Deterministic spatial ordering: top-to-bottom, left-to-right for pipes; preserve x order for belts.
    belt.sort(key=lambda e: (e["y"], e["x"], e["dx"], e["dy"]))
    pipe.sort(key=lambda e: (e["y"], e["x"], e["dx"], e["dy"]))
    return belt, pipe


LOGISTICS_EN_FALLBACK = {fac_id: fallback_name for fac_id, _, fallback_name, _, _, _ in LOGISTICS_ORDER}


def build_locales(
    facilities: list[dict[str, Any]],
    items: list[dict[str, Any]],
    fbt: dict[str, Any],
    rev: dict[str, Any],
    item_table: dict[str, Any],
) -> dict[str, dict[str, dict[str, str]]]:
    item_to_bid = {
        entry["itemId"].upper(): bid
        for bid, entry in rev.items()
        if isinstance(entry, dict) and entry.get("itemId")
    }
    locales: dict[str, dict[str, dict[str, str]]] = {}

    for lang_code, table_suffix in SUPPORTED_LOCALES:
        i18n_tbl = fetch_json(ENDFIELD_DATA_RAW + f"I18nTextTable_{table_suffix}.json")
        ec_items = fetch_json(ENDFIELD_CALC_RAW + f"public/locales/{lang_code}/item.json")

        def resolve_table_name(item_id_lower: str) -> str:
            it = item_table.get(item_id_lower, {})
            nid = it.get("name", {}).get("id")
            if nid is not None and str(nid) in i18n_tbl:
                return str(i18n_tbl[str(nid)])
            return ""

        fac_names: dict[str, str] = {}
        for fac in facilities:
            fid = str(fac["id"]).upper()
            lower = fid.lower()
            name = resolve_table_name(lower)
            if not name and fid in item_to_bid:
                bnid = fbt.get(item_to_bid[fid], {}).get("name", {}).get("id")
                if bnid is not None and str(bnid) in i18n_tbl:
                    name = str(i18n_tbl[str(bnid)])
            if not name:
                name = str(ec_items.get(lower, ""))
            if not name and lang_code == "en":
                name = LOGISTICS_EN_FALLBACK.get(fid, "")
            fac_names[fid] = name or fid

        item_names: dict[str, str] = {}
        for it_def in items:
            iid = str(it_def["id"]).upper()
            lower = iid.lower()
            name = str(ec_items.get(lower, "")) or resolve_table_name(lower)
            item_names[iid] = name or iid

        locales[lang_code] = {
            "facilities": fac_names,
            "items": item_names,
        }

    return locales


def sync_all() -> tuple[
    list[dict[str, Any]],
    list[dict[str, Any]],
    list[dict[str, Any]],
    dict[str, dict[str, dict[str, str]]],
]:
    fbt = fetch_json(ENDFIELD_DATA_RAW + "FactoryBuildingTable.json")
    rev = fetch_json(ENDFIELD_DATA_RAW + "FactoryBuildingItemReverseTable.json")
    power_poles = fetch_json(ENDFIELD_DATA_RAW + "FactoryPowerPoleTable.json")
    item_table = fetch_json(ENDFIELD_DATA_RAW + "ItemTable.json")

    ec_items_ts = fetch_text(ENDFIELD_CALC_RAW + "src/data/items.ts")
    ec_recipes_ts = fetch_text(ENDFIELD_CALC_RAW + "src/data/recipes.ts")

    # 1. Build facilities.json (structural data only; localized names live under data/lang/*.json)
    facilities: list[dict[str, Any]] = []
    building_to_item_upper: dict[str, str] = {}

    for bid in BUILDING_ORDER:
        if bid not in fbt:
            raise ValueError(f"Building '{bid}' missing from FactoryBuildingTable.json")
        b = fbt[bid]
        item_lower = rev.get(bid, {}).get("itemId", "")
        if not item_lower:
            raise ValueError(f"Building '{bid}' missing itemId in FactoryBuildingItemReverseTable.json")
        fac_id = item_lower.upper()
        building_to_item_upper[bid.upper()] = fac_id

        rng = b.get("range", {})
        grid_w = int(rng.get("width", 3))
        grid_h = int(rng.get("depth", 3))
        power_consumption = int(b.get("powerConsume", 0))
        tier = int(item_table.get(item_lower, {}).get("rarity", 1))

        belt_in, pipe_in = convert_ports(b.get("inputPorts", []), grid_h, is_output=False)
        belt_out, pipe_out = convert_ports(b.get("outputPorts", []), grid_h, is_output=True)

        # Preserve Sub-PAC/PAC legacy port order (x=1..7 interleaved top/bottom -> keep x-sorted top then bottom).
        if bid in ("sp_hub_1", "sp_sub_hub_1"):
            belt_in.sort(key=lambda e: (e["x"], e["y"]))
            belt_out.sort(key=lambda e: (e["y"], e["x"]))

        entry: dict[str, Any] = {
            "id": fac_id,
            "powerConsumption": power_consumption,
            "tier": tier,
            "gridW": grid_w,
            "gridH": grid_h,
        }

        place_domains = b.get("placeDomains", [])
        recommend_domains = b.get("recommendDomains", [])
        if place_domains == ["domain_2"] or recommend_domains == ["domain_2"]:
            entry["wolongOnly"] = True

        pole = power_poles.get(bid)
        if pole and pole.get("defaultEnableDiffuser"):
            reach = int(pole.get("rangeExtend", {}).get("x", 0))
            if reach > 0:
                entry["powerSupplyReach"] = reach

        if belt_in:
            entry["conveyorInputPorts"] = belt_in
        if belt_out:
            entry["conveyorOutputPorts"] = belt_out
        if pipe_in:
            entry["waterPipeInputPorts"] = pipe_in
        if pipe_out:
            entry["waterPipeOutputPorts"] = pipe_out

        facilities.append(entry)

    for fac_id, _item_lower, _fallback_name, kind, in_ports, out_ports in LOGISTICS_ORDER:
        entry = {
            "id": fac_id,
            "powerConsumption": 0,
            "tier": 0,
            "gridW": 1,
            "gridH": 1,
        }
        if kind == "conveyor":
            if in_ports:
                entry["conveyorInputPorts"] = in_ports
            if out_ports:
                entry["conveyorOutputPorts"] = out_ports
        else:
            entry["wolongOnly"] = True
            if in_ports:
                entry["waterPipeInputPorts"] = in_ports
            if out_ports:
                entry["waterPipeOutputPorts"] = out_ports
        facilities.append(entry)

    # 2. Build items.json (structural data only; localized names live under data/lang/*.json)
    raw_items = parse_ts_array(ec_items_ts, "items")
    items: list[dict[str, Any]] = []
    for raw in raw_items:
        iid = str(raw["id"]).upper()
        entry = {"id": iid, "tier": int(raw.get("tier", 1))}
        if raw.get("isLiquid"):
            entry["isLiquid"] = True
        if raw.get("isGas"):
            entry["isGas"] = True
        if raw.get("asTarget") is False:
            entry["asTarget"] = False
        items.append(entry)

    # 3. Build recipes.json
    raw_recipes = parse_ts_array(ec_recipes_ts, "recipes")
    recipes: list[dict[str, Any]] = []
    for raw in raw_recipes:
        fid_enum = raw["facilityId"]
        if fid_enum not in building_to_item_upper:
            raise ValueError(f"Recipe '{raw['id']}' references unmapped facilityId '{fid_enum}'")
        entry = {
            "id": raw["id"],
            "inputs": [{"itemId": x["itemId"], "amount": int(x["amount"])} for x in raw.get("inputs", [])],
            "outputs": [{"itemId": x["itemId"], "amount": int(x["amount"])} for x in raw.get("outputs", [])],
            "facilityId": building_to_item_upper[fid_enum],
            "craftingTime": int(raw.get("craftingTime", 2)),
        }
        if "gasEnv" in raw:
            entry["gasEnv"] = int(raw["gasEnv"])
        recipes.append(entry)

    # 4. Build data/lang/<lang>.json
    locales = build_locales(facilities, items, fbt, rev, item_table)

    return facilities, items, recipes, locales


def load_local_locales() -> dict[str, dict[str, dict[str, str]]]:
    locales: dict[str, dict[str, dict[str, str]]] = {}
    if not LANG_DIR.is_dir():
        return locales
    for path in sorted(LANG_DIR.glob("*.json")):
        locales[path.stem] = json.loads(path.read_text(encoding="utf-8"))
    return locales


def write_locales(locales: dict[str, dict[str, dict[str, str]]]) -> None:
    LANG_DIR.mkdir(parents=True, exist_ok=True)
    for lang_code, payload in sorted(locales.items()):
        (LANG_DIR / f"{lang_code}.json").write_text(
            json.dumps(payload, indent=2, ensure_ascii=False) + "\n",
            encoding="utf-8",
        )


def validate_data(
    facilities: list[dict[str, Any]],
    items: list[dict[str, Any]],
    recipes: list[dict[str, Any]],
    locales: dict[str, dict[str, dict[str, str]]],
) -> None:
    fac_ids: set[str] = set()
    for f in facilities:
        fid = f["id"]
        assert fid == fid.upper(), f"Facility id must be uppercase: {fid}"
        assert "displayName" not in f, f"Inline displayName should live in data/lang/*.json: {fid}"
        assert fid not in fac_ids, f"Duplicate facility id: {fid}"
        fac_ids.add(fid)
        w, h = f["gridW"], f["gridH"]
        assert w > 0 and h > 0, f"Invalid size on {fid}: {w}x{h}"
        for key in (
            "conveyorInputPorts",
            "conveyorOutputPorts",
            "waterPipeInputPorts",
            "waterPipeOutputPorts",
        ):
            for p in f.get(key, []):
                assert 0 <= p["x"] < w and 0 <= p["y"] < h, f"Out-of-bounds port on {fid}.{key}: {p}"
                assert abs(p["dx"]) + abs(p["dy"]) == 1, f"Non-cardinal normal on {fid}.{key}: {p}"
        # The router tracks item binding and one-to-one port reservation in 32-bit masks
        # (RouterWorkspace::kMaxPortMaskBits). Ports beyond that cannot be represented, so reject
        # such data here rather than letting routing refuse the ports silently at run time.
        for side, keys in (
            ("input", ("conveyorInputPorts", "waterPipeInputPorts")),
            ("output", ("conveyorOutputPorts", "waterPipeOutputPorts")),
        ):
            count = sum(len(f.get(k, [])) for k in keys)
            assert count <= 32, f"Facility {fid} has {count} {side} ports; router limit is 32"

    item_ids: set[str] = set()
    for it in items:
        iid = it["id"]
        assert iid == iid.upper(), f"Item id must be uppercase: {iid}"
        assert "displayName" not in it, f"Inline displayName should live in data/lang/*.json: {iid}"
        assert iid not in item_ids, f"Duplicate item id: {iid}"
        item_ids.add(iid)

    recipe_ids: set[str] = set()
    for r in recipes:
        rid = r["id"]
        assert rid not in recipe_ids, f"Duplicate recipe id: {rid}"
        recipe_ids.add(rid)
        assert r["facilityId"] in fac_ids, f"Recipe {rid} references unknown facility {r['facilityId']}"
        for io in r["inputs"] + r["outputs"]:
            assert io["itemId"] in item_ids, f"Recipe {rid} references unknown item {io['itemId']}"

    for lang_code, _ in SUPPORTED_LOCALES:
        assert lang_code in locales, f"Missing required locale file: data/lang/{lang_code}.json"

    for lang_code, payload in sorted(locales.items()):
        fac_map = payload.get("facilities")
        item_map = payload.get("items")
        assert isinstance(fac_map, dict), f"Locale '{lang_code}' missing 'facilities' object"
        assert isinstance(item_map, dict), f"Locale '{lang_code}' missing 'items' object"
        assert set(fac_map.keys()) == fac_ids, (
            f"Locale '{lang_code}' facility keys mismatch: "
            f"missing={sorted(fac_ids - set(fac_map.keys()))}, "
            f"extra={sorted(set(fac_map.keys()) - fac_ids)}"
        )
        assert set(item_map.keys()) == item_ids, (
            f"Locale '{lang_code}' item keys mismatch: "
            f"missing={sorted(item_ids - set(item_map.keys()))}, "
            f"extra={sorted(set(item_map.keys()) - item_ids)}"
        )
        for fid, name in fac_map.items():
            assert isinstance(name, str) and name.strip(), f"Empty facility name for {lang_code}.{fid}"
        for iid, name in item_map.items():
            assert isinstance(name, str) and name.strip(), f"Empty item name for {lang_code}.{iid}"


PNG_MAGIC = b"\x89PNG\r\n\x1a\n"


def fetch_bytes(url: str) -> bytes | None:
    req = urllib.request.Request(url, headers={"User-Agent": "EndfieldFactoryOptimizer/1.0"})
    try:
        with urllib.request.urlopen(req, timeout=30) as resp:
            return resp.read()
    except urllib.error.HTTPError as err:
        if err.code == 404:
            return None
        raise


def sync_facility_images(facilities: list[dict[str, Any]]) -> tuple[int, int]:
    rev = fetch_json(ENDFIELD_DATA_RAW + "FactoryBuildingItemReverseTable.json")
    item_to_bid = {
        entry["itemId"].upper(): bid
        for bid, entry in rev.items()
        if isinstance(entry, dict) and entry.get("itemId")
    }
    FACILITY_IMAGES_DIR.mkdir(parents=True, exist_ok=True)
    from_enkad = 0
    from_calc = 0
    missing: list[str] = []
    for fac in facilities:
        fid = str(fac["id"]).upper()
        png_bytes = fetch_bytes(ENKAD_ITEMICON_RAW + f"{fid.lower()}.png")
        if png_bytes and png_bytes.startswith(PNG_MAGIC):
            (FACILITY_IMAGES_DIR / f"{fid}.png").write_bytes(png_bytes)
            from_enkad += 1
            continue
        bid = item_to_bid.get(fid)
        if bid:
            png_bytes = fetch_bytes(ENDFIELD_CALC_RAW + f"public/images/facilities/{bid}.png")
            if png_bytes and png_bytes.startswith(PNG_MAGIC):
                (FACILITY_IMAGES_DIR / f"{fid}.png").write_bytes(png_bytes)
                from_calc += 1
                continue
        missing.append(fid)
    assert not missing, f"Failed to fetch PNG icons for facilities: {missing}"
    return from_enkad, from_calc


def validate_graph_census(
    facilities: list[dict[str, Any]],
    items: list[dict[str, Any]],
    recipes: list[dict[str, Any]],
) -> None:
    import sys
    from collections import defaultdict

    sys.setrecursionlimit(max(sys.getrecursionlimit(), 10000))

    def tarjan_sccs(nodes: list[str], adj: dict[str, set[str]]) -> list[list[str]]:
        idx_counter = [0]
        indices: dict[str, int] = {}
        lowlink: dict[str, int] = {}
        on_stack: set[str] = set()
        stack: list[str] = []
        sccs: list[list[str]] = []

        def dfs(v: str) -> None:
            indices[v] = lowlink[v] = idx_counter[0]
            idx_counter[0] += 1
            stack.append(v)
            on_stack.add(v)
            for w in adj.get(v, ()):
                if w not in indices:
                    dfs(w)
                    lowlink[v] = min(lowlink[v], lowlink[w])
                elif w in on_stack:
                    lowlink[v] = min(lowlink[v], indices[w])
            if lowlink[v] == indices[v]:
                comp: list[str] = []
                while True:
                    w = stack.pop()
                    on_stack.remove(w)
                    comp.append(w)
                    if w == v:
                        break
                sccs.append(comp)

        for v in nodes:
            if v not in indices:
                dfs(v)
        return sccs

    def bridges_and_aps(nodes: set[str], adj: dict[str, set[str]]) -> tuple[int, int]:
        timer = [0]
        disc: dict[str, int] = {}
        low: dict[str, int] = {}
        bridges = [0]
        aps: set[str] = set()

        def dfs(u: str, parent: str | None) -> None:
            disc[u] = low[u] = timer[0]
            timer[0] += 1
            children = 0
            for v in adj.get(u, ()):
                if v == parent:
                    continue
                if v not in disc:
                    children += 1
                    dfs(v, u)
                    low[u] = min(low[u], low[v])
                    if low[v] > disc[u]:
                        bridges[0] += 1
                    if parent is not None and low[v] >= disc[u]:
                        aps.add(u)
                else:
                    low[u] = min(low[u], disc[v])
            if parent is None and children > 1:
                aps.add(u)

        for v in sorted(nodes):
            if v not in disc:
                dfs(v, None)
        return bridges[0], len(aps)

    assert len(items) == 210, f"Expected 210 items, got {len(items)}"
    assert len(recipes) == 320, f"Expected 320 recipes, got {len(recipes)}"
    assert len(facilities) == 50, f"Expected 50 facilities, got {len(facilities)}"
    facs_with_recipes = {r["facilityId"] for r in recipes}
    assert len(facs_with_recipes) == 19, f"Expected 19 facilities with recipes, got {len(facs_with_recipes)}"

    max_in = max(len(f.get("conveyorInputPorts", [])) + len(f.get("waterPipeInputPorts", [])) for f in facilities)
    max_out = max(len(f.get("conveyorOutputPorts", [])) + len(f.get("waterPipeOutputPorts", [])) for f in facilities)
    max_total = max(
        len(f.get("conveyorInputPorts", []))
        + len(f.get("waterPipeInputPorts", []))
        + len(f.get("conveyorOutputPorts", []))
        + len(f.get("waterPipeOutputPorts", []))
        for f in facilities
    )
    assert (max_in, max_out, max_total) == (14, 7, 20), f"Unexpected port maxima: {(max_in, max_out, max_total)}"

    item_ids = [it["id"] for it in items]
    item_adj: dict[str, set[str]] = defaultdict(set)
    produced: set[str] = set()
    consumed: set[str] = set()
    producers: dict[str, list[str]] = defaultdict(list)
    for r in recipes:
        for o in r["outputs"]:
            produced.add(o["itemId"])
            producers[o["itemId"]].append(r["id"])
        for inp in r["inputs"]:
            consumed.add(inp["itemId"])
            for o in r["outputs"]:
                if inp["itemId"] != o["itemId"]:
                    item_adj[inp["itemId"]].add(o["itemId"])

    item_sccs = tarjan_sccs(item_ids, item_adj)
    item_nt = sorted([len(c) for c in item_sccs if len(c) > 1], reverse=True)
    assert len(item_sccs) == 84 and item_nt == [119] + [2] * 8, (
        f"Unexpected item SCCs: total={len(item_sccs)}, nontrivial={item_nt}"
    )

    recipe_ids = [r["id"] for r in recipes]
    recipe_adj: dict[str, set[str]] = defaultdict(set)
    for r in recipes:
        for inp in r["inputs"]:
            for p in producers.get(inp["itemId"], ()):
                recipe_adj[p].add(r["id"])
    recipe_nt = sorted([len(c) for c in tarjan_sccs(recipe_ids, recipe_adj) if len(c) > 1], reverse=True)
    assert recipe_nt == [218] + [2] * 8, f"Unexpected recipe SCCs: {recipe_nt}"

    nodis = [r for r in recipes if r["facilityId"] != "ITEM_PORT_DISMANTLER_1"]
    nodis_producers: dict[str, list[str]] = defaultdict(list)
    for r in nodis:
        for o in r["outputs"]:
            nodis_producers[o["itemId"]].append(r["id"])
    nodis_adj: dict[str, set[str]] = defaultdict(set)
    for r in nodis:
        for inp in r["inputs"]:
            for p in nodis_producers.get(inp["itemId"], ()):
                nodis_adj[p].add(r["id"])
    nodis_nt = sorted([len(c) for c in tarjan_sccs([r["id"] for r in nodis], nodis_adj) if len(c) > 1], reverse=True)
    assert nodis_nt == [49, 6] + [2] * 9, f"Unexpected non-dismantler recipe SCCs: {nodis_nt}"

    mid_items = produced & consumed
    assert len(mid_items) == 167, f"Expected 167 produced-and-consumed items, got {len(mid_items)}"
    undir: dict[str, set[str]] = defaultdict(set)
    edges: set[tuple[str, str]] = set()
    for u, nbrs in item_adj.items():
        if u not in mid_items:
            continue
        for v in nbrs:
            if v in mid_items and u != v:
                undir[u].add(v)
                undir[v].add(u)
                edges.add((u, v) if u < v else (v, u))
    n_bridges, n_aps = bridges_and_aps(mid_items, undir)
    assert (len(edges), n_bridges, n_aps) == (283, 19, 17), (
        f"Unexpected induced 167-item graph: edges={len(edges)}, bridges={n_bridges}, aps={n_aps}"
    )


def validate_facility_images(facilities: list[dict[str, Any]]) -> int:
    missing: list[str] = []
    invalid: list[str] = []
    for fac in facilities:
        fid = str(fac["id"]).upper()
        png_path = FACILITY_IMAGES_DIR / f"{fid}.png"
        if not png_path.is_file() or png_path.stat().st_size == 0:
            missing.append(fid)
        elif not png_path.read_bytes().startswith(PNG_MAGIC):
            invalid.append(fid)
    assert not missing, f"Missing PNG facility images under {FACILITY_IMAGES_DIR}: {missing}"
    assert not invalid, f"Invalid (non-PNG) facility images under {FACILITY_IMAGES_DIR}: {invalid}"
    return len(facilities)


def main() -> int:
    parser = argparse.ArgumentParser(description="Sync or validate Endfield JSON game data and locales.")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--check", action="store_true", help="Validate local data/*.json, data/lang/*.json, and images.")
    group.add_argument(
        "--check-graph",
        action="store_true",
        help="Validate committed recipe/item graph SCC and port census invariants.",
    )
    group.add_argument(
        "--sync-lang",
        action="store_true",
        help="Fetch upstream translations into data/lang/*.json for the existing local data/*.json.",
    )
    group.add_argument(
        "--sync-images",
        action="store_true",
        help="Fetch upstream facility PNG icons into web/public/images/facilities/.",
    )
    args = parser.parse_args()

    if args.check_graph:
        facilities = json.loads((DATA_DIR / "facilities.json").read_text(encoding="utf-8"))
        items = json.loads((DATA_DIR / "items.json").read_text(encoding="utf-8"))
        recipes = json.loads((DATA_DIR / "recipes.json").read_text(encoding="utf-8"))
        validate_graph_census(facilities, items, recipes)
        print("[OK] Validated graph census invariants (items=210, recipes=320, facilities=50/19)")
        return 0

    if args.check:
        facilities = json.loads((DATA_DIR / "facilities.json").read_text(encoding="utf-8"))
        items = json.loads((DATA_DIR / "items.json").read_text(encoding="utf-8"))
        recipes = json.loads((DATA_DIR / "recipes.json").read_text(encoding="utf-8"))
        locales = load_local_locales()
        validate_data(facilities, items, recipes, locales)
        png_count = validate_facility_images(facilities)
        lang_list = ", ".join(sorted(locales.keys()))
        print(
            f"[OK] Validated {len(facilities)} facilities, {len(items)} items, "
            f"{len(recipes)} recipes, {len(locales)} locales ({lang_list}), "
            f"{png_count} PNG facility images"
        )
        return 0

    if args.sync_images:
        facilities = json.loads((DATA_DIR / "facilities.json").read_text(encoding="utf-8"))
        from_enkad, from_calc = sync_facility_images(facilities)
        print(
            f"[OK] Synced {from_enkad + from_calc} PNG facility images "
            f"({from_enkad} enkad.enka.network, {from_calc} endfield-calc) in {FACILITY_IMAGES_DIR}"
        )
        return 0

    if args.sync_lang:
        facilities = json.loads((DATA_DIR / "facilities.json").read_text(encoding="utf-8"))
        items = json.loads((DATA_DIR / "items.json").read_text(encoding="utf-8"))
        recipes = json.loads((DATA_DIR / "recipes.json").read_text(encoding="utf-8"))
        fbt = fetch_json(ENDFIELD_DATA_RAW + "FactoryBuildingTable.json")
        rev = fetch_json(ENDFIELD_DATA_RAW + "FactoryBuildingItemReverseTable.json")
        item_table = fetch_json(ENDFIELD_DATA_RAW + "ItemTable.json")

        locales = build_locales(facilities, items, fbt, rev, item_table)

        stripped_fac = [{k: v for k, v in f.items() if k != "displayName"} for f in facilities]
        stripped_items = [{k: v for k, v in it.items() if k != "displayName"} for it in items]
        validate_data(stripped_fac, stripped_items, recipes, locales)

        if stripped_fac != facilities:
            (DATA_DIR / "facilities.json").write_text(json.dumps(stripped_fac, indent=2) + "\n", encoding="utf-8")
        if stripped_items != items:
            (DATA_DIR / "items.json").write_text(json.dumps(stripped_items, indent=2) + "\n", encoding="utf-8")
        write_locales(locales)
        lang_list = ", ".join(sorted(locales.keys()))
        print(
            f"[OK] Synced {len(locales)} locales ({lang_list}) for "
            f"{len(stripped_fac)} facilities and {len(stripped_items)} items"
        )
        return 0

    facilities, items, recipes, locales = sync_all()
    validate_data(facilities, items, recipes, locales)

    (DATA_DIR / "facilities.json").write_text(json.dumps(facilities, indent=2) + "\n", encoding="utf-8")
    (DATA_DIR / "items.json").write_text(json.dumps(items, indent=2) + "\n", encoding="utf-8")
    (DATA_DIR / "recipes.json").write_text(json.dumps(recipes, indent=2) + "\n", encoding="utf-8")
    write_locales(locales)
    lang_list = ", ".join(sorted(locales.keys()))
    print(
        f"[OK] Synced {len(facilities)} facilities, {len(items)} items, "
        f"{len(recipes)} recipes, {len(locales)} locales ({lang_list})"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
