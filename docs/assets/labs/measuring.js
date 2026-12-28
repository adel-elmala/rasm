// Labs of docs/guides/measuring.html.

// Twice the signed area between an edge and the zero point.
function cross2(a, b) {
    return a[0] * b[1] - a[1] * b[0];
}

// Whether the segments ab and cd cross. Touching is not crossing.
function isCrossing(a, b, c, d) {
    function side(p, q, r) { return cross2([q[0] - p[0], q[1] - p[1]], [r[0] - p[0], r[1] - p[1]]); }
    return side(a, b, c) * side(a, b, d) < 0 && side(c, d, a) * side(c, d, b) < 0;
}

// The pairs of an outline's edges that cross, each edge named by its first corner.
function findCrossings(corners) {
    const count = corners.length;
    const pairs = [];
    for (let i = 0; i < count; i++) {
        for (let j = i + 2; j < count; j++) {
            if (isCrossing(corners[i], corners[(i + 1) % count], corners[j], corners[(j + 1) % count])) pairs.push([i, j]);
        }
    }
    return pairs;
}

// Two scanned points and their copies on the GPU: 16 bits per axis over the part's box, so each number is a whole
// count of steps of size / 65535. The page's worked example uses the start values: A = (120.70, 90.60), B = (122.30,
// 90.60) and a box of 40 km.
RasmLab.register("measure-rounding", function (lab) {
    const svg = lab.svg(760, 330, "Two scanned points A and B seen from above, a grid of the steps that the GPU's positions can have, and the grid corner that each point moves to. Two lines show the distance in the file and the distance between the rounded points.");
    const size = lab.choice({
        label: "Size of the part's box",
        options: [{ value: 1000, label: "1 km" }, { value: 10000, label: "10 km" }, { value: 40000, label: "40 km" }],
        value: 40000,
    });
    const fileOut = lab.readout("distance in the file");
    const gpuOut = lab.readout("distance from the GPU's positions");
    const errorOut = lab.readout("error");
    const note = lab.note();
    const taskWrong = lab.task("At 40 km, make the GPU's distance wrong by 50 cm or more.");
    const taskSame = lab.task("At 40 km, hold A and B 40 cm apart or more, and let the GPU say that the distance is 0.");

    const STEPS = 65535;
    const SCALE = 200;                  // pixels in a metre
    const LEFT = 119.9;                 // metres from the box's corner
    const LOW = 90.0;
    const WIDTH = 760 / SCALE;
    const HEIGHT = 330 / SCALE;
    function sx(x) { return (x - LEFT) * SCALE; }
    function sy(y) { return 330 - (y - LOW) * SCALE; }

    const grid = lab.el(svg, "path", { class: "grid" });
    const gridLabel = lab.el(svg, "text", { x: 744, y: 48, class: "end small halo" });
    const fileLine = lab.el(svg, "line", { class: "arrow ok thick" });
    const gpuLine = lab.el(svg, "line", { class: "arrow bad thick dashed" });
    const marks = ["A", "B"].map(function (name) {
        return {
            move: lab.el(svg, "line", { class: "arrow bad", "marker-end": "url(#ah-bad)" }),
            rounded: lab.el(svg, "rect", { width: 12, height: 12, class: "bad" }),
            label: lab.el(svg, "text", { class: "title halo", text: name }),
        };
    });
    const handles = [[120.7, 90.6], [122.3, 90.6]].map(function (p, k) {
        return lab.handle(svg, { x: sx(p[0]), y: sy(p[1]), label: `Move the scanned point ${"AB"[k]}`, minX: 20, maxX: 740, minY: 40, maxY: 310 });
    });

    lab.draw(function () {
        const step = size.value / STEPS;
        const points = handles.map(function (h) { return [LEFT + h.x / SCALE, LOW + (330 - h.y) / SCALE]; });
        const rounded = points.map(function (p) { return [Math.round(p[0] / step) * step, Math.round(p[1] / step) * step]; });

        // Lines closer than a few pixels would be one gray area.
        const shown = step * SCALE >= 12;
        let lines = "";
        if (shown) {
            for (let k = Math.ceil(LEFT / step); k * step < LEFT + WIDTH; k++) lines += `M${sx(k * step).toFixed(1)},0V330`;
            for (let k = Math.ceil(LOW / step); k * step < LOW + HEIGHT; k++) lines += `M0,${sy(k * step).toFixed(1)}H760`;
        }
        const stepText = step >= 0.1 ? `${(step * 100).toFixed(0)} cm` : `${(step * 1000).toFixed(0)} mm`;
        lab.set(grid, { d: lines || "M0,0" });
        lab.set(gridLabel, { text: shown ? `the GPU's steps: ${stepText}` : `the GPU's steps, ${stepText}, are too fine to draw here` });

        marks.forEach(function (mark, k) {
            const from = handles[k];
            const to = [sx(rounded[k][0]), sy(rounded[k][1])];
            const far = Math.hypot(to[0] - from.x, to[1] - from.y);
            const end = Math.max(0, 1 - 9 / Math.max(far, 1));
            lab.set(mark.move, { x1: from.x, y1: from.y, x2: from.x + (to[0] - from.x) * end, y2: from.y + (to[1] - from.y) * end, class: far > 22 ? "arrow bad" : "hide" });
            lab.set(mark.rounded, { x: to[0] - 6, y: to[1] - 6 });
            lab.set(mark.label, { x: from.x - 4, y: from.y + (from.y > 280 ? -16 : 28) });
        });
        lab.set(fileLine, { x1: handles[0].x, y1: handles[0].y, x2: handles[1].x, y2: handles[1].y });
        lab.set(gpuLine, { x1: sx(rounded[0][0]), y1: sy(rounded[0][1]), x2: sx(rounded[1][0]), y2: sy(rounded[1][1]) });

        const real = Math.hypot(points[1][0] - points[0][0], points[1][1] - points[0][1]);
        const seen = Math.hypot(rounded[1][0] - rounded[0][0], rounded[1][1] - rounded[0][1]);
        const error = Math.abs(seen - real);
        fileOut.set(`${real.toFixed(3)} m`, "ok");
        gpuOut.set(`${seen.toFixed(3)} m`, error > 0.02 ? "bad" : null);
        errorOut.set(error >= 0.1 ? `${(error * 100).toFixed(0)} cm` : `${(error * 1000).toFixed(0)} mm`, error > 0.02 ? "bad" : "ok");
        if (seen === 0 && real > 0) note.set("Both points moved to the same step, so for the GPU they are one point.", "bad");
        else if (error > 0.02) note.set(`Each point moved to the nearest step, up to ${(step * 50).toFixed(0)} cm along each axis. The file still has both exact positions.`, "bad");
        else if (size.value === 1000) note.set("In a box of 1 km the steps are 15 mm. You do not see this error, but a surveyor would.", "ok");
        else note.set("The two errors are nearly the same here, so the distance is almost right. That is luck.", "ok");
        taskWrong.reach(size.value === 40000 && error >= 0.5);
        taskSame.reach(size.value === 40000 && seen === 0 && real >= 0.4);
    });
});

// An outline of five corners from above. The shoelace sum gives its area, and a strip-by-strip count of how often the
// outline goes around each place shows what the sum adds and what it takes away. The page's worked example uses the
// start values.
RasmLab.register("measure-outline", function (lab) {
    const svg = lab.svg(760, 340, "An outline with five corners on a piece of land, seen from above. Where the outline goes around the other way after crossing itself, the land is red and counts as minus.");
    const sumOut = lab.readout("half of the sum: the \"area\"");
    const insideOut = lab.readout("land inside the outline");
    const sayOut = lab.readout("what a tool should say");
    const note = lab.note();
    const taskDent = lab.task("Make a dent: one corner bends inward, and no lines cross.");
    const taskEight = lab.task("Make an 8: the sum says less than 5 m², with more than 30 m² inside the outline.");

    const SCALE = 25;
    const LEFT = 200;
    const BOTTOM = 300;
    const STRIP = 2;                    // pixels
    const FILLS = { plus: "var(--ok-fill)", minus: "var(--bad-fill)", twice: "var(--mem-fill)" };
    function text(v) { return v.toFixed(1).replace(/^-0\.0$/, "0.0").replace("-", "−"); }

    let lines = "";
    for (let x = 0; x <= 760; x += SCALE) lines += `M${x},0V340`;
    for (let y = 0; y <= 340; y += SCALE) lines += `M0,${y}H760`;
    lab.el(svg, "path", { class: "grid", d: lines });
    const areas = {};
    for (const kind in FILLS) areas[kind] = lab.el(svg, "path", { fill: FILLS[kind] });
    const outline = lab.el(svg, "polygon", { class: "arrow thick" });
    const crossings = lab.el(svg, "g");
    lab.el(svg, "text", { x: 744, y: 326, class: "end small halo", text: "1 square = 1 m × 1 m" });
    const names = "ABCDE".split("");
    const labels = names.map(function (name) { return lab.el(svg, "text", { class: "mid title halo", text: name }); });
    const handles = [[0, 0], [12, 0], [12, 6], [6, 10], [0, 6]].map(function (p, k) {
        return lab.handle(svg, { x: LEFT + p[0] * SCALE, y: BOTTOM - p[1] * SCALE, label: `Move the corner ${names[k]}`, minX: 25, maxX: 735, minY: 25, maxY: 315 });
    });

    lab.draw(function () {
        const corners = handles.map(function (h) { return [(h.x - LEFT) / SCALE, (BOTTOM - h.y) / SCALE]; });
        const count = corners.length;
        let sum = 0;
        corners.forEach(function (corner, k) { sum += cross2(corner, corners[(k + 1) % count]); });
        const sign = sum < 0 ? -1 : 1;

        // How often the outline goes around each piece of a strip.
        const paths = { plus: "", minus: "", twice: "" };
        const pixels = { plus: 0, minus: 0, twice: 0 };
        for (let y = STRIP / 2; y < 340; y += STRIP) {
            const cuts = [];
            handles.forEach(function (from, k) {
                const to = handles[(k + 1) % count];
                if ((from.y <= y) === (to.y <= y)) return;
                cuts.push({ x: from.x + (to.x - from.x) * (y - from.y) / (to.y - from.y), turn: from.y > y ? 1 : -1 });
            });
            cuts.sort(function (a, b) { return a.x - b.x; });
            let around = 0;
            for (let k = 0; k + 1 < cuts.length; k++) {
                around -= cuts[k].turn * sign;
                if (around === 0) continue;
                const kind = around === 1 ? "plus" : (around > 1 ? "twice" : "minus");
                paths[kind] += `M${cuts[k].x.toFixed(1)},${y - STRIP / 2}H${cuts[k + 1].x.toFixed(1)}v${STRIP}H${cuts[k].x.toFixed(1)}z`;
                pixels[kind] += (cuts[k + 1].x - cuts[k].x) * STRIP;
            }
        }
        // An outline with nothing inside gives no direction to call plus.
        for (const kind in FILLS) lab.set(areas[kind], { d: paths[kind] || "M0,0" });
        lab.set(outline, { points: handles.map(function (h) { return `${h.x},${h.y}`; }).join(" ") });

        const crossed = findCrossings(corners);
        lab.clear(crossings);
        crossed.forEach(function (pair) {
            const a = handles[pair[0]];
            const b = handles[(pair[0] + 1) % count];
            const c = handles[pair[1]];
            const d = handles[(pair[1] + 1) % count];
            const t = cross2([c.x - a.x, c.y - a.y], [d.x - c.x, d.y - c.y]) / cross2([b.x - a.x, b.y - a.y], [d.x - c.x, d.y - c.y]);
            lab.el(crossings, "circle", { cx: a.x + (b.x - a.x) * t, cy: a.y + (b.y - a.y) * t, r: 12, class: "hot" });
        });
        const middle = [0, 1].map(function (axis) { return handles.reduce(function (total, h) { return total + (axis === 0 ? h.x : h.y) / count; }, 0); });
        handles.forEach(function (h, k) {
            const away = Math.max(Math.hypot(h.x - middle[0], h.y - middle[1]), 1);
            lab.set(labels[k], { x: h.x + (h.x - middle[0]) / away * 20, y: h.y + (h.y - middle[1]) / away * 20 + 5 });
        });

        const area = Math.abs(sum) / 2;
        const square = SCALE * SCALE;
        const inside = crossed.length === 0 ? area : (pixels.plus + pixels.minus + pixels.twice) / square;
        sumOut.set(`${text(area)} m²`, crossed.length === 0 ? "ok" : "bad");
        insideOut.set(`${text(inside)} m²`);
        sayOut.set(crossed.length === 0 ? `${text(area)} m²` : "it crosses itself", crossed.length === 0 ? "ok" : "bad");

        const dent = corners.some(function (corner, k) {
            const before = corners[(k + count - 1) % count];
            const after = corners[(k + 1) % count];
            return sign * cross2([corner[0] - before[0], corner[1] - before[1]], [after[0] - corner[0], after[1] - corner[1]]) < -0.5;
        });
        if (crossed.length > 0 && pixels.minus > 0) note.set(`The outline crosses itself. It goes around the red part the other way, so ${text(pixels.minus / square)} m² are taken away.`, "bad");
        else if (crossed.length > 0) note.set(`The outline crosses itself. It goes around the amber part twice, so ${text(pixels.twice / square)} m² are counted two times.`, "bad");
        else if (dent) note.set("One corner bends inward, and nothing crosses. The sum is still right.", "ok");
        else note.set("The outline goes around every part once. The sum is right.", "ok");
        taskDent.reach(crossed.length === 0 && dent);
        taskEight.reach(crossed.length > 0 && area < 5 && inside > 30);
    });
});

// A flat roof whose corners the reader drags on the roof itself, and turns up from the ground. Its corners in 3D go
// into the sum of cross products. The page's worked example uses the start values: 30 m x 10 m, rising 3 for every 4.
RasmLab.register("measure-roof", function (lab) {
    const svg = lab.svg(760, 424, "Left: a roof seen straight on, with four corners. Right, above: the same roof from the side, rising from the ground, with the arrow S standing on it. Right, below: the roof seen from above, narrower than it is.");
    const pitch = lab.slider({ label: "Slope", min: 0, max: 90, step: 0.03, value: 36.87, format: function (v) { return `${v.toFixed(1)}°`; } });
    const sumOut = lab.readout("S: east, north, up");
    const slopedOut = lab.readout("along the slope: |S| / 2");
    const aboveOut = lab.readout("from above: |S up| / 2");
    const note = lab.note();
    const taskHalf = lab.task("Find the slope where the map shows half of the roof (49 to 51 %).");
    const taskWall = lab.task("Make a wall: less than 1 m² from above, and still 100 m² or more along itself.");

    const SCALE = 8;
    const FRONT = { x: 40, y: 260 };    // the roof's zero corner, straight on
    const SIDE = { x: 480, y: 262 };    // the same corner from the side
    const ABOVE = { x: 480, y: 398 };   // and from above
    function text(v) { return v.toFixed(0).replace(/^-0$/, "0").replace("-", "−"); }

    lab.el(svg, "text", { x: 30, y: 22, class: "title", text: "The roof, straight on" });
    lab.el(svg, "text", { x: 30, y: 38, class: "small", text: "drag its corners" });
    lab.el(svg, "text", { x: 744, y: 22, class: "end title", text: "From the side" });
    lab.el(svg, "text", { x: 400, y: 344, class: "title", text: "From above" });
    lab.el(svg, "text", { x: 400, y: 360, class: "small", text: "as on a map" });
    let lines = "";
    for (let u = 0; u <= 30; u += 2) lines += `M${FRONT.x + u * SCALE},${FRONT.y - 12 * SCALE}V${FRONT.y}`;
    for (let v = 0; v <= 12; v += 2) lines += `M${FRONT.x},${FRONT.y - v * SCALE}H${FRONT.x + 30 * SCALE}`;
    lab.el(svg, "path", { class: "grid", d: lines });
    lab.el(svg, "text", { x: FRONT.x, y: FRONT.y + 24, class: "small", text: "1 square = 2 m × 2 m" });
    lab.el(svg, "line", { x1: 400, y1: SIDE.y, x2: 744, y2: SIDE.y, class: "surface" });
    lab.el(svg, "text", { x: 744, y: SIDE.y - 8, class: "end small", text: "ground" });
    const drops = lab.el(svg, "path", { class: "dashed" });
    const front = lab.el(svg, "polygon", { class: "cpu" });
    const above = lab.el(svg, "polygon", { class: "ok" });
    const side = lab.el(svg, "line", { class: "arrow cpu thick" });
    const upPart = lab.el(svg, "line", { class: "arrow ok thick", "marker-end": "url(#ah-ok)" });
    const acrossPart = lab.el(svg, "line", { class: "arrow dashed" });
    const arrow = lab.el(svg, "line", { class: "arrow hot thick", "marker-end": "url(#ah-hot)" });
    const arrowLabel = lab.el(svg, "text", { class: "mid title halo t-hot", text: "S" });
    const upLabel = lab.el(svg, "text", { class: "small halo t-ok", text: "its part up" });
    const handles = [[0, 0], [30, 0], [30, 10], [0, 10]].map(function (p, k) {
        return lab.handle(svg, { x: FRONT.x + p[0] * SCALE, y: FRONT.y - p[1] * SCALE, r: 8, label: `Move the roof's corner ${k + 1}`, minX: FRONT.x, maxX: FRONT.x + 30 * SCALE, minY: FRONT.y - 12 * SCALE, maxY: FRONT.y });
    });

    lab.draw(function () {
        const angle = pitch.value * Math.PI / 180;
        const flat = handles.map(function (h) { return [(h.x - FRONT.x) / SCALE, (FRONT.y - h.y) / SCALE]; });
        // East, north and up. The roof rises to the east.
        const corners = flat.map(function (p) { return [p[0] * Math.cos(angle), p[1], p[0] * Math.sin(angle)]; });
        const sum = [0, 0, 0];
        corners.forEach(function (a, k) {
            const b = corners[(k + 1) % corners.length];
            sum[0] += a[1] * b[2] - a[2] * b[1];
            sum[1] += a[2] * b[0] - a[0] * b[2];
            sum[2] += a[0] * b[1] - a[1] * b[0];
        });
        const length = Math.hypot(sum[0], sum[1], sum[2]);
        const sloped = length / 2;
        const fromAbove = Math.abs(sum[2]) / 2;
        // A steep outline is looked at from the front, any other from above: S within 60 degrees of up.
        const seen = Math.cos(angle) > 0.5 ? corners.map(function (c) { return [c[0], c[1]]; }) : flat;
        const crossed = findCrossings(seen).length > 0;

        lab.set(front, { points: handles.map(function (h) { return `${h.x},${h.y}`; }).join(" ") });
        lab.set(above, { points: corners.map(function (c) { return `${(ABOVE.x + c[0] * SCALE).toFixed(1)},${(ABOVE.y - c[1] * SCALE).toFixed(1)}`; }).join(" ") });
        const along = flat.map(function (c) { return c[0]; });
        const low = corners[along.indexOf(Math.min(...along))];
        const high = corners[along.indexOf(Math.max(...along))];
        const ends = [low, high].map(function (c) { return [SIDE.x + c[0] * SCALE, SIDE.y - c[2] * SCALE]; });
        lab.set(side, { x1: ends[0][0], y1: ends[0][1], x2: ends[1][0], y2: ends[1][1] });
        lab.set(drops, { d: ends.map(function (e) { return `M${e[0].toFixed(1)},${e[1].toFixed(1)}V${ABOVE.y}`; }).join("") });

        // S stands on the middle of the roof, an eighth of a pixel for each of its square metres.
        const from = [(ends[0][0] + ends[1][0]) / 2, (ends[0][1] + ends[1][1]) / 2];
        const turn = sum[2] < 0 || (sum[2] === 0 && sum[0] > 0) ? -1 : 1;     // drawn upward, whichever way around the corners go
        const tip = [from[0] + turn * sum[0] / 8, from[1] - turn * sum[2] / 8];
        const shown = length > 80;
        lab.set(arrow, { x1: from[0], y1: from[1], x2: tip[0], y2: tip[1], class: shown ? "arrow hot thick" : "hide" });
        lab.set(upPart, { x1: from[0], y1: from[1], x2: from[0], y2: tip[1], class: shown && from[1] - tip[1] > 14 ? "arrow ok thick" : "hide" });
        lab.set(acrossPart, { x1: from[0], y1: tip[1], x2: tip[0], y2: tip[1], class: shown ? "arrow dashed" : "hide" });
        lab.set(arrowLabel, { x: tip[0] - 14, y: tip[1] + 4, class: shown ? "mid title halo t-hot" : "hide" });
        lab.set(upLabel, { x: from[0] + 8, y: tip[1] - 4, class: shown && from[1] - tip[1] > 14 ? "small halo t-ok" : "hide" });

        sumOut.set(`(${text(sum[0])}, ${text(sum[1])}, ${text(sum[2])})`);
        slopedOut.set(`${sloped.toFixed(1)} m²`, "cpu");
        aboveOut.set(`${fromAbove.toFixed(1)} m²`, "ok");
        const share = sloped > 0 ? fromAbove / sloped : 1;
        if (crossed) note.set("The roof's outline crosses itself, so its parts cancel and neither number is an area.", "bad");
        else if (sloped < 1) note.set("The corners lie almost in a line: there is no roof.", "bad");
        else if (pitch.value < 0.5) note.set("Flat like a field: S points straight up, and both areas are the same.", "ok");
        else if (share < 0.01) note.set("A wall: S lies flat, so its part up is nothing. A map shows only a line.");
        else note.set(`From above you see ${(share * 100).toFixed(0)} % of the roof. Its own area does not change when it tilts.`);
        taskHalf.reach(!crossed && sloped > 20 && share >= 0.49 && share <= 0.51);
        taskWall.reach(!crossed && fromAbove < 1 && sloped >= 100);
    });
});
