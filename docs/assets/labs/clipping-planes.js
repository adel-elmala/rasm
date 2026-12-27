// Labs of docs/guides/clipping-planes.html.

// A small repeatable random generator, so every reader gets the same scene.
function makeRandom(seed) {
    let state = seed;
    return function () {
        state = (state * 1664525 + 1013904223) % 4294967296;
        return state / 4294967296;
    };
}

// The side view of a scanned house beside a tree, cut by one plane: a point P the reader drags and a normal the reader
// turns. Each scanned point is kept or dropped by the sign of dot(n, p - P). The page's worked example uses the start
// values: P = (5, 3), n = (0.6, -0.8), Q = (10, 1).
RasmLab.register("clip-plane", function (lab) {
    const svg = lab.svg(760, 330, "A side view of a scanned house beside a tree, as dots. A plane through the point P cuts it: the dots on the side the normal points to are kept. A line shows the distance from the point Q to the plane.");
    const keptOut = lab.readout("points kept");
    const planeOut = lab.readout("the plane as numbers: n and w");
    const distanceOut = lab.readout("signed distance of Q");
    const note = lab.note();
    const taskRoof = lab.task("Take the roof off: cut all of its points, and keep every point of the furniture.");
    const taskWall = lab.task("Look in from the left: cut the tree and all of the left wall, and keep all of the furniture and the right wall.");
    const taskZero = lab.task("Put Q on the plane: a distance between −0.05 and 0.05.");

    const SCALE = 40;
    const ARROW = 60;       // pixels: only the normal's direction counts
    function sx(x) { return x * SCALE; }
    function sy(y) { return 300 - y * SCALE; }
    function text(v) { return v.toFixed(2).replace(/^-0\.00$/, "0.00").replace("-", "−"); }

    // the scan: points a quarter of a meter apart along the surfaces, moved a little
    const random = makeRandom(11);
    const points = [];
    function addPoint(x, y, part) {
        points.push({ x: x + (random() - 0.5) * 0.08, y: y + (random() - 0.5) * 0.08, part: part });
    }
    function addLine(x0, y0, x1, y1, part) {
        const steps = Math.round(Math.hypot(x1 - x0, y1 - y0) / 0.25);
        for (let k = 0; k <= steps; k++) addPoint(x0 + (x1 - x0) * k / steps, y0 + (y1 - y0) * k / steps, part);
    }
    addLine(0.3, 0, 18.7, 0, "ground");
    addLine(6, 0.25, 6, 3, "leftWall");
    addLine(13, 0.25, 13, 3, "rightWall");
    addLine(5.4, 3.2, 9.5, 5.6, "roof");
    addLine(9.75, 5.45, 13.6, 3.2, "roof");
    addLine(7.3, 0.9, 9.0, 0.9, "furniture");
    addLine(7.5, 0.25, 7.5, 0.7, "furniture");
    addLine(8.8, 0.25, 8.8, 0.7, "furniture");
    addLine(10.8, 0.5, 12.2, 0.5, "furniture");
    addLine(12.2, 0.7, 12.2, 1.2, "furniture");
    addLine(2.2, 0.25, 2.2, 2.0, "tree");
    for (let k = 0; k < 46; k++) {
        const angle = random() * 2 * Math.PI;
        const reach = 1.25 * Math.sqrt(random());
        addPoint(2.2 + reach * Math.cos(angle), 3.3 + reach * Math.sin(angle), "tree");
    }

    const cutSide = lab.el(svg, "polygon", { class: "shade o-25" });
    const dots = points.map(function (p) { return lab.el(svg, "circle", { cx: sx(p.x), cy: sy(p.y), r: 3.4 }); });
    const line = lab.el(svg, "line", { class: "hot" });
    const normal = lab.el(svg, "line", { class: "arrow ok thick", "marker-end": "url(#ah-ok)" });
    const measure = lab.el(svg, "line", { class: "arrow cpu dashed" });
    const labelP = lab.el(svg, "text", { class: "title halo t-hot", text: "P" });
    const labelN = lab.el(svg, "text", { class: "title halo t-ok", text: "n" });
    const labelQ = lab.el(svg, "text", { class: "title halo t-cpu", text: "Q" });
    lab.el(svg, "text", { x: 744, y: 24, class: "end small", text: "1 unit = 1 m, x = 0 at the left edge, y = 0 on the ground" });
    const start = [5, 3];
    const p = lab.handle(svg, { x: sx(start[0]), y: sy(start[1]), label: "Move the plane's point P", minX: 66, maxX: 694, minY: 66, maxY: 264 });
    const tip = lab.handle(svg, { x: sx(start[0]) + ARROW * 0.6, y: sy(start[1]) + ARROW * 0.8, r: 7, label: "Turn the plane's normal", minX: 4, maxX: 756, minY: 4, maxY: 326 });
    const q = lab.handle(svg, { x: sx(10), y: sy(1), r: 7, label: "Move the point Q", minX: 10, maxX: 750, minY: 14, maxY: 316 });
    const n = [0.6, -0.8];      // y up, as the page counts
    const last = { x: p.x, y: p.y };

    lab.draw(function () {
        // Moving P carries the arrow along. Moving the arrow's tip turns the normal, and the arrow keeps its length.
        if (p.x === last.x && p.y === last.y) {
            const dx = tip.x - p.x;
            const dy = p.y - tip.y;
            const length = Math.hypot(dx, dy);
            if (length > 1) {
                n[0] = dx / length;
                n[1] = dy / length;
            }
        }
        last.x = p.x;
        last.y = p.y;
        tip.x = p.x + n[0] * ARROW;
        tip.y = p.y - n[1] * ARROW;
        lab.set(tip.el, { cx: tip.x.toFixed(1), cy: tip.y.toFixed(1) });

        const px = p.x / SCALE;
        const py = (300 - p.y) / SCALE;
        const w = -(n[0] * px + n[1] * py);
        function distance(x, y) { return n[0] * x + n[1] * y + w; }

        const kept = {};
        const total = {};
        let keptCount = 0;
        points.forEach(function (point, k) {
            const keep = distance(point.x, point.y) >= 0;
            total[point.part] = (total[point.part] || 0) + 1;
            kept[point.part] = (kept[point.part] || 0) + (keep ? 1 : 0);
            if (keep) keptCount += 1;
            lab.set(dots[k], { class: keep ? "gpu" : "ghost" });
        });
        function whole(part) { return kept[part] === total[part]; }

        // the plane, seen edge-on, and the side it cuts away
        const along = [n[1], n[0]];     // on the screen, where y points down
        const far = 1200;
        const a = [p.x + along[0] * far, p.y + along[1] * far];
        const b = [p.x - along[0] * far, p.y - along[1] * far];
        const back = [-n[0] * far, n[1] * far];
        lab.set(line, { x1: a[0], y1: a[1], x2: b[0], y2: b[1] });
        lab.set(cutSide, { points: `${a[0]},${a[1]} ${b[0]},${b[1]} ${b[0] + back[0]},${b[1] + back[1]} ${a[0] + back[0]},${a[1] + back[1]}` });
        lab.set(normal, { x1: p.x, y1: p.y, x2: p.x + n[0] * (ARROW - 8), y2: p.y - n[1] * (ARROW - 8) });
        lab.set(labelP, { x: p.x - 24, y: p.y - 8 });
        lab.set(labelN, { x: tip.x + 12, y: tip.y + 5 });

        const d = distance(q.x / SCALE, (300 - q.y) / SCALE);
        lab.set(measure, { x1: q.x, y1: q.y, x2: q.x - n[0] * d * SCALE, y2: q.y + n[1] * d * SCALE });
        lab.set(labelQ, { x: q.x + 12, y: q.y + 5 });

        keptOut.set(`${keptCount} / ${points.length}`, "gpu");
        planeOut.set(`(${text(n[0])}, ${text(n[1])}), ${text(w)}`);
        distanceOut.set(`${text(d)} m`, d >= 0 ? "ok" : "bad");
        if (d >= 0) note.set(`Q is on the side that n points to: ${text(d)} is 0 or more, so Q is kept.`, "ok");
        else note.set(`Q is behind the plane: ${text(d)} is below 0, so Q is cut away.`, "bad");

        taskRoof.reach(kept.roof === 0 && whole("furniture"));
        taskWall.reach(kept.tree === 0 && kept.leftWall === 0 && whole("furniture") && whole("rightWall"));
        taskZero.reach(Math.abs(d) <= 0.05);
    });
});

// A clip box from above, and the draws' bounding spheres tested against its planes, one plane at a time, as culling
// does. A sphere that no plane drops is measured against the kept region itself, to find the ones drawn for nothing.
// The page's worked example uses the four named spheres and the start values: a box of 14 x 8 around (19, 8).
RasmLab.register("clip-cull", function (lab) {
    const svg = lab.svg(760, 340, "A view from above of a clip box and many bounding spheres. Spheres inside all planes are drawn whole, spheres that cross a plane are cut per pixel, and spheres all behind one plane are dropped before drawing.");
    const turn = lab.slider({ label: "Turn", min: -90, max: 90, step: 1, value: 0, format: function (v) { return `${v}°`; } });
    const size = lab.slider({ label: "Box width", min: 2, max: 30, step: 1, value: 14, format: function (v) { return `${v} m`; } });
    const extra = lab.toggle({ label: "One more plane", value: false });
    const drawnOut = lab.readout("draws left after culling");
    const cutOut = lab.readout("of these, cut per pixel");
    const wasteOut = lab.readout("of these, drawn for nothing");
    const note = lab.note();
    const taskSave = lab.task("Save 85 % of the draws or more, and still keep one sphere whole.");
    const taskTurn = lab.task("Sphere D is drawn for nothing. Get it dropped with the turn alone: same place, same width, no extra plane.");

    const SCALE = 20;
    function sx(x) { return x * SCALE; }
    function sy(y) { return 330 - y * SCALE; }

    const START = { x: sx(19), y: sy(8), width: 14 };
    const spheres = [
        { x: 15, y: 9, r: 1, name: "A" },
        { x: 26.5, y: 8, r: 1, name: "B" },
        { x: 29.5, y: 8, r: 1, name: "C" },
        { x: 26.8, y: 12.8, r: 1, name: "D" },
    ];
    const random = makeRandom(5);
    for (let tries = 0; tries < 4000 && spheres.length < 72; tries++) {
        const s = { x: 0.9 + random() * 36.2, y: 0.4 + random() * 15.4, r: 0.4 + random() * 0.8 };
        const free = spheres.every(function (o) { return Math.hypot(o.x - s.x, o.y - s.y) > o.r + s.r + 0.1; });
        if (free) spheres.push(s);
    }

    const region = lab.el(svg, "polygon", { class: "zone" });
    const lines = lab.el(svg, "g");
    const circles = spheres.map(function (s) { return lab.el(svg, "circle", { cx: sx(s.x), cy: sy(s.y), r: s.r * SCALE }); });
    const outline = lab.el(svg, "polygon", { class: "hot" });
    spheres.forEach(function (s) {
        if (s.name) lab.el(svg, "text", { x: sx(s.x), y: sy(s.y) + 5, class: "mid title halo", text: s.name });
    });
    const middle = lab.handle(svg, { x: START.x, y: START.y, r: 8, label: "Move the box", minX: 20, maxX: 740, minY: 20, maxY: 335 });

    // What is left of a polygon on the kept side of a plane.
    function clipPolygon(polygon, plane) {
        const out = [];
        polygon.forEach(function (from, k) {
            const to = polygon[(k + 1) % polygon.length];
            const d0 = plane[0] * from[0] + plane[1] * from[1] + plane[2];
            const d1 = plane[0] * to[0] + plane[1] * to[1] + plane[2];
            if (d0 >= 0) out.push(from);
            if ((d0 >= 0) !== (d1 >= 0)) {
                const t = d0 / (d0 - d1);
                out.push([from[0] + (to[0] - from[0]) * t, from[1] + (to[1] - from[1]) * t]);
            }
        });
        return out;
    }

    // From a point outside a convex polygon to the nearest point of its edge.
    function edgeDistance(polygon, x, y) {
        let best = Infinity;
        polygon.forEach(function (from, k) {
            const to = polygon[(k + 1) % polygon.length];
            const ex = to[0] - from[0];
            const ey = to[1] - from[1];
            const t = lab.clamp(((x - from[0]) * ex + (y - from[1]) * ey) / Math.max(ex * ex + ey * ey, 1e-12), 0, 1);
            best = Math.min(best, Math.hypot(x - from[0] - ex * t, y - from[1] - ey * t));
        });
        return best;
    }

    lab.draw(function () {
        const angle = turn.value * Math.PI / 180;
        const axes = [[Math.cos(angle), Math.sin(angle)], [-Math.sin(angle), Math.cos(angle)]];
        const half = [size.value / 2, size.value / 2 * 4 / 7];
        const center = [middle.x / SCALE, (330 - middle.y) / SCALE];

        const planes = [];      // (n, w): kept where n.x * x + n.y * y + w >= 0
        function addPlane(nx, ny, x, y) { planes.push([nx, ny, -(nx * x + ny * y)]); }
        axes.forEach(function (axis, k) {
            addPlane(-axis[0], -axis[1], center[0] + axis[0] * half[k], center[1] + axis[1] * half[k]);
            addPlane(axis[0], axis[1], center[0] - axis[0] * half[k], center[1] - axis[1] * half[k]);
        });
        if (extra.value) addPlane(-Math.SQRT1_2, -Math.SQRT1_2, center[0], center[1] + 1.5);

        let kept = [[-60, -60], [100, -60], [100, 80], [-60, 80]];
        planes.forEach(function (plane) { kept = clipPolygon(kept, plane); });
        const corners = kept.map(function (c) { return `${sx(c[0]).toFixed(1)},${sy(c[1]).toFixed(1)}`; }).join(" ");
        lab.set(region, { points: corners });
        lab.set(outline, { points: corners });
        lab.clear(lines);
        planes.forEach(function (plane) {
            const x = -plane[0] * plane[2];
            const y = -plane[1] * plane[2];
            lab.el(lines, "line", { x1: sx(x - plane[1] * 80), y1: sy(y + plane[0] * 80), x2: sx(x + plane[1] * 80), y2: sy(y - plane[0] * 80), class: "dashed" });
        });

        const dropped = [];
        const count = { whole: 0, cut: 0, waste: 0, dropped: 0 };
        spheres.forEach(function (s, k) {
            let least = Infinity;
            planes.forEach(function (plane) { least = Math.min(least, plane[0] * s.x + plane[1] * s.y + plane[2]); });
            let kind = "whole";
            if (least < -s.r) kind = "dropped";                                         // the culling test
            else if (least < 0 && edgeDistance(kept, s.x, s.y) >= s.r) kind = "waste";  // no plane drops it, yet nothing is kept
            else if (least < s.r) kind = "cut";
            count[kind] += 1;
            dropped.push(kind === "dropped");
            lab.set(circles[k], { class: { whole: "gpu", cut: "mem", waste: "bad", dropped: "ghost" }[kind] });
        });

        const drawn = spheres.length - count.dropped;
        const saved = Math.round(100 * count.dropped / spheres.length);
        drawnOut.set(`${drawn} / ${spheres.length}`, "gpu");
        cutOut.set(String(count.cut), "mem");
        wasteOut.set(String(count.waste), count.waste > 0 ? "bad" : "ok");
        if (count.waste > 0) note.set(`Culling saves ${saved} % of the draws. ${count.waste === 1 ? "One red sphere is" : `${count.waste} red spheres are`} beyond a corner: no single plane has all of the sphere behind it, so it is drawn, and its pixels are all cut.`);
        else note.set(`Culling saves ${saved} % of the draws, and every sphere that is drawn shows something.`, "ok");
        taskSave.reach(count.dropped >= 0.85 * spheres.length && count.whole >= 1);
        taskTurn.reach(dropped[3] && middle.x === START.x && middle.y === START.y && size.value === START.width && !extra.value);
    });
});

// The same cut far from the world's origin, once in world space floats and once relative to the camera. Math.fround is
// the rounding a float does. The page's section on precision uses the start values.
RasmLab.register("clip-precision", function (lab) {
    const svg = lab.svg(760, 236, "Two copies of a wall three metres long, cut by the same plane. The upper one is cut with world-space floats and its edge is in the wrong place far from the origin. The lower one is cut relative to the camera and its edge is on the plane.");
    const origin = lab.choice({
        label: "Distance from the origin",
        options: [{ value: 0, label: "0" }, { value: 100000, label: "100 km" }, { value: 1000000, label: "1000 km" }, { value: 6370000, label: "6370 km" }],
        value: 6370000,
    });
    const offset = lab.slider({ label: "Plane at + ", min: 0.3, max: 2.7, step: 0.01, value: 0.37, format: function (v) { return `${v.toFixed(2)} m`; } });
    const stepOut = lab.readout("step between two floats there");
    const worldOut = lab.readout("error with world-space floats");
    const cameraOut = lab.readout("error relative to the camera");
    const note = lab.note();
    const taskWorst = lab.task("At 6370 km, find a place where the upper cut is wrong by 45 cm or more.");
    const taskJump = lab.task("Find the nearest distance in the list where the upper cut is wrong by 2 cm or more.");

    const LEFT = 130;
    const SCALE = 200;
    const SAMPLES = 1200;       // over 3 m
    function sx(t) { return LEFT + t * SCALE; }
    const rows = [{ y: 40, title: "world-space", under: "floats" }, { y: 124, title: "relative to", under: "the camera" }].map(function (row) {
        lab.el(svg, "text", { x: 16, y: row.y + 24, class: "title", text: row.title });
        lab.el(svg, "text", { x: 16, y: row.y + 41, class: "title", text: row.under });
        lab.el(svg, "rect", { x: LEFT, y: row.y, width: 3 * SCALE, height: 56, class: "ghost" });
        return { y: row.y, kept: lab.el(svg, "rect", { y: row.y, height: 56, class: "gpu" }) };
    });
    const wrong = lab.el(svg, "rect", { y: rows[0].y, height: 56, class: "bad" });
    const plane = lab.el(svg, "line", { y1: 24, y2: 194, class: "hot" });
    const planeLabel = lab.el(svg, "text", { y: 16, class: "mid small t-hot", text: "the plane" });
    for (let t = 0; t <= 6; t++) {
        lab.el(svg, "line", { x1: sx(t / 2), y1: 196, x2: sx(t / 2), y2: 204, class: "arrow" });
        lab.el(svg, "text", { x: sx(t / 2), y: 220, class: "mid small", text: `+${(t / 2).toFixed(1)} m` });
    }

    lab.draw(function () {
        const base = origin.value;
        const planeAt = base + offset.value;        // a double, as every number of JavaScript
        const camera = base + 12.5;
        const worldW = Math.fround(-planeAt);
        const cameraW = Math.fround(camera - planeAt);
        // The first kept place along the wall, the normal pointing to +.
        function findEdge(isKept) {
            for (let k = 0; k <= SAMPLES; k++) if (isKept(3 * k / SAMPLES)) return 3 * k / SAMPLES;
            return 3;
        }
        const worldEdge = findEdge(function (t) { return Math.fround(Math.fround(base + t) + worldW) >= 0; });
        const cameraEdge = findEdge(function (t) { return Math.fround(Math.fround(base + t - camera) + cameraW) >= 0; });

        [worldEdge, cameraEdge].forEach(function (edge, k) {
            lab.set(rows[k].kept, { x: sx(edge).toFixed(1), width: ((3 - edge) * SCALE).toFixed(1) });
        });
        const low = Math.min(worldEdge, offset.value);
        const high = Math.max(worldEdge, offset.value);
        lab.set(wrong, { x: sx(low).toFixed(1), width: Math.max(0, (high - low) * SCALE).toFixed(1), class: high - low > 0.003 ? "bad" : "hide" });
        lab.set(plane, { x1: sx(offset.value), x2: sx(offset.value) });
        lab.set(planeLabel, { x: sx(offset.value) });

        const step = Math.pow(2, Math.floor(Math.log2(Math.max(base, 1))) - 23);
        // The edge is found to a quarter of a centimetre, so an error under that reads as none.
        const worldError = Math.abs(worldEdge - offset.value) < 0.003 ? 0 : Math.abs(worldEdge - offset.value);
        const cameraError = Math.abs(cameraEdge - offset.value) < 0.003 ? 0 : Math.abs(cameraEdge - offset.value);
        stepOut.set(step >= 0.01 ? `${(step * 100).toFixed(1)} cm` : (step >= 0.0001 ? `${(step * 1000).toFixed(1)} mm` : "under 0.1 mm"));
        worldOut.set(worldError > 0 ? `${(worldError * 100).toFixed(1)} cm` : "under 0.3 cm", worldError > 0 ? "bad" : "ok");
        cameraOut.set(cameraError > 0 ? `${(cameraError * 100).toFixed(1)} cm` : "under 0.3 cm", cameraError > 0 ? "bad" : "ok");
        if (worldError > 0) note.set("The red part is behind the plane and still drawn: the wall's positions and the plane's number were both rounded to the nearest float.", "bad");
        else if (base === 0) note.set("Near the origin floats are fine: both cuts are on the plane.", "ok");
        else note.set("Both cuts are on the plane here. The upper one is right only because this place is close to a float.", "ok");
        taskWorst.reach(base === 6370000 && worldError >= 0.45);
        taskJump.reach(base === 1000000 && worldError >= 0.02);
    });
});
