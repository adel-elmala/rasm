// Labs of docs/guides/decals.html.

// A side view: a decal box over bumpy ground with a step. Each ground point goes into the box's frame with two dot
// products; inside the box it takes the stripe of the picture at u = 0.5 + 0.5 * local.x. Its stretch is 1 / (n . Z),
// and the angle fade takes the decal away between 60 and 80 degrees.
RasmLab.register("decal-project", function (lab) {
    const svg = lab.svg(760, 300, "A side view of bumpy ground with a step. A rotated decal box covers part of it; the ground inside the box is painted with the picture's stripes, wider where the ground turns away from the box's Z.");
    const angle = lab.slider({ label: "Box tilt", min: -60, max: 60, step: 1, value: 0, format: function (v) { return `${v}°`; } });
    const fade = lab.toggle({ label: "Angle fade (60° to 80°)", value: false });
    const stretchOut = lab.readout("largest stretch painted");
    const coverOut = lab.readout("ground painted");
    const note = lab.note();
    const smearTask = lab.task("With the fade off, turn the box until the picture is stretched 5 times or more somewhere.");
    const wallTask = lab.task("With the fade on, paint the step's upright face at half strength or more.");

    const SCALE = 70;           // pixels per meter
    const LEFT = 30;
    const BASE = 225;           // the ground's height 0 on screen
    const STRIPES = 8;
    const CENTER = { x: 5.9, y: 0.6 };
    const HALF = { x: 2.2, z: 1.0 };
    const COS_START = Math.cos(60 * Math.PI / 180);
    const COS_END = Math.cos(80 * Math.PI / 180);

    // The ground: flat, a bump, flat, then a step up with a vertical face; points and their normals.
    function height(x) {
        return 0.75 * Math.exp(-Math.pow((x - 4.6) / 0.55, 2));
    }
    const points = [];
    for (let x = 0; x <= 7.6; x += 0.02) {
        const slope = (height(x + 0.001) - height(x - 0.001)) / 0.002;
        const length = Math.hypot(slope, 1);
        points.push({ x: x, y: height(x), nx: -slope / length, ny: 1 / length });
    }
    for (let y = 0; y <= 1.3; y += 0.02)
        points.push({ x: 7.6, y: y, nx: -1, ny: 0 });
    for (let x = 7.6; x <= 10; x += 0.02)
        points.push({ x: x, y: 1.3, nx: 0, ny: 1 });

    function screen(x, y) {
        return [LEFT + x * SCALE, BASE - y * SCALE];
    }
    let ground = "";
    points.forEach(function (p, k) {
        const s = screen(p.x, p.y);
        ground += (k === 0 ? "M" : "L") + s[0].toFixed(1) + "," + s[1].toFixed(1);
    });
    lab.el(svg, "path", { d: ground, class: "surface nofill" });
    const paint = lab.el(svg, "g", {});
    const boxGroup = lab.el(svg, "g", {});
    lab.el(svg, "text", { x: LEFT, y: 292, class: "small t-faint", text: "Each painted point shows the stripe of the picture it reads; wide stripes are stretched." });

    lab.draw(function () {
        const a = angle.value * Math.PI / 180;
        const X = { x: Math.cos(a), y: -Math.sin(a) };
        const Z = { x: Math.sin(a), y: Math.cos(a) };
        lab.clear(paint);
        lab.clear(boxGroup);

        // The box and its picture on the top face, then rays down along -Z.
        const corners = [[-1, -1], [1, -1], [1, 1], [-1, 1]].map(function (c) {
            return screen(CENTER.x + X.x * c[0] * HALF.x + Z.x * c[1] * HALF.z, CENTER.y + X.y * c[0] * HALF.x + Z.y * c[1] * HALF.z);
        });
        lab.el(boxGroup, "path", { d: "M" + corners.map(function (c) { return c[0].toFixed(1) + "," + c[1].toFixed(1); }).join("L") + "z", class: "hot nofill dashed" });
        for (let k = 0; k < STRIPES; k++) {
            const u0 = -1 + 2 * k / STRIPES;
            const u1 = -1 + 2 * (k + 1) / STRIPES;
            const p0 = screen(CENTER.x + X.x * u0 * HALF.x + Z.x * HALF.z, CENTER.y + X.y * u0 * HALF.x + Z.y * HALF.z);
            const p1 = screen(CENTER.x + X.x * u1 * HALF.x + Z.x * HALF.z, CENTER.y + X.y * u1 * HALF.x + Z.y * HALF.z);
            lab.el(boxGroup, "line", { x1: p0[0], y1: p0[1], x2: p1[0], y2: p1[1], class: (k % 2 === 0 ? "arrow hot" : "arrow cpu") + " thick" });
        }
        for (let k = 1; k < 8; k += 2) {
            const u = -1 + 2 * k / 8;
            const top = screen(CENTER.x + X.x * u * HALF.x + Z.x * HALF.z, CENTER.y + X.y * u * HALF.x + Z.y * HALF.z);
            const bottom = screen(CENTER.x + X.x * u * HALF.x - Z.x * HALF.z, CENTER.y + X.y * u * HALF.x - Z.y * HALF.z);
            lab.el(boxGroup, "line", { x1: top[0], y1: top[1], x2: bottom[0], y2: bottom[1], class: "arrow light dashed o-50" });
        }
        const axisEnd = screen(CENTER.x + Z.x * 1.5, CENTER.y + Z.y * 1.5);
        const centerScreen = screen(CENTER.x, CENTER.y);
        lab.el(boxGroup, "line", { x1: centerScreen[0], y1: centerScreen[1], x2: axisEnd[0], y2: axisEnd[1], class: "arrow" });
        lab.el(boxGroup, "text", { x: axisEnd[0] + 6, y: axisEnd[1], class: "small mono", text: "Z" });

        // Each ground point: into the box's frame, inside or not, its stripe, its stretch and its fade.
        let worst = 0;
        let painted = 0;
        let wall = 0;               // the strongest paint on the step's upright face
        for (let k = 0; k + 1 < points.length; k++) {
            const p = points[k];
            const dx = p.x - CENTER.x;
            const dy = p.y - CENTER.y;
            const lx = (dx * X.x + dy * X.y) / HALF.x;
            const lz = (dx * Z.x + dy * Z.y) / HALF.z;
            if (Math.abs(lx) > 1 || Math.abs(lz) > 1)
                continue;
            const cosine = p.nx * Z.x + p.ny * Z.y;
            const cosStart = fade.value ? COS_START : 0;
            const cosEnd = fade.value ? COS_END : 0;
            const weight = Math.min(Math.max((cosine - cosEnd) / Math.max(cosStart - cosEnd, 1e-3), 0), 1);
            if (weight <= 0)
                continue;
            const stripe = Math.min(Math.floor((0.5 + 0.5 * lx) * STRIPES), STRIPES - 1);
            const s0 = screen(p.x, p.y);
            const s1 = screen(points[k + 1].x, points[k + 1].y);
            lab.el(paint, "line", { x1: s0[0], y1: s0[1], x2: s1[0], y2: s1[1], class: (stripe % 2 === 0 ? "arrow hot" : "arrow cpu") + " thick", opacity: weight.toFixed(2) });
            worst = Math.max(worst, 1 / Math.max(cosine, 1e-3));
            painted += 1;
            if (p.nx === -1)
                wall = Math.max(wall, weight);
        }
        smearTask.reach(!fade.value && worst >= 5);
        wallTask.reach(fade.value && wall >= 0.5);
        stretchOut.set(worst > 20 ? "> 20 ×" : `${worst.toFixed(1)} ×`, worst > 3 ? "bad" : "ok");
        coverOut.set(`${(painted * 0.02).toFixed(1)} m`, "gpu");
        if (worst > 3 && fade.value)
            note.set(`The ground at ${Math.round(Math.acos(1 / worst) * 180 / Math.PI)}° from Z still takes a little of the picture, thinned out by the fade: the smear is hard to see.`, "ok");
        else if (worst > 3)
            note.set(`Somewhere the ground turns ${Math.round(Math.acos(1 / worst) * 180 / Math.PI)}° away from Z: the picture is ${worst.toFixed(1)} times longer there. Turn the fade on.`, "bad");
        else if (fade.value)
            note.set("The fade keeps only ground within 80° of Z; past 60° it thins out. No smear is left.", "ok");
        else
            note.set("Every painted point faces Z closely enough: the stripes keep their width.", "ok");
    });
});

// A row of pixels across a seam of the mesh's UVs: on the left island u grows from 0.6, on the right one it starts again
// at 0.05. The mip of each 2 x 2 quad is log2 of how far u moves across it, in texels. Coordinates from the position do
// not jump, so neither does their mip.
RasmLab.register("decal-mip", function (lab) {
    const svg = lab.svg(760, 250, "A row of 16 pixels in 8 quads of two. Above each, its u coordinate; below each quad, the mip it reads, as a bar. With the mesh's UVs, the quad across the seam reads the smallest mip.");
    const source = lab.choice({ label: "u from", options: [{ value: "mesh", label: "the mesh's UVs" }, { value: "position", label: "the position" }], value: "mesh" });
    const size = lab.choice({ label: "Texture", options: ["256", "1024"], value: "256" });
    const seamOut = lab.readout("mip at the seam");
    const restOut = lab.readout("mip elsewhere");
    const note = lab.note();
    const worseTask = lab.task("Make the line along the seam blurrier: a mip of 9 or more there.");
    const evenTask = lab.task("With the larger texture, read the same mip in every quad.");

    const PIXELS = 16;
    const LEFT = 60;
    const CELL = 40;
    const TOP = 70;
    const SEAM = 9;             // the first pixel of the right island; the quad of pixels 8 and 9 straddles it
    const STEP = 0.016;         // u per pixel on the surface
    lab.el(svg, "text", { x: LEFT, y: 30, class: "title", text: "mip = log2( |Δu across the quad| × texels )" });
    const cells = lab.el(svg, "g", {});
    lab.el(svg, "line", { x1: LEFT + SEAM * CELL, y1: TOP - 14, x2: LEFT + SEAM * CELL, y2: TOP + 54, class: "arrow bad dashed" });
    lab.el(svg, "text", { x: LEFT + SEAM * CELL + 4, y: TOP - 18, class: "small t-bad", text: "UV seam" });
    lab.el(svg, "text", { x: LEFT - 8, y: TOP + 26, class: "end small", text: "u" });
    lab.el(svg, "text", { x: LEFT - 8, y: TOP + 112, class: "end small", text: "mip" });

    function u(pixel) {
        if (source.value === "position")
            return 0.3 + STEP * pixel;
        return pixel < SEAM ? 0.55 + STEP * pixel : 0.05 + STEP * (pixel - SEAM);
    }

    lab.draw(function () {
        const texels = Number(size.value);
        const maxMip = Math.log2(texels);
        lab.clear(cells);
        let seamMip = 0;
        let restMip = 0;
        for (let q = 0; q < PIXELS / 2; q++) {
            const a = 2 * q;
            const delta = Math.abs(u(a + 1) - u(a));
            const mip = Math.min(Math.max(Math.log2(Math.max(delta * texels, 1e-6)), 0), maxMip);
            const straddles = a + 1 === SEAM;
            if (straddles)
                seamMip = mip;
            else
                restMip = Math.max(restMip, mip);
            for (let k = 0; k < 2; k++) {
                const x = LEFT + (a + k) * CELL;
                lab.el(cells, "rect", { x: x + 1, y: TOP, width: CELL - 2, height: 40, rx: 3, class: straddles && source.value === "mesh" ? "bad o-50" : "zone" });
                lab.el(cells, "text", { x: x + CELL / 2, y: TOP + 25, class: "mid small mono", text: u(a + k).toFixed(2) });
            }
            const barHeight = 4 + 60 * mip / maxMip;
            lab.el(cells, "rect", { x: LEFT + a * CELL + 6, y: TOP + 150 - barHeight, width: 2 * CELL - 12, height: barHeight, rx: 2, class: straddles && source.value === "mesh" ? "bad" : "gpu" });
            lab.el(cells, "text", { x: LEFT + a * CELL + CELL, y: TOP + 166, class: "mid small mono", text: mip.toFixed(1) });
        }
        seamOut.set(seamMip.toFixed(1), seamMip > restMip + 1 ? "bad" : "ok");
        restOut.set(restMip.toFixed(1), "gpu");
        worseTask.reach(seamMip >= 9);
        evenTask.reach(texels === 1024 && Math.abs(seamMip - restMip) < 0.01);
        if (seamMip > restMip + 1)
            note.set(`Across the seam u jumps by ${Math.abs(u(SEAM) - u(SEAM - 1)).toFixed(2)}: the quad reads mip ${seamMip.toFixed(1)}, a blur of the whole image, as a line along the seam.`, "bad");
        else
            note.set("From the position u never jumps: every quad reads the same sharp mip, seam or not.", "ok");
    });
});

// The view from above, cut into 4 tiles across and 5 slices in depth. Each cluster's box is the box around its four
// corners. A decal is a rotated rectangle; it is in a cluster when no axis of the two boxes separates them. A cluster
// keeps its decals from the highest priority down, up to its capacity.
RasmLab.register("decal-clusters", function (lab) {
    const svg = lab.svg(760, 330, "A view from above cut into 4 tiles and 5 depth slices. Rotated rectangles are decals with priorities. Each cluster is shaded by how many decals it keeps; a cluster that had to drop decals is outlined in red.");
    const capacity = lab.choice({ label: "Capacity", options: ["1", "2", "3", "4"], value: "3" });
    const turn = lab.slider({ label: "Turn the dragged decal", min: 0, max: 90, step: 1, value: 20, format: function (v) { return `${v}°`; } });
    const inOut = lab.readout("clusters the dragged decal is in");
    const dropOut = lab.readout("decals dropped");
    const note = lab.note();
    const manyTask = lab.task("Drag the decal to where it lies in 6 clusters or more. Its size stays the same: what is different there?");
    const fullTask = lab.task("Set the capacity to 2, and make a cluster drop a decal.");

    const EYE = { x: 380, y: 310 };
    const TAN_HALF = 0.78;
    const NEAR = 45;
    const FAR = 290;
    const TILES = 4;
    const SLICES = 5;
    // depth from the camera upward, x across; priorities: higher on top
    const decals = [
        { x: -70, z: 110, w: 44, h: 28, turn: 10, priority: 1 },
        { x: 40, z: 140, w: 34, h: 34, turn: 45, priority: 0 },
        { x: -30, z: 205, w: 80, h: 22, turn: -20, priority: 2 },
        { x: 90, z: 240, w: 40, h: 26, turn: 0, priority: 3 },
    ];
    const cellGroup = lab.el(svg, "g", {});
    const decalGroup = lab.el(svg, "g", {});
    lab.el(svg, "circle", { cx: EYE.x, cy: EYE.y, r: 6, class: "cpu" });
    lab.el(svg, "text", { x: EYE.x + 10, y: EYE.y + 4, class: "small t-cpu", text: "camera" });
    const drag = lab.handle(svg, { x: 360, y: 150, label: "Move the top decal", minX: 180, maxX: 580, minY: 30, maxY: 260 });

    const heat = lab.css("--accent");
    function toScreen(x, z) {
        return [EYE.x + x, EYE.y - z];
    }
    function sliceDepth(k) {
        return NEAR * Math.pow(FAR / NEAR, k / SLICES);
    }
    function corners(d) {
        const a = d.turn * Math.PI / 180;
        const ax = { x: Math.cos(a), z: Math.sin(a) };
        const az = { x: -Math.sin(a), z: Math.cos(a) };
        return { center: { x: d.x, z: d.z }, axes: [{ x: ax.x * d.w / 2, z: ax.z * d.w / 2 }, { x: az.x * d.h / 2, z: az.z * d.h / 2 }] };
    }
    // The separating axis test of a rotated rectangle against an axis-aligned box: the box's two axes, then the
    // rectangle's two.
    function touches(rect, min, max) {
        const c = { x: (min.x + max.x) / 2, z: (min.z + max.z) / 2 };
        const h = { x: (max.x - min.x) / 2, z: (max.z - min.z) / 2 };
        const o = { x: rect.center.x - c.x, z: rect.center.z - c.z };
        const reachX = Math.abs(rect.axes[0].x) + Math.abs(rect.axes[1].x);
        const reachZ = Math.abs(rect.axes[0].z) + Math.abs(rect.axes[1].z);
        if (Math.abs(o.x) > h.x + reachX || Math.abs(o.z) > h.z + reachZ)
            return false;
        for (const axis of rect.axes) {
            const length2 = axis.x * axis.x + axis.z * axis.z;
            if (Math.abs(o.x * axis.x + o.z * axis.z) > length2 + h.x * Math.abs(axis.x) + h.z * Math.abs(axis.z))
                return false;
        }
        return true;
    }

    lab.draw(function () {
        const top = { x: drag.x - EYE.x, z: EYE.y - drag.y, w: 46, h: 30, turn: turn.value, priority: 4, dragged: true };
        const all = decals.concat([top]).sort(function (a, b) { return b.priority - a.priority; });
        const keep = Number(capacity.value);
        lab.clear(cellGroup);
        lab.clear(decalGroup);
        let draggedIn = 0;
        let dropped = 0;
        for (let t = 0; t < TILES; t++) {
            const x0 = -1 + 2 * t / TILES;
            const x1 = -1 + 2 * (t + 1) / TILES;
            for (let s = 0; s < SLICES; s++) {
                const z0 = sliceDepth(s);
                const z1 = sliceDepth(s + 1);
                const quad = [[x0 * z0 * TAN_HALF, z0], [x1 * z0 * TAN_HALF, z0], [x1 * z1 * TAN_HALF, z1], [x0 * z1 * TAN_HALF, z1]];
                const min = { x: Math.min(quad[0][0], quad[3][0]), z: z0 };
                const max = { x: Math.max(quad[1][0], quad[2][0]), z: z1 };
                const list = all.filter(function (d) { return touches(corners(d), min, max); });
                const kept = list.slice(0, keep);
                dropped += list.length - kept.length;
                if (kept.some(function (d) { return d.dragged; }))
                    draggedIn += 1;
                const points = quad.map(function (p) { const q = toScreen(p[0], p[1]); return q[0].toFixed(1) + "," + q[1].toFixed(1); }).join(" ");
                // The cluster's heat: how many decals it keeps.
                lab.el(cellGroup, "polygon", { points: points, class: "paper" });
                if (kept.length > 0)
                    lab.el(cellGroup, "polygon", { points: points, fill: heat, "fill-opacity": (0.2 + 0.2 * kept.length).toFixed(2), stroke: "none" });
                lab.el(cellGroup, "polygon", { points: points, class: list.length > kept.length ? "bad nofill thick" : "grid nofill" });
                if (kept.length > 0) {
                    const mid = toScreen((quad[0][0] + quad[2][0]) / 2, (z0 + z1) / 2);
                    lab.el(cellGroup, "text", { x: mid[0], y: mid[1] + 4, class: "mid small mono halo", text: kept.map(function (d) { return d.priority; }).join(" ") });
                }
            }
        }
        all.forEach(function (d) {
            const r = corners(d);
            const pts = [[1, 1], [-1, 1], [-1, -1], [1, -1]].map(function (s) {
                const p = toScreen(r.center.x + r.axes[0].x * s[0] + r.axes[1].x * s[1], r.center.z + r.axes[0].z * s[0] + r.axes[1].z * s[1]);
                return p[0].toFixed(1) + "," + p[1].toFixed(1);
            }).join(" ");
            lab.el(decalGroup, "polygon", { points: pts, class: d.dragged ? "gpu nofill thick" : "shader nofill thick" });
        });
        inOut.set(String(draggedIn), "gpu");
        dropOut.set(String(dropped), dropped > 0 ? "bad" : "ok");
        manyTask.reach(draggedIn >= 6);
        fullTask.reach(keep === 2 && dropped > 0);
        if (dropped > 0)
            note.set(`${dropped} times a cluster had more decals than its ${keep} places: it kept the highest priorities (the numbers) and dropped the rest.`, "bad");
        else
            note.set("Every cluster keeps all the decals that touch it, listed from the top priority down.", "ok");
    });
});
