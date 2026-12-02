// Labs of docs/guides/animation-blending.html.

// A two-bone arm plays clip A; at 1.5 s clip B starts with a cross-fade. The weights are the page's fade rule: from
// the current weight to the target over the fade time. The pose mixes the bones' turns as unit complex numbers (a
// 2D rotation is one), weighted and normalized: the same nlerp a quaternion blend uses.
RasmLab.register("cross-fade", function (lab) {
    const svg = lab.svg(760, 330, "Top: the weights of two clips over 4 seconds; clip A fades out and clip B fades in from 1.5 seconds. Bottom: a two-bone arm in clip A's pose (faint), clip B's pose (faint) and the blended pose at the chosen time.");
    const clock = lab.slider({ label: "Clock", min: 0, max: 4, step: 0.02, value: 1.8, format: function (v) { return `${v.toFixed(2)} s`; } });
    const fade = lab.slider({ label: "Fade time", min: 0, max: 2, step: 0.05, value: 0.6, format: function (v) { return `${v.toFixed(2)} s`; } });
    const aOut = lab.readout("weight A");
    const bOut = lab.readout("weight B");
    const note = lab.note();

    const START = 1.5;
    const X0 = 60;
    const X1 = 720;
    const Y0 = 130;
    const Y1 = 40;
    const toX = function (t) { return X0 + (t / 4) * (X1 - X0); };
    const toY = function (w) { return Y0 - w * (Y0 - Y1); };

    lab.el(svg, "text", { x: 20, y: 22, class: "title", text: "Weights over the clock" });
    lab.el(svg, "line", { x1: X0, y1: Y0, x2: X1 + 16, y2: Y0, class: "arrow", "marker-end": "url(#ah)" });
    lab.el(svg, "text", { x: X1 + 4, y: Y0 + 18, class: "small", text: "clock" });
    lab.el(svg, "text", { x: X0 - 8, y: Y1 + 4, class: "end small", text: "1" });
    lab.el(svg, "text", { x: X0 - 8, y: Y0 + 4, class: "end small", text: "0" });
    const curveA = lab.el(svg, "path", { class: "arrow cpu thick" });
    const curveB = lab.el(svg, "path", { class: "arrow gpu thick" });
    lab.el(svg, "text", { x: toX(0.3), y: Y1 - 6, class: "small t-cpu", text: "A" });
    lab.el(svg, "text", { x: toX(3.7), y: Y1 - 6, class: "small t-gpu", text: "B" });
    const marker = lab.el(svg, "line", { y1: Y1 - 10, y2: Y0, class: "arrow hot dashed" });

    const BASE_X = 380;
    const BASE_Y = 300;
    const LENGTH = 70;
    lab.el(svg, "line", { x1: BASE_X - 90, y1: BASE_Y, x2: BASE_X + 90, y2: BASE_Y, class: "surface" });
    const ghostA = lab.el(svg, "path", { class: "arrow cpu thick o-25" });
    const ghostB = lab.el(svg, "path", { class: "arrow gpu thick o-25" });
    const arm = lab.el(svg, "path", { class: "arrow hot thick" });
    const joints = lab.el(svg, "g", {});

    // The clips' bone angles (degrees, from straight up), each looping on its own.
    function clipA(t) { return [-20 + 25 * Math.sin(2 * Math.PI * t / 1.2), 30 + 30 * Math.sin(2 * Math.PI * t / 1.2 + 1)]; }
    function clipB(t) { return [60 + 15 * Math.sin(2 * Math.PI * t / 0.8), 80 + 20 * Math.sin(2 * Math.PI * t / 0.8)]; }
    function fadeWeight(from, to, start, end, t) {
        if (t >= end) return to;
        if (t <= start) return from;
        return from + (to - from) * ((t - start) / (end - start));
    }
    function weights(t, f) {
        return [fadeWeight(1, 0, START, START + f, t), t < START ? 0 : fadeWeight(f > 0 ? 0 : 1, 1, START, START + f, t)];
    }
    // nlerp of 2D rotations: a weighted sum of unit vectors, normalized.
    function mix(angles, ws) {
        let x = 0;
        let y = 0;
        angles.forEach(function (a, k) { x += ws[k] * Math.cos(a * Math.PI / 180); y += ws[k] * Math.sin(a * Math.PI / 180); });
        return Math.atan2(y, x) * 180 / Math.PI;
    }
    function armPath(shoulder, elbow) {
        const a = shoulder * Math.PI / 180;
        const b = (shoulder + elbow) * Math.PI / 180;
        const x1 = BASE_X + LENGTH * Math.sin(a);
        const y1 = BASE_Y - LENGTH * Math.cos(a);
        const x2 = x1 + LENGTH * Math.sin(b);
        const y2 = y1 - LENGTH * Math.cos(b);
        return { d: `M${BASE_X},${BASE_Y} L${x1.toFixed(1)},${y1.toFixed(1)} L${x2.toFixed(1)},${y2.toFixed(1)}`, points: [[BASE_X, BASE_Y], [x1, y1], [x2, y2]] };
    }

    lab.draw(function () {
        const t = clock.value;
        const f = fade.value;
        let dA = "";
        let dB = "";
        for (let i = 0; i <= 200; i++) {
            const s = (i / 200) * 4;
            const w = weights(s, f);
            dA += `${i === 0 ? "M" : "L"}${toX(s).toFixed(1)},${toY(w[0]).toFixed(1)}`;
            dB += `${i === 0 ? "M" : "L"}${toX(s).toFixed(1)},${toY(w[1]).toFixed(1)}`;
        }
        lab.set(curveA, { d: dA });
        lab.set(curveB, { d: dB });
        lab.set(marker, { x1: toX(t), x2: toX(t) });

        const w = weights(t, f);
        const a = clipA(t);
        const b = clipB(t);
        lab.set(ghostA, { d: armPath(a[0], a[1]).d });
        lab.set(ghostB, { d: armPath(b[0], b[1]).d });
        const shoulder = mix([a[0], b[0]], w);
        const elbow = mix([a[1], b[1]], w);
        const blended = armPath(shoulder, elbow);
        lab.set(arm, { d: blended.d });
        lab.clear(joints);
        blended.points.forEach(function (p) { lab.el(joints, "circle", { cx: p[0], cy: p[1], r: 5, class: "solid" }); });

        aOut.set(w[0].toFixed(2), "cpu");
        bOut.set(w[1].toFixed(2), "gpu");
        if (f === 0 && Math.abs(t - START) < 0.05)
            note.set("Fade time 0 is a cut: the pose jumps from A to B in one frame.", "bad");
        else if (t < START)
            note.set("Only clip A plays. Move the clock past 1.5 s, where clip B starts.", "ok");
        else if (t < START + f)
            note.set(`Mid-fade: A ${(100 * w[0]).toFixed(0)} % and B ${(100 * w[1]).toFixed(0)} %. The sum stays 1, so the arm never sags toward the rest pose.`, "ok");
        else
            note.set("The fade is over: B alone, and A's track can go.", "ok");
    });
});

// A side view of a small skeleton. The base layer holds a walking pose; an upper layer holds a lean-and-look pose.
// The upper layer covers the nodes under its mask node (the node and every node below it, found by walking up the
// parents, as the real rule does) by its weight: override mixes toward its pose, additive adds its change from its
// first key.
RasmLab.register("layer-stack", function (lab) {
    const svg = lab.svg(760, 330, "A stick figure seen from the side: hips, spine, neck, head, an arm on the spine and a leg on the hips. A faint figure shows the base layer's pose; the solid figure shows the result after the upper layer. Joints the upper layer's mask holds are highlighted.");
    const mask = lab.choice({ label: "Mask node", options: ["none", "spine", "neck"], value: "spine" });
    const weight = lab.slider({ label: "Layer weight", min: 0, max: 1, step: 0.05, value: 1, format: function (v) { return v.toFixed(2); } });
    const blend = lab.choice({ label: "Blend", options: ["override", "additive"], value: "override" });
    const movedOut = lab.readout("nodes the layer moves");
    const note = lab.note();

    // name, parent, bone length, base angle, the upper layer's angle now, the upper layer's angle at its first key
    const NODES = [
        { name: "hips", parent: -1, length: 0, base: 0, upper: 0, first: 0 },
        { name: "spine", parent: 0, length: 70, base: 8, upper: 30, first: 5 },
        { name: "neck", parent: 1, length: 30, base: 0, upper: 25, first: 0 },
        { name: "head", parent: 2, length: 26, base: -5, upper: 20, first: -5 },
        { name: "upper arm", parent: 1, length: 50, base: 160, upper: 100, first: 170 },
        { name: "forearm", parent: 4, length: 45, base: 30, upper: -60, first: 20 },
        { name: "thigh", parent: 0, length: 60, base: 200, upper: 180, first: 180 },
        { name: "shin", parent: 6, length: 55, base: -30, upper: 0, first: 0 },
    ];
    const MASKS = { none: -1, spine: 1, neck: 2 };
    lab.el(svg, "text", { x: 20, y: 22, class: "title", text: "A base walk with an upper layer on top" });
    lab.el(svg, "line", { x1: 200, y1: 318, x2: 560, y2: 318, class: "surface" });
    const ghost = lab.el(svg, "g", {});
    const figure = lab.el(svg, "g", {});
    const labels = lab.el(svg, "g", {});

    function inMask(node, maskNode) {
        if (maskNode < 0) return true;
        for (let n = node; n >= 0; n = NODES[n].parent)
            if (n === maskNode) return true;
        return false;
    }
    function pose(angles) {
        const points = [];
        const worlds = [];
        NODES.forEach(function (node, k) {
            if (node.parent < 0) {
                points.push([380, 200]);
                worlds.push(angles[k]);
                return;
            }
            const world = worlds[node.parent] + angles[k];
            const start = points[node.parent];
            const a = world * Math.PI / 180;
            points.push([start[0] + node.length * Math.sin(a), start[1] - node.length * Math.cos(a)]);
            worlds.push(world);
        });
        return points;
    }
    function drawFigure(group, points, cls, highlight) {
        lab.clear(group);
        NODES.forEach(function (node, k) {
            if (node.parent < 0) return;
            const p = points[node.parent];
            const q = points[k];
            lab.el(group, "line", { x1: p[0], y1: p[1], x2: q[0], y2: q[1], class: cls });
        });
        NODES.forEach(function (node, k) {
            lab.el(group, "circle", { cx: points[k][0], cy: points[k][1], r: k === 3 ? 10 : 5, class: highlight && highlight[k] ? "hot" : "solid" });
        });
    }

    lab.draw(function () {
        const maskNode = MASKS[mask.value];
        const w = weight.value;
        const base = NODES.map(function (n) { return n.base; });
        const held = NODES.map(function (n, k) { return inMask(k, maskNode); });
        const result = NODES.map(function (n, k) {
            if (!held[k] || w <= 0) return n.base;
            if (blend.value === "additive") return n.base + w * (n.upper - n.first);
            return n.base + (n.upper - n.base) * w;
        });
        drawFigure(ghost, pose(base), "arrow thick o-25", null);
        const points = pose(result);
        drawFigure(figure, points, "arrow thick", held);
        lab.clear(labels);
        lab.el(labels, "text", { x: points[3][0] + 14, y: points[3][1] - 8, class: "small", text: "head" });
        lab.el(labels, "text", { x: points[1][0] + 10, y: points[1][1] + 4, class: "small", text: "spine" });
        const moved = held.filter(function (h) { return h; }).length;
        movedOut.set(`${moved} of ${NODES.length}`, maskNode < 0 ? "bad" : "ok");
        if (w <= 0)
            note.set("Weight 0: the layer covers nothing, the base pose shows.", "ok");
        else if (maskNode < 0 && blend.value === "override")
            note.set("No mask: the override layer takes the legs too, and the walk is gone.", "bad");
        else if (blend.value === "additive")
            note.set("Additive: each held node turns by the layer's change from its first key, on top of the walk.", "ok");
        else
            note.set(`The layer holds the ${mask.value} and every node below it; the legs keep walking.`, "ok");
    });
});

// One clip of 1 s with two events, played at speed 1 from clock 0. A clock step [from, to) fires every event whose
// position e + k · period lies in the step (a ping-pong also passes 2d − e), the half-open rule of the page.
RasmLab.register("event-sweep", function (lab) {
    const svg = lab.svg(760, 300, "A graph of the clip time over the clock from 0 to 6 seconds, for the chosen loop mode. Two horizontal lines mark the events at 0.25 and 0.75 seconds. The chosen clock step is a shaded band; the points where the clip time crosses an event line inside the band are the events that fire.");
    const mode = lab.choice({ label: "Loop", options: ["REPEAT", "CLAMP", "ONCE", "PING_PONG"], value: "REPEAT" });
    const from = lab.slider({ label: "Step from", min: 0, max: 5, step: 0.05, value: 0.6, format: function (v) { return `${v.toFixed(2)} s`; } });
    const size = lab.slider({ label: "Step length", min: 0.02, max: 3, step: 0.02, value: 0.5, format: function (v) { return `${v.toFixed(2)} s`; } });
    const hitsOut = lab.readout("events fired");
    const note = lab.note();

    const D = 1.0;
    const EVENTS = [{ time: 0.25, name: "left" }, { time: 0.75, name: "right" }];
    const X0 = 60;
    const X1 = 720;
    const Y0 = 250;
    const Y1 = 60;
    const toX = function (t) { return X0 + (t / 6) * (X1 - X0); };
    const toY = function (c) { return Y0 - (c / D) * (Y0 - Y1); };

    lab.el(svg, "text", { x: 20, y: 22, class: "title", text: "Clip time over the clock, and one clock step" });
    const band = lab.el(svg, "rect", { y: Y1 - 14, height: Y0 - Y1 + 14, class: "zone" });
    lab.el(svg, "line", { x1: X0, y1: Y0, x2: X1 + 16, y2: Y0, class: "arrow", "marker-end": "url(#ah)" });
    lab.el(svg, "line", { x1: X0, y1: Y0, x2: X0, y2: Y1 - 20, class: "arrow", "marker-end": "url(#ah)" });
    lab.el(svg, "text", { x: X1 + 16, y: Y0 + 32, class: "end small", text: "clock" });
    lab.el(svg, "text", { x: X0 + 10, y: Y1 - 14, class: "small", text: "clip time" });
    for (let s = 0; s <= 6; s++)
        lab.el(svg, "text", { x: toX(s), y: Y0 + 16, class: "mid small", text: `${s} s` });
    EVENTS.forEach(function (e) {
        lab.el(svg, "line", { x1: X0, y1: toY(e.time), x2: X1, y2: toY(e.time), class: "arrow mem dashed" });
        lab.el(svg, "text", { x: X0 - 8, y: toY(e.time) + 4, class: "end small t-mem", text: e.name });
    });
    const curve = lab.el(svg, "path", { class: "arrow gpu thick" });
    const dots = lab.el(svg, "g", {});

    function clipTime(clock, how) {
        const p = clock;
        if (how === "REPEAT") return p - Math.floor(p / D) * D;
        if (how === "PING_PONG") {
            const m = p - Math.floor(p / (2 * D)) * 2 * D;
            return m <= D ? m : 2 * D - m;
        }
        return Math.min(Math.max(p, 0), D);
    }
    // A ONCE clip ends at its end (no fade here): its weight is 0 from then on, so it fires nothing.
    function weight(clock, how) { return how === "ONCE" && clock >= D ? 0 : 1; }
    function sweep(a, b, how) {
        const hits = [];
        const period = how === "REPEAT" ? D : (how === "PING_PONG" ? 2 * D : 0);
        EVENTS.forEach(function (e) {
            const bases = [e.time];
            if (how === "PING_PONG" && e.time > 0 && e.time < D) bases.push(2 * D - e.time);
            bases.forEach(function (base) {
                if (period <= 0) {
                    if (base >= a && base < b && weight(base, how) > 0) hits.push({ clock: base, event: e });
                    return;
                }
                for (let k = Math.ceil((a - base) / period); base + k * period < b; k++) {
                    const c = base + k * period;
                    if (c >= a && weight(c, how) > 0) hits.push({ clock: c, event: e });
                }
            });
        });
        hits.sort(function (x, y) { return x.clock - y.clock; });
        return hits;
    }

    lab.draw(function () {
        const how = mode.value;
        const a = from.value;
        const b = Math.min(6, a + size.value);
        let d = "";
        for (let i = 0; i <= 600; i++) {
            const t = (i / 600) * 6;
            d += `${i === 0 ? "M" : "L"}${toX(t).toFixed(1)},${toY(clipTime(t, how)).toFixed(1)}`;
        }
        lab.set(curve, { d: d });
        lab.set(band, { x: toX(a), width: Math.max(1, toX(b) - toX(a)) });
        const hits = sweep(a, b, how);
        lab.clear(dots);
        hits.forEach(function (h) {
            lab.el(dots, "circle", { cx: toX(h.clock), cy: toY(clipTime(h.clock, how)), r: 6, class: "hot" });
        });
        hitsOut.set(String(hits.length), hits.length > 0 ? "hot" : "gpu");
        if (hits.length === 0)
            note.set(how === "ONCE" && a >= D ? "The ONCE clip ended at 1 s: it fires nothing after its end." :
                (how === "CLAMP" && a >= D ? "The clamped clip holds its last pose: it never passes an event again." : "No event lies in this step. It may fire in the next one."), "ok");
        else
            note.set(`${hits.map(function (h) { return `${h.event.name} at ${h.clock.toFixed(2)} s`; }).join(", ")}. Each fires once: an event exactly at the step's end belongs to the next step.`, "ok");
    });
});
