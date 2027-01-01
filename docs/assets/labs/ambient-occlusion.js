// Labs of docs/guides/ambient-occlusion.html.

// A floor between two long walls, from the side. The share of the cosine-weighted light that reaches a point of the
// floor is exact for walls without an end: half of cos(left) + cos(right), the angles up to the walls' tops. The page's
// worked example uses the start values.
RasmLab.register("open-sky", function (lab) {
    const svg = lab.svg(760, 320, "A floor between two walls from the side. From a point of the floor, the open part of the sky is drawn as a fan of light between the tops of the two walls.");
    const left = lab.slider({ label: "Left wall", min: 0, max: 3, step: 0.1, value: 1.5, format: function (v) { return `${v.toFixed(1)} m`; } });
    const right = lab.slider({ label: "Right wall", min: 0, max: 3, step: 0.1, value: 1, format: function (v) { return `${v.toFixed(1)} m`; } });
    const openOut = lab.readout("of the light arrives: the occlusion value");
    const leftOut = lab.readout("lost to the left wall");
    const rightOut = lab.readout("lost to the right wall");
    const note = lab.note();
    const taskHalf = lab.task("Put the point at the foot of the 1.5 m wall and keep it above 45 %. Then make that wall higher: why does it lose almost nothing more?");
    const taskDark = lab.task("Make a place that gets less than 25 %.");

    const SCALE = 82;
    const WIDTH = 4;            // metres between the walls
    const X0 = 380 - WIDTH * SCALE / 2;
    const Y0 = 286;
    const fan = lab.el(svg, "path", { class: "light o-50" });
    const lostLeft = lab.el(svg, "path", { class: "shade o-50" });
    const lostRight = lab.el(svg, "path", { class: "shade o-50" });
    const rays = lab.el(svg, "g");
    const leftWall = lab.el(svg, "rect", { class: "solid", width: 26 });
    const rightWall = lab.el(svg, "rect", { class: "solid", width: 26 });
    lab.el(svg, "line", { x1: 40, y1: Y0, x2: 720, y2: Y0, class: "surface" });
    const band = lab.el(svg, "g");
    lab.el(svg, "text", { x: 40, y: Y0 + 30, class: "small", text: "the floor, shaded by the value" });
    const point = lab.handle(svg, { x: X0 + 0.5 * SCALE, y: Y0, minX: X0 + 2, maxX: X0 + WIDTH * SCALE - 2, minY: Y0, maxY: Y0, label: "The point on the floor" });

    function open(x) {          // x in metres from the left wall
        const a = Math.atan2(left.value, Math.max(x, 1e-6));
        const b = Math.atan2(right.value, Math.max(WIDTH - x, 1e-6));
        return { a: a, b: b, value: (Math.cos(a) + Math.cos(b)) / 2 };
    }
    function sector(from, to, r) {  // angles from the floor's right side, counterclockwise
        const p = [point.x + r * Math.cos(from), Y0 - r * Math.sin(from)];
        const q = [point.x + r * Math.cos(to), Y0 - r * Math.sin(to)];
        return `M${point.x.toFixed(1)},${Y0}L${p[0].toFixed(1)},${p[1].toFixed(1)}A${r},${r} 0 0 0 ${q[0].toFixed(1)},${q[1].toFixed(1)}z`;
    }

    lab.draw(function () {
        const x = (point.x - X0) / SCALE;
        const o = open(x);
        lab.set(leftWall, { x: X0 - 26, y: Y0 - left.value * SCALE, height: left.value * SCALE });
        lab.set(rightWall, { x: X0 + WIDTH * SCALE, y: Y0 - right.value * SCALE, height: right.value * SCALE });
        const R = 120;
        lab.set(fan, { d: sector(o.b, Math.PI - o.a, R) });
        lab.set(lostLeft, { d: sector(Math.PI - o.a, Math.PI, R) });
        lab.set(lostRight, { d: sector(0, o.b, R) });
        lab.clear(rays);
        for (let k = 1; k < 12; k++) {
            const angle = k * Math.PI / 12;
            if (angle < o.b || angle > Math.PI - o.a) continue;
            // An arrow's length is the cosine: light from straight above counts the most.
            const far = 18 + 92 * Math.sin(angle);
            lab.el(rays, "line", { x1: point.x + far * Math.cos(angle), y1: Y0 - far * Math.sin(angle), x2: point.x + 14 * Math.cos(angle), y2: Y0 - 14 * Math.sin(angle), class: "arrow light", "marker-end": "url(#ah-light)" });
        }
        lab.clear(band);
        const STEPS = 80;
        for (let k = 0; k < STEPS; k++) {
            const v = open((k + 0.5) * WIDTH / STEPS).value;
            const gray = Math.round(255 * Math.pow(v, 1 / 2.2));
            lab.el(band, "rect", { x: (X0 + k * WIDTH * SCALE / STEPS).toFixed(1), y: Y0 + 3, width: (WIDTH * SCALE / STEPS + 0.4).toFixed(1), height: 10, fill: `rgb(${gray},${gray},${gray})` });
        }
        openOut.set(`${(100 * o.value).toFixed(0)} %`, o.value < 0.5 ? "bad" : "ok");
        leftOut.set(`${(50 * (1 - Math.cos(o.a))).toFixed(0)} %`);
        rightOut.set(`${(50 * (1 - Math.cos(o.b))).toFixed(0)} %`);
        if (o.value < 0.5) note.set("Both walls take a part here. Under the sky this floor is dark, even at noon with no direct sun on it.", "bad");
        else if (x < 0.3 || WIDTH - x < 0.3) note.set("At the foot of one wall, the wall takes almost half: everything on its side. It cannot take more.");
        else note.set("The flat rays from the sides carry little light. So a low wall costs little, and the sky straight above counts the most.", "ok");
        taskHalf.reach(x < 0.15 && o.value > 0.45 && left.value >= 2.5);
        taskDark.reach(o.value < 0.25);
    });
});

// Ambient occlusion from a depth image, as the shader does it: the depth of a small scene, the normal from the
// neighbours' depth, cuts through each pixel, the horizon on both sides of a cut, and the light between them.
RasmLab.register("gtao", function (lab) {
    const W = 152;
    const H = 88;
    const ZOOM = 5;
    const ctx = lab.canvas(W * ZOOM, H * ZOOM, "A ball, a box, a thin post and a wall on a floor, in gray: white where all the light from around arrives, darker at contacts and in the gap behind the box.");
    const radius = lab.slider({ label: "Radius", min: 0.05, max: 2, step: 0.05, value: 0.5, format: function (v) { return `${v.toFixed(2)} m`; } });
    const work = lab.choice({ label: "Cuts x steps", options: [{ value: "1x2", label: "1 x 2" }, { value: "2x4", label: "2 x 4" }, { value: "8x8", label: "8 x 8" }], value: "2x4" });
    const blur = lab.toggle({ label: "Blur", value: false });
    const readsOut = lab.readout("depth reads per pixel");
    const errorOut = lab.readout("mean error against 12 x 12");
    const floorOut = lab.readout("arrives at the floor 0.6 m from the box");
    const note = lab.note();
    const taskBlur = lab.task("Keep 2 x 4, and bring the error under 2 %.");
    const taskBrute = lab.task("Now do it without the blur. Compare the number of reads.");
    const taskRadius = lab.task("Find a radius at which the box darkens the floor 0.6 m in front of it: 95 % or less arrives there.");

    const UNIT = 4.4 / W;               // metres per pixel: an orthographic view
    const TILT = 32 * Math.PI / 180;    // the camera looks down by this much
    const FORWARD = [0, -Math.sin(TILT), -Math.cos(TILT)];
    const UP = [0, Math.cos(TILT), -Math.sin(TILT)];

    // The distance along the view ray to the scene: a floor, a back wall, a ball, and two boxes.
    function trace(o) {
        let best = -o[1] / FORWARD[1];
        best = Math.min(best, (-1.3 - o[2]) / FORWARD[2]);
        const c = [o[0] + 1.15, o[1] - 0.45, o[2] - 0.15];
        const b = c[1] * FORWARD[1] + c[2] * FORWARD[2];
        const disc = b * b - (c[0] * c[0] + c[1] * c[1] + c[2] * c[2] - 0.45 * 0.45);
        if (disc > 0) best = Math.min(best, -b - Math.sqrt(disc));
        [[0.05, 0, -1.1, 0.95, 0.75, -0.3], [1.5, 0, -0.1, 1.58, 0.9, -0.02]].forEach(function (box) {
            if (o[0] < box[0] || o[0] > box[3]) return;
            let enter = -Infinity;
            let leave = Infinity;
            for (let axis = 1; axis < 3; axis++) {
                const t0 = (box[axis] - o[axis]) / FORWARD[axis];
                const t1 = (box[axis + 3] - o[axis]) / FORWARD[axis];
                enter = Math.max(enter, Math.min(t0, t1));
                leave = Math.min(leave, Math.max(t0, t1));
            }
            if (enter < leave) best = Math.min(best, enter);
        });
        return best;
    }
    const depth = new Float32Array(W * H);
    for (let y = 0; y < H; y++) {
        for (let x = 0; x < W; x++) {
            const u = (x + 0.5 - W / 2) * UNIT;
            const v = (H / 2 - y - 0.5) * UNIT + 0.35;
            depth[y * W + x] = trace([u, UP[1] * v - FORWARD[1] * 6, UP[2] * v - FORWARD[2] * 6]);
        }
    }
    // A pixel's point in view space: x right, y up, z toward the camera.
    function pointAt(x, y) { return [(x + 0.5) * UNIT, -(y + 0.5) * UNIT, -depth[y * W + x]]; }

    // The normals: on each axis the neighbour nearer in depth is on the same surface.
    const normal = new Float32Array(W * H * 3);
    for (let y = 0; y < H; y++) {
        for (let x = 0; x < W; x++) {
            const c = depth[y * W + x];
            const l = x > 0 ? c - depth[y * W + x - 1] : Infinity;
            const r = x < W - 1 ? depth[y * W + x + 1] - c : Infinity;
            const a = y > 0 ? c - depth[(y - 1) * W + x] : Infinity;
            const b = y < H - 1 ? depth[(y + 1) * W + x] - c : Infinity;
            const dx = (Math.abs(r) < Math.abs(l) ? r : l) / UNIT;     // depth per metre to the right
            const dy = -(Math.abs(b) < Math.abs(a) ? b : a) / UNIT;    // and up
            const length = Math.hypot(dx, dy, 1);
            normal.set([dx / length, dy / length, 1 / length], (y * W + x) * 3);
        }
    }

    // Where the depth jumps: the objects' outlines, drawn so the picture can be read.
    const edge = new Uint8Array(W * H);
    for (let y = 0; y < H; y++) {
        for (let x = 0; x < W; x++) {
            const c = depth[y * W + x];
            const far = Math.max(x > 0 ? depth[y * W + x - 1] : c, x < W - 1 ? depth[y * W + x + 1] : c, y > 0 ? depth[(y - 1) * W + x] : c);
            edge[y * W + x] = far - c > 0.15 ? 1 : 0;
        }
    }

    function arc(h, n) { return 0.25 * (Math.cos(n) + 2 * h * Math.sin(n) - Math.cos(2 * h - n)); }

    function occlusion(slices, steps, r) {
        const out = new Float32Array(W * H);
        const pixels = r / UNIT;
        for (let y = 0; y < H; y++) {
            for (let x = 0; x < W; x++) {
                const p = pointAt(x, y);
                const N = normal.subarray((y * W + x) * 3, (y * W + x) * 3 + 3);
                const turn = ((((x + y) & 3) << 2) + (x & 3)) / 16;     // the 4 x 4 pattern
                const shift = ((y - x) & 3) * 0.25 + 0.125;
                let sum = 0;
                for (let s = 0; s < slices; s++) {
                    const angle = (s + turn) * Math.PI / slices;
                    const dir = [Math.cos(angle), Math.sin(angle)];
                    // The camera looks along -z, so the cut's plane holds z and the direction.
                    const along = N[0] * dir[0] + N[1] * dir[1];
                    const length = Math.hypot(along, N[2]);
                    if (length < 1e-4) continue;
                    const n = Math.atan2(along, N[2]);
                    const low = [Math.cos(n - Math.PI / 2), Math.cos(n + Math.PI / 2)];
                    const horizon = [low[0], low[1]];
                    for (let k = 0; k < steps; k++) {
                        const t = (k + shift) / steps;
                        const reach = Math.max(t * t * pixels, 1 + k);
                        const mx = Math.round(dir[0] * reach);
                        const my = Math.round(-dir[1] * reach);
                        for (let side = 0; side < 2; side++) {
                            const qx = side === 0 ? x - mx : x + mx;
                            const qy = side === 0 ? y - my : y + my;
                            if (qx < 0 || qy < 0 || qx >= W || qy >= H) continue;
                            const q = pointAt(qx, qy);
                            const distance = Math.hypot(q[0] - p[0], q[1] - p[1], q[2] - p[2]);
                            // What lies in the surface's own plane hides nothing.
                            const rise = ((q[0] - p[0]) * N[0] + (q[1] - p[1]) * N[1] + (q[2] - p[2]) * N[2]) / Math.max(distance, 1e-6);
                            const weight = lab.clamp((r - distance) / (0.6 * r), 0, 1) * lab.clamp(rise * 16, 0, 1);
                            const height = (q[2] - p[2]) / Math.max(distance, 1e-6);
                            horizon[side] = Math.max(horizon[side], low[side] + (height - low[side]) * weight);
                        }
                    }
                    sum += length * (arc(-Math.acos(lab.clamp(horizon[0], -1, 1)), n) + arc(Math.acos(lab.clamp(horizon[1], -1, 1)), n));
                }
                out[y * W + x] = lab.clamp(sum / slices, 0, 1);
            }
        }
        return out;
    }

    // A 5 x 5 box with half weights at its rim, so each of the 16 phases counts the same; a pixel off the surface's own
    // plane does not count.
    function blurred(source, r) {
        const out = new Float32Array(W * H);
        const tolerance = 0.1 * r + 0.012;
        for (let y = 0; y < H; y++) {
            for (let x = 0; x < W; x++) {
                const p = pointAt(x, y);
                const i = (y * W + x) * 3;
                let sum = 0;
                let weights = 0;
                for (let dy = -2; dy <= 2; dy++) {
                    for (let dx = -2; dx <= 2; dx++) {
                        const qx = lab.clamp(x + dx, 0, W - 1);
                        const qy = lab.clamp(y + dy, 0, H - 1);
                        const q = pointAt(qx, qy);
                        const off = Math.abs(normal[i] * (q[0] - p[0]) + normal[i + 1] * (q[1] - p[1]) + normal[i + 2] * (q[2] - p[2]));
                        const weight = (Math.abs(dx) === 2 ? 0.5 : 1) * (Math.abs(dy) === 2 ? 0.5 : 1) * lab.clamp(1 - off / tolerance, 0, 1);
                        sum += source[qy * W + qx] * weight;
                        weights += weight;
                    }
                }
                out[y * W + x] = sum / weights;
            }
        }
        return out;
    }

    const references = {};              // by radius: 12 cuts of 12 steps, blurred
    const small = document.createElement("canvas");
    small.width = W;
    small.height = H;
    lab.draw(function () {
        const r = radius.value;
        const size = work.value.split("x").map(Number);
        references[r] = references[r] || blurred(occlusion(12, 12, r), r);
        let result = occlusion(size[0], size[1], r);
        if (blur.value) result = blurred(result, r);

        const image = ctx.createImageData(W, H);
        let error = 0;
        for (let i = 0; i < W * H; i++) {
            error += Math.abs(result[i] - references[r][i]);
            const gray = 255 * Math.pow(result[i], 1 / 2.2);
            image.data.set(edge[i] ? [70, 130, 210, 255] : [gray, gray, gray, 255], i * 4);
        }
        error = 100 * error / (W * H);
        small.getContext("2d").putImageData(image, 0, 0);
        ctx.imageSmoothingEnabled = false;
        ctx.drawImage(small, 0, 0, W * ZOOM, H * ZOOM);

        let floor = 0;                  // the floor 0.6 m in front of the box
        for (let y = 60; y < 63; y++) for (let x = 88; x < 98; x++) floor += references[r][y * W + x] / 30;
        readsOut.set(`${size[0] * size[1] * 2}${blur.value ? " + 25" : ""}`);
        errorOut.set(`${error.toFixed(1)} %`, error < 2 ? "ok" : "bad");
        floorOut.set(`${(100 * floor).toFixed(0)} %`, floor <= 0.95 ? "bad" : "ok");
        if (floor <= 0.95) note.set("The radius is as large as the scene. The box darkens the floor far in front of it, and the contacts no longer stand out.", "bad");
        else if (error >= 2) note.set("Each pixel looks along its own few cuts, so neighbours disagree: a pattern that repeats every 4 x 4 pixels.", "bad");
        else if (blur.value) note.set("The blur takes the mean of the whole pattern, and stops at edges. 16 directions for the price of a few.", "ok");
        else note.set("Smooth without a blur, for many times the reads.", "ok");
        taskBlur.reach(work.value === "2x4" && blur.value && error < 2);
        taskBrute.reach(!blur.value && error < 2);
        taskRadius.reach(floor <= 0.95);
        lab.probe = { error: error, floor: floor };
    });
});
