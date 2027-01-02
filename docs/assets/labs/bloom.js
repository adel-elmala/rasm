// Labs of docs/guides/bloom.html.

// One row of pixels with a bright spot, through the bloom chain of the page in one dimension: each down level samples
// the level above at five bilinear taps with the 13-tap filter's weights along a row (1/8, 1/4, 1/4, 1/4, 1/8), each
// up level adds a three-tap tent of the level below, and the last one divides by the levels it added. The chain stops
// at the last level of at least 2 pixels. It has no Karis weights: a lone bright pixel is what they take out. The tone map mixes the bloom in and maps grays with the page's AgX curve.
RasmLab.register("bloom-chain", function (lab) {
    const svg = lab.svg(760, 330, "One row of pixels with a bright spot in the middle. Top: the pixels on screen after the bloom and the tone curve. Middle: the light along the row on a log scale: the scene, the bloom and their mix. Bottom: the chain's levels and which of them run.");
    const brightness = lab.slider({ label: "Spot brightness (stops above 1)", min: 0, max: 12, step: 1, value: 8, format: function (v) { return `${v} (× ${Math.pow(2, v)})`; } });
    const strength = lab.slider({ label: "Bloom strength", min: 0, max: 0.2, step: 0.01, value: 0.04, format: function (v) { return v.toFixed(2); } });
    const width = lab.choice({ label: "Source width", options: [{ value: "128", label: "128 px" }, { value: "24", label: "24 px" }, { value: "6", label: "6 px" }], value: "128" });
    const levelsOut = lab.readout("levels that run");
    const energyOut = lab.readout("light the bloom keeps");
    const glowOut = lab.readout("pixels made brighter");
    const note = lab.note();
    const taskGlow = lab.task("At strength 0.04 on 128 px, find the lowest brightness whose glow reaches 64 pixels or more.");
    const taskStop = lab.task("Make the chain stop after its first level.");

    const LEVELS = 6;
    const MIN_LEVEL_SIZE = 2;
    const BACKGROUND = 0.05;
    const PLOT_X = 40;
    const PLOT_W = 700;
    const PLOT_TOP = 96;
    const PLOT_BOTTOM = 246;
    const EV_MIN = -6;
    const EV_MAX = 13;

    // AgX for a gray, as on the tone-mapping page: a gray stays gray through both matrices.
    function agxGray(x) {
        const ev = Math.max(-12.47393, Math.min(4.026069, Math.log2(Math.max(x, 1e-10))));
        const t = (ev + 12.47393) / 16.5;
        const t2 = t * t;
        const t4 = t2 * t2;
        const v = 15.5 * t4 * t2 - 40.14 * t4 * t + 31.96 * t4 - 6.868 * t2 * t + 0.4298 * t2 + 0.1191 * t - 0.00232;
        return Math.pow(Math.max(0, Math.min(1, v)), 2.2);
    }
    function toByte(linear) {
        const s = linear <= 0.0031308 ? 12.92 * linear : 1.055 * Math.pow(linear, 1 / 2.4) - 0.055;
        return Math.round(255 * Math.max(0, Math.min(1, s)));
    }
    // A bilinear lookup at texel position p (texel centers at whole numbers), clamped at the edges.
    function sample(row, p) {
        const i = Math.floor(p);
        const f = p - i;
        const at = function (k) { return row[Math.max(0, Math.min(row.length - 1, k))]; };
        return at(i) * (1 - f) + at(i + 1) * f;
    }
    // The position, in the source's texels, of target texel x's center.
    function sourcePosition(x, targetSize, sourceSize) {
        return (x + 0.5) / targetSize * sourceSize - 0.5;
    }
    function downsample(source, size) {
        const taps = [[-2, 0.125], [-1, 0.25], [0, 0.25], [1, 0.25], [2, 0.125]];
        const out = [];
        for (let x = 0; x < size; x++) {
            const p = sourcePosition(x, size, source.length);
            out.push(taps.reduce(function (sum, tap) { return sum + tap[1] * sample(source, p + tap[0]); }, 0));
        }
        return out;
    }
    function upsample(base, lower, scale) {
        return base.map(function (value, x) {
            let tent = 0;
            if (lower) {
                const p = sourcePosition(x, base.length, lower.length);
                tent = 0.25 * sample(lower, p - 1) + 0.5 * sample(lower, p) + 0.25 * sample(lower, p + 1);
            }
            return (value + tent) * scale;
        });
    }
    function levelCount(sizes) {
        let count = 0;
        while (count < sizes.length && sizes[count] >= MIN_LEVEL_SIZE) count++;
        return Math.max(count, 1);
    }

    const cells = lab.el(svg, "g", {});
    lab.el(svg, "text", { x: PLOT_X, y: 22, class: "small", text: "on screen, after the bloom and the tone curve" });
    lab.el(svg, "rect", { x: PLOT_X, y: PLOT_TOP, width: PLOT_W, height: PLOT_BOTTOM - PLOT_TOP, class: "zone" });
    let grid = "";
    for (let ev = EV_MIN; ev <= EV_MAX; ev += 2) {
        const y = PLOT_BOTTOM - (ev - EV_MIN) / (EV_MAX - EV_MIN) * (PLOT_BOTTOM - PLOT_TOP);
        grid += `M${PLOT_X},${y.toFixed(1)}H${PLOT_X + PLOT_W}`;
    }
    lab.el(svg, "path", { d: grid, class: "grid" });
    lab.el(svg, "text", { x: PLOT_X - 6, y: PLOT_TOP + 4, class: "end small", text: "8192" });
    lab.el(svg, "text", { x: PLOT_X - 6, y: PLOT_BOTTOM + 4, class: "end small", text: "1/64" });
    lab.el(svg, "text", { x: PLOT_X, y: PLOT_TOP - 8, class: "small", text: "light along the row, log scale: one grid line = 4 times" });
    const sceneLine = lab.el(svg, "path", { class: "arrow mem dashed" });
    const bloomLine = lab.el(svg, "path", { class: "arrow gpu thick" });
    const mixLine = lab.el(svg, "path", { class: "arrow shader" });
    const levelGroup = lab.el(svg, "g", {});

    function plotY(value) {
        const ev = Math.max(EV_MIN, Math.min(EV_MAX, Math.log2(Math.max(value, 1e-6))));
        return PLOT_BOTTOM - (ev - EV_MIN) / (EV_MAX - EV_MIN) * (PLOT_BOTTOM - PLOT_TOP);
    }
    function path(values) {
        const step = PLOT_W / values.length;
        return values.map(function (v, x) { return `${x === 0 ? "M" : "L"}${(PLOT_X + (x + 0.5) * step).toFixed(1)},${plotY(v).toFixed(1)}`; }).join(" ");
    }

    // The row, its bloom and their mix for a spot of 2^stops.
    function run(n, stops) {
        const scene = [];
        for (let x = 0; x < n; x++) scene.push(BACKGROUND);
        scene[n >> 1] = Math.pow(2, stops);

        const sizes = [];
        for (let i = 1; i <= LEVELS; i++) sizes.push(Math.max(1, n >> i));
        const levels = levelCount(sizes);
        const down = [];
        let source = scene;
        for (let i = 0; i < levels; i++) {
            source = downsample(source, sizes[i]);
            down.push(source);
        }
        let up = levels > 1 ? down[levels - 1] : null;
        for (let i = levels - 2; i >= 0; i--) up = upsample(down[i], up, i === 0 ? 1 / levels : 1);
        if (levels === 1) up = upsample(down[0], null, 1);

        const bloom = scene.map(function (v, x) { return sample(up, sourcePosition(x, n, up.length)); });
        const mixed = scene.map(function (v, x) { return v + (bloom[x] - v) * strength.value; });
        const brighter = mixed.filter(function (v, x) { return toByte(agxGray(v)) > toByte(agxGray(scene[x])); }).length;
        return { scene: scene, sizes: sizes, levels: levels, bloom: bloom, mixed: mixed, brighter: brighter };
    }

    lab.draw(function () {
        const n = Number(width.value);
        const { scene, sizes, levels, bloom, mixed, brighter } = run(n, brightness.value);

        lab.clear(cells);
        const cellW = PLOT_W / n;
        mixed.forEach(function (v, x) {
            const byte = toByte(agxGray(v));
            lab.el(cells, "rect", { x: PLOT_X + x * cellW, y: 30, width: n > 64 ? cellW + 0.6 : Math.max(cellW - 1, 1), height: 34, fill: `rgb(${byte}, ${byte}, ${byte})` });
        });
        lab.set(sceneLine, { d: path(scene) });
        lab.set(bloomLine, { d: path(bloom) });
        lab.set(mixLine, { d: path(mixed) });

        lab.clear(levelGroup);
        lab.el(levelGroup, "text", { x: PLOT_X, y: 276, class: "small", text: "the chain's levels (each half the one before):" });
        sizes.forEach(function (size, i) {
            const runs = i < levels;
            lab.el(levelGroup, "text", { x: PLOT_X + i * 117, y: 298, class: runs ? "small t-ok" : "small t-faint", text: `1/${1 << (i + 1)}: ${size} px` });
            lab.el(levelGroup, "text", { x: PLOT_X + i * 117, y: 314, class: runs ? "small t-ok" : "small t-faint", text: runs ? "runs" : "too small" });
        });

        const sceneSum = scene.reduce(function (a, b) { return a + b; }, 0);
        const bloomSum = bloom.reduce(function (a, b) { return a + b; }, 0);
        levelsOut.set(`${levels} of ${LEVELS}`, levels === LEVELS ? "ok" : "hot");
        energyOut.set(`${Math.round(100 * bloomSum / sceneSum)} %`, "gpu");
        glowOut.set(`${brighter} of ${n}`);
        taskGlow.reach(n === 128 && Math.abs(strength.value - 0.04) < 0.001 && brighter >= 64 && brightness.value > 0 && run(n, brightness.value - 1).brighter < 64);
        taskStop.reach(levels === 1);
        if (levels < LEVELS)
            note.set(`A ${n}-pixel source halves to under 2 pixels after level ${levels}, so the chain stops there: a smaller glow, and no level of zero size.`, "ok");
        else if (strength.value === 0)
            note.set("Strength 0: the image is the scene alone, and the passes would dispatch nothing.", "ok");
        else
            note.set(`The spot keeps its light but spreads a little of it (${Math.round(strength.value * 100)} %) over a wide area, sharp near the spot and soft far away.`, "ok");
    });
});

// The first down step on a square light in a dark image: the 13-tap filter of the page with no weights, with one Karis
// weight for each box of four taps, or with a weight for each tap inside its box. The bars are the new texels in the
// row through the light.
RasmLab.register("bloom-firefly", function (lab) {
    const svg = lab.svg(760, 300, "Left: a grid of source pixels with a square light in the middle; thicker lines mark the 2 by 2 pixels of each new texel. Right: bars on a log scale, one per new texel in the row through the light, with the chosen weights, and dashed outlines without weights.");
    const brightness = lab.slider({ label: "Light (stops above 1)", min: 2, max: 12, step: 1, value: 10, format: function (v) { return `${v} (× ${Math.pow(2, v)})`; } });
    const size = lab.choice({ label: "Light size", value: "1", options: [{ value: "1", label: "1 px" }, { value: "2", label: "2 px" }, { value: "4", label: "4 px" }, { value: "8", label: "8 px" }] });
    const weights = lab.choice({ label: "Weights", value: "none", options: [{ value: "none", label: "none" }, { value: "box", label: "each box" }, { value: "tap", label: "each tap" }] });
    const maxOut = lab.readout("brightest new texel");
    const keptOut = lab.readout("light that stays");
    const plainOut = lab.readout("brightest without weights");
    const note = lab.note();
    const taskTame = lab.task("Bring a 1 px light of 1024 below white: no new texel above 1.");
    const taskKeep = lab.task("Keep those weights on, and find a light of 256 or more that keeps over half of its light.");

    const BACKGROUND = 0.05;
    const WEIGHTS = [0.5, 0.125, 0.125, 0.125, 0.125];
    // The taps of each box, in source pixels from the new texel's center: the inner one, then the four corners.
    const BOXES = [[[-1, -1], [1, -1], [-1, 1], [1, 1]], [[-2, -2], [0, -2], [-2, 0], [0, 0]], [[0, -2], [2, -2], [0, 0], [2, 0]],
                   [[-2, 0], [0, 0], [-2, 2], [0, 2]], [[0, 0], [2, 0], [0, 2], [2, 2]]];

    // The new texel whose center is the corner (cx, cy) between source pixels; the light starts at pixel -floor(w / 2).
    function newTexel(cx, cy, w, light, mode) {
        const start = -(w >> 1);
        const pixel = function (x, y) { return x >= start && x < start + w && y >= start && y < start + w ? light : BACKGROUND; };
        const tap = function (x, y) { return (pixel(x - 1, y - 1) + pixel(x, y - 1) + pixel(x - 1, y) + pixel(x, y)) / 4; };
        let sum = 0;
        let total = 0;
        BOXES.forEach(function (box, n) {
            let value = 0;
            let share = 0;
            box.forEach(function (offset) {
                const t = tap(cx + offset[0], cy + offset[1]);
                const tapWeight = mode === "tap" ? 1 / (1 + t) : 1;
                value += t * tapWeight;
                share += tapWeight;
            });
            value /= share;
            const boxWeight = WEIGHTS[n] * (mode === "box" ? 1 / (1 + value) : 1);
            sum += value * boxWeight;
            total += boxWeight;
        });
        return sum / total;
    }
    function step(w, light, mode) {
        const row = [];
        let brightest = 0;
        let excess = 0;
        for (let y = -6; y <= 6; y++) {
            for (let x = -6; x <= 6; x++) {
                const value = newTexel(2 * x + 1, 2 * y + 1, w, light, mode);
                if (y === 0 && x >= -4 && x <= 3) row.push(value);
                brightest = Math.max(brightest, value);
                excess += (value - BACKGROUND) * 4;
            }
        }
        return { row: row, brightest: brightest, kept: excess / ((light - BACKGROUND) * w * w) };
    }

    const GRID_X = 24;
    const GRID_Y = 42;
    const CELL = 13;
    const HALF = 8;
    lab.el(svg, "text", { x: GRID_X, y: 24, class: "small", text: "source pixels; thick: new texels" });
    lab.el(svg, "rect", { x: GRID_X, y: GRID_Y, width: 2 * HALF * CELL, height: 2 * HALF * CELL, class: "paper" });
    const light = lab.el(svg, "rect", { class: "light" });
    let fine = "";
    let coarse = "";
    for (let i = 0; i <= 2 * HALF; i++) {
        const at = i * CELL;
        const line = `M${GRID_X + at},${GRID_Y}V${GRID_Y + 2 * HALF * CELL}M${GRID_X},${GRID_Y + at}H${GRID_X + 2 * HALF * CELL}`;
        if (i % 2) fine += line;
        else coarse += line;
    }
    lab.el(svg, "path", { d: fine, class: "grid" });
    lab.el(svg, "path", { d: coarse, class: "arrow thin o-50" });
    lab.el(svg, "rect", { x: GRID_X, y: GRID_Y + HALF * CELL, width: 2 * HALF * CELL, height: 2 * CELL, class: "hot" });
    lab.el(svg, "text", { x: GRID_X, y: GRID_Y + 2 * HALF * CELL + 20, class: "small t-hot", text: "the row of the bars" });

    const PLOT_X = 310;
    const PLOT_W = 430;
    const TOP = 42;
    const BOTTOM = 250;
    const EV_MIN = -5;
    const EV_MAX = 12;
    function plotY(value) { return BOTTOM - (Math.max(EV_MIN, Math.min(EV_MAX, Math.log2(value))) - EV_MIN) / (EV_MAX - EV_MIN) * (BOTTOM - TOP); }
    lab.el(svg, "text", { x: PLOT_X, y: 24, class: "small", text: "the new texels of that row, log scale" });
    lab.el(svg, "rect", { x: PLOT_X, y: TOP, width: PLOT_W, height: BOTTOM - TOP, class: "zone" });
    const STEP = PLOT_W / 8;
    const ghosts = [];
    const bars = [];
    const labels = [];
    for (let i = 0; i < 8; i++) {
        ghosts.push(lab.el(svg, "rect", { x: PLOT_X + i * STEP + 6, width: STEP - 12, class: "ghost" }));
        bars.push(lab.el(svg, "rect", { x: PLOT_X + i * STEP + 6, width: STEP - 12 }));
        labels.push(lab.el(svg, "text", { x: PLOT_X + (i + 0.5) * STEP, y: BOTTOM + 18, class: "mid small" }));
    }
    lab.el(svg, "line", { x1: PLOT_X, x2: PLOT_X + PLOT_W, y1: plotY(1), y2: plotY(1), class: "arrow hot dashed" });
    lab.el(svg, "text", { x: PLOT_X - 6, y: plotY(1) + 4, class: "end small t-hot", text: "white, 1" });
    lab.el(svg, "text", { x: PLOT_X - 6, y: plotY(64) + 4, class: "end small", text: "64" });
    lab.el(svg, "text", { x: PLOT_X - 6, y: TOP + 6, class: "end small", text: "4096" });
    lab.el(svg, "text", { x: PLOT_X + PLOT_W, y: BOTTOM + 38, class: "end small t-faint", text: "dashed: without weights" });

    function show(v) { return v < 10 ? v.toFixed(2) : v.toFixed(0); }

    lab.draw(function () {
        const w = Number(size.value);
        const value = Math.pow(2, brightness.value);
        const mode = weights.value;
        const plain = step(w, value, "none");
        const now = step(w, value, mode);
        const start = GRID_X + (HALF - (w >> 1)) * CELL;
        lab.set(light, { x: start, y: start - GRID_X + GRID_Y, width: w * CELL, height: w * CELL });
        for (let i = 0; i < 8; i++) {
            lab.set(ghosts[i], { y: plotY(plain.row[i]), height: BOTTOM - plotY(plain.row[i]) });
            lab.set(bars[i], { y: plotY(now.row[i]), height: BOTTOM - plotY(now.row[i]), class: now.row[i] > 1 ? "light" : "gpu" });
            lab.set(labels[i], { text: show(now.row[i]) });
        }
        maxOut.set(show(now.brightest), now.brightest > 1 && w === 1 ? "bad" : "ok");
        keptOut.set(`${(100 * now.kept).toFixed(now.kept < 0.1 ? 1 : 0)} %`, "gpu");
        plainOut.set(show(plain.brightest));
        taskTame.reach(w === 1 && value >= 1024 && now.brightest <= 1);
        taskKeep.reach(mode === "tap" && value >= 256 && now.kept > 0.5);

        if (mode === "none")
            note.set(w === 1 ? "No weights: the one pixel is shared out over a few new texels, and all of its light goes on into the blur. If the pixel is gone in the next frame, the glow is gone too." : "No weights: all of the light goes on into the blur, whatever the size of the light.", w === 1 ? "bad" : "ok");
        else if (mode === "box")
            note.set(w === 1 ? "One weight for each box: the new texel on the pixel does not change. All five boxes read the pixel, so their weights are equal. Only its neighbours get darker." : "One weight for each box: the texels at the edge of the light get darker, and its middle does not change.", w === 1 ? "bad" : "ok");
        else if (w === 1)
            note.set("A weight for each tap: in every box one tap is very bright and counts for almost nothing. The firefly is gone, and so is the glow of a real light of this size.", "ok");
        else
            note.set(`A weight for each tap: the light keeps ${Math.round(100 * now.kept)} % here. Boxes where all four taps are bright keep their value, so a larger light loses only its edge.`, "ok");
    });
});
