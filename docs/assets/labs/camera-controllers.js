// Labs of docs/guides/camera-controllers.html.

// A percentage with enough digits to tell small values apart.
function cameraControllersPercent(v) {
    const p = 100 * v;
    return `${p < 0.1 ? p.toFixed(2) : p.toFixed(1)}%`;
}

// Distance left to the target over half a second, stepped at a chosen frame rate with the two ways to pick t.
RasmLab.register("easing-rate", function (lab) {
    const svg = lab.svg(760, 290, "A plot of the distance left to the target over half a second. Steps with a factor computed from the frame time lie on one curve at every frame rate. Steps with a fixed factor of 0.1 leave the curve when the frame rate changes.");
    const fps = lab.slider({ label: "Frame rate", min: 10, max: 240, step: 2, value: 30, format: function (v) { return `${v} fps`; } });
    const speed = lab.slider({ label: "Easing speed k", min: 1, max: 20, step: 0.5, value: 6, format: function (v) { return v.toFixed(1); } });
    const tOut = lab.readout("t per frame, from the frame time");
    const timeOut = lab.readout("left after 0.5 s, t from the frame time");
    const fixedOut = lab.readout("left after 0.5 s, fixed t = 0.1");
    const note = lab.note();
    const taskRate = lab.task("Keep k at 6.0. Find the frame rate where the fixed factor gives almost the same result.");
    const taskSpeed = lab.task("Set 144 fps. Find the k that a fixed factor of 0.1 really gives there.");

    const X0 = 70;
    const X1 = 730;
    const Y0 = 236;
    const Y1 = 36;
    const SPAN = 0.5;
    function px(time) { return X0 + (X1 - X0) * time / SPAN; }
    function py(left) { return Y0 + (Y1 - Y0) * left; }

    lab.el(svg, "path", { d: `M${X0},${py(0.5)}H${X1}M${px(0.25)},${Y1}V${Y0}`, class: "grid" });
    lab.el(svg, "line", { x1: X0, y1: Y0, x2: X1 + 14, y2: Y0, class: "arrow" });
    lab.el(svg, "line", { x1: X0, y1: Y0, x2: X0, y2: Y1 - 14, class: "arrow" });
    lab.el(svg, "text", { x: X0 - 8, y: py(1) + 4, class: "end small", text: "100%" });
    lab.el(svg, "text", { x: X0 - 8, y: py(0.5) + 4, class: "end small", text: "50%" });
    lab.el(svg, "text", { x: X0 - 8, y: py(0) + 4, class: "end small", text: "0" });
    lab.el(svg, "text", { x: px(0), y: Y0 + 18, class: "mid small", text: "0" });
    lab.el(svg, "text", { x: px(0.25), y: Y0 + 18, class: "mid small", text: "0.25 s" });
    lab.el(svg, "text", { x: px(0.5), y: Y0 + 18, class: "mid small", text: "0.5 s" });
    lab.el(svg, "text", { x: (X0 + X1) / 2, y: Y0 + 40, class: "mid small", text: "time since the target moved" });
    lab.el(svg, "text", { x: X0 + 10, y: Y1 - 14, class: "small", text: "distance left" });
    const curve = lab.el(svg, "polyline", { class: "arrow dashed" });
    const fixedLine = lab.el(svg, "polyline", { class: "arrow bad" });
    const fixedDots = lab.el(svg, "g");
    const timeDots = lab.el(svg, "g");

    lab.draw(function () {
        const k = speed.value;
        const dt = 1 / fps.value;
        const t = 1 - Math.exp(-k * dt);
        const FIXED = 0.1;

        let points = "";
        for (let i = 0; i <= 80; i++) {
            const time = SPAN * i / 80;
            points += `${px(time).toFixed(1)},${py(Math.exp(-k * time)).toFixed(1)} `;
        }
        lab.set(curve, { points: points });

        // step both values frame by frame, as a controller does
        lab.clear(fixedDots);
        lab.clear(timeDots);
        const r = fps.value > 90 ? 2 : 3.5;
        let leftTime = 1;
        let leftFixed = 1;
        let fixedPoints = `${px(0)},${py(1)} `;
        const frames = Math.floor(SPAN * fps.value + 1e-9);
        for (let i = 1; i <= frames; i++) {
            leftTime += (0 - leftTime) * t;
            leftFixed += (0 - leftFixed) * FIXED;
            const x = px(i * dt).toFixed(1);
            fixedPoints += `${x},${py(leftFixed).toFixed(1)} `;
            lab.el(fixedDots, "circle", { cx: x, cy: py(leftFixed).toFixed(1), r: r, class: "bad" });
            lab.el(timeDots, "circle", { cx: x, cy: py(leftTime).toFixed(1), r: r, class: "accent" });
        }
        lab.set(fixedLine, { points: fixedPoints });

        // the values at exactly 0.5 s
        const endTime = Math.exp(-k * SPAN);
        const endFixed = Math.pow(1 - FIXED, SPAN * fps.value);
        const ratio = endFixed / endTime;
        taskRate.reach(k === 6 && Math.abs(ratio - 1) < 0.06);
        taskSpeed.reach(fps.value === 144 && Math.abs(ratio - 1) < 0.1);
        tOut.set(t.toFixed(3));
        timeOut.set(cameraControllersPercent(endTime), "ok");
        fixedOut.set(cameraControllersPercent(endFixed), ratio > 1.25 || ratio < 0.8 ? "bad" : "");
        if (ratio > 1.25) note.set(`At ${fps.value} fps the fixed factor runs too few times: the camera is ${ratio.toFixed(ratio < 10 ? 1 : 0)} times farther from its target than it should be. The steps from the frame time stay on the curve.`, "bad");
        else if (ratio < 0.8) note.set(`At ${fps.value} fps the fixed factor runs too many times: the camera arrives too fast, with ${(1 / ratio).toFixed(1 / ratio < 10 ? 1 : 0)} times less distance left than it should have. The steps from the frame time stay on the curve.`, "bad");
        else note.set(`Here the two agree, but only by chance: at ${fps.value} fps and k = ${k.toFixed(1)} the right factor is ${t.toFixed(3)}, close to 0.1. Change the frame rate and they part again.`, "ok");
    });
});

// An orbit turn, blended two ways: a straight mix of the two positions, and a turn along the arc.
RasmLab.register("orbit-mix", function (lab) {
    const svg = lab.svg(760, 290, "Left: an orbit circle around a center, with the current and the target camera position. A straight mix of the positions cuts through the circle; a blend of the rotation follows the circle. Right: the distance to the center during the blend, for both.");
    const turn = lab.slider({ label: "Turn", min: 10, max: 180, step: 5, value: 120, format: function (v) { return `${v}°`; } });
    const blend = lab.slider({ label: "Blend t", min: 0, max: 1, step: 0.01, value: 0.5, format: function (v) { return v.toFixed(2); } });
    const mixOut = lab.readout("distance to the center, straight mix");
    const arcOut = lab.readout("distance to the center, along the arc");
    const worstOut = lab.readout("closest point of the straight mix");
    const note = lab.note();
    const taskThrough = lab.task("Make the straight mix fly through the center itself.");
    const taskSmall = lab.task("Find the largest turn where the straight mix never gets closer than 95%.");

    const CX = 190;
    const CY = 170;
    const R = 110;
    const X0 = 450;
    const X1 = 730;
    const Y0 = 240;
    const Y1 = 60;
    function at(angle, radius) { return [CX + radius * Math.cos(angle), CY - radius * Math.sin(angle)]; }
    function gx(t) { return X0 + (X1 - X0) * t; }
    function gy(d) { return Y0 + (Y1 - Y0) * d; }

    lab.el(svg, "circle", { cx: CX, cy: CY, r: R, class: "ghost" });
    const chord = lab.el(svg, "line", { class: "arrow bad" });
    const arc = lab.el(svg, "path", { class: "arrow ok thick" });
    const spokeMix = lab.el(svg, "line", { class: "arrow bad dashed" });
    const spokeArc = lab.el(svg, "line", { class: "arrow ok dashed" });
    lab.el(svg, "circle", { cx: CX, cy: CY, r: 4, class: "solid" });
    lab.el(svg, "text", { x: CX, y: CY + 20, class: "mid small", text: "center" });
    const from = lab.el(svg, "circle", { r: 7, class: "cpu" });
    const to = lab.el(svg, "circle", { r: 7, class: "cpu" });
    const fromText = lab.el(svg, "text", { class: "mid small halo", text: "current" });
    const toText = lab.el(svg, "text", { class: "mid small halo", text: "target" });
    const mixDot = lab.el(svg, "circle", { r: 6, class: "bad" });
    const arcDot = lab.el(svg, "circle", { r: 6, class: "ok" });

    lab.el(svg, "path", { d: `M${X0},${gy(0.5)}H${X1}`, class: "grid" });
    lab.el(svg, "line", { x1: X0, y1: Y0, x2: X1 + 12, y2: Y0, class: "arrow" });
    lab.el(svg, "line", { x1: X0, y1: Y0, x2: X0, y2: Y1 - 16, class: "arrow" });
    lab.el(svg, "text", { x: X0 - 8, y: gy(1) + 4, class: "end small", text: "100%" });
    lab.el(svg, "text", { x: X0 - 8, y: gy(0.5) + 4, class: "end small", text: "50%" });
    lab.el(svg, "text", { x: X0 - 8, y: gy(0) + 4, class: "end small", text: "0" });
    lab.el(svg, "text", { x: gx(0), y: Y0 + 18, class: "mid small", text: "t = 0" });
    lab.el(svg, "text", { x: gx(1), y: Y0 + 18, class: "mid small", text: "t = 1" });
    lab.el(svg, "text", { x: X0 + 8, y: Y1 - 22, class: "small", text: "distance to the center, during the blend" });
    lab.el(svg, "line", { x1: gx(0), y1: gy(1), x2: gx(1), y2: gy(1), class: "arrow ok thick" });
    const mixCurve = lab.el(svg, "polyline", { class: "arrow bad" });
    const marker = lab.el(svg, "line", { class: "dashed" });
    const mixMark = lab.el(svg, "circle", { r: 5, class: "bad" });
    const arcMark = lab.el(svg, "circle", { r: 5, class: "ok" });

    lab.draw(function () {
        const angle = turn.value * Math.PI / 180;
        const t = blend.value;
        const a0 = Math.PI / 2 + angle / 2;
        const a1 = Math.PI / 2 - angle / 2;
        const p0 = at(a0, R);
        const p1 = at(a1, R);
        // straight mix of the two positions, and its distance to the center (the orbit distance is 1)
        function mixDistance(s) {
            const x = (1 - s) * Math.cos(a0) + s * Math.cos(a1);
            const y = (1 - s) * Math.sin(a0) + s * Math.sin(a1);
            return Math.hypot(x, y);
        }
        const mixed = [(1 - t) * p0[0] + t * p1[0], (1 - t) * p0[1] + t * p1[1]];
        const onArc = at(a0 + (a1 - a0) * t, R);

        lab.set(from, { cx: p0[0], cy: p0[1] });
        lab.set(to, { cx: p1[0], cy: p1[1] });
        const l0 = at(a0, R + 20);
        const l1 = at(a1, R + 20);
        lab.set(fromText, { x: (l0[0] - 14).toFixed(1), y: (l0[1] + 4).toFixed(1) });
        lab.set(toText, { x: (l1[0] + 12).toFixed(1), y: (l1[1] + 4).toFixed(1) });
        lab.set(chord, { x1: p0[0], y1: p0[1], x2: p1[0], y2: p1[1] });
        lab.set(arc, { d: `M${p0[0].toFixed(1)},${p0[1].toFixed(1)} A${R},${R} 0 0,1 ${onArc[0].toFixed(1)},${onArc[1].toFixed(1)}` });
        lab.set(spokeMix, { x1: CX, y1: CY, x2: mixed[0], y2: mixed[1] });
        lab.set(spokeArc, { x1: CX, y1: CY, x2: onArc[0], y2: onArc[1] });
        lab.set(mixDot, { cx: mixed[0], cy: mixed[1] });
        lab.set(arcDot, { cx: onArc[0], cy: onArc[1] });

        let points = "";
        for (let i = 0; i <= 50; i++) points += `${gx(i / 50).toFixed(1)},${gy(mixDistance(i / 50)).toFixed(1)} `;
        lab.set(mixCurve, { points: points });
        const d = mixDistance(t);
        lab.set(marker, { x1: gx(t), y1: Y0, x2: gx(t), y2: gy(1) });
        lab.set(mixMark, { cx: gx(t), cy: gy(d) });
        lab.set(arcMark, { cx: gx(t), cy: gy(1) });

        const worst = Math.cos(angle / 2);
        taskThrough.reach(d < 0.02);
        taskSmall.reach(turn.value === 35);
        mixOut.set(`${(100 * d).toFixed(0)}%`, d < 0.98 ? "bad" : "");
        arcOut.set("100%", "ok");
        worstOut.set(`${(100 * worst).toFixed(0)}%`, worst < 0.98 ? "bad" : "");
        if (worst < 0.02) note.set("A half turn: the straight mix passes through the center itself. The arc keeps the distance.", "bad");
        else if (d < 0.98) note.set(`The straight mix is at ${(100 * d).toFixed(0)}% of the orbit distance here: the view zooms in, then out again. The arc stays at 100%.`, "bad");
        else if (worst < 0.98) note.set(`At this t the two are close, but halfway the straight mix drops to ${(100 * worst).toFixed(0)}% of the orbit distance.`, "");
        else note.set("For a small turn the two paths are almost the same. The error grows with the angle.", "ok");
    });
});

// An orthographic view of a few shapes on a plane (left) and the plane from above with the view's box (right). The
// wheel scales the box by 0.9 a step; at the pointer, the camera also moves by the pointer's offset times (1 - f), so
// the shape under the pointer stays under it.
RasmLab.register("ortho-zoom", function (lab) {
    const svg = lab.svg(760, 320, "Left: what an orthographic view shows, with the pointer. Right: the plane from above, the view's box before the zoom (dashed) and after (solid), and the point that was under the pointer.");
    const steps = lab.slider({ label: "Wheel steps (forward zooms in)", min: -8, max: 12, step: 1, value: 6, format: function (v) { return String(v); } });
    const atPointer = lab.toggle({ label: "Zoom at the pointer", value: true });
    const zoomOut = lab.readout("box size, times");
    const movedOut = lab.readout("the point under the pointer moved");
    const note = lab.note();
    const taskCentre = lab.task("Turn \"Zoom at the pointer\" off, keep 4 steps or more, and find the one place where the point still moves by less than 5 pixels.");

    const SCREEN = { x: 20, y: 20, w: 440, h: 280 };
    const MAP = { x: 490, y: 20, w: 250, h: 280 };
    const HALF = 10;            // the box's half width before the zoom, in world units
    const SHAPES = [
        { x: -6, y: 3, r: 1.2 }, { x: 4.5, y: 2.5, r: 0.8 }, { x: 2, y: -3.5, r: 1.5 },
        { x: -3, y: -2, r: 0.6 }, { x: 7, y: -4, r: 1.0 }, { x: 0.5, y: 0.8, r: 0.5 },
    ];

    lab.el(svg, "rect", { x: SCREEN.x, y: SCREEN.y, width: SCREEN.w, height: SCREEN.h, rx: 4, class: "zone" });
    lab.el(svg, "rect", { x: MAP.x, y: MAP.y, width: MAP.w, height: MAP.h, rx: 4, class: "paper" });
    lab.el(svg, "text", { x: SCREEN.x + SCREEN.w / 2, y: 316, class: "mid small", text: "the view after the zoom" });
    lab.el(svg, "text", { x: MAP.x + MAP.w / 2, y: 316, class: "mid small", text: "the plane from above" });
    lab.el(lab.el(svg, "clipPath", { id: "ortho-zoom-screen" }), "rect", { x: SCREEN.x, y: SCREEN.y, width: SCREEN.w, height: SCREEN.h });
    const screenShapes = lab.el(svg, "g", { "clip-path": "url(#ortho-zoom-screen)" });
    const mapGroup = lab.el(svg, "g", {});
    const pointer = lab.handle(svg, { x: 339, y: 105, label: "The pointer", minX: SCREEN.x + 8, maxX: SCREEN.x + SCREEN.w - 8, minY: SCREEN.y + 8, maxY: SCREEN.y + SCREEN.h - 8 });

    // World to the map panel: 26 world units across its width.
    function mapX(x) { return MAP.x + MAP.w / 2 + x * MAP.w / 26; }
    function mapY(y) { return MAP.y + MAP.h / 2 - y * MAP.w / 26; }

    lab.draw(function () {
        const aspect = SCREEN.h / SCREEN.w;
        const f = Math.pow(0.9, steps.value);
        // The point under the pointer before the zoom: the camera at 0, 0 and the box HALF wide.
        const before = { x: (pointer.x - SCREEN.x - SCREEN.w / 2) / (SCREEN.w / 2) * HALF, y: -(pointer.y - SCREEN.y - SCREEN.h / 2) / (SCREEN.h / 2) * HALF * aspect };
        const camera = atPointer.value ? { x: before.x * (1 - f), y: before.y * (1 - f) } : { x: 0, y: 0 };
        const half = HALF * f;
        function screenX(x) { return SCREEN.x + SCREEN.w / 2 + (x - camera.x) / half * SCREEN.w / 2; }
        function screenY(y) { return SCREEN.y + SCREEN.h / 2 - (y - camera.y) / (half * aspect) * SCREEN.h / 2; }

        lab.clear(screenShapes);
        SHAPES.forEach(function (s) {
            const x = screenX(s.x);
            const y = screenY(s.y);
            const r = s.r / half * SCREEN.w / 2;
            if (x + r < SCREEN.x || x - r > SCREEN.x + SCREEN.w || y + r < SCREEN.y || y - r > SCREEN.y + SCREEN.h) return;
            lab.el(screenShapes, "circle", { cx: x, cy: y, r: Math.min(r, 400), class: "cpu o-50" });
        });
        const ax = screenX(before.x);
        const ay = screenY(before.y);
        if (ax > SCREEN.x && ax < SCREEN.x + SCREEN.w && ay > SCREEN.y && ay < SCREEN.y + SCREEN.h)
            lab.el(screenShapes, "circle", { cx: ax, cy: ay, r: 5, class: "solid" });

        lab.clear(mapGroup);
        SHAPES.forEach(function (s) { lab.el(mapGroup, "circle", { cx: mapX(s.x), cy: mapY(s.y), r: s.r * MAP.w / 26, class: "cpu o-50" }); });
        lab.el(mapGroup, "rect", { x: mapX(-HALF), y: mapY(HALF * aspect), width: mapX(HALF) - mapX(-HALF), height: mapY(-HALF * aspect) - mapY(HALF * aspect), class: "ghost dashed" });
        lab.el(mapGroup, "rect", { x: mapX(camera.x - half), y: mapY(camera.y + half * aspect), width: mapX(half) - mapX(-half), height: mapY(-half * aspect) - mapY(half * aspect), class: "arrow" });
        lab.el(mapGroup, "circle", { cx: mapX(camera.x), cy: mapY(camera.y), r: 3, class: "cpu" });
        lab.el(mapGroup, "circle", { cx: mapX(before.x), cy: mapY(before.y), r: 4, class: "hot" });

        const moved = Math.hypot(ax - pointer.x, ay - pointer.y);
        taskCentre.reach(!atPointer.value && steps.value >= 4 && moved < 5);
        zoomOut.set(f.toFixed(3));
        movedOut.set(`${moved.toFixed(1)} px`, moved < 0.5 ? "ok" : "bad");
        if (moved < 0.5)
            note.set("The camera moved by the pointer's offset times (1 − f): the point under the pointer is where it was.", "ok");
        else
            note.set("Zoomed at the centre: the box shrank around the camera, and the point that was under the pointer slid toward the edge.", "bad");
    });
});

// The same zoom in a perspective view: the camera and its center come nearer to the point under the pointer by one part.
// Then a drag, which moves the camera by the pointer's way at the distance it takes the point to have.
// Left: the picture. Right: the scene from above, with the camera before (dashed) and after.
RasmLab.register("point-zoom", function (lab) {
    const svg = lab.svg(760, 320, "Left: what a perspective view shows, with the pointer. Right: the scene from above, with the camera before and after the zoom, its center, and the point that was under the pointer.");
    const steps = lab.slider({ label: "Wheel steps (forward zooms in)", min: -6, max: 16, step: 1, value: 6, format: function (v) { return String(v); } });
    const drag = lab.slider({ label: "Then drag to the right, pixels", min: 0, max: 90, step: 10, value: 0, format: function (v) { return String(v); } });
    const asks = lab.toggle({ label: "Ask what is under the pointer", value: true });
    const depthOut = lab.readout("distance used for the point");
    const leftOut = lab.readout("left to what is under the pointer");
    const moveOut = lab.readout("the drag moved it by");
    const note = lab.note();
    const taskStuck = lab.task("Turn the asking off. Zoom in until a drag of 90 pixels moves the ball by less than 15.");
    const taskThrough = lab.task("Still without asking, put the pointer on the nearest ball and zoom until the camera flies through it.");
    const taskGrab = lab.task("Turn the asking on. Zoom in 16 steps, and make a drag of 90 pixels move the ball by 90.");

    const SCREEN = { x: 20, y: 20, w: 440, h: 280 };
    const MAP = { x: 490, y: 20, w: 250, h: 280 };
    const RADIUS = 60;          // the camera's distance to its center, which is at 0, 0, 0
    const LENS = 0.5;           // half the picture's width at a distance of 1
    // x to the right, y up, z toward the camera, which starts at 0, 0, RADIUS and looks along -z.
    const BALLS = [
        { x: -9, y: -3, z: 30, r: 3.5 }, { x: 8, y: 2, z: 2, r: 5 }, { x: -22, y: 9, z: -40, r: 6 }, { x: 30, y: 14, z: -60, r: 6 },
    ];

    lab.el(svg, "rect", { x: SCREEN.x, y: SCREEN.y, width: SCREEN.w, height: SCREEN.h, rx: 4, class: "zone" });
    lab.el(svg, "rect", { x: MAP.x, y: MAP.y, width: MAP.w, height: MAP.h, rx: 4, class: "paper" });
    lab.el(svg, "text", { x: SCREEN.x + SCREEN.w / 2, y: 316, class: "mid small", text: "the view after the zoom" });
    lab.el(svg, "text", { x: MAP.x + MAP.w / 2, y: 316, class: "mid small", text: "the scene from above" });
    lab.el(lab.el(svg, "clipPath", { id: "point-zoom-screen" }), "rect", { x: SCREEN.x, y: SCREEN.y, width: SCREEN.w, height: SCREEN.h });
    lab.el(lab.el(svg, "clipPath", { id: "point-zoom-map" }), "rect", { x: MAP.x, y: MAP.y, width: MAP.w, height: MAP.h });
    const screenShapes = lab.el(svg, "g", { "clip-path": "url(#point-zoom-screen)" });
    const mapGroup = lab.el(svg, "g", { "clip-path": "url(#point-zoom-map)" });
    const pointer = lab.handle(svg, { x: 350, y: 108, label: "The pointer", minX: SCREEN.x + 8, maxX: SCREEN.x + SCREEN.w - 8, minY: SCREEN.y + 8, maxY: SCREEN.y + SCREEN.h - 8 });

    const SCALE = SCREEN.w / 2 / LENS;
    const MAP_SCALE = MAP.h / 190;
    function mapX(x) { return MAP.x + MAP.w / 2 + x * MAP_SCALE; }
    function mapY(z) { return MAP.y + 105 * MAP_SCALE + z * MAP_SCALE; }
    // A world point in the picture of a camera at eye.
    function project(p, eye) {
        const depth = eye.z - p.z;
        return { x: SCREEN.x + SCREEN.w / 2 + (p.x - eye.x) / depth * SCALE, y: SCREEN.y + SCREEN.h / 2 - (p.y - eye.y) / depth * SCALE, depth: depth };
    }

    lab.draw(function () {
        const eye = { x: 0, y: 0, z: RADIUS };
        const f = Math.pow(0.9, steps.value);
        const px = (pointer.x - SCREEN.x - SCREEN.w / 2) / SCALE;
        const py = -(pointer.y - SCREEN.y - SCREEN.h / 2) / SCALE;
        // The pick: the nearest ball the pointer is on, before the zoom.
        let hit = null;
        BALLS.forEach(function (b) {
            const p = project(b, eye);
            if (Math.hypot(p.x - pointer.x, p.y - pointer.y) <= b.r / p.depth * SCALE && (hit === null || p.depth < hit)) hit = p.depth;
        });
        const truth = hit === null ? RADIUS : hit;
        const used = asks.value ? truth : RADIUS;
        const at = { x: px * used, y: py * used, z: eye.z - used };
        const real = { x: px * truth, y: py * truth, z: eye.z - truth };
        const after = { x: at.x + (eye.x - at.x) * f, y: at.y + (eye.y - at.y) * f, z: at.z + (eye.z - at.z) * f };
        const still = project(real, after);
        // The center is straight ahead: as far as before, but at least half and at most twice as far as the point.
        const reach = Math.min(Math.max(RADIUS, 0.5 * used), 2 * used) * f;
        after.x -= drag.value / SCALE * used * f;
        const center = { x: after.x, z: after.z - reach };

        lab.clear(screenShapes);
        BALLS.slice().sort(function (a, b) { return a.z - b.z; }).forEach(function (b) {
            const p = project(b, after);
            if (p.depth < 1) return;
            lab.el(screenShapes, "circle", { cx: p.x, cy: p.y, r: Math.min(b.r / p.depth * SCALE, 600), class: "cpu o-50" });
        });
        const shown = project(real, after);
        const visible = shown.depth > 0;
        if (visible) lab.el(screenShapes, "circle", { cx: shown.x, cy: shown.y, r: 5, class: "solid" });
        // Where the pointer is after the drag.
        if (drag.value > 0) lab.el(screenShapes, "path", { d: `M${pointer.x},${pointer.y}H${pointer.x + drag.value}m-7,-5l7,5l-7,5`, class: "arrow hot" });
        const moved = shown.x - still.x;
        taskStuck.reach(!asks.value && hit !== null && visible && drag.value === 90 && moved < 15);
        taskThrough.reach(!asks.value && hit !== null && !visible);
        taskGrab.reach(asks.value && hit !== null && steps.value === 16 && drag.value === 90 && Math.abs(moved - 90) < 1);

        lab.clear(mapGroup);
        BALLS.forEach(function (b) { lab.el(mapGroup, "circle", { cx: mapX(b.x), cy: mapY(b.z), r: b.r * MAP_SCALE, class: "cpu o-50" }); });
        function drawCamera(c, cls) {
            const far = 34;
            lab.el(mapGroup, "path", { d: `M${mapX(c.x - LENS * far)},${mapY(c.z - far)}L${mapX(c.x)},${mapY(c.z)}L${mapX(c.x + LENS * far)},${mapY(c.z - far)}`, class: cls });
        }
        drawCamera(eye, "ghost dashed");
        drawCamera(after, "arrow");
        lab.el(mapGroup, "line", { x1: mapX(eye.x), y1: mapY(eye.z), x2: mapX(at.x), y2: mapY(at.z), class: "arrow hot dashed" });
        lab.el(mapGroup, "circle", { cx: mapX(center.x), cy: mapY(center.z), r: 3, class: "solid" });
        lab.el(mapGroup, "circle", { cx: mapX(real.x), cy: mapY(real.z), r: 4, class: "hot" });

        depthOut.set(`${used.toFixed(0)} m${asks.value && hit === null ? " (the center's)" : ""}`);
        leftOut.set(visible ? `${shown.depth.toFixed(0)} of ${truth.toFixed(0)} m` : "none: flown through", visible ? undefined : "bad");
        moveOut.set(visible ? `${moved.toFixed(0)} of ${drag.value} pixels` : "-", visible && Math.abs(moved - drag.value) > 1 ? "bad" : undefined);
        if (visible && drag.value > 0 && Math.abs(moved - drag.value) > 1)
            note.set(`The drag moves what is ${(used * f).toFixed(0)} m away with the pointer, as far as the center is. The ball is ${shown.depth.toFixed(0)} m away, so it moves by ${moved.toFixed(0)} pixels, not ${drag.value}.`, "bad");
        else if (visible && drag.value > 0)
            note.set("The ball stays under the pointer: the drag counts at the ball's own distance.", "ok");
        else if (steps.value === 0)
            note.set("No zoom yet. Turn the wheel with the slider.", "ok");
        else if (!visible)
            note.set(`The ball is ${truth.toFixed(0)} m away, but the steps were parts of ${used.toFixed(0)} m, the center's distance: the camera flew through it.`, "bad");
        else if (Math.abs(used - truth) > 0.5 && truth > used)
            note.set(`The ball is ${truth.toFixed(0)} m away, but the steps are parts of ${used.toFixed(0)} m, the center's distance: however long you zoom, ${(truth - used).toFixed(0)} m stay. It keeps its pixel, since the camera moves on the line to it.`, "bad");
        else if (Math.abs(used - truth) > 0.5)
            note.set(`The ball is ${truth.toFixed(0)} m away, but the steps are parts of ${used.toFixed(0)} m, the center's distance: each goes too far, and soon the camera flies through it.`, "bad");
        else if (hit === null)
            note.set("Nothing is under the pointer, so the zoom takes the center's distance. It goes toward the pointer all the same.", "ok");
        else
            note.set("Each step takes a tenth of the way that is left, so it feels the same for a near and a far thing, and never goes through it.", "ok");
    });
});

// How far one small horizontal step of a drag turns the view, as the pointer moves from the view's centre past its
// edge: Shoemake's sphere clamped to the rim, Holroyd's sphere and hyperbola, and a turntable that reads the motion only.
RasmLab.register("orbit-edge", function (lab) {
    const svg = lab.svg(760, 300, "A plot of the turn per drag step against the pointer's x, from the centre past the view's edge, for a clamped sphere, Holroyd's smooth ball and a turntable.");
    const height = lab.slider({ label: "The drag's height y", min: 0, max: 0.9, step: 0.01, value: 0.2, format: function (v) { return v.toFixed(2); } });
    const rimOut = lab.readout("clamped sphere at x = 1.5");
    const smoothOut = lab.readout("smooth ball at x = 1.5");
    const note = lab.note();
    const taskStop = lab.task("Find the height where a drag past the edge turns nothing at all on the clamped sphere.");
    const STEP = 0.02;
    const X0 = 70;
    const X1 = 730;
    const Y0 = 250;
    const Y1 = 30;
    const MAX_X = 2.5;
    const MAX_ANGLE = 2.2;  // degrees per step on the plot's top

    function shoemake(x, y) {
        const d2 = x * x + y * y;
        if (d2 <= 1) return [x, y, Math.sqrt(1 - d2)];
        const d = Math.sqrt(d2);
        return [x / d, y / d, 0];
    }
    function holroyd(x, y) {
        const d2 = x * x + y * y;
        const z = d2 <= 0.5 ? Math.sqrt(1 - d2) : 0.5 / Math.sqrt(d2);
        const n = Math.hypot(x, y, z);
        return [x / n, y / n, z / n];
    }
    function angle(map, x, y) {
        const a = map(x, y);
        const b = map(x + STEP, y);
        const dot = Math.min(1, a[0] * b[0] + a[1] * b[1] + a[2] * b[2]);
        return Math.acos(dot) * 180 / Math.PI;
    }
    function px(x) { return X0 + (X1 - X0) * x / MAX_X; }
    function py(a) { return Y0 + (Y1 - Y0) * Math.min(a, MAX_ANGLE) / MAX_ANGLE; }

    lab.el(svg, "rect", { x: px(1), y: Y1, width: px(MAX_X) - px(1), height: Y0 - Y1, class: "zone" });
    lab.el(svg, "line", { x1: X0, y1: Y0, x2: X1, y2: Y0, class: "arrow" });
    lab.el(svg, "line", { x1: X0, y1: Y0, x2: X0, y2: Y1, class: "arrow" });
    lab.el(svg, "text", { x: px(1) + 8, y: Y1 + 16, class: "small", text: "past the view's edge" });
    lab.el(svg, "text", { x: (X0 + X1) / 2, y: 290, class: "mid small", text: "the pointer's x (NDC: 0 the centre, 1 the edge of the view's smaller side)" });
    lab.el(svg, "text", { x: X0 - 8, y: Y1 + 4, class: "end small", text: `${MAX_ANGLE}°` });
    lab.el(svg, "text", { x: X0 - 8, y: Y0 + 4, class: "end small", text: "0°" });
    const turntable = lab.el(svg, "path", { class: "arrow cpu thick" });
    const rim = lab.el(svg, "path", { class: "arrow bad thick" });
    const smooth = lab.el(svg, "path", { class: "arrow ok thick" });
    lab.el(svg, "text", { x: X1, y: 110, class: "end small t-cpu", text: "turntable: the motion only" });
    lab.el(svg, "text", { x: X1, y: 128, class: "end small t-ok", text: "smooth ball (Holroyd)" });
    lab.el(svg, "text", { x: X1, y: 146, class: "end small t-bad", text: "sphere clamped to its rim (Shoemake)" });

    lab.draw(function () {
        const y = height.value;
        const k = STEP * 90;   // the turntable: 90 degrees per unit
        let a = "";
        let b = "";
        let c = "";
        for (let i = 0; i <= 120; i++) {
            const x = MAX_X * i / 120;
            a += `${i === 0 ? "M" : "L"}${px(x).toFixed(1)},${py(angle(shoemake, x, y)).toFixed(1)} `;
            b += `${i === 0 ? "M" : "L"}${px(x).toFixed(1)},${py(angle(holroyd, x, y)).toFixed(1)} `;
            c += `${i === 0 ? "M" : "L"}${px(x).toFixed(1)},${py(k).toFixed(1)} `;
        }
        lab.set(rim, { d: a });
        lab.set(smooth, { d: b });
        lab.set(turntable, { d: c });
        const rimAt = angle(shoemake, 1.5, y);
        const smoothAt = angle(holroyd, 1.5, y);
        taskStop.reach(rimAt < 0.005);
        rimOut.set(`${rimAt.toFixed(2)}° a step`, rimAt < 0.05 ? "bad" : "");
        smoothOut.set(`${smoothAt.toFixed(2)}° a step`, "ok");
        if (y < 0.05)
            note.set("On the clamped sphere every point past the rim is the same point: the turn stops dead at the edge. The smooth ball slows down but keeps turning; the turntable does not care where the pointer is.", "bad");
        else
            note.set("Past the rim the clamped sphere only slides along its edge, a roll around the view's centre, not the turn the drag asked for. The smooth ball keeps turning the same way.", "bad");
    });
});
