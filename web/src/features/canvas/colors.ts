/**
 * Facility display colors matching AppWindow::getFacilityColor in src/GUI/AppWindow.cpp.
 */
const FACILITY_RGB: Record<string, [number, number, number]> = {
  ITEM_PORT_FURNANCE_1: [255, 100, 50],
  ITEM_PORT_GRINDER_1: [100, 200, 100],
  ITEM_PORT_SHAPER_1: [100, 150, 255],
  ITEM_PORT_WINDER_1: [200, 100, 255],
  ITEM_PORT_CMPT_MC_1: [255, 200, 50],
  ITEM_PORT_SEEDCOL_1: [50, 200, 50],
  ITEM_PORT_PLANTER_1: [100, 255, 150],
  ITEM_PORT_FILLING_PD_MC_1: [255, 150, 200],
  ITEM_PORT_TOOLS_ASM_MC_1: [200, 200, 100],
  ITEM_PORT_DISMANTLER_1: [255, 80, 80],
  ITEM_PORT_LIQUID_CLEANER_1: [80, 200, 255],
  ITEM_PORT_MIX_POOL_1: [150, 100, 200],
  ITEM_PORT_THICKENER_1: [200, 150, 100],
  ITEM_PORT_XIRANITE_OVEN_1: [255, 50, 150],
  ITEM_PORT_POWER_DIFFUSER_1: [50, 150, 255],
  ITEM_PORT_LOG_HONGS_BUS_SOURCE: [255, 120, 180],
  ITEM_PORT_LOG_HONGS_BUS: [220, 90, 150],
  ITEM_LOG_CONNECTOR: [80, 120, 255],
  ITEM_LOG_CONVERGER: [255, 170, 60],
  ITEM_LOG_SPLITTER: [255, 220, 80],
};

const FALLBACK_RGB: [number, number, number] = [180, 180, 180];

export function getFacilityRgb(typeId: string): [number, number, number] {
  return FACILITY_RGB[typeId] ?? FALLBACK_RGB;
}

export function rgba(rgb: [number, number, number], alpha: number): string {
  return `rgba(${rgb[0]}, ${rgb[1]}, ${rgb[2]}, ${alpha})`;
}
