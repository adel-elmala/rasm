// Labs of docs/guides/cascaded-shadows.html.

// A top view of a camera's frustum, cut into cascades by the split rule, with the sphere and the square box that
// each cascade fits around its slice. The camera has a 45° vertical field of view, a 16:9 image and a near plane at
// 0.1; every map has 2048 texels per side. The page's worked example uses the start values.
RasmLab.register("csm-splits", function (lab) {
    const svg = lab.svg(760, 430, "A top view of a camera's view frustum, cut into slices by the split rule. Each slice has a dashed sphere around it and a square shadow map box. The split depths are written under the frustum.");
    const count = lab.choice({ label: "Cascades", options: ["1", "2", "3", "4"], value: "4" });
    const lambda = lab.slider({ label: "Split mix (lambda)", min: 0, max: 1, step: 0.05, value: 0.7, format: function (v) { return v.toFixed(2); } });
    const distance = lab.slider({ label: "Shadow distance", min: 20, max: 200, step: 5, value: 60 });
    const nearOut = lab.readout("cascade 0: one texel");
    const farOut = lab.readout("last cascade: one texel");
    const gainOut = lab.readout("near texels vs one map");
    const note = lab.note();
    const taskTwo = lab.task("With only 2 cascades, make cascade 0's texels 10 times smaller than one map's. It must still end 2 units or more from the camera.");
    const taskFar = lab.task("Reach 200 units with texels under 0.5 cm in cascade 0, which ends 3 units or more from the camera.");
    const taskWaste = lab.task("Waste a cascade: let cascade 0 end less than 1 unit from the camera.");

    const NEAR = 0.1;
    const MAP = 2048;
    const TAN_Y = Math.tan(22.5 * Math.PI / 180);
    const TAN_X = TAN_Y * 16 / 9;
    const HALF_DIAGONAL = Math.sqrt(TAN_X * TAN_X + TAN_Y * TAN_Y);
    const ORIGIN = { x: 50, y: 190 };

    // The split rule: a mix of logarithmic and even, the last split at the distance.
    function splits(n, mix, far) {
        const out = [];
        for (let i = 1; i <= n; i++) {
            const t = i / n;
            out.push(mix * NEAR * Math.pow(far / NEAR, t) + (1 - mix) * (NEAR + (far - NEAR) * t));
        }
        out[n - 1] = far;
        return out;
    }

    // The smallest sphere centred on the view axis around the slice from zn to zf: the depth on the axis as far
    // from the near corners as from the far ones, kept inside the slice.
    function sphere(zn, zf) {
        const rn = zn * HALF_DIAGONAL;
        const rf = zf * HALF_DIAGONAL;
        const c = lab.clamp((zf * zf + rf * rf - zn * zn - rn * rn) / (2 * (zf - zn)), zn, zf);
        const r = Math.max(Math.hypot(c - zn, rn), Math.hypot(zf - c, rf));
        return { c: c, r: r };
    }

    function centimeters(r) {
        const cm = 2 * r / MAP * 100;
        return cm < 10 ? `${cm.toFixed(2)} cm` : `${cm.toFixed(1)} cm`;
    }

    // The far boxes are taller than the picture: they are cut at its top and bottom.
    const clip = lab.el(lab.el(svg, "defs"), "clipPath", { id: "csm-splits-clip" });
    lab.el(clip, "rect", { x: 0, y: 6, width: 760, height: 364 });
    const view = lab.el(svg, "g", { "clip-path": "url(#csm-splits-clip)" });
    const slices = lab.el(view, "g");
    const frustum = lab.el(view, "polygon", { class: "cpu o-50" });
    const boxes = lab.el(view, "g");
    const lines = lab.el(view, "g");
    const labels = lab.el(svg, "g");
    lab.el(svg, "circle", { cx: ORIGIN.x, cy: ORIGIN.y, r: 6, class: "solid" });
    lab.el(svg, "text", { x: 42, y: ORIGIN.y + 4, class: "end small", text: "camera" });
    lab.el(svg, "line", { x1: 0, y1: 370, x2: 760, y2: 370, class: "grid" });
    lab.el(svg, "text", { x: 20, y: 424, class: "small t-faint", text: "split depths in world units · dashed circle: each cascade's sphere · square: its shadow map box" });

    lab.draw(function () {
        const n = parseInt(count.value, 10);
        const far = distance.value;
        const s = splits(n, lambda.value, far);
        const fits = [];
        for (let i = 0; i < n; i++) fits.push(sphere(i === 0 ? NEAR : s[i - 1], s[i]));
        const last = fits[n - 1];
        const scale = Math.min(690 / (last.c + last.r), 320 / last.r);
        function x(z) { return ORIGIN.x + z * scale; }
        function y(v) { return ORIGIN.y - v * scale; }

        lab.set(frustum, { points: `${x(NEAR)},${y(NEAR * TAN_X)} ${x(far)},${y(far * TAN_X)} ${x(far)},${y(-far * TAN_X)} ${x(NEAR)},${y(-NEAR * TAN_X)}` });

        lab.clear(slices);
        lab.clear(boxes);
        lab.clear(lines);
        lab.clear(labels);
        let labelX = 0;
        for (let i = 0; i < n; i++) {
            const zn = i === 0 ? NEAR : s[i - 1];
            const zf = s[i];
            if (i % 2 === 1) {
                lab.el(slices, "polygon", { class: "zone", points: `${x(zn)},${y(zn * TAN_X)} ${x(zf)},${y(zf * TAN_X)} ${x(zf)},${y(-zf * TAN_X)} ${x(zn)},${y(-zn * TAN_X)}` });
            }
            const f = fits[i];
            lab.el(boxes, "circle", { cx: x(f.c), cy: ORIGIN.y, r: f.r * scale, class: "ghost" });
            lab.el(boxes, "rect", { x: x(f.c - f.r), y: y(f.r), width: 2 * f.r * scale, height: 2 * f.r * scale, class: "hot" });
            lab.el(lines, "line", { x1: x(zf), y1: y(zf * TAN_X), x2: x(zf), y2: 370, class: "dashed" });
            // Labels under the picture, pushed apart when splits are close together.
            labelX = Math.max(x(zf), labelX + 58);
            lab.el(labels, "text", { x: labelX, y: 392, class: "mid small mono", text: zf < 10 ? zf.toFixed(2) : zf.toFixed(1) });
            lab.el(labels, "text", { x: labelX, y: 408, class: "mid small t-hot", text: `cascade ${i}` });
        }

        const one = sphere(NEAR, far);
        const gain = one.r / fits[0].r;
        nearOut.set(centimeters(fits[0].r), n > 1 ? "ok" : "bad");
        farOut.set(centimeters(last.r));
        gainOut.set(`× ${gain.toFixed(1)}`, gain >= 4 ? "ok" : "bad");
        if (n === 1) note.set(`One map: each texel is ${centimeters(one.r)} wide, next to the camera and at ${far} units alike. Near shadows are blurry. Add cascades.`, "bad");
        else if (s[0] < 2) note.set(`Almost logarithmic: cascade 0 ends ${s[0].toFixed(2)} units from the camera, where there is little to see. Most near shadows fall in cascade 1. Lower lambda.`, "bad");
        else if (gain < 4) note.set(`Almost even: cascade 0 already reaches ${s[0].toFixed(1)} units, so its texels are only ${gain.toFixed(1)} times smaller than one map's. Raise lambda.`, "bad");
        else note.set(`Cascade 0 ends at ${s[0].toFixed(1)} units, and its texels are ${gain.toFixed(1)} times smaller than one map's. The last cascade still reaches ${far} units.`, "ok");

        taskTwo.reach(n === 2 && gain >= 10 && s[0] >= 2);
        taskFar.reach(far === 200 && 200 * fits[0].r / MAP < 0.5 && s[0] >= 3);
        taskWaste.reach(n > 1 && s[0] < 1);
    });
});

// One cascade from above, with the sun straight overhead, so the map's texels lie flat on the ground. The camera moves
// and turns; the crate does not. The map is rasterized for real: a texel is dark when its centre is in the crate's
// shadow. The right picture is a piece of the world, so what changes there is what the viewer sees as crawling.
RasmLab.register("csm-snap", function (lab) {
    const svg = lab.svg(760, 330, "Left: from above, a slice of the camera's view, the box of its shadow map with 24 by 24 texels, and a crate. Right: the crate's shadow as the map has it, with the parts that changed since the start in red.");
    const box = lab.choice({ label: "Box", options: [{ value: "tight", label: "tight" }, { value: "tight snap", label: "tight, whole texels" }, { value: "sphere", label: "sphere" }, { value: "sphere snap", label: "sphere, whole texels" }], value: "tight" });
    const move = lab.slider({ label: "Camera moves", min: 0, max: 2, step: 0.05, value: 0.5, format: function (v) { return v.toFixed(2); } });
    const turn = lab.slider({ label: "Camera turns", min: 0, max: 20, step: 1, value: 0, format: function (v) { return `${v}°`; } });
    const texelOut = lab.readout("one texel, width × height in units");
    const gridOut = lab.readout("grid moved, in parts of a texel");
    const changedOut = lab.readout("of the shadow changed since the start");
    const note = lab.note();
    const taskTurn = lab.task("Use a box that moves in whole texels, do not move the camera, and still make the shadow change.");
    const taskStill = lab.task("Move the camera by 1.5 or more and turn it by 15° or more, with no change at all.");

    const TEXELS = 24;
    const SLICE = [[3, 1.5], [8, 4], [8, -4], [3, -1.5]];   // ahead, to the left
    const CENTER = 1.25 * (3 + 8) / 2;                      // as far from the near corners as from the far ones
    const RADIUS = Math.hypot(8 - CENTER, 4);
    const CRATE = { x: 7, y: 0.05, half: 0.7, turn: 0.45 };
    const WINDOW = { x: 7, y: 0.05, half: 1.3 };
    const CELLS = 120;                                      // samples of the right picture, per side
    const SCALE = 24;
    const ZOOM = 282 / (2 * WINDOW.half);
    function lx(x) { return 34 + x * SCALE; }
    function ly(y) { return 190 - y * SCALE; }
    function rx(x) { return 440 + (x - WINDOW.x + WINDOW.half) * ZOOM; }
    function ry(y) { return 30 + (WINDOW.y + WINDOW.half - y) * ZOOM; }

    function inCrate(x, y) {
        const dx = x - CRATE.x;
        const dy = y - CRATE.y;
        const c = Math.cos(CRATE.turn);
        const s = Math.sin(CRATE.turn);
        return Math.abs(dx * c + dy * s) < CRATE.half && Math.abs(dy * c - dx * s) < CRATE.half;
    }
    function slicePoints(x, angle) {
        const c = Math.cos(angle);
        const s = Math.sin(angle);
        return SLICE.map(function (p) { return [x + p[0] * c - p[1] * s, p[0] * s + p[1] * c]; });
    }
    // The map's box: its lower left corner and its size. Snapping rounds the corner to whole texels of the world.
    function fit(kind, x, angle) {
        const b = {};
        if (kind.startsWith("sphere")) {
            b.w = b.h = 2 * RADIUS;
            b.x = x + CENTER * Math.cos(angle) - RADIUS;
            b.y = CENTER * Math.sin(angle) - RADIUS;
        } else {
            const p = slicePoints(x, angle);
            const xs = p.map(function (q) { return q[0]; });
            const ys = p.map(function (q) { return q[1]; });
            b.x = Math.min(...xs);
            b.y = Math.min(...ys);
            b.w = Math.max(...xs) - b.x;
            b.h = Math.max(...ys) - b.y;
        }
        b.tx = b.w / TEXELS;
        b.ty = b.h / TEXELS;
        if (kind.endsWith("snap")) {
            b.x = Math.floor(b.x / b.tx + 1e-9) * b.tx;
            b.y = Math.floor(b.y / b.ty + 1e-9) * b.ty;
        }
        return b;
    }
    function isDark(b, x, y) {
        const i = Math.floor((x - b.x) / b.tx);
        const j = Math.floor((y - b.y) / b.ty);
        return inCrate(b.x + (i + 0.5) * b.tx, b.y + (j + 0.5) * b.ty);
    }
    function outline(fx, fy) {
        const c = Math.cos(CRATE.turn) * CRATE.half;
        const s = Math.sin(CRATE.turn) * CRATE.half;
        return [[c - s, s + c], [-c - s, -s + c], [-c + s, -s - c], [c + s, s - c]].map(function (p) { return `${fx(CRATE.x + p[0]).toFixed(1)},${fy(CRATE.y + p[1]).toFixed(1)}`; }).join(" ");
    }

    lab.el(svg, "text", { x: 20, y: 18, class: "title", text: "From above" });
    lab.el(svg, "text", { x: 440, y: 18, class: "title", text: "The crate's shadow in the map" });
    const clip = lab.el(lab.el(svg, "defs"), "clipPath", { id: "csm-snap-clip" });
    lab.el(clip, "rect", { x: 440, y: 30, width: 282, height: 282 });
    const slice = lab.el(svg, "polygon", { class: "cpu o-50" });
    const sphere = lab.el(svg, "circle", { class: "ghost" });
    const grid = lab.el(svg, "path", { class: "grid" });
    const frame = lab.el(svg, "rect", { class: "hot" });
    lab.el(svg, "polygon", { class: "solid", points: outline(lx, ly) });
    const camera = lab.el(svg, "circle", { r: 6, class: "solid" });
    lab.el(svg, "rect", { x: 440, y: 30, width: 282, height: 282, class: "lit" });
    const dark = lab.el(svg, "path", { class: "shade" });
    const changed = lab.el(svg, "path", { class: "t-bad o-75" });
    const zoomGrid = lab.el(svg, "path", { class: "grid", "clip-path": "url(#csm-snap-clip)" });
    lab.el(svg, "polygon", { class: "hot", points: outline(rx, ry) });
    lab.el(svg, "text", { x: 581, y: 326, class: "mid small", text: "orange: the crate's real outline" });

    function gridPath(b, fx, fy) {
        let d = "";
        for (let i = 0; i <= TEXELS; i++) {
            d += `M${fx(b.x + i * b.tx).toFixed(1)},${fy(b.y).toFixed(1)}V${fy(b.y + b.h).toFixed(1)}`;
            d += `M${fx(b.x).toFixed(1)},${fy(b.y + i * b.ty).toFixed(1)}H${fx(b.x + b.w).toFixed(1)}`;
        }
        return d;
    }

    lab.draw(function () {
        const angle = turn.value * Math.PI / 180;
        const b = fit(box.value, move.value, angle);
        const start = fit(box.value, 0, 0);
        const round = box.value.startsWith("sphere");
        lab.set(slice, { points: slicePoints(move.value, angle).map(function (p) { return `${lx(p[0]).toFixed(1)},${ly(p[1]).toFixed(1)}`; }).join(" ") });
        lab.set(sphere, { cx: lx(move.value + CENTER * Math.cos(angle)), cy: ly(CENTER * Math.sin(angle)), r: RADIUS * SCALE, class: round ? "ghost" : "hide" });
        lab.set(frame, { x: lx(b.x), y: ly(b.y + b.h), width: b.w * SCALE, height: b.h * SCALE });
        lab.set(grid, { d: gridPath(b, lx, ly) });
        lab.set(zoomGrid, { d: gridPath(b, rx, ry) });
        lab.set(camera, { cx: lx(move.value), cy: ly(0) });

        // The right picture, sample by sample, in runs along each row.
        const size = 282 / CELLS;
        const paths = { dark: "", changed: "" };
        let before = 0;
        let different = 0;
        for (let j = 0; j < CELLS; j++) {
            const y = WINDOW.y + WINDOW.half - (j + 0.5) * 2 * WINDOW.half / CELLS;
            let run = null;
            for (let i = 0; i <= CELLS; i++) {
                let kind = null;
                if (i < CELLS) {
                    const x = WINDOW.x - WINDOW.half + (i + 0.5) * 2 * WINDOW.half / CELLS;
                    const now = isDark(b, x, y);
                    const then = isDark(start, x, y);
                    before += then ? 1 : 0;
                    different += now !== then ? 1 : 0;
                    kind = now !== then ? "changed" : (now ? "dark" : null);
                }
                if (run && run.kind !== kind) {
                    paths[run.kind] += `M${(440 + run.from * size).toFixed(1)},${(30 + j * size).toFixed(1)}h${((i - run.from) * size).toFixed(1)}v${(size + 0.15).toFixed(2)}h${((run.from - i) * size).toFixed(1)}z`;
                    run = null;
                }
                if (!run && kind) run = { kind: kind, from: i };
            }
        }
        lab.set(dark, { d: paths.dark || "M0,0" });
        lab.set(changed, { d: paths.changed || "M0,0" });

        function part(now, then, texel) {
            const p = (now - then) / texel;
            return Math.abs(p - Math.round(p));
        }
        const sameSize = Math.abs(b.tx - start.tx) + Math.abs(b.ty - start.ty) < 1e-9;
        const shift = Math.max(part(b.x, start.x, b.tx), part(b.y, start.y, b.ty));
        const share = 100 * different / before;
        texelOut.set(`${b.tx.toFixed(2)} × ${b.ty.toFixed(2)}`, sameSize ? "ok" : "bad");
        gridOut.set(sameSize ? shift.toFixed(2) : "other size", sameSize && shift < 1e-6 ? "ok" : "bad");
        changedOut.set(`${share.toFixed(0)} %`, different === 0 ? "ok" : "bad");
        const moved = move.value > 0 || turn.value > 0;
        if (!moved) note.set("This is the start. Move or turn the camera.");
        else if (different === 0 && sameSize && shift < 1e-6) note.set("The grid lies on the same lines of the world as at the start, with the same texel size. Every texel gives the same answer.", "ok");
        else if (!sameSize) note.set("The camera turned, so the tight box has another size, and so has each texel. Whole texels do not help when the texel itself changes.", "bad");
        else if (different === 0) note.set("The grid moved, and by luck no texel's centre crossed the edge. Move a little more.");
        else note.set("The texels keep their size, but the grid has moved by part of a texel. Other centres are in the shadow, so its edge has other stairs.", "bad");

        taskTurn.reach(box.value.endsWith("snap") && move.value === 0 && different > 0);
        taskStill.reach(move.value >= 1.5 && turn.value >= 15 && different === 0);
    });
});

// RASM itself draws a road with these cascades. The texel sizes are those of the spheres above, for the same camera.
RasmLab.register("csm-live", function (lab) {
    const live = lab.live({
        scene: "shadows",
        picture: "shadows.jpg",
        label: "A road with trees, lamps and a railing of thin bars in low sunlight. Their shadows lie across the road.",
        settings: function () {
            return { cascades: Number(count.value), size: Number(size.value), lambda: lambda.value, distance: distance.value, lines: lines.value ? 1 : 0 };
        },
    });
    const count = lab.choice({ label: "Cascades", options: ["1", "2", "3", "4"], value: "4" });
    const size = lab.choice({ label: "Texels per side", options: ["512", "1024", "2048", "4096"], value: "2048" });
    const lambda = lab.slider({ label: "Split mix (lambda)", min: 0, max: 1, step: 0.05, value: 0.7, format: function (v) { return v.toFixed(2); } });
    const distance = lab.slider({ label: "Shadow distance", min: 20, max: 200, step: 5, value: 60, format: function (v) { return `${v} m`; } });
    const lines = lab.toggle({ label: "Show where each cascade ends", value: false });
    const nearOut = lab.readout("one texel, 6 m away");
    const farOut = lab.readout("one texel, at the far end");
    const memoryOut = lab.readout("memory of the maps");
    const note = lab.note();
    const taskFar = lab.task("Trees 100 m away have their full shadow, and a texel 6 m away is still under 1.5 cm.");
    const taskSmall = lab.task("The same with 16 MB.");

    const NEAR = 0.1;
    const HALF_DIAGONAL = Math.tan(22.5 * Math.PI / 180) * Math.hypot(1, 16 / 9);

    // A texel's side in centimeters, of the cascade from zn to zf.
    function texel(zn, zf, texels) {
        const rn = zn * HALF_DIAGONAL;
        const rf = zf * HALF_DIAGONAL;
        const c = lab.clamp((zf * zf + rf * rf - zn * zn - rn * rn) / (2 * (zf - zn)), zn, zf);
        return 200 * Math.max(Math.hypot(c - zn, rn), Math.hypot(zf - c, rf)) / texels;
    }

    lab.draw(function () {
        const n = Number(count.value);
        const far = distance.value;
        const texels = Number(size.value);
        const ends = [NEAR];
        for (let i = 1; i <= n; i++) ends.push(i === n ? far : lambda.value * NEAR * Math.pow(far / NEAR, i / n) + (1 - lambda.value) * (NEAR + (far - NEAR) * i / n));
        const at = ends.findIndex(function (end) { return end >= 6; });
        const near = texel(ends[at - 1], ends[at], texels);
        const last = texel(ends[n - 1], far, texels);
        // The cascades share one map, in cells: one, two side by side, or two by two. Three leave a cell empty.
        const megabytes = (n > 2 ? 4 : n) * texels * texels * 4 / 1048576;
        nearOut.set(`${near.toFixed(near < 2 ? 2 : 1)} cm`, near < 1.5 ? "ok" : near > 3 ? "bad" : "");
        farOut.set(`${last.toFixed(1)} cm`);
        memoryOut.set(`${megabytes} MB`);
        if (near > 3) note.set("The bars of the railing are 3 cm thick. A texel is larger than that, so their shadows melt into one.", "bad");
        else if (far < 40) note.set("The shadows end close by. Watch them appear in front of you.", "bad");
        else note.set(`Cascade ${at - 1} covers the ground 6 m away, where the railing's shadow lies.`, near < 1.5 ? "ok" : "");
        // The last tenth of the distance fades out.
        taskFar.reach(live.frame && 0.9 * far >= 100 && near < 1.5);
        taskSmall.reach(live.frame && 0.9 * far >= 100 && near < 1.5 && megabytes <= 16);
    });
});
