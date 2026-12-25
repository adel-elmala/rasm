// Labs of docs/guides/terrain.html.

// Section 3: the height inside one cell, by the rule of sampleTerrainHeight in src/scene/terrain.cpp: two triangles, split
// from (0, 1) to (1, 0), against a bilinear filter of the four corners. The page's worked example uses the start values (the
// corners, and the point at 0.75, 0.5), so its numbers change with them.
RasmLab.register("terrain-cell", function (lab) {
    const svg = lab.svg(760, 300, "Left, one cell from above, cut into two triangles by a diagonal, with a line per metre of height and a point the reader drags. Right, the ground cut along a line through the point: the drawn triangles and the filtered read.");
    const corner = lab.slider({ label: "Corner d, stored", min: 3120, max: 3312, step: 16, value: 3248, format: function (v) { return `${v}: ${512 + v / 16} m`; } });
    const drawnOut = lab.readout("drawn height");
    const filteredOut = lab.readout("filtered height");
    const offOut = lab.readout("difference");
    const note = lab.note();
    const taskWorst = lab.task("Start corners: find the place where the filtered height is wrong by 0.95 m or more.");
    const taskFlat = lab.task("Move corner d until the filtered height is right everywhere in the cell.");

    const CELL = { x: 60, y: 50, size: 220, metres: 8 };
    const CUT = { x: 400, y: 50, w: 330, h: 220, low: 706, high: 720 };
    function metres(stored) { return 512 + stored / 16; }
    const a = metres(3136);
    const c = metres(3168);
    const b = metres(3152);

    function cellX(fx) { return CELL.x + CELL.size * fx; }
    function cellY(fz) { return CELL.y + CELL.size * fz; }
    function cutX(fx) { return CUT.x + CUT.w * fx; }
    function cutY(h) { return CUT.y + CUT.h * (CUT.high - h) / (CUT.high - CUT.low); }

    lab.el(svg, "text", { x: CELL.x, y: 22, class: "title", text: "the cell from above" });
    lab.el(svg, "text", { x: CUT.x, y: 22, class: "title", text: "the ground along the dashed line" });
    lab.el(svg, "rect", { x: CELL.x, y: CELL.y, width: CELL.size, height: CELL.size, class: "paper" });
    const contours = lab.el(svg, "path", { class: "arrow gpu" });
    lab.el(svg, "line", { x1: cellX(0), y1: cellY(1), x2: cellX(1), y2: cellY(0), class: "arrow thick" });
    const cutLine = lab.el(svg, "line", { x1: cellX(0), x2: cellX(1), class: "arrow hot dashed" });
    lab.el(svg, "text", { x: cellX(0), y: cellY(0) - 8, class: "mid small", text: `a: ${a} m` });
    lab.el(svg, "text", { x: cellX(1), y: cellY(0) - 8, class: "mid small", text: `c: ${c} m` });
    lab.el(svg, "text", { x: cellX(0), y: cellY(1) + 18, class: "mid small", text: `b: ${b} m` });
    const labelD = lab.el(svg, "text", { x: cellX(1), y: cellY(1) + 18, class: "mid small" });
    lab.el(svg, "text", { x: cellX(0.5), y: cellY(1) + 18, class: "mid small t-faint", text: "fx →" });
    lab.el(svg, "text", { x: cellX(0) - 10, y: cellY(0.5), class: "end small t-faint", text: "fz ↓" });

    let grid = "";
    for (let h = CUT.low; h <= CUT.high; h += 2) {
        grid += `M${CUT.x},${cutY(h)}H${CUT.x + CUT.w}`;
        lab.el(svg, "text", { x: CUT.x - 8, y: cutY(h) + 4, class: "end small", text: `${h} m` });
    }
    lab.el(svg, "path", { d: grid, class: "grid" });
    lab.el(svg, "text", { x: cutX(0), y: CUT.y + CUT.h + 18, class: "mid small", text: "fx = 0" });
    lab.el(svg, "text", { x: cutX(1), y: CUT.y + CUT.h + 18, class: "mid small", text: "fx = 1" });
    const filtered = lab.el(svg, "line", { class: "arrow mem dashed" });
    const drawn = lab.el(svg, "polyline", { class: "arrow gpu thick" });
    const off = lab.el(svg, "line", { class: "arrow bad thick" });
    const dot = lab.el(svg, "circle", { r: 5, class: "gpu" });
    const point = lab.handle(svg, { x: cellX(0.75), y: cellY(0.5), label: "The point in the cell", minX: cellX(0), maxX: cellX(1), minY: cellY(0), maxY: cellY(1) });

    // sampleTerrainHeight's rule.
    function getDrawn(d, fx, fz) {
        if (fx + fz <= 1) return a + fx * (c - a) + fz * (b - a);
        return d + (1 - fx) * (b - d) + (1 - fz) * (c - d);
    }
    function getFiltered(d, fx, fz) {
        return (1 - fz) * ((1 - fx) * a + fx * c) + fz * ((1 - fx) * b + fx * d);
    }
    // The line of one height across one flat triangle.
    function addContour(corners, height) {
        const ends = [];
        for (let i = 0; i < 3; i++) {
            const p = corners[i];
            const q = corners[(i + 1) % 3];
            if ((p[2] < height) === (q[2] < height)) continue;
            const t = (height - p[2]) / (q[2] - p[2]);
            ends.push(`${cellX(p[0] + t * (q[0] - p[0])).toFixed(1)},${cellY(p[1] + t * (q[1] - p[1])).toFixed(1)}`);
        }
        return ends.length === 2 ? `M${ends[0]}L${ends[1]}` : "";
    }

    lab.draw(function () {
        const d = metres(corner.value);
        const fx = (point.x - CELL.x) / CELL.size;
        const fz = (point.y - CELL.y) / CELL.size;
        const h = getDrawn(d, fx, fz);
        const f = getFiltered(d, fx, fz);

        let path = "";
        for (let height = Math.ceil(Math.min(a, b, c, d)); height <= Math.max(a, b, c, d); height++) {
            path += addContour([[0, 0, a], [0, 1, b], [1, 0, c]], height);
            path += addContour([[1, 1, d], [0, 1, b], [1, 0, c]], height);
        }
        lab.set(contours, { d: path || "M0,0" });
        lab.set(labelD, { text: `d: ${d} m` });
        lab.set(cutLine, { y1: point.y, y2: point.y });
        lab.set(filtered, { x1: cutX(0), y1: cutY(getFiltered(d, 0, fz)), x2: cutX(1), y2: cutY(getFiltered(d, 1, fz)) });
        lab.set(drawn, { points: [0, 1 - fz, 1].map(function (x) { return `${cutX(x).toFixed(1)},${cutY(getDrawn(d, x, fz)).toFixed(1)}`; }).join(" ") });
        lab.set(off, { x1: cutX(fx), x2: cutX(fx), y1: cutY(h), y2: cutY(f) });
        lab.set(dot, { cx: cutX(fx), cy: cutY(h) });

        const difference = f - h;
        const fold = a - b - c + d;
        drawnOut.set(`${h.toFixed(2)} m`, "gpu");
        filteredOut.set(`${f.toFixed(2)} m`, "mem");
        offOut.set(`${Math.abs(difference).toFixed(2)} m`, Math.abs(difference) < 0.005 ? "ok" : "bad");
        const where = `fx + fz = ${(fx + fz).toFixed(2)}, so this is the ${fx + fz <= 1 ? "first" : "second"} triangle. `;
        if (fold === 0) note.set(where + "The four corners lie in one plane, so there is no fold, and both rules give the same height everywhere.", "ok");
        else if (Math.abs(difference) < 0.005) note.set(where + "On the cell's sides both rules agree: there, both are a straight line between two corners.", "ok");
        else note.set(where + `An object placed at the filtered height would ${difference > 0 ? "float above" : "sink into"} the drawn ground by ${Math.abs(difference).toFixed(2)} m.`, "bad");
        taskWorst.reach(corner.value === 3248 && Math.abs(difference) >= 0.95);
        taskFlat.reach(fold === 0);
    });
});

// Section 4: the crack between two levels, seen from the side along their shared edge. The ground's height along the
// edge is a sum of two waves. The coarse tile has COARSE cells along the edge, the fine one 2 or 4 times as many; each
// edge is a straight line between its own points. The gap is where the two lines part; a skirt hangs down from both
// edges, and the hole is the part of the gap the upper edge's skirt does not reach.
RasmLab.register("terrain-skirt", function (lab) {
    const EDGE = 256;           // metres along the edge
    const COARSE = 2;           // the coarse tile's cells along it
    const X0 = 40;
    const X1 = 720;
    const BASE_Y = 140;
    const PX_PER_M = 2;
    const svg = lab.svg(760, 400, "The shared edge of a coarse and a fine tile seen from the side: the ground, the two edges, the gap between them, and the skirts that hang from them.");
    const hills = lab.slider({ label: "Hills", min: 0, max: 60, step: 1, value: 30, format: function (v) { return `${v} m`; } });
    const skirt = lab.slider({ label: "Skirt", min: 0, max: 60, step: 1, value: 4, format: function (v) { return `${v} m`; } });
    const levels = lab.choice({ label: "Levels apart", options: [{ value: "1", label: "1" }, { value: "2", label: "2" }], value: "1" });
    const gapOut = lab.readout("largest gap");
    const holeOut = lab.readout("largest hole");
    const note = lab.note();
    const taskShortest = lab.task("Hills of 30 m, 1 level apart: close every hole with the shortest skirt that does it.");
    const taskLevels = lab.task("Set the skirt to 13 m, 5 % of this edge. Find hills where it is long enough 1 level apart, but too short 2 levels apart.");

    lab.el(svg, "text", { x: X0, y: 24, class: "title", text: "Along the shared edge" });
    const legend = [
        ["arrow cpu thick", "coarse edge"],
        ["arrow gpu thick", "fine edge"],
        ["shade o-50", "the gap"],
        ["bad", "a hole: the sky shows"],
    ];
    const LEGEND_X = [220, 330, 430, 520];
    legend.forEach(function (row, i) {
        const x = LEGEND_X[i];
        if (row[0].indexOf("arrow") === 0) lab.el(svg, "line", { x1: x, y1: 20, x2: x + 18, y2: 20, class: row[0] });
        else lab.el(svg, "rect", { x: x, y: 13, width: 18, height: 14, class: row[0] });
        lab.el(svg, "text", { x: x + 24, y: 24, class: "small", text: row[1] });
    });
    const ground = lab.el(svg, "polyline", { class: "surface o-50" });
    const skirts = lab.el(svg, "g");
    const gapArea = lab.el(svg, "polygon", { class: "shade o-50" });
    const holes = lab.el(svg, "g");
    const coarseLine = lab.el(svg, "polyline", { class: "arrow cpu thick" });
    const fineLine = lab.el(svg, "polyline", { class: "arrow gpu thick" });
    const points = lab.el(svg, "g");
    lab.el(svg, "text", { x: X0, y: 392, class: "small t-faint", text: `0 m` });
    lab.el(svg, "text", { x: X1, y: 392, class: "end small t-faint", text: `${EDGE} m` });

    function height(t, amplitude) {
        return amplitude * (0.6 * Math.sin(2 * Math.PI * 1.3 * t + 0.4) + 0.4 * Math.sin(2 * Math.PI * 3.1 * t + 1.1));
    }

    // A tile's edge: a straight line between its points, at t from 0 to 1.
    function edgeAt(t, cells, amplitude) {
        const x = Math.min(t * cells, cells - 1e-9);
        const i = Math.floor(x);
        const f = x - i;
        return (1 - f) * height(i / cells, amplitude) + f * height((i + 1) / cells, amplitude);
    }

    function px(t) {
        return (X0 + (X1 - X0) * t).toFixed(1);
    }

    function py(metres) {
        return (BASE_Y - metres * PX_PER_M).toFixed(1);
    }

    // The largest distance between the two edges, over the same points as the picture.
    function getGap(fineCells, amplitude, samples) {
        let gap = 0;
        for (let k = 0; k <= samples; k++) gap = Math.max(gap, Math.abs(edgeAt(k / samples, COARSE, amplitude) - edgeAt(k / samples, fineCells, amplitude)));
        return gap;
    }

    lab.draw(function () {
        const amplitude = hills.value;
        const fineCells = COARSE * (levels.value === "1" ? 2 : 4);
        const s = skirt.value;
        const SAMPLES = 160;
        const groundPoints = [];
        const coarsePoints = [];
        const finePoints = [];
        const upper = [];
        const lower = [];
        let largestGap = 0;
        let largestHole = 0;
        for (let k = 0; k <= SAMPLES; k++) {
            const t = k / SAMPLES;
            const c = edgeAt(t, COARSE, amplitude);
            const f = edgeAt(t, fineCells, amplitude);
            groundPoints.push(`${px(t)},${py(height(t, amplitude))}`);
            coarsePoints.push(`${px(t)},${py(c)}`);
            finePoints.push(`${px(t)},${py(f)}`);
            upper.push(Math.max(c, f));
            lower.push(Math.min(c, f));
            largestGap = Math.max(largestGap, Math.abs(c - f));
            largestHole = Math.max(largestHole, Math.abs(c - f) - s);
        }
        lab.set(ground, { points: groundPoints.join(" ") });
        lab.set(coarseLine, { points: coarsePoints.join(" ") });
        lab.set(fineLine, { points: finePoints.join(" ") });
        const gap = [];
        for (let k = 0; k <= SAMPLES; k++) gap.push(`${px(k / SAMPLES)},${py(upper[k])}`);
        for (let k = SAMPLES; k >= 0; k--) gap.push(`${px(k / SAMPLES)},${py(lower[k])}`);
        lab.set(gapArea, { points: gap.join(" ") });

        // Each edge's skirt, hanging s metres below it.
        lab.clear(skirts);
        [[COARSE, "cpu o-25"], [fineCells, "gpu o-25"]].forEach(function (edge) {
            const poly = [];
            for (let k = 0; k <= SAMPLES; k++) poly.push(`${px(k / SAMPLES)},${py(edgeAt(k / SAMPLES, edge[0], amplitude))}`);
            for (let k = SAMPLES; k >= 0; k--) poly.push(`${px(k / SAMPLES)},${py(edgeAt(k / SAMPLES, edge[0], amplitude) - s)}`);
            lab.el(skirts, "polygon", { points: poly.join(" "), class: edge[1] });
        });

        // The holes: from the lower edge up to where the upper edge's skirt ends.
        lab.clear(holes);
        let run = null;
        for (let k = 0; k <= SAMPLES; k++) {
            const open = upper[k] - s > lower[k] + 1e-6;
            if (open) {
                if (!run) run = { top: [], bottom: [] };
                run.top.push(`${px(k / SAMPLES)},${py(upper[k] - s)}`);
                run.bottom.unshift(`${px(k / SAMPLES)},${py(lower[k])}`);
            }
            if ((!open || k === SAMPLES) && run) {
                lab.el(holes, "polygon", { points: run.top.concat(run.bottom).join(" "), class: "bad" });
                run = null;
            }
        }

        lab.clear(points);
        for (let i = 0; i <= fineCells; i++) lab.el(points, "circle", { cx: px(i / fineCells), cy: py(height(i / fineCells, amplitude)), r: 4, class: "gpu" });
        for (let i = 0; i <= COARSE; i++) lab.el(points, "circle", { cx: px(i / COARSE), cy: py(height(i / COARSE, amplitude)), r: 5, class: "cpu" });

        gapOut.set(`${largestGap.toFixed(1)} m`, largestGap > 0.05 ? "hot" : "ok");
        holeOut.set(largestHole > 0.05 ? `${largestHole.toFixed(1)} m` : "none", largestHole > 0.05 ? "bad" : "ok");
        if (largestGap < 0.05) note.set("Flat ground: both edges are the same line, so there is no gap.", "ok");
        else if (largestHole > 0.05) note.set(`The skirt (${s} m) is shorter than the gap (${largestGap.toFixed(1)} m): the sky shows through the red holes.`, "bad");
        else note.set(`The skirt (${s} m) reaches past the largest gap (${largestGap.toFixed(1)} m): no hole is left.`, "ok");
        taskShortest.reach(amplitude === 30 && levels.value === "1" && s >= largestGap && s < largestGap + 1);
        taskLevels.reach(s === 13 && levels.value === "2" && largestHole > 0.05 && getGap(COARSE * 2, amplitude, SAMPLES) <= s);
    });
});
