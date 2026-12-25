import type { LayoutIssueKind, NodeIssueKind } from './diagnostics';
import type { StarterPresetId } from './starterPresets';
import type { CatalogLocales, FacilityType } from './types';

export type Language = 'en' | 'ko' | 'ja' | 'zh-Hans' | 'zh-Hant';

export const SUPPORTED_LANGUAGES: readonly Language[] = ['en', 'ko', 'ja', 'zh-Hans', 'zh-Hant'];

export const LANGUAGE_LABELS: Record<Language, string> = {
  en: 'EN',
  ko: '한국어',
  ja: '日本語',
  'zh-Hans': '简体中文',
  'zh-Hant': '繁體中文',
};

export const LANGUAGE_STORAGE_KEY = 'endfield.lang';

export type StatusNoteState =
  | { kind: 'loaded'; filename: string; nodes: number; nets: number }
  | { kind: 'parseFailed'; filename: string }
  | { kind: 'exportFailed' }
  | { kind: 'exported' }
  | { kind: 'pngExported'; filename: string }
  | { kind: 'pngExportFailed' }
  | { kind: 'sharedCopied' }
  | { kind: 'sharedUrlReady' }
  | { kind: 'shareFailed' }
  | { kind: 'shareLinkInvalid' }
  | { kind: 'cleared' };

export interface UiMessages {
  appTitle: string;
  loadingWasm: string;
  initFailedTitle: string;
  languageAriaLabel: string;
  regionValleyBadge: string;
  regionWolongBadge: string;
  regionValleyLabel: string;
  regionWolongLabel: string;
  regionWolongShort: string;
  tabFacilities: string;
  tabRegionIO: string;
  tabControls: string;
  // FacilitiesTab
  facilitiesHint: string;
  facilitiesHintValleyLocked: string;
  filterFacilitiesPlaceholder: string;
  wolongOnlyTooltip: (name: string) => string;
  facilitySizeTooltip: (name: string, w: number, h: number) => string;
  switchToWolongTooltip: string;
  placeFacilityTooltip: (name: string) => string;
  pipeMetaTag: string;
  // IOLinesTab
  sectionRegionMode: string;
  sectionDirectionGrid: string;
  valleyActiveDirectionsHint: string;
  ioLineDirectionsAria: string;
  compassLabels: readonly [string, string, string, string, string, string, string, string, string];
  sectionLineLengths: string;
  northLength: string;
  westLength: string;
  ioLengthsSummary: (north: number, west: number) => string;
  sectionWaterEntrySides: string;
  waterEntrySidesHint: string;
  wolongWaterSidesAria: string;
  toggleWaterSideTooltip: (dir: string) => string;
  waterSideNames: readonly [string, string, string, string];
  noneLabel: string;
  waterSidesSummary: (sides: string) => string;
  sectionWolongRules: string;
  depotBusPorts: string;
  depotBusSections: string;
  undergroundConduits: string;
  conduitMaxRange: (count: number, maxDist: number) => string;
  wolongRulesHint: string;
  stopToModifyIOHint: string;
  // ControlsTab
  sectionFileProject: string;
  importJson: string;
  exportJson: string;
  exportPng: string;
  shareLink: string;
  clearLayout: string;
  clearLayoutTooltip: string;
  loadPresetPlaceholder: string;
  presetLabels: Record<StarterPresetId, string>;
  sectionTargetBox: string;
  width: string;
  height: string;
  sectionSaParameters: string;
  initTemp: string;
  coolingRate: string;
  stepsPerBatch: string;
  threads: string;
  sectionControls: string;
  autoShrinkBox: string;
  enableLPCompaction: string;
  dynamicPortRouting: string;
  autoManagePylons: string;
  autoManagePylonsTooltip: string;
  startSTSA: string;
  startMTSA: string;
  startMTSATooltipSupported: string;
  startMTSATooltipUnsupported: string;
  undoOptimization: string;
  resetPositions: string;
  abortParallelSA: string;
  stopSingleThread: string;
  applyBestValid: string;
  sectionStats: string;
  statStatus: string;
  statusOptimizingST: string;
  statusOptimizingMT: (threads: number) => string;
  statusIdle: string;
  statusFail: string;
  statusSuccess: string;
  statTemperature: string;
  statIteration: string;
  statEnergy: string;
  statBestEnergy: string;
  statRegion: string;
  statGrid: string;
  statWireLength: string;
  statOverlapArea: string;
  statOobPenalty: string;
  statRoutingFailures: string;
  statBendsCount: string;
  statUnpoweredPenalty: string;
  statIORegionPenalty: string;
  statIllegalRegionFac: string;
  statDepotBusPenalty: string;
  statWaterEntryPenalty: string;
  statConduitPenalty: string;
  statNodesNets: string;
  seed: string;
  seedRandomPlaceholder: string;
  budgetMs: string;
  budgetUnlimitedPlaceholder: string;
  statPhase: string;
  statProgress: string;
  statPareto: string;
  sectionRemoteRefine: string;
  remoteRefineUrlPlaceholder: string;
  remoteRefineButton: string;
  remoteRefiningButton: string;
  // Status notes
  formatStatusNote: (note: StatusNoteState) => string;
  // Canvas & HUD
  fitView: string;
  fitViewTooltip: string;
  pinFacility: string;
  unpinFacility: string;
  pinFacilityTooltip: string;
  unpinFacilityTooltip: string;
  canvasHudHint: string;
  canvasWaterBand: readonly [string, string, string, string];
  canvasNorthIO: string;
  canvasWestIO: string;
  diagnosticsSummary: (count: number) => string;
  diagnosticLabels: Record<LayoutIssueKind, string>;
  diagnosticHints: Record<NodeIssueKind, string>;
  // Port legend & hover tooltip
  portLegendTitle: string;
  portLegendToggleTooltip: string;
  portLegendBeltOut: string;
  portLegendBeltOutDesc: string;
  portLegendBeltIn: string;
  portLegendBeltInDesc: string;
  portLegendPipeOut: string;
  portLegendPipeOutDesc: string;
  portLegendPipeIn: string;
  portLegendPipeInDesc: string;
  portLegendConduitIn: string;
  portLegendConduitInDesc: string;
  portLegendConduitOut: string;
  portLegendConduitOutDesc: string;
  portLegendConnectHint: string;
  // Footer & About/Credits Modal
  footerUnofficialTag: string;
  footerAboutButton: string;
  aboutModalTitle: string;
  aboutCloseLabel: string;
  aboutDisclaimerHeading: string;
  aboutDisclaimerBody: string;
  aboutWarningHeading: string;
  aboutWarningBody: string;
  aboutCreditsHeading: string;
  aboutCreditEnkadDesc: string;
  aboutCreditEndfieldCalcDesc: string;
  aboutCreditEndfieldDataDesc: string;
  aboutCreditStackNote: string;
  aboutSourceHeading: string;
  aboutSourceBody: string;
  aboutRepoLinkLabel: string;
  aboutNoticesLinkLabel: string;
}

export const UI_MESSAGES: Record<Language, UiMessages> = {
  en: {
    appTitle: 'Endfield Factory Optimizer',
    loadingWasm: 'Loading Endfield Factory Optimizer (WASM)...',
    initFailedTitle: 'Failed to initialize WebAssembly optimizer',
    languageAriaLabel: 'Language',
    regionValleyBadge: 'VALLEY IV',
    regionWolongBadge: 'WOLONG',
    regionValleyLabel: 'Valley IV',
    regionWolongLabel: 'Wolong (Wuling)',
    regionWolongShort: 'Wolong',
    tabFacilities: 'Facilities',
    tabRegionIO: 'Region / IO',
    tabControls: 'Controls',
    facilitiesHint: 'Drag onto grid or click + to place',
    facilitiesHintValleyLocked: ' · Wolong facilities locked in Valley IV',
    filterFacilitiesPlaceholder: 'Filter facilities...',
    wolongOnlyTooltip: (name) => `${name} is only available in Wolong (Wuling) mode`,
    facilitySizeTooltip: (name, w, h) => `${name} (${w}x${h})`,
    switchToWolongTooltip: 'Switch to Wolong mode in Region / IO tab',
    placeFacilityTooltip: (name) => `Place ${name}`,
    pipeMetaTag: 'Pipe',
    sectionRegionMode: 'Region Mode',
    sectionDirectionGrid: 'Direction Grid',
    valleyActiveDirectionsHint: 'Active directions: North (N) and West (W)',
    ioLineDirectionsAria: 'IO Line Directions',
    compassLabels: ['NW', 'N', 'NE', 'W', '·', 'E', 'SW', 'S', 'SE'],
    sectionLineLengths: 'Line Lengths',
    northLength: 'North Length',
    westLength: 'West Length',
    ioLengthsSummary: (north, west) => `N: ${north} cells · W: ${west} cells`,
    sectionWaterEntrySides: 'External Water Entry Sides',
    waterEntrySidesHint:
      'Click N / E / S / W to select outside edges where Fluid Pumps & Gas Extractors dock.',
    wolongWaterSidesAria: 'Wolong Water Entry Sides',
    toggleWaterSideTooltip: (dir) => `Toggle ${dir} exterior water side`,
    waterSideNames: ['N', 'E', 'S', 'W'],
    noneLabel: 'None',
    waterSidesSummary: (sides) => `Water Sides: ${sides}`,
    sectionWolongRules: 'Wolong Rules',
    depotBusPorts: 'Depot Bus Ports',
    depotBusSections: 'Depot Bus Sections',
    undergroundConduits: 'Underground Conduits',
    conduitMaxRange: (count, maxDist) => `${count} (max ${maxDist}m)`,
    wolongRulesHint:
      'Bus Sections activate via orthogonal edge touch from a Bus Port. Drag violet UG diamonds from Conduit Inlet to Outlet to link; right-click a diamond to unlink.',
    stopToModifyIOHint: 'Stop optimization to modify region or IO configuration.',
    sectionFileProject: 'File & Project',
    importJson: 'Import JSON',
    exportJson: 'Export JSON',
    exportPng: 'Export PNG',
    shareLink: 'Share Link',
    clearLayout: 'Clear',
    clearLayoutTooltip: 'Start a blank layout',
    loadPresetPlaceholder: 'Load starter example...',
    presetLabels: {
      valley_starter: 'Valley IV — SC Valley Battery (8 fac / 6 nets)',
      valley_dual_line: 'Valley IV — Buck Capsule [B] (11 fac / 9 nets)',
      wolong_fluid: 'Wolong — Liquid Xiranite (11 fac / 8 nets)',
      valley_aic_core: 'Valley IV — HC Valley Battery AIC (22 fac / 20 nets)',
      valley_endgame_aic: 'Valley IV — HC Battery + Buck Capsule [A] (50 fac / 51 nets)',
      wolong_endgame_aic: 'Wolong — SC Wuling Battery + Yazhen [A] (53 fac / 55 nets)',
    },
    sectionTargetBox: 'Target Box',
    width: 'Width',
    height: 'Height',
    sectionSaParameters: 'SA Parameters',
    initTemp: 'Init Temp',
    coolingRate: 'Cooling Rate',
    stepsPerBatch: 'Steps/Batch (ST-SA)',
    threads: 'Threads (MT-SA)',
    sectionControls: 'Controls',
    autoShrinkBox: 'Auto-Shrink Box',
    enableLPCompaction: 'Enable LP Compaction',
    dynamicPortRouting: 'Dynamic Port Routing',
    autoManagePylons: 'Auto-Manage Pylons',
    autoManagePylonsTooltip: 'Add pylons on power starvation and prune redundant unpinned pylons during compaction',
    startSTSA: 'Start ST-SA',
    startMTSA: 'Start MT-SA',
    startMTSATooltipSupported: 'Run parallel Multi-Threaded SA',
    startMTSATooltipUnsupported:
      'MT-SA requires Cross-Origin Isolation (SharedArrayBuffer), unavailable in this browser context',
    undoOptimization: 'Undo Optimization',
    resetPositions: 'Reset Positions',
    abortParallelSA: 'Abort Parallel SA',
    stopSingleThread: 'Stop Single-Thread',
    applyBestValid: 'Apply Best Valid Result',
    sectionStats: 'Stats',
    statStatus: 'Status',
    statusOptimizingST: 'OPTIMIZING (ST)',
    statusOptimizingMT: (threads) => `OPTIMIZING (MT: ${threads})`,
    statusIdle: 'NO',
    statusFail: 'FAIL',
    statusSuccess: 'SUCCESS',
    statTemperature: 'Temperature',
    statIteration: 'Iteration',
    statEnergy: 'Energy',
    statBestEnergy: 'Best Energy',
    statRegion: 'Region',
    statGrid: 'Grid',
    statWireLength: 'Wire Length',
    statOverlapArea: 'Overlap Area',
    statOobPenalty: 'OOB Penalty',
    statRoutingFailures: 'Routing Failures',
    statBendsCount: 'Bends Count',
    statUnpoweredPenalty: 'Unpowered Penalty',
    statIORegionPenalty: 'IO / Region Penalty',
    statIllegalRegionFac: 'Illegal Region Fac.',
    statDepotBusPenalty: 'Depot Bus Penalty',
    statWaterEntryPenalty: 'Water Entry Penalty',
    statConduitPenalty: 'Conduit Penalty',
    statNodesNets: 'Nodes | Nets',
    seed: 'Seed',
    seedRandomPlaceholder: 'Random',
    budgetMs: 'Budget (ms)',
    budgetUnlimitedPlaceholder: 'Unlimited',
    statPhase: 'Phase',
    statProgress: 'Progress',
    statPareto: 'Pareto',
    sectionRemoteRefine: 'Remote Refine',
    remoteRefineUrlPlaceholder: 'http://127.0.0.1:8787/refine',
    remoteRefineButton: 'Refine',
    remoteRefiningButton: 'Refining...',
    formatStatusNote: (note) => {
      switch (note.kind) {
        case 'loaded':
          return `Loaded ${note.filename} (${note.nodes} nodes, ${note.nets} nets)`;
        case 'parseFailed':
          return `Failed to parse ${note.filename}`;
        case 'exportFailed':
          return 'Failed to export layout JSON';
        case 'exported':
          return 'Exported layout.json';
        case 'pngExported':
          return `Exported ${note.filename}`;
        case 'pngExportFailed':
          return 'Failed to export PNG image';
        case 'sharedCopied':
          return 'Shareable blueprint link copied to clipboard';
        case 'sharedUrlReady':
          return 'Updated URL bar with shareable blueprint link';
        case 'shareFailed':
          return 'Failed to generate shareable link';
        case 'shareLinkInvalid':
          return 'Shared blueprint link is invalid or corrupted';
        case 'cleared':
          return 'Cleared layout';
      }
    },
    fitView: 'Fit View',
    fitViewTooltip: 'Fit grid to viewport (Space)',
    pinFacility: 'Pin',
    unpinFacility: 'Unpin',
    pinFacilityTooltip: 'Lock selected facility position/rotation during optimization (P)',
    unpinFacilityTooltip: 'Unlock selected facility for optimization (P)',
    canvasHudHint:
      'Drag port→port: connect · Right-click: rotate / unlink · Wheel: zoom · R / P / Del',
    canvasWaterBand: ['WATER IN (N)', 'WATER (E)', 'WATER IN (S)', 'WATER (W)'],
    canvasNorthIO: 'N-IO',
    canvasWestIO: 'W',
    diagnosticsSummary: (count) => (count === 1 ? '1 issue' : `${count} issues`),
    diagnosticLabels: {
      overlap: 'Overlap',
      oob: 'Out of Bounds',
      region: 'Wrong Region',
      unpowered: 'Unpowered',
      valleyIo: 'Valley IO',
      bus: 'Depot Bus',
      water: 'Water Dock',
      unrouted: 'Unrouted',
      conduit: 'Conduit',
    },
    diagnosticHints: {
      overlap: 'Overlaps another facility',
      oob: 'Outside target grid bounds',
      region: 'Not allowed in Valley IV mode (switch to Wolong)',
      unpowered: 'Unpowered — place an Electric or Xiranite Pylon within range',
      valleyIo: 'Must sit flush on North/West IO line facing inward',
      bus: 'Disconnected from Depot Bus Port, over bus cap, or unattached loader',
      water: 'Must dock outside an enabled Wolong water edge facing inward',
    },
    portLegendTitle: 'Port Legend',
    portLegendToggleTooltip: 'Show or hide port color legend',
    portLegendBeltOut: 'Belt Output (OUT)',
    portLegendBeltOutDesc: 'Items exit facility',
    portLegendBeltIn: 'Belt Input (IN)',
    portLegendBeltInDesc: 'Items enter facility',
    portLegendPipeOut: 'Pipe Output (OUT)',
    portLegendPipeOutDesc: 'Fluid exits facility',
    portLegendPipeIn: 'Pipe Input (IN)',
    portLegendPipeInDesc: 'Fluid enters facility',
    portLegendConduitIn: 'UG Inlet (UG)',
    portLegendConduitInDesc: 'Sends underground',
    portLegendConduitOut: 'UG Outlet (UG)',
    portLegendConduitOutDesc: 'Receives from underground',
    portLegendConnectHint: 'Drag Output → Input (matching type)',
    footerUnofficialTag: 'Unofficial fan tool',
    footerAboutButton: 'About & Credits',
    aboutModalTitle: 'About & Credits',
    aboutCloseLabel: 'Close',
    aboutDisclaimerHeading: 'Unofficial Fan Project',
    aboutDisclaimerBody:
      'Endfield Factory Optimizer is an unofficial, non-commercial fan-made tool for Arknights: Endfield and is not affiliated with, endorsed by, or associated with Hypergryph or Gryphline. All game data, facility icons, names, and trademarks belong to Hypergryph / Gryphline.',
    aboutWarningHeading: 'Notice',
    aboutWarningBody:
      'Bundled game tables reflect community v1.5 data and may differ from future game patches. Optimization results are heuristic and provided as-is.',
    aboutCreditsHeading: 'Data, Assets & Thanks',
    aboutCreditEnkadDesc: 'In-game facility PNG icons',
    aboutCreditEndfieldCalcDesc: 'Items, recipes, locales & fallback icon (MIT)',
    aboutCreditEndfieldDataDesc: 'Building, logistics, power & i18n tables',
    aboutCreditStackNote:
      'Built with nlohmann/json, Emscripten, React, and Vite (+ Raylib, Dear ImGui, rlImGui for native GUI). MT-SA adapted from Vales-Alonso et al. (2003).',
    aboutSourceHeading: 'Source & License',
    aboutSourceBody:
      'Original source code is licensed under the MIT License. Rights holders may open a GitHub issue to request removal of any asset or table.',
    aboutRepoLinkLabel: 'GitHub Repository',
    aboutNoticesLinkLabel: 'Third-Party Notices',
  },
  ko: {
    appTitle: '엔드필드 공장 최적화 도구',
    loadingWasm: '엔드필드 공장 최적화 도구 (WASM) 불러오는 중...',
    initFailedTitle: 'WebAssembly 최적화 엔진 초기화 실패',
    languageAriaLabel: '언어 선택',
    regionValleyBadge: '4번 협곡',
    regionWolongBadge: '무릉',
    regionValleyLabel: '4번 협곡',
    regionWolongLabel: '무릉',
    regionWolongShort: '무릉',
    tabFacilities: '시설',
    tabRegionIO: '지역 / 입출력',
    tabControls: '제어',
    facilitiesHint: '그리드로 드래그하거나 + 버튼으로 배치',
    facilitiesHintValleyLocked: ' · 4번 협곡에서는 무릉 시설 잠금',
    filterFacilitiesPlaceholder: '시설 검색...',
    wolongOnlyTooltip: (name) => `${name}은(는) 무릉 모드에서만 사용할 수 있습니다`,
    facilitySizeTooltip: (name, w, h) => `${name} (${w}x${h})`,
    switchToWolongTooltip: '지역 / 입출력 탭에서 무릉 모드로 전환하세요',
    placeFacilityTooltip: (name) => `${name} 배치`,
    pipeMetaTag: '파이프',
    sectionRegionMode: '지역 모드',
    sectionDirectionGrid: '입출력 방향',
    valleyActiveDirectionsHint: '활성 방향: 북쪽(북) 및 서쪽(서)',
    ioLineDirectionsAria: '입출력 라인 방향',
    compassLabels: ['북서', '북', '북동', '서', '·', '동', '남서', '남', '남동'],
    sectionLineLengths: '라인 길이',
    northLength: '북쪽 길이',
    westLength: '서쪽 길이',
    ioLengthsSummary: (north, west) => `북: ${north}칸 · 서: ${west}칸`,
    sectionWaterEntrySides: '외부 수자원 경계면',
    waterEntrySidesHint:
      '북 / 동 / 남 / 서를 클릭하여 양수기 및 기체 수집기를 배치할 외부 경계를 선택하세요.',
    wolongWaterSidesAria: '무릉 외부 수자원 경계면',
    toggleWaterSideTooltip: (dir) => `${dir}쪽 외부 수자원 경계 전환`,
    waterSideNames: ['북', '동', '남', '서'],
    noneLabel: '없음',
    waterSidesSummary: (sides) => `수자원 경계: ${sides}`,
    sectionWolongRules: '무릉 규칙',
    depotBusPorts: '창고 입출력 핵심 장치',
    depotBusSections: '창고 입출력 기초 장치',
    undergroundConduits: '매립형 파이프 연결',
    conduitMaxRange: (count, maxDist) => `${count} (최대 ${maxDist}m)`,
    wolongRulesHint:
      '기초 장치는 핵심 장치와 직교 변이 맞닿으면 활성화됩니다. 보라색 UG 다이아몬드를 입구에서 출구로 드래그해 연결하고, 우클릭으로 해제하세요.',
    stopToModifyIOHint: '지역 또는 입출력 설정을 변경하려면 최적화를 중지하세요.',
    sectionFileProject: '파일 및 프로젝트',
    importJson: 'JSON 불러오기',
    exportJson: 'JSON 내보내기',
    exportPng: 'PNG 내보내기',
    shareLink: '링크 공유',
    clearLayout: '초기화',
    clearLayoutTooltip: '빈 레이아웃으로 시작',
    loadPresetPlaceholder: '예제 레이아웃 불러오기...',
    presetLabels: {
      valley_starter: '4번 협곡 — 중용량 협곡 배터리 (8시설 / 6연결)',
      valley_dual_line: '4번 협곡 — 메밀꽃 치유 캡슐(중) (11시설 / 9연결)',
      wolong_fluid: '무릉 — 액체 식양 (11시설 / 8연결)',
      valley_aic_core: '4번 협곡 — 대용량 협곡 배터리 AIC (22시설 / 20연결)',
      valley_endgame_aic: '4번 협곡 — 대용량 배터리 + 메밀꽃 캡슐(대) (50시설 / 51연결)',
      wolong_endgame_aic: '무릉 — 중용량 무릉 배터리 + 고급 야침 주사약 (53시설 / 55연결)',
    },
    sectionTargetBox: '목표 영역',
    width: '너비',
    height: '높이',
    sectionSaParameters: 'SA 파라미터',
    initTemp: '초기 온도',
    coolingRate: '냉각률',
    stepsPerBatch: '배치당 스텝 (ST-SA)',
    threads: '스레드 수 (MT-SA)',
    sectionControls: '실행 제어',
    autoShrinkBox: '영역 자동 축소',
    enableLPCompaction: 'LP 압축 활성화',
    dynamicPortRouting: '동적 포트 라우팅',
    autoManagePylons: '전력 공급기 자동 관리',
    autoManagePylonsTooltip: '전력 부족 시 공급기를 추가하고 압축 중 불필요한 미고정 공급기를 제거합니다',
    startSTSA: 'ST-SA 시작',
    startMTSA: 'MT-SA 시작',
    startMTSATooltipSupported: '병렬 멀티스레드 SA 실행',
    startMTSATooltipUnsupported:
      'MT-SA는 현재 브라우저 환경에서 사용할 수 없는 교차 출처 격리(SharedArrayBuffer)가 필요합니다',
    undoOptimization: '최적화 되돌리기',
    resetPositions: '위치 초기화',
    abortParallelSA: '병렬 SA 중단',
    stopSingleThread: '단일 스레드 중지',
    applyBestValid: '최적 유효 결과 적용',
    sectionStats: '통계',
    statStatus: '상태',
    statusOptimizingST: '최적화 중 (ST)',
    statusOptimizingMT: (threads) => `최적화 중 (MT: ${threads})`,
    statusIdle: '대기',
    statusFail: '실패',
    statusSuccess: '성공',
    statTemperature: '온도',
    statIteration: '반복 횟수',
    statEnergy: '에너지',
    statBestEnergy: '최적 에너지',
    statRegion: '지역',
    statGrid: '그리드',
    statWireLength: '배선 길이',
    statOverlapArea: '겹침 면적',
    statOobPenalty: '영역 이탈 페널티',
    statRoutingFailures: '라우팅 실패',
    statBendsCount: '꺾임 횟수',
    statUnpoweredPenalty: '전력 미공급 페널티',
    statIORegionPenalty: '입출력 / 지역 페널티',
    statIllegalRegionFac: '허용되지 않은 시설',
    statDepotBusPenalty: '창고 라인 페널티',
    statWaterEntryPenalty: '수자원 경계 페널티',
    statConduitPenalty: '매립 파이프 페널티',
    statNodesNets: '시설 | 연결',
    seed: '시드',
    seedRandomPlaceholder: '무작위',
    budgetMs: '시간 제한 (ms)',
    budgetUnlimitedPlaceholder: '무제한',
    statPhase: '단계',
    statProgress: '진행률',
    statPareto: '파레토',
    sectionRemoteRefine: '원격 최적화',
    remoteRefineUrlPlaceholder: 'http://127.0.0.1:8787/refine',
    remoteRefineButton: '최적화',
    remoteRefiningButton: '최적화 중...',
    formatStatusNote: (note) => {
      switch (note.kind) {
        case 'loaded':
          return `${note.filename} 불러옴 (시설 ${note.nodes}개, 연결 ${note.nets}개)`;
        case 'parseFailed':
          return `${note.filename} 파싱 실패`;
        case 'exportFailed':
          return '레이아웃 JSON 내보내기 실패';
        case 'exported':
          return 'layout.json 내보냄';
        case 'pngExported':
          return `${note.filename} 이미지 내보냄`;
        case 'pngExportFailed':
          return 'PNG 이미지 내보내기 실패';
        case 'sharedCopied':
          return '공유 링크를 클립보드에 복사했습니다';
        case 'sharedUrlReady':
          return '주소창에 공유 링크가 반영되었습니다';
        case 'shareFailed':
          return '공유 링크 생성 실패';
        case 'shareLinkInvalid':
          return '공유된 블루프린트 링크가 올바르지 않습니다';
        case 'cleared':
          return '레이아웃 초기화됨';
      }
    },
    fitView: '화면 맞춤',
    fitViewTooltip: '그리드를 화면에 맞춤 (Space)',
    pinFacility: '고정',
    unpinFacility: '고정 해제',
    pinFacilityTooltip: '최적화 중 선택한 시설의 위치와 회전을 고정합니다 (P)',
    unpinFacilityTooltip: '선택한 시설의 고정을 해제해 최적화 대상에 포함합니다 (P)',
    canvasHudHint:
      '포트 드래그: 연결 · 우클릭: 회전 / 연결 해제 · 휠: 확대/축소 · R / P / Del',
    canvasWaterBand: ['수자원 (북)', '수자원 (동)', '수자원 (남)', '수자원 (서)'],
    canvasNorthIO: '북-IO',
    canvasWestIO: '서',
    diagnosticsSummary: (count) => `문제 ${count}건`,
    diagnosticLabels: {
      overlap: '겹침',
      oob: '영역 초과',
      region: '지역 제한',
      unpowered: '전력 없음',
      valleyIo: '협곡 IO',
      bus: '버스 연결',
      water: '수원 도킹',
      unrouted: '배선 실패',
      conduit: '암관 오류',
    },
    diagnosticHints: {
      overlap: '다른 시설과 겹쳐 있습니다',
      oob: '목표 그리드 영역을 벗어났습니다',
      region: '4번 협곡에서 사용할 수 없는 시설입니다 (무릉으로 전환)',
      unpowered: '전력 미공급 — 중계기 또는 식양 중계기 범위 안에 배치하세요',
      valleyIo: '북쪽/서쪽 IO 라인에 밀착해 안쪽을 향해야 합니다',
      bus: '창고 입출력 라인 원점과 분리되었거나 한도 초과/미부착 상태입니다',
      water: '활성화된 무릉 수자원 외곽 경계에 안쪽 방향으로 도킹해야 합니다',
    },
    portLegendTitle: '포트 범례',
    portLegendToggleTooltip: '포트 색상 범례 펼치기/접기',
    portLegendBeltOut: '벨트 출력 (OUT)',
    portLegendBeltOutDesc: '시설에서 아이템이 나감',
    portLegendBeltIn: '벨트 입력 (IN)',
    portLegendBeltInDesc: '시설로 아이템이 들어옴',
    portLegendPipeOut: '파이프 출력 (OUT)',
    portLegendPipeOutDesc: '시설에서 유체가 나감',
    portLegendPipeIn: '파이프 입력 (IN)',
    portLegendPipeInDesc: '시설로 유체가 들어옴',
    portLegendConduitIn: '매립 입구 (UG)',
    portLegendConduitInDesc: '지하로 보내기',
    portLegendConduitOut: '매립 출구 (UG)',
    portLegendConduitOutDesc: '지하에서 받기',
    portLegendConnectHint: '연결: 출력 → 입력으로 드래그 (같은 종류끼리)',
    footerUnofficialTag: '비공식 팬 도구',
    footerAboutButton: '정보 · 출처',
    aboutModalTitle: '정보 및 출처',
    aboutCloseLabel: '닫기',
    aboutDisclaimerHeading: '비공식 팬 프로젝트',
    aboutDisclaimerBody:
      'Endfield Factory Optimizer는 명일방주: 엔드필드의 비공식·비상업적 팬 제작 도구이며 Hypergryph 또는 Gryphline과 제휴, 보증 또는 관련이 없습니다. 모든 게임 데이터, 시설 아이콘, 명칭 및 상표의 권리는 Hypergryph / Gryphline에 귀속됩니다.',
    aboutWarningHeading: '주의사항',
    aboutWarningBody:
      '포함된 게임 데이터는 커뮤니티 v1.5 테이블 기준이며 향후 게임 패치와 다를 수 있습니다. 최적화 결과는 휴리스틱 기반으로 현 상태 그대로 제공됩니다.',
    aboutCreditsHeading: '데이터 · 에셋 및 감사',
    aboutCreditEnkadDesc: '인게임 시설 PNG 아이콘',
    aboutCreditEndfieldCalcDesc: '아이템, 레시피, 번역 및 대체 아이콘 (MIT)',
    aboutCreditEndfieldDataDesc: '시설, 물류, 전력 및 다국어 테이블',
    aboutCreditStackNote:
      'nlohmann/json, Emscripten, React, Vite(네이티브 GUI: Raylib, Dear ImGui, rlImGui)로 제작되었으며, MT-SA는 Vales-Alonso et al. (2003)을 참고해 적용했습니다.',
    aboutSourceHeading: '소스 코드 및 라이선스',
    aboutSourceBody:
      '원본 소스 코드는 MIT 라이선스를 따릅니다. 권리자께서는 에셋 또는 테이블 삭제가 필요한 경우 GitHub 이슈로 요청해 주세요.',
    aboutRepoLinkLabel: 'GitHub 저장소',
    aboutNoticesLinkLabel: '서드파티 고지',
  },
  ja: {
    appTitle: 'エンドフィールド工場最適化ツール',
    loadingWasm: 'エンドフィールド工場最適化ツール (WASM) を読み込み中...',
    initFailedTitle: 'WebAssembly 最適化エンジンの初期化に失敗しました',
    languageAriaLabel: '言語選択',
    regionValleyBadge: '四号谷地',
    regionWolongBadge: '武陵',
    regionValleyLabel: '四号谷地',
    regionWolongLabel: '武陵',
    regionWolongShort: '武陵',
    tabFacilities: '施設',
    tabRegionIO: '地域 / 入出力',
    tabControls: '制御',
    facilitiesHint: 'グリッドへドラッグ、または + ボタンで配置',
    facilitiesHintValleyLocked: ' · 四号谷地では武陵施設はロックされます',
    filterFacilitiesPlaceholder: '施設を検索...',
    wolongOnlyTooltip: (name) => `${name}は武陵モードでのみ使用できます`,
    facilitySizeTooltip: (name, w, h) => `${name} (${w}x${h})`,
    switchToWolongTooltip: '地域 / 入出力タブで武陵モードに切り替えてください',
    placeFacilityTooltip: (name) => `${name}を配置`,
    pipeMetaTag: 'パイプ',
    sectionRegionMode: '地域モード',
    sectionDirectionGrid: '入出力方向',
    valleyActiveDirectionsHint: '有効な方向: 北 (N) と 西 (W)',
    ioLineDirectionsAria: '入出力ライン方向',
    compassLabels: ['北西', '北', '北東', '西', '·', '東', '南西', '南', '南東'],
    sectionLineLengths: 'ライン長',
    northLength: '北側の長さ',
    westLength: '西側の長さ',
    ioLengthsSummary: (north, west) => `北: ${north}マス · 西: ${west}マス`,
    sectionWaterEntrySides: '外部水源の境界',
    waterEntrySidesHint:
      '北 / 東 / 南 / 西をクリックして、液体ポンプ・ガス収集ポンプを配置する外周を選択してください。',
    wolongWaterSidesAria: '武陵の外部水源境界',
    toggleWaterSideTooltip: (dir) => `${dir}側の外部水源境界を切り替え`,
    waterSideNames: ['北', '東', '南', '西'],
    noneLabel: 'なし',
    waterSidesSummary: (sides) => `水源境界: ${sides}`,
    sectionWolongRules: '武陵ルール',
    depotBusPorts: '倉庫連結ハブ基礎',
    depotBusSections: '倉庫連結ハブ部品',
    undergroundConduits: '地下配管リンク',
    conduitMaxRange: (count, maxDist) => `${count} (最大 ${maxDist}m)`,
    wolongRulesHint:
      'ハブ部品はハブ基礎と辺が接すると有効化されます。紫色の UG ひし形を地下配管（入）から（出）へドラッグして接続し、右クリックで解除します。',
    stopToModifyIOHint: '地域や入出力設定を変更するには最適化を停止してください。',
    sectionFileProject: 'ファイル / プロジェクト',
    importJson: 'JSON 読込',
    exportJson: 'JSON 保存',
    exportPng: 'PNG 保存',
    shareLink: 'リンク共有',
    clearLayout: 'クリア',
    clearLayoutTooltip: '空のレイアウトから開始',
    loadPresetPlaceholder: 'サンプルレイアウトを読み込む...',
    presetLabels: {
      valley_starter: '四号谷地 — 中容量谷地バッテリー (8設備 / 6接続)',
      valley_dual_line: '四号谷地 — 蕎花カプセルⅡ (11設備 / 9接続)',
      wolong_fluid: '武陵 — 液化息壌 (11設備 / 8接続)',
      valley_aic_core: '四号谷地 — 大容量谷地バッテリー AIC (22設備 / 20接続)',
      valley_endgame_aic: '四号谷地 — 大容量バッテリー + 蕎花カプセルⅢ (50設備 / 51接続)',
      wolong_endgame_aic: '武陵 — 中容量武陵バッテリー + 芽針注射剤Ⅱ (53設備 / 55接続)',
    },
    sectionTargetBox: '目標領域',
    width: '幅',
    height: '高さ',
    sectionSaParameters: 'SA パラメータ',
    initTemp: '初期温度',
    coolingRate: '冷却率',
    stepsPerBatch: 'バッチ当たりのステップ (ST-SA)',
    threads: 'スレッド数 (MT-SA)',
    sectionControls: '実行制御',
    autoShrinkBox: '領域の自動縮小',
    enableLPCompaction: 'LP 圧縮を有効化',
    dynamicPortRouting: '動的ポート配線',
    autoManagePylons: '送電スタンド自動管理',
    autoManagePylonsTooltip: '電力不足時に送電スタンドを追加し、圧縮時に不要な未固定スタンドを削除します',
    startSTSA: 'ST-SA 開始',
    startMTSA: 'MT-SA 開始',
    startMTSATooltipSupported: 'マルチスレッド並列 SA を実行',
    startMTSATooltipUnsupported:
      'MT-SA には現在のブラウザー環境で利用できないクロスオリジン分離 (SharedArrayBuffer) が必要です',
    undoOptimization: '最適化を元に戻す',
    resetPositions: '配置をリセット',
    abortParallelSA: '並列 SA を中止',
    stopSingleThread: '単一スレッド停止',
    applyBestValid: '最良の有効結果を適用',
    sectionStats: '統計',
    statStatus: '状態',
    statusOptimizingST: '最適化中 (ST)',
    statusOptimizingMT: (threads) => `最適化中 (MT: ${threads})`,
    statusIdle: '待機',
    statusFail: '失敗',
    statusSuccess: '成功',
    statTemperature: '温度',
    statIteration: '反復回数',
    statEnergy: 'エネルギー',
    statBestEnergy: '最良エネルギー',
    statRegion: '地域',
    statGrid: 'グリッド',
    statWireLength: '配線長',
    statOverlapArea: '重複面積',
    statOobPenalty: '領域外ペナルティ',
    statRoutingFailures: '配線失敗',
    statBendsCount: '屈曲回数',
    statUnpoweredPenalty: '未給電ペナルティ',
    statIORegionPenalty: '入出力 / 地域ペナルティ',
    statIllegalRegionFac: '地域非対応施設',
    statDepotBusPenalty: '倉庫ハブペナルティ',
    statWaterEntryPenalty: '水源境界ペナルティ',
    statConduitPenalty: '地下配管ペナルティ',
    statNodesNets: '施設 | 接続',
    seed: 'シード',
    seedRandomPlaceholder: 'ランダム',
    budgetMs: '時間制限 (ms)',
    budgetUnlimitedPlaceholder: '無制限',
    statPhase: 'フェーズ',
    statProgress: '進捗',
    statPareto: 'パレート',
    sectionRemoteRefine: 'リモート最適化',
    remoteRefineUrlPlaceholder: 'http://127.0.0.1:8787/refine',
    remoteRefineButton: '最適化',
    remoteRefiningButton: '最適化中...',
    formatStatusNote: (note) => {
      switch (note.kind) {
        case 'loaded':
          return `${note.filename} を読み込みました (施設 ${note.nodes}、接続 ${note.nets})`;
        case 'parseFailed':
          return `${note.filename} の解析に失敗しました`;
        case 'exportFailed':
          return 'レイアウト JSON の書き出しに失敗しました';
        case 'exported':
          return 'layout.json を書き出しました';
        case 'pngExported':
          return `${note.filename} を書き出しました`;
        case 'pngExportFailed':
          return 'PNG 画像の書き出しに失敗しました';
        case 'sharedCopied':
          return '共有リンクをクリップボードにコピーしました';
        case 'sharedUrlReady':
          return 'URL バーに共有リンクを設定しました';
        case 'shareFailed':
          return '共有リンクの作成に失敗しました';
        case 'shareLinkInvalid':
          return '共有リンクの形式が正しくありません';
        case 'cleared':
          return 'レイアウトをクリアしました';
      }
    },
    fitView: '全体表示',
    fitViewTooltip: 'グリッドを画面に合わせる (Space)',
    pinFacility: '固定',
    unpinFacility: '固定解除',
    pinFacilityTooltip: '最適化中に選択した施設の位置と回転を固定します (P)',
    unpinFacilityTooltip: '選択した施設の固定を解除して最適化対象に戻します (P)',
    canvasHudHint:
      'ポート間ドラッグ: 接続 · 右クリック: 回転 / 解除 · ホイール: 拡大縮小 · R / P / Del',
    canvasWaterBand: ['水源 (北)', '水源 (東)', '水源 (南)', '水源 (西)'],
    canvasNorthIO: '北-IO',
    canvasWestIO: '西',
    diagnosticsSummary: (count) => `問題 ${count}件`,
    diagnosticLabels: {
      overlap: '重複',
      oob: '範囲外',
      region: '地域制限',
      unpowered: '未給電',
      valleyIo: '谷地IO',
      bus: 'バス未接続',
      water: '水源ドック',
      unrouted: '配線失敗',
      conduit: '暗管エラー',
    },
    diagnosticHints: {
      overlap: '他の設備と重なっています',
      oob: '目標グリッドの範囲外です',
      region: '四号谷地では使用できない設備です（武陵に切替）',
      unpowered: '電力未供給 — 中継タワーまたは息壌中継タワーの範囲内に配置してください',
      valleyIo: '北・西のIOラインに密着し、内側向きに配置してください',
      bus: '倉庫連結ハブと未接続、上限超過、またはローダー未接続です',
      water: '有効な武陵の水源外周に内側向きでドッキングしてください',
    },
    portLegendTitle: 'ポート凡例',
    portLegendToggleTooltip: 'ポート色の凡例を表示/非表示',
    portLegendBeltOut: 'ベルト出力 (OUT)',
    portLegendBeltOutDesc: '施設から搬出',
    portLegendBeltIn: 'ベルト入力 (IN)',
    portLegendBeltInDesc: '施設へ搬入',
    portLegendPipeOut: 'パイプ出力 (OUT)',
    portLegendPipeOutDesc: '施設から液体を搬出',
    portLegendPipeIn: 'パイプ入力 (IN)',
    portLegendPipeInDesc: '施設へ液体を搬入',
    portLegendConduitIn: '暗管入口 (UG)',
    portLegendConduitInDesc: '地下へ送る',
    portLegendConduitOut: '暗管出口 (UG)',
    portLegendConduitOutDesc: '地下から受け取る',
    portLegendConnectHint: '接続: 出力 → 入力へドラッグ (同種のみ)',
    footerUnofficialTag: '非公式ファンツール',
    footerAboutButton: '情報・クレジット',
    aboutModalTitle: '情報・クレジット',
    aboutCloseLabel: '閉じる',
    aboutDisclaimerHeading: '非公式ファンプロジェクト',
    aboutDisclaimerBody:
      'Endfield Factory Optimizer は『アークナイツ：エンドフィールド』の非公式・非商用ファンツールであり、Hypergryph および Gryphline とは一切関係・提携・公認されていません。すべてのゲームデータ、施設アイコン、名称および商標は Hypergryph / Gryphline に帰属します。',
    aboutWarningHeading: 'ご注意',
    aboutWarningBody:
      '収録データはコミュニティの v1.5 テーブルに基づいており、今後のゲームアップデートと異なる場合があります。最適化結果はヒューリスティック手法によるもので、無保証で提供されます。',
    aboutCreditsHeading: 'データ・素材・謝辞',
    aboutCreditEnkadDesc: 'ゲーム内施設 PNG アイコン',
    aboutCreditEndfieldCalcDesc: 'アイテム・レシピ・翻訳および予備アイコン (MIT)',
    aboutCreditEndfieldDataDesc: '施設・物流・電力・多言語テーブル',
    aboutCreditStackNote:
      'nlohmann/json、Emscripten、React、Vite（ネイティブ GUI は Raylib・Dear ImGui・rlImGui）を使用。MT-SA は Vales-Alonso et al. (2003) を参考に実装しています。',
    aboutSourceHeading: 'ソースコード・ライセンス',
    aboutSourceBody:
      '独自ソースコードは MIT ライセンスで公開されています。権利者様からの素材・データ削除要請は GitHub Issue よりご連絡ください。',
    aboutRepoLinkLabel: 'GitHub リポジトリ',
    aboutNoticesLinkLabel: 'サードパーティ通知',
  },
  'zh-Hans': {
    appTitle: '终末地工厂布局优化器',
    loadingWasm: '正在加载终末地工厂布局优化器 (WASM)...',
    initFailedTitle: 'WebAssembly 优化引擎初始化失败',
    languageAriaLabel: '选择语言',
    regionValleyBadge: '四号谷地',
    regionWolongBadge: '武陵',
    regionValleyLabel: '四号谷地',
    regionWolongLabel: '武陵',
    regionWolongShort: '武陵',
    tabFacilities: '设施',
    tabRegionIO: '地区 / 存取',
    tabControls: '控制',
    facilitiesHint: '拖放到网格或点击 + 放置设施',
    facilitiesHintValleyLocked: ' · 四号谷地模式已锁定武陵设施',
    filterFacilitiesPlaceholder: '搜索设施...',
    wolongOnlyTooltip: (name) => `${name}仅可在武陵模式下使用`,
    facilitySizeTooltip: (name, w, h) => `${name} (${w}x${h})`,
    switchToWolongTooltip: '请在“地区 / 存取”标签页切换至武陵模式',
    placeFacilityTooltip: (name) => `放置 ${name}`,
    pipeMetaTag: '管道',
    sectionRegionMode: '地区模式',
    sectionDirectionGrid: '存取方向',
    valleyActiveDirectionsHint: '有效方向：北 (N) 与 西 (W)',
    ioLineDirectionsAria: '存取线方向',
    compassLabels: ['西北', '北', '东北', '西', '·', '东', '西南', '南', '东南'],
    sectionLineLengths: '存取线长度',
    northLength: '北侧长度',
    westLength: '西侧长度',
    ioLengthsSummary: (north, west) => `北: ${north}格 · 西: ${west}格`,
    sectionWaterEntrySides: '外部水源边界',
    waterEntrySidesHint:
      '点击 北 / 东 / 南 / 西 选择可供水泵与气体收集泵停靠的外侧边界。',
    wolongWaterSidesAria: '武陵外部水源边界',
    toggleWaterSideTooltip: (dir) => `切换${dir}侧外部水源边界`,
    waterSideNames: ['北', '东', '南', '西'],
    noneLabel: '无',
    waterSidesSummary: (sides) => `水源边界: ${sides}`,
    sectionWolongRules: '武陵规则',
    depotBusPorts: '仓库存取线源桩',
    depotBusSections: '仓库存取线基段',
    undergroundConduits: '暗管连接',
    conduitMaxRange: (count, maxDist) => `${count} (最大 ${maxDist}m)`,
    wolongRulesHint:
      '存取线基段需与源桩正交贴边才可激活。拖动紫色 UG 菱形从暗管入口连向出口，右键菱形可取消连接。',
    stopToModifyIOHint: '请先停止优化再修改地区或存取配置。',
    sectionFileProject: '文件与项目',
    importJson: '导入 JSON',
    exportJson: '导出 JSON',
    exportPng: '导出 PNG',
    shareLink: '分享链接',
    clearLayout: '清空',
    clearLayoutTooltip: '新建空白布局',
    loadPresetPlaceholder: '加载示例布局...',
    presetLabels: {
      valley_starter: '四号谷地 — 中容谷地电池 (8设施 / 6连接)',
      valley_dual_line: '四号谷地 — 优质荞愈胶囊 (11设施 / 9连接)',
      wolong_fluid: '武陵 — 液化息壤 (11设施 / 8连接)',
      valley_aic_core: '四号谷地 — 高容谷地电池核心 (22设施 / 20连接)',
      valley_endgame_aic: '四号谷地 — 高容电池 + 精选荞愈胶囊 (50设施 / 51连接)',
      wolong_endgame_aic: '武陵 — 中容武陵电池 + 优质芽针针剂 (53设施 / 55连接)',
    },
    sectionTargetBox: '目标区域',
    width: '宽度',
    height: '高度',
    sectionSaParameters: 'SA 参数',
    initTemp: '初始温度',
    coolingRate: '冷却率',
    stepsPerBatch: '每批步数 (ST-SA)',
    threads: '线程数 (MT-SA)',
    sectionControls: '运行控制',
    autoShrinkBox: '自动收缩区域',
    enableLPCompaction: '启用 LP 压缩',
    dynamicPortRouting: '动态端口布线',
    autoManagePylons: '自动管理供电桩',
    autoManagePylonsTooltip: '供电不足时自动补充供电桩，并在压缩时移除多余的未固定供电桩',
    startSTSA: '启动 ST-SA',
    startMTSA: '启动 MT-SA',
    startMTSATooltipSupported: '运行多线程并行 SA',
    startMTSATooltipUnsupported:
      'MT-SA 需要跨源隔离（SharedArrayBuffer），当前浏览器上下文不可用',
    undoOptimization: '撤销优化',
    resetPositions: '重置位置',
    abortParallelSA: '中止并行 SA',
    stopSingleThread: '停止单线程',
    applyBestValid: '应用最优有效结果',
    sectionStats: '统计信息',
    statStatus: '状态',
    statusOptimizingST: '优化中 (ST)',
    statusOptimizingMT: (threads) => `优化中 (MT: ${threads})`,
    statusIdle: '待机',
    statusFail: '失败',
    statusSuccess: '成功',
    statTemperature: '温度',
    statIteration: '迭代次数',
    statEnergy: '能量',
    statBestEnergy: '最优能量',
    statRegion: '地区',
    statGrid: '网格',
    statWireLength: '线缆长度',
    statOverlapArea: '重叠面积',
    statOobPenalty: '越界惩罚',
    statRoutingFailures: '布线失败',
    statBendsCount: '弯折次数',
    statUnpoweredPenalty: '未供电惩罚',
    statIORegionPenalty: '存取 / 地区惩罚',
    statIllegalRegionFac: '地区限制设施',
    statDepotBusPenalty: '存取线惩罚',
    statWaterEntryPenalty: '水源边界惩罚',
    statConduitPenalty: '暗管惩罚',
    statNodesNets: '设施 | 连线',
    seed: '随机种子',
    seedRandomPlaceholder: '随机',
    budgetMs: '时间预算 (ms)',
    budgetUnlimitedPlaceholder: '不限',
    statPhase: '阶段',
    statProgress: '进度',
    statPareto: '帕累托',
    sectionRemoteRefine: '远程优化',
    remoteRefineUrlPlaceholder: 'http://127.0.0.1:8787/refine',
    remoteRefineButton: '优化',
    remoteRefiningButton: '优化中...',
    formatStatusNote: (note) => {
      switch (note.kind) {
        case 'loaded':
          return `已加载 ${note.filename}（${note.nodes} 个设施，${note.nets} 条连线）`;
        case 'parseFailed':
          return `解析 ${note.filename} 失败`;
        case 'exportFailed':
          return '导出布局 JSON 失败';
        case 'exported':
          return '已导出 layout.json';
        case 'pngExported':
          return `已导出 ${note.filename}`;
        case 'pngExportFailed':
          return '导出 PNG 图片失败';
        case 'sharedCopied':
          return '已复制分享链接到剪贴板';
        case 'sharedUrlReady':
          return '已在地址栏生成分享链接';
        case 'shareFailed':
          return '生成分享链接失败';
        case 'shareLinkInvalid':
          return '分享链接无效或已损坏';
        case 'cleared':
          return '已清空布局';
      }
    },
    fitView: '适应视图',
    fitViewTooltip: '将网格缩放至视图大小 (Space)',
    pinFacility: '固定',
    unpinFacility: '取消固定',
    pinFacilityTooltip: '优化时锁定选中设施的位置和旋转 (P)',
    unpinFacilityTooltip: '解锁选中设施以参与优化 (P)',
    canvasHudHint:
      '拖动端口相连 · 右键：旋转 / 断开 · 滚轮：缩放 · R / P / Del',
    canvasWaterBand: ['水源 (北)', '水源 (东)', '水源 (南)', '水源 (西)'],
    canvasNorthIO: '北-IO',
    canvasWestIO: '西',
    diagnosticsSummary: (count) => `${count} 项问题`,
    diagnosticLabels: {
      overlap: '重叠',
      oob: '越界',
      region: '地区限制',
      unpowered: '未供电',
      valleyIo: '谷地存取',
      bus: '存取线',
      water: '水源停靠',
      unrouted: '布线失败',
      conduit: '暗管错误',
    },
    diagnosticHints: {
      overlap: '与其他设施发生重叠',
      oob: '超出目标网格边界',
      region: '四号谷地模式下不可使用（请切换至武陵）',
      unpowered: '未供电 — 请在供电桩或息壤供电桩范围内放置',
      valleyIo: '需紧贴北侧/西侧存取线且端口朝向场内',
      bus: '未连接至仓库存取线源桩、超过数量上限或存取机未贴合',
      water: '需停靠在已启用的武陵外部水源边界外侧且管道朝向场内',
    },
    portLegendTitle: '端口图例',
    portLegendToggleTooltip: '展开或收起端口颜色图例',
    portLegendBeltOut: '传送带输出 (OUT)',
    portLegendBeltOutDesc: '物品从设施输出',
    portLegendBeltIn: '传送带输入 (IN)',
    portLegendBeltInDesc: '物品进入设施',
    portLegendPipeOut: '管道输出 (OUT)',
    portLegendPipeOutDesc: '流体从设施输出',
    portLegendPipeIn: '管道输入 (IN)',
    portLegendPipeInDesc: '流体进入设施',
    portLegendConduitIn: '暗管入口 (UG)',
    portLegendConduitInDesc: '送入地下',
    portLegendConduitOut: '暗管出口 (UG)',
    portLegendConduitOutDesc: '从地下接收',
    portLegendConnectHint: '连接：从输出拖向同类输入',
    footerUnofficialTag: '非官方同人工具',
    footerAboutButton: '关于与致谢',
    aboutModalTitle: '关于与致谢',
    aboutCloseLabel: '关闭',
    aboutDisclaimerHeading: '非官方同人项目',
    aboutDisclaimerBody:
      'Endfield Factory Optimizer 是《明日方舟：终末地》的非官方、非商业粉丝工具，与 Hypergryph 或 Gryphline 无任何关联、赞助或背书关系。所有游戏数据、设施图标、名称及商标均归 Hypergryph / Gryphline 所有。',
    aboutWarningHeading: '注意事项',
    aboutWarningBody:
      '内置游戏数据基于社区 v1.5 数据表，可能与后续游戏更新存在差异。布局优化结果为启发式计算结果，按现状提供。',
    aboutCreditsHeading: '数据、素材与致谢',
    aboutCreditEnkadDesc: '游戏内设施 PNG 图标',
    aboutCreditEndfieldCalcDesc: '物品、配方、多语言文本与备用图标 (MIT)',
    aboutCreditEndfieldDataDesc: '设施、物流、电力与多语言数据表',
    aboutCreditStackNote:
      '基于 nlohmann/json、Emscripten、React 与 Vite 构建（原生 GUI 使用 Raylib、Dear ImGui、rlImGui）；MT-SA 并行策略改编自 Vales-Alonso et al. (2003)。',
    aboutSourceHeading: '源代码与许可证',
    aboutSourceBody:
      '本项目原创源代码采用 MIT 许可证。版权方或上游维护者如需移除素材或数据表，请通过 GitHub Issue 联系。',
    aboutRepoLinkLabel: 'GitHub 仓库',
    aboutNoticesLinkLabel: '第三方声明',
  },
  'zh-Hant': {
    appTitle: '終末地工廠佈局優化器',
    loadingWasm: '正在載入終末地工廠佈局優化器 (WASM)...',
    initFailedTitle: 'WebAssembly 優化引擎初始化失敗',
    languageAriaLabel: '選擇語言',
    regionValleyBadge: '四號谷地',
    regionWolongBadge: '武陵',
    regionValleyLabel: '四號谷地',
    regionWolongLabel: '武陵',
    regionWolongShort: '武陵',
    tabFacilities: '設施',
    tabRegionIO: '地區 / 存取',
    tabControls: '控制',
    facilitiesHint: '拖放到網格或點擊 + 放置設施',
    facilitiesHintValleyLocked: ' · 四號谷地模式已鎖定武陵設施',
    filterFacilitiesPlaceholder: '搜尋設施...',
    wolongOnlyTooltip: (name) => `${name}僅可在武陵模式下使用`,
    facilitySizeTooltip: (name, w, h) => `${name} (${w}x${h})`,
    switchToWolongTooltip: '請在「地區 / 存取」分頁切換至武陵模式',
    placeFacilityTooltip: (name) => `放置 ${name}`,
    pipeMetaTag: '管道',
    sectionRegionMode: '地區模式',
    sectionDirectionGrid: '存取方向',
    valleyActiveDirectionsHint: '有效方向：北 (N) 與 西 (W)',
    ioLineDirectionsAria: '存取線方向',
    compassLabels: ['西北', '北', '東北', '西', '·', '東', '西南', '南', '東南'],
    sectionLineLengths: '存取線長度',
    northLength: '北側長度',
    westLength: '西側長度',
    ioLengthsSummary: (north, west) => `北: ${north}格 · 西: ${west}格`,
    sectionWaterEntrySides: '外部水源邊界',
    waterEntrySidesHint:
      '點擊 北 / 東 / 南 / 西 選擇可供水泵與氣體收集泵停靠的外側邊界。',
    wolongWaterSidesAria: '武陵外部水源邊界',
    toggleWaterSideTooltip: (dir) => `切換${dir}側外部水源邊界`,
    waterSideNames: ['北', '東', '南', '西'],
    noneLabel: '無',
    waterSidesSummary: (sides) => `水源邊界: ${sides}`,
    sectionWolongRules: '武陵規則',
    depotBusPorts: '倉庫存取線源樁',
    depotBusSections: '倉庫存取線基段',
    undergroundConduits: '暗管連接',
    conduitMaxRange: (count, maxDist) => `${count} (最大 ${maxDist}m)`,
    wolongRulesHint:
      '存取線基段需與源樁正交貼邊才可啟用。拖曳紫色 UG 菱形從暗管入口連向出口，右鍵菱形可取消連接。',
    stopToModifyIOHint: '請先停止優化再修改地區或存取設定。',
    sectionFileProject: '檔案與專案',
    importJson: '匯入 JSON',
    exportJson: '匯出 JSON',
    exportPng: '匯出 PNG',
    shareLink: '分享連結',
    clearLayout: '清空',
    clearLayoutTooltip: '建立空白佈局',
    loadPresetPlaceholder: '載入範例佈局...',
    presetLabels: {
      valley_starter: '四號谷地 — 中容量谷地電池 (8設施 / 6連接)',
      valley_dual_line: '四號谷地 — 優質蕎癒膠囊 (11設施 / 9連接)',
      wolong_fluid: '武陵 — 液化息壤 (11設施 / 8連接)',
      valley_aic_core: '四號谷地 — 高容量谷地電池核心 (22設施 / 20連接)',
      valley_endgame_aic: '四號谷地 — 高容電池 + 精選蕎癒膠囊 (50設施 / 51連接)',
      wolong_endgame_aic: '武陵 — 中容量武陵電池 + 優質芽針針劑 (53設施 / 55連接)',
    },
    sectionTargetBox: '目標區域',
    width: '寬度',
    height: '高度',
    sectionSaParameters: 'SA 參數',
    initTemp: '初始溫度',
    coolingRate: '冷卻率',
    stepsPerBatch: '每批步數 (ST-SA)',
    threads: '執行緒數 (MT-SA)',
    sectionControls: '執行控制',
    autoShrinkBox: '自動收縮區域',
    enableLPCompaction: '啟用 LP 壓縮',
    dynamicPortRouting: '動態連接埠佈線',
    autoManagePylons: '自動管理供電樁',
    autoManagePylonsTooltip: '供電不足時自動補充供電樁，並在壓縮時移除多餘的未固定供電樁',
    startSTSA: '啟動 ST-SA',
    startMTSA: '啟動 MT-SA',
    startMTSATooltipSupported: '執行多執行緒並行 SA',
    startMTSATooltipUnsupported:
      'MT-SA 需要跨來源隔離（SharedArrayBuffer），目前瀏覽器環境無法使用',
    undoOptimization: '復原優化',
    resetPositions: '重設位置',
    abortParallelSA: '中止並行 SA',
    stopSingleThread: '停止單執行緒',
    applyBestValid: '套用最優有效結果',
    sectionStats: '統計資訊',
    statStatus: '狀態',
    statusOptimizingST: '優化中 (ST)',
    statusOptimizingMT: (threads) => `優化中 (MT: ${threads})`,
    statusIdle: '待機',
    statusFail: '失敗',
    statusSuccess: '成功',
    statTemperature: '溫度',
    statIteration: '迭代次數',
    statEnergy: '能量',
    statBestEnergy: '最優能量',
    statRegion: '地區',
    statGrid: '網格',
    statWireLength: '線路長度',
    statOverlapArea: '重疊面積',
    statOobPenalty: '越界懲罰',
    statRoutingFailures: '佈線失敗',
    statBendsCount: '彎折次數',
    statUnpoweredPenalty: '未供電懲罰',
    statIORegionPenalty: '存取 / 地區懲罰',
    statIllegalRegionFac: '地區限制設施',
    statDepotBusPenalty: '存取線懲罰',
    statWaterEntryPenalty: '水源邊界懲罰',
    statConduitPenalty: '暗管懲罰',
    statNodesNets: '設施 | 連線',
    seed: '隨機種子',
    seedRandomPlaceholder: '隨機',
    budgetMs: '時間預算 (ms)',
    budgetUnlimitedPlaceholder: '不限',
    statPhase: '階段',
    statProgress: '進度',
    statPareto: '柏拉圖',
    sectionRemoteRefine: '遠端最佳化',
    remoteRefineUrlPlaceholder: 'http://127.0.0.1:8787/refine',
    remoteRefineButton: '最佳化',
    remoteRefiningButton: '最佳化中...',
    formatStatusNote: (note) => {
      switch (note.kind) {
        case 'loaded':
          return `已載入 ${note.filename}（${note.nodes} 個設施，${note.nets} 條連線）`;
        case 'parseFailed':
          return `解析 ${note.filename} 失敗`;
        case 'exportFailed':
          return '匯出佈局 JSON 失敗';
        case 'exported':
          return '已匯出 layout.json';
        case 'pngExported':
          return `已匯出 ${note.filename}`;
        case 'pngExportFailed':
          return '匯出 PNG 圖片失敗';
        case 'sharedCopied':
          return '已複製分享連結到剪貼簿';
        case 'sharedUrlReady':
          return '已在網址列產生分享連結';
        case 'shareFailed':
          return '產生分享連結失敗';
        case 'shareLinkInvalid':
          return '分享連結無效或已損毀';
        case 'cleared':
          return '已清空佈局';
      }
    },
    fitView: '適應檢視',
    fitViewTooltip: '將網格縮放至檢視大小 (Space)',
    pinFacility: '固定',
    unpinFacility: '取消固定',
    pinFacilityTooltip: '優化時鎖定選取設施的位置與旋轉 (P)',
    unpinFacilityTooltip: '解鎖選取設施以參與優化 (P)',
    canvasHudHint:
      '拖曳連接埠相連 · 右鍵：旋轉 / 斷開 · 滾輪：縮放 · R / P / Del',
    canvasWaterBand: ['水源 (北)', '水源 (東)', '水源 (南)', '水源 (西)'],
    canvasNorthIO: '北-IO',
    canvasWestIO: '西',
    diagnosticsSummary: (count) => `${count} 項問題`,
    diagnosticLabels: {
      overlap: '重疊',
      oob: '越界',
      region: '地區限制',
      unpowered: '未供電',
      valleyIo: '谷地存取',
      bus: '存取線',
      water: '水源停靠',
      unrouted: '佈線失敗',
      conduit: '暗管錯誤',
    },
    diagnosticHints: {
      overlap: '與其他設施發生重疊',
      oob: '超出目標網格邊界',
      region: '四號谷地模式下不可使用（請切換至武陵）',
      unpowered: '未供電 — 請在供電樁或息壤供電樁範圍內放置',
      valleyIo: '需緊貼北側/西側存取線且連接埠朝向場內',
      bus: '未連接至倉庫存取線源樁、超過數量上限或存取機未貼合',
      water: '需停靠在已啟用的武陵外部水源邊界外側且管道朝向場內',
    },
    portLegendTitle: '連接埠圖例',
    portLegendToggleTooltip: '展開或收起連接埠顏色圖例',
    portLegendBeltOut: '輸送帶輸出 (OUT)',
    portLegendBeltOutDesc: '物品從設施輸出',
    portLegendBeltIn: '輸送帶輸入 (IN)',
    portLegendBeltInDesc: '物品進入設施',
    portLegendPipeOut: '管道輸出 (OUT)',
    portLegendPipeOutDesc: '流體從設施輸出',
    portLegendPipeIn: '管道輸入 (IN)',
    portLegendPipeInDesc: '流體進入設施',
    portLegendConduitIn: '暗管入口 (UG)',
    portLegendConduitInDesc: '送入地下',
    portLegendConduitOut: '暗管出口 (UG)',
    portLegendConduitOutDesc: '從地下接收',
    portLegendConnectHint: '連接：從輸出拖向同類輸入',
    footerUnofficialTag: '非官方同人工具',
    footerAboutButton: '關於與致謝',
    aboutModalTitle: '關於與致謝',
    aboutCloseLabel: '關閉',
    aboutDisclaimerHeading: '非官方同人專案',
    aboutDisclaimerBody:
      'Endfield Factory Optimizer 是《明日方舟：終末地》的非官方、非商業粉絲工具，與 Hypergryph 或 Gryphline 無任何關聯、贊助或背書關係。所有遊戲資料、設施圖示、名稱及商標皆歸 Hypergryph / Gryphline 所有。',
    aboutWarningHeading: '注意事項',
    aboutWarningBody:
      '內建遊戲資料基於社群 v1.5 資料表，可能與後續遊戲更新有所差異。佈局優化結果為啟發式演算法產出，依現狀提供。',
    aboutCreditsHeading: '資料、素材與致謝',
    aboutCreditEnkadDesc: '遊戲內設施 PNG 圖示',
    aboutCreditEndfieldCalcDesc: '物品、配方、多語言文本與備用圖示 (MIT)',
    aboutCreditEndfieldDataDesc: '設施、物流、電力與多語言資料表',
    aboutCreditStackNote:
      '以 nlohmann/json、Emscripten、React 與 Vite 建置（原生 GUI 使用 Raylib、Dear ImGui、rlImGui）；MT-SA 並行策略改編自 Vales-Alonso et al. (2003)。',
    aboutSourceHeading: '原始碼與授權',
    aboutSourceBody:
      '本專案原創原始碼採用 MIT 授權條款。權利人或上游維護者如需移除素材或資料表，請透過 GitHub Issue 聯繫。',
    aboutRepoLinkLabel: 'GitHub 儲存庫',
    aboutNoticesLinkLabel: '第三方聲明',
  },
};

function isSupportedLanguage(value: string | null | undefined): value is Language {
  return (
    value === 'en' ||
    value === 'ko' ||
    value === 'ja' ||
    value === 'zh-Hans' ||
    value === 'zh-Hant'
  );
}

export function detectInitialLanguage(
  storage?: Pick<Storage, 'getItem'> | null,
  navigatorLang?: string,
): Language {
  try {
    const store = storage === undefined ? globalThis.localStorage : storage;
    const saved = store?.getItem(LANGUAGE_STORAGE_KEY);
    if (isSupportedLanguage(saved)) return saved;
  } catch {
    // Ignore storage access failures (private browsing / sandboxed iframes).
  }

  const navLang = (navigatorLang ?? globalThis.navigator?.language ?? '').toLowerCase();
  if (navLang.startsWith('ko')) {
    return 'ko';
  }
  if (navLang.startsWith('ja')) {
    return 'ja';
  }
  if (navLang.startsWith('zh')) {
    if (
      navLang.includes('hant') ||
      navLang.includes('-tw') ||
      navLang.includes('-hk') ||
      navLang.includes('-mo')
    ) {
      return 'zh-Hant';
    }
    return 'zh-Hans';
  }
  return 'en';
}

export function persistLanguage(
  lang: Language,
  storage?: Pick<Storage, 'setItem'> | null,
): void {
  try {
    const store = storage === undefined ? globalThis.localStorage : storage;
    store?.setItem(LANGUAGE_STORAGE_KEY, lang);
  } catch {
    // Ignore storage write failures.
  }
}

export function getFacilityName(
  facility: Pick<FacilityType, 'id' | 'displayName'>,
  lang: Language,
  locales?: CatalogLocales,
): string {
  const upperId = facility.id.toUpperCase();
  const localized = locales?.[lang]?.facilities?.[upperId];
  if (localized) return localized;
  const fallbackEn = locales?.en?.facilities?.[upperId];
  if (fallbackEn) return fallbackEn;
  return facility.displayName || facility.id;
}

export function getFacilityNameById(
  typeId: string,
  lang: Language,
  facilityMap: Map<string, FacilityType>,
  locales?: CatalogLocales,
): string {
  const upperId = typeId.toUpperCase();
  const localized = locales?.[lang]?.facilities?.[upperId];
  if (localized) return localized;
  const fallbackEn = locales?.en?.facilities?.[upperId];
  if (fallbackEn) return fallbackEn;
  const ft = facilityMap.get(upperId) ?? facilityMap.get(typeId);
  return ft ? ft.displayName || ft.id : typeId;
}

export function getItemName(
  itemId: string,
  lang: Language,
  locales?: CatalogLocales,
): string {
  const upperId = itemId.toUpperCase();
  const localized = locales?.[lang]?.items?.[upperId];
  if (localized) return localized;
  const fallbackEn = locales?.en?.items?.[upperId];
  if (fallbackEn) return fallbackEn;
  return itemId;
}
