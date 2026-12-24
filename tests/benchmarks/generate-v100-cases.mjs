/**
 * Generates the diagnostic V≈100 coupled benchmark suite from the verified
 * wolong_aic_wuling_53 fixture. Two copies are stacked and linked with two
 * cross-module conveyor nets so the active net graph is one connected component.
 *
 * Output: tests/benchmarks/scale-cases-v100.json
 */

import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { loadGameCatalog, validateCaseRecipeIntegrity } from './benchmark-utils.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(__dirname, '../..');
const baseSuitePath = path.join(__dirname, 'scale-cases.json');
const outPath = path.join(__dirname, 'scale-cases-v100.json');

const ID_OFFSET = 100;
const Y_OFFSET = 50;
const CROSS_ITEM = 'ITEM_BOTTLED_REC_HP_5';
const CROSS_SRC = 41; // TOOLS_ASM_MC_1 -> hub 0 (ITEM_BOTTLED_REC_HP_5)
const CROSS_DST = 0;  // ITEM_PORT_SP_SUB_HUB_1

function findBaseCase() {
    const suite = JSON.parse(fs.readFileSync(baseSuitePath, 'utf8'));
    const base = suite.cases.find((c) => c.name === 'wolong_aic_wuling_53');
    if (!base) throw new Error('base case wolong_aic_wuling_53 not found');
    return base;
}

function buildCoupledLayout(baseLayout) {
    const nodes = [];
    for (const n of baseLayout.nodes) {
        nodes.push({ ...n, connectedNodeIds: [] });
    }
    for (const n of baseLayout.nodes) {
        nodes.push({
            ...n,
            id: n.id + ID_OFFSET,
            y: n.y + Y_OFFSET,
            connectedNodeIds: [],
        });
    }

    const nets = [];
    for (const net of baseLayout.nets) {
        nets.push({ ...net });
    }
    for (const net of baseLayout.nets) {
        nets.push({
            ...net,
            srcId: net.srcId + ID_OFFSET,
            dstId: net.dstId + ID_OFFSET,
        });
    }

    const aCross = nets.find(
        (n) => n.srcId === CROSS_SRC && n.dstId === CROSS_DST && n.itemId === CROSS_ITEM,
    );
    const bCross = nets.find(
        (n) => n.srcId === CROSS_SRC + ID_OFFSET &&
               n.dstId === CROSS_DST + ID_OFFSET &&
               n.itemId === CROSS_ITEM,
    );
    if (!aCross || !bCross) throw new Error('cross-link candidate nets not found');

    // A hub input ports 0/1 are used by A43/A41; port 2 is free.
    bCross.dstId = CROSS_DST;
    bCross.dstPortIdx = 2;
    // B hub input port 1 is freed by moving B41 -> A0; A41 -> B0 uses it.
    aCross.dstId = CROSS_DST + ID_OFFSET;
    aCross.dstPortIdx = 1;

    // Keep connectedNodeIds consistent with the final net list.
    for (const n of nodes) n.connectedNodeIds = [];
    for (const net of nets) {
        const src = nodes.find((n) => n.id === net.srcId);
        const dst = nodes.find((n) => n.id === net.dstId);
        if (!src || !dst) throw new Error(`net endpoint missing: ${net.srcId} -> ${net.dstId}`);
        if (!src.connectedNodeIds.includes(dst.id)) src.connectedNodeIds.push(dst.id);
        if (!dst.connectedNodeIds.includes(src.id)) dst.connectedNodeIds.push(src.id);
    }

    return {
        nodes,
        nets,
        ioLines: {
            ...baseLayout.ioLines,
            maxBusPorts: 2,
            maxBusSections: 24,
        },
    };
}

function effectiveDims(n) {
    return (n.rotation === 90 || n.rotation === 270)
        ? [n.baseH, n.baseW]
        : [n.baseW, n.baseH];
}

function preflightLayout(layout, catalog) {
    const errors = [];
    const ids = new Set();
    for (const n of layout.nodes) {
        if (ids.has(n.id)) errors.push(`duplicate node id ${n.id}`);
        ids.add(n.id);
        const fac = catalog.facilitiesById.get(n.typeId);
        if (!fac) {
            errors.push(`node ${n.id}: unknown typeId ${n.typeId}`);
            continue;
        }
        const [w, h] = effectiveDims(n);
        // Wolong exterior pumps sit outside the west edge by design (x < 0).
        const isExteriorPump = n.typeId === 'ITEM_PORT_PUMP_1';
        if (!isExteriorPump && (n.x < 0 || n.y < 0 || n.x + w > 55 || n.y + h > 96)) {
            errors.push(`node ${n.id}: out of grid bounds`);
        }
        const hubPorts = fac.conveyorInputPorts?.length ?? 0;
        if (n.typeId === 'ITEM_PORT_SP_SUB_HUB_1' && hubPorts < 3) {
            errors.push(`hub ${n.id}: only ${hubPorts} input ports (need 3)`);
        }
    }
    for (let i = 0; i < layout.nodes.length; i++) {
        const a = layout.nodes[i];
        const [aw, ah] = effectiveDims(a);
        for (let j = i + 1; j < layout.nodes.length; j++) {
            const b = layout.nodes[j];
            const [bw, bh] = effectiveDims(b);
            if (a.x < b.x + bw && b.x < a.x + aw && a.y < b.y + bh && b.y < a.y + ah) {
                errors.push(`initial overlap: nodes ${a.id} and ${b.id}`);
            }
        }
    }

    // Active (net-incident) nodes must form one connected component.
    const adj = new Map();
    for (const n of layout.nodes) adj.set(n.id, new Set());
    for (const net of layout.nets) {
        adj.get(net.srcId)?.add(net.dstId);
        adj.get(net.dstId)?.add(net.srcId);
    }
    const incident = [...adj.entries()].filter(([, s]) => s.size > 0).map(([id]) => id);
    const seen = new Set();
    const stack = incident.length > 0 ? [incident[0]] : [];
    while (stack.length > 0) {
        const id = stack.pop();
        if (seen.has(id)) continue;
        seen.add(id);
        for (const nxt of adj.get(id) ?? []) stack.push(nxt);
    }
    if (seen.size !== incident.length) {
        errors.push(`active net graph is disconnected: ${seen.size}/${incident.length} nodes in first component`);
    }
    return errors;
}

function buildCase(base) {
    const layout = buildCoupledLayout(base.layout);
    return {
        name: 'wolong_coupled_v100',
        description:
            '106-facility recipe-verified coupled Wuling (Wolong) AIC complex: two wolong_aic_wuling_53 ' +
            'modules stacked and linked by two cross-module ITEM_BOTTLED_REC_HP_5 conveyor nets ' +
            '(B41 -> A0 hub, A41 -> B0 hub), grid 55x96, bus caps 2 ports / 24 sections. Diagnostic until calibrated.',
        required: false,
        trials: 3,
        threadModes: [0, 4],
        initialGrid: { width: 55, height: 96 },
        timeLimitMs: 120000,
        timeLimitMsByMode: { ST: 120000, 'MT-4': 60000 },
        maxMedianTimeMsByMode: { ST: 90000, 'MT-4': 45000 },
        options: { ...base.options, seed: 12345 },
        benchmark: {
            maxArea: 6500,
            maxMedianArea: 6000,
            maxAreaByMode: { ST: 6500, 'MT-4': 6500 },
            maxMedianAreaByMode: { ST: 6000, 'MT-4': 6000 },
        },
        layout,
    };
}

const base = findBaseCase();
const coupled = buildCase(base);
const catalog = loadGameCatalog(repoRoot);

const preflightErrors = preflightLayout(coupled.layout, catalog);
const integrity = validateCaseRecipeIntegrity(coupled, catalog);
if (!integrity.ok) preflightErrors.push(...integrity.errors);

if (preflightErrors.length > 0) {
    console.error('V≈100 fixture validation failed:');
    for (const e of preflightErrors.slice(0, 20)) console.error('  -', e);
    process.exit(1);
}

const suite = {
    description:
        'Diagnostic V≈100 coupled suite (generated by generate-v100-cases.mjs). ' +
        'Not required for CI until baselines are calibrated.',
    cases: [coupled],
};

function formatSuite(value) {
    const lines = ['{'];
    lines.push('  "description": ' + JSON.stringify(value.description) + ',');
    lines.push('  "cases": [');
    value.cases.forEach((tc, ci) => {
        lines.push('    {');
        for (const [key, val] of Object.entries(tc)) {
            if (key === 'layout') continue;
            const body = JSON.stringify(val, null, 2).replace(/\n/g, '\n      ');
            lines.push(`      ${JSON.stringify(key)}: ${body},`);
        }
        lines.push('      "layout": {');
        lines.push('        "nodes": [');
        tc.layout.nodes.forEach((n, i) => {
            lines.push('          ' + JSON.stringify(n) + (i + 1 < tc.layout.nodes.length ? ',' : ''));
        });
        lines.push('        ],');
        lines.push('        "nets": [');
        tc.layout.nets.forEach((n, i) => {
            lines.push('          ' + JSON.stringify(n) + (i + 1 < tc.layout.nets.length ? ',' : ''));
        });
        lines.push('        ],');
        lines.push('        "ioLines": ' + JSON.stringify(tc.layout.ioLines));
        lines.push('      }');
        lines.push('    }' + (ci + 1 < value.cases.length ? ',' : ''));
    });
    lines.push('  ]');
    lines.push('}');
    return lines.join('\n') + '\n';
}

fs.writeFileSync(outPath, formatSuite(suite), 'utf8');
console.log(
    `wrote ${path.relative(repoRoot, outPath)}: ${coupled.layout.nodes.length} nodes, ` +
    `${coupled.layout.nets.length} nets, integrity=OK, active net graph=connected`,
);
