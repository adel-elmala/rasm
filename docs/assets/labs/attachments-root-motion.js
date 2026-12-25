// Labs of docs/guides/attachments-root-motion.html.

// A two-bone arm swings; a sword hangs on its hand. Placed in the same step as the pose, the sword sits in the hand.
// Placed from the pose of the frame before, as a CPU copy of last frame's GPU pose would be, it trails behind by one
// frame's motion, and the gap grows with the speed. 2 px are 1 cm. The page's worked example is the start state.
RasmLab.register("socket", function (lab) {
    const svg = lab.svg(760, 300, "A two-bone arm swings. A sword hangs on its hand: either placed from this frame's pose, where it sits in the hand, or from the frame before, where it trails behind the hand.");
    const clock = lab.slider({ label: "Clock", min: 0, max: 2, step: 1 / 60, value: 0.55, format: function (v) { return `${v.toFixed(2)} s`; } });
    const speed = lab.slider({ label: "Swing speed", min: 0.2, max: 3, step: 0.1, value: 1.5, format: function (v) { return `${v.toFixed(1)}×`; } });
    const late = lab.toggle({ label: "Place it from the frame before", value: false });
    const gapOut = lab.readout("from the hand to the grip");
    const speedOut = lab.readout("speed of the hand over the last frame");
    const note = lab.note();
    const taskGap = lab.task("Make the grip leave the hand by 10 cm or more.");
    const taskStill = lab.task("Keep the sword a frame late and the speed at 1.0× or more. Find a moment when the gap is under 0.5 cm. What does the arm do there?");

    const BASE_X = 380;
    const BASE_Y = 250;
    const LENGTH = 80;
    const SWORD = 90;
    const FRAME = 1 / 60;
    const PX_PER_CM = 2;
    lab.el(svg, "line", { x1: BASE_X - 120, y1: BASE_Y, x2: BASE_X + 120, y2: BASE_Y, class: "surface" });
    const ghost = lab.el(svg, "path", { class: "arrow cpu thick o-25" });
    const arm = lab.el(svg, "path", { class: "arrow cpu thick" });
    const sword = lab.el(svg, "path", { class: "arrow hot thick" });
    const guard = lab.el(svg, "path", { class: "arrow hot" });
    const hand = lab.el(svg, "circle", { r: 5, class: "gpu" });
    lab.el(svg, "text", { x: 20, y: 24, class: "title", text: "world = parent · node · local" });
    const label = lab.el(svg, "text", { x: 20, y: 44, class: "small t-faint" });

    // The arm's pose at a time: the shoulder and elbow angles, from straight up.
    function pose(t, s) {
        const phase = 2 * Math.PI * t * s;
        return [-35 + 40 * Math.sin(phase), 40 + 35 * Math.sin(phase + 0.9)];
    }
    // The hand's world matrix as a 2D frame: its position and its angle.
    function handFrame(angles) {
        const a = angles[0] * Math.PI / 180;
        const b = (angles[0] + angles[1]) * Math.PI / 180;
        const x1 = BASE_X + LENGTH * Math.sin(a);
        const y1 = BASE_Y - LENGTH * Math.cos(a);
        return { elbow: [x1, y1], x: x1 + LENGTH * Math.sin(b), y: y1 - LENGTH * Math.cos(b), angle: b };
    }
    function armPath(frame) {
        return `M${BASE_X},${BASE_Y} L${frame.elbow[0].toFixed(1)},${frame.elbow[1].toFixed(1)} L${frame.x.toFixed(1)},${frame.y.toFixed(1)}`;
    }

    lab.draw(function () {
        const t = clock.value;
        const now = handFrame(pose(t, speed.value));
        const before = handFrame(pose(t - FRAME, speed.value));
        // The sword's local transform: along the hand, turned 70 degrees. Its grip is the hand's origin.
        const placed = late.value ? before : now;
        const angle = placed.angle + 70 * Math.PI / 180;
        const tipX = placed.x + SWORD * Math.sin(angle);
        const tipY = placed.y - SWORD * Math.cos(angle);
        const gx = 12 * Math.cos(angle);
        const gy = 12 * Math.sin(angle);
        lab.set(ghost, { d: late.value ? armPath(before) : "" });
        lab.set(arm, { d: armPath(now) });
        lab.set(hand, { cx: now.x, cy: now.y });
        lab.set(sword, { d: `M${placed.x.toFixed(1)},${placed.y.toFixed(1)} L${tipX.toFixed(1)},${tipY.toFixed(1)}` });
        lab.set(guard, { d: `M${(placed.x - gx).toFixed(1)},${(placed.y - gy).toFixed(1)} L${(placed.x + gx).toFixed(1)},${(placed.y + gy).toFixed(1)}` });
        lab.set(label, { text: late.value ? "faint: the arm the frame before, which placed the sword" : "the sword placed from this frame's hand" });
        const gap = Math.hypot(now.x - placed.x, now.y - placed.y) / PX_PER_CM;
        const moved = Math.hypot(now.x - before.x, now.y - before.y) / PX_PER_CM;
        gapOut.set(`${gap.toFixed(1)} cm`, late.value ? "bad" : "ok");
        speedOut.set(`${(moved / FRAME / 100).toFixed(1)} m/s`);
        if (!late.value) note.set("The grip is in the hand: the sword is placed after the pose, in the same frame.", "ok");
        else if (gap < 0.5) note.set("Still one frame late, but the hand hardly moves now, so the gap is small. A picture of this moment would not show the bug.", "bad");
        else note.set("The sword is one frame late: it trails the hand by the distance the hand moved in 1/60 s.", "bad");

        taskGap.reach(gap >= 10);
        taskStill.reach(late.value && speed.value >= 1 && gap < 0.5);
    });
});

// A walker's clip moves its root 1.2 m along the ground per 1 s loop, and bobs. When nothing moves the character, the
// root runs ahead of it and jumps back at each wrap. With root motion the pose keeps the root at its first key, and the
// character moves by the root's travel since the last step: across a wrap that is the part to the end, a loop's travel
// (last key minus first) per whole loop, and the part from the start. The difference of the wrapped samples leaves the
// loops out, so the character itself jumps back. A blend with an idle clip, which holds the root still, scales the travel
// by the walk's weight, as the pose would.
RasmLab.register("root-motion", function (lab) {
    const svg = lab.svg(760, 260, "A walker seen from the side over the ground. When nothing moves the character, the root runs ahead of it and jumps back at each loop. With root motion the character moves by the root's travel and the root stays over it.");
    const mover = lab.choice({
        label: "The character moves by",
        options: [
            { value: "nothing", label: "nothing" },
            { value: "wrapped", label: "wrapped clip time" },
            { value: "travel", label: "root motion" },
        ],
        value: "travel",
    });
    const walk = lab.slider({ label: "Walk weight (rest: idle)", min: 0, max: 1, step: 0.05, value: 1, format: function (v) { return v.toFixed(2); } });
    const entityOut = lab.readout("the character's position");
    const rootOut = lab.readout("the root in the world");
    const loopOut = lab.readout("the character moves per loop");
    const note = lab.note();
    const taskAhead = lab.task("Make the body run 1 m ahead of the character's position.");
    const taskJump = lab.task("Make the character itself jump back once a loop.");
    const taskSlow = lab.task("Make the character walk exactly 0.30 m per loop, with no jump and no change to the clip.");

    const TRAVEL = 1.2;
    const DURATION = 1.0;
    const SCALE = 90;
    const X0 = 40;
    const GROUND = 210;
    lab.el(svg, "line", { x1: 20, y1: GROUND, x2: 740, y2: GROUND, class: "surface" });
    let path = "";
    for (let m = 0; m <= 7; m++)
        path += `M${X0 + m * SCALE},${GROUND} V${GROUND + 6}`;
    lab.el(svg, "path", { d: path, class: "grid" });
    for (let m = 0; m <= 7; m++)
        lab.el(svg, "text", { x: X0 + m * SCALE, y: GROUND + 34, class: "mid small t-faint", text: `${m} m` });
    const trail = lab.el(svg, "path", { class: "arrow gpu dashed" });
    const body = lab.el(svg, "rect", { width: 26, height: 70, rx: 4, class: "cpu" });
    const entity = lab.el(svg, "path", { class: "arrow hot thick" });
    const root = lab.el(svg, "circle", { r: 6, class: "gpu" });
    lab.el(svg, "text", { x: 20, y: 24, class: "small t-hot", text: "▲ the character's position" });
    lab.el(svg, "text", { x: 20, y: 42, class: "small t-gpu", text: "● the root node, in the world" });

    // The walk clip's root at a clip time: along the ground, with a bob at mid-step.
    function walkRoot(t) {
        return [TRAVEL * t / DURATION, 0.03 * Math.abs(Math.sin(2 * Math.PI * t / DURATION))];
    }
    function wrapped(u) {
        return walkRoot(u - Math.floor(u / DURATION) * DURATION);
    }
    // The root's position along an unwrapped clip time: a loop's travel per whole loop, plus the clip at the rest.
    function unwrapped(u) {
        const loops = Math.floor(u / DURATION);
        const p = wrapped(u);
        const first = walkRoot(0);
        const last = walkRoot(DURATION);
        return [p[0] + loops * (last[0] - first[0]), p[1] + loops * (last[1] - first[1])];
    }
    // How far the character goes along the ground in one step of the clock.
    function stepOf(mode, weight, from, to) {
        if (mode === "nothing") return 0;
        const at = mode === "wrapped" ? wrapped : unwrapped;
        return weight * (at(to)[0] - at(from)[0]);
    }

    let clock = 0;
    let entityX = 0;
    let points = [];
    let mode = null;
    let jumped = false;
    lab.draw(function () {
        // A change of what moves the character starts the walk again from 0 m.
        if (mode !== mover.value) {
            mode = mover.value;
            clock = 0;
            entityX = 0;
            points = [];
            jumped = false;
        }
        const w = walk.value;
        const clip = wrapped(clock);
        // The pose's root: the walk's sample (or its first key with root motion), blended with idle's still root.
        const poseRoot = mode === "nothing" ? [w * clip[0], w * clip[1]] : [0, 0];
        const worldRoot = entityX + poseRoot[0];
        const x = X0 + entityX * SCALE;
        lab.set(entity, { d: `M${x.toFixed(1)},${GROUND + 5} l-7,12 h14 z` });
        const rx = X0 + worldRoot * SCALE;
        const ry = GROUND - 80 - poseRoot[1] * SCALE;
        lab.set(body, { x: rx - 13, y: ry + 6 });
        lab.set(root, { cx: rx, cy: ry });
        points.push([rx, ry]);
        if (points.length > 240)
            points.shift();
        lab.set(trail, { d: points.map(function (p, i) { return `${i === 0 ? "M" : "L"}${p[0].toFixed(1)},${p[1].toFixed(1)}`; }).join(" ") });

        // A loop as 50 steps of 0.02 s, one of them across the wrap.
        let perLoop = 0;
        for (let k = 0; k < 50; k++)
            perLoop += stepOf(mode, w, (k + 0.5) * 0.02, (k + 1.5) * 0.02);
        entityOut.set(`${entityX.toFixed(2)} m`);
        rootOut.set(`${worldRoot.toFixed(2)} m`, "gpu");
        loopOut.set(`${(Math.abs(perLoop) < 0.005 ? 0 : perLoop).toFixed(2)} m`, w > 0 && mode !== "travel" ? "bad" : "ok");
        if (w === 0)
            note.set("Only the idle clip counts, and it holds the root still: no travel.", "ok");
        else if (mode === "nothing")
            note.set("The character stays at 0 m. The body runs ahead of it and jumps back at each loop's end.", "bad");
        else if (mode === "wrapped")
            note.set("The character moves with the clip, but at the wrap the clip time falls back to 0, and the character goes back with it.", "bad");
        else
            note.set("The character moves by the root's travel, and the body stays over it, also across each loop's end.", "ok");

        taskAhead.reach(worldRoot - entityX >= 1);
        taskJump.reach(jumped);
        taskSlow.reach(mode === "travel" && Math.abs(perLoop - 0.3) < 0.005);
    });
    lab.animate(function (dt) {
        const before = clock;
        clock += dt;
        const step = stepOf(mover.value, walk.value, before, clock);
        entityX += step;
        if (step < -0.05) jumped = true;
        if (entityX > 6.6) {
            entityX = 0;
            points = [];
        }
    });
});
