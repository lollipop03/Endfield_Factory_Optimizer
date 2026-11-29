#!/usr/bin/env python3
"""Sync data/facilities.json, data/items.json, and data/recipes.json from
JamboChen/endfield-calc (v1.5 items/recipes/locales) and rmxlinux/EndfieldData
(FactoryBuildingTable, logistics tables, power pole tables).

Usage:
  python3 scripts/sync_game_data.py          # fetch upstream & update data/*.json
  python3 scripts/sync_game_data.py --check  # validate existing data/*.json only
"""

from __future__ import annotations

import argparse
import json
import re
import sys
import urllib.request
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parent.parent
DATA_DIR = REPO_ROOT / "data"

ENDFIELD_CALC_RAW = "https://raw.githubusercontent.com/JamboChen/endfield-calc/master/"
ENDFIELD_DATA_RAW = "https://raw.githubusercontent.com/rmxlinux/EndfieldData/main/TableCfg/"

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


def sync_all() -> tuple[list[dict[str, Any]], list[dict[str, Any]], list[dict[str, Any]]]:
    fbt = fetch_json(ENDFIELD_DATA_RAW + "FactoryBuildingTable.json")
    rev = fetch_json(ENDFIELD_DATA_RAW + "FactoryBuildingItemReverseTable.json")
    power_poles = fetch_json(ENDFIELD_DATA_RAW + "FactoryPowerPoleTable.json")
    item_table = fetch_json(ENDFIELD_DATA_RAW + "ItemTable.json")
    i18n_en = fetch_json(ENDFIELD_DATA_RAW + "I18nTextTable_EN.json")

    ec_items_ts = fetch_text(ENDFIELD_CALC_RAW + "src/data/items.ts")
    ec_recipes_ts = fetch_text(ENDFIELD_CALC_RAW + "src/data/recipes.ts")
    ec_en_items = fetch_json(ENDFIELD_CALC_RAW + "public/locales/en/item.json")

    def resolve_item_name(item_id_lower: str) -> str:
        it = item_table.get(item_id_lower, {})
        nid = it.get("name", {}).get("id")
        if nid is not None and str(nid) in i18n_en:
            return i18n_en[str(nid)]
        return ""

    # 1. Build facilities.json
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

        display_name = resolve_item_name(item_lower)
        if not display_name:
            nid = b.get("name", {}).get("id")
            display_name = i18n_en.get(str(nid), fac_id) if nid is not None else fac_id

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
            "displayName": display_name,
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

    for fac_id, item_lower, fallback_name, kind, in_ports, out_ports in LOGISTICS_ORDER:
        display_name = resolve_item_name(item_lower) or fallback_name
        entry = {
            "id": fac_id,
            "displayName": display_name,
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

    # 2. Build items.json
    raw_items = parse_ts_array(ec_items_ts, "items")
    items: list[dict[str, Any]] = []
    for raw in raw_items:
        iid = raw["id"]
        entry = {"id": iid}
        en_name = ec_en_items.get(iid.lower(), "")
        if en_name:
            entry["displayName"] = en_name
        entry["tier"] = int(raw.get("tier", 1))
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

    return facilities, items, recipes


def validate_data(
    facilities: list[dict[str, Any]],
    items: list[dict[str, Any]],
    recipes: list[dict[str, Any]],
) -> None:
    fac_ids: set[str] = set()
    for f in facilities:
        fid = f["id"]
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

    item_ids: set[str] = set()
    for it in items:
        iid = it["id"]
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


def main() -> int:
    parser = argparse.ArgumentParser(description="Sync or validate Endfield v1.5 JSON data files.")
    parser.add_argument("--check", action="store_true", help="Validate local data/*.json without fetching.")
    args = parser.parse_args()

    if args.check:
        facilities = json.loads((DATA_DIR / "facilities.json").read_text(encoding="utf-8"))
        items = json.loads((DATA_DIR / "items.json").read_text(encoding="utf-8"))
        recipes = json.loads((DATA_DIR / "recipes.json").read_text(encoding="utf-8"))
        validate_data(facilities, items, recipes)
        print(f"[OK] Validated {len(facilities)} facilities, {len(items)} items, {len(recipes)} recipes")
        return 0

    facilities, items, recipes = sync_all()
    validate_data(facilities, items, recipes)

    (DATA_DIR / "facilities.json").write_text(json.dumps(facilities, indent=2) + "\n", encoding="utf-8")
    (DATA_DIR / "items.json").write_text(json.dumps(items, indent=2) + "\n", encoding="utf-8")
    (DATA_DIR / "recipes.json").write_text(json.dumps(recipes, indent=2) + "\n", encoding="utf-8")
    print(f"[OK] Synced {len(facilities)} facilities, {len(items)} items, {len(recipes)} recipes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
