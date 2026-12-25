// Labs of docs/guides/skinning.html.

// A two-bone arm seen from the side. The strip of vertices is modelled straight (the bind pose). The upper arm's
// joint stays put; the forearm's joint turns by the elbow angle. Each vertex has a weight for the forearm that
// rises from 0 to 1 across a band around the elbow, and its posed place is the linear blend of the two joint
// matrices: (1 − w) · J0 · v + w · J1 · v, with J1 = T(elbow) · R(angle) · T(−elbow). Lengths are in millimeters.
(function () {
    const SHOULDER_X = 150;
    const BASE_Y = 260;
    const BONE = 200;
    const HALF = 26;
    const COLUMNS = 25;

    function toSvg(p) {
        return { x: SHOULDER_X + p.x, y: BASE_Y - p.y };
    }

    // The forearm's weight at a distance x from the shoulder: a smooth step across [elbow − band, elbow + band].
    function forearmWeight(x, band) {
        if (band <= 0.001) return x < BONE ? 0 : 1;
        const t = Math.min(Math.max((x - (BONE - band)) / (2 * band), 0), 1);
        return t * t * (3 - 2 * t);
    }

    // The forearm's joint matrix applied to a bind-pose point: move the elbow to the origin (the inverse bind
    // matrix), turn, move back (the joint's world matrix now).
    function forearm(p, angle) {
        const c = Math.cos(angle);
        const s = Math.sin(angle);
        const x = p.x - BONE;
        return { x: BONE + c * x - s * p.y, y: s * x + c * p.y };
    }

    function skin(p, w, angle) {
        const q = forearm(p, angle);
        return { x: (1 - w) * p.x + w * q.x, y: (1 - w) * p.y + w * q.y };
    }

    // The bind-pose vertices: a top and a bottom row, from the shoulder to the wrist.
    function bindVertices() {
        const top = [];
        const bottom = [];
        for (let i = 0; i < COLUMNS; i++) {
            const x = (i / (COLUMNS - 1)) * 2 * BONE;
            top.push({ x: x, y: HALF });
            bottom.push({ x: x, y: -HALF });
        }
        return { top: top, bottom: bottom };
    }

    function pathOf(points) {
        return points.map(function (p, i) {
            const s = toSvg(p);
            return `${i === 0 ? "M" : "L"}${s.x.toFixed(1)},${s.y.toFixed(1)}`;
        }).join("");
    }

    function weightClass(w) {
        if (w <= 0.02) return "cpu";
        if (w >= 0.98) return "shader";
        return "hot";
    }

    RasmLab.register("bend-arm", function (lab) {
        const svg = lab.svg(760, 330, "An arm made of a strip of vertices, upper arm on the left, forearm on the right. The faint strip is the bind pose, straight. The colored strip is the skinned pose: the forearm turned by the elbow angle. Vertex dots are blue when they follow only the upper arm, purple when they follow only the forearm, orange when they mix both.");
        const angleControl = lab.slider({ label: "Elbow angle", min: 0, max: 150, step: 1, value: 60, format: function (v) { return `${v}°`; } });
        const bandControl = lab.slider({ label: "Blend band", min: 0, max: 120, step: 2, value: 40, format: function (v) { return v === 0 ? "rigid" : `±${v} mm`; } });
        const weightsOut = lab.readout("weights at the elbow: upper / forearm");
        const mixedOut = lab.readout("pairs of vertices that mix");
        const thicknessOut = lab.readout("arm thickness at the elbow");
        const note = lab.note();
        const taskCrack = lab.task("Open the crack: bend the elbow while no vertex mixes the two joints.");
        const taskHalf = lab.task("With weights that mix, bend until the elbow keeps only half its thickness. Which angle is it?");
        const taskNarrow = lab.task("At 90°, narrow the band until only one pair of vertices mixes. Does the elbow get thicker?");

        const bind = bindVertices();
        const ghost = lab.el(svg, "path", { class: "ghost" });
        const strip = lab.el(svg, "path", { class: "gpu o-50" });
        const rungs = lab.el(svg, "path", { class: "grid" });
        const outline = lab.el(svg, "path", { class: "arrow gpu" });
        const dots = lab.el(svg, "g", {});
        const upperBone = lab.el(svg, "line", { class: "arrow cpu thick" });
        const foreBone = lab.el(svg, "line", { class: "arrow shader thick" });
        const shoulder = lab.el(svg, "circle", { r: 7, class: "mem" });
        const elbow = lab.el(svg, "circle", { r: 7, class: "mem" });
        const wrist = lab.el(svg, "circle", { r: 5, class: "mem" });
        lab.el(svg, "text", { x: 20, y: 24, class: "title", text: "(1 − w) · J₀ · v + w · J₁ · v" });
        const elbowLabel = lab.el(svg, "text", { class: "small t-faint", text: "elbow" });
        lab.el(svg, "text", { x: SHOULDER_X - 10, y: BASE_Y + 50, class: "end small t-faint", text: "shoulder" });

        const ghostPath = pathOf(bind.top) + pathOf(bind.bottom.slice().reverse()).replace("M", "L") + "Z";
        lab.set(ghost, { d: ghostPath });

        lab.draw(function () {
            const angle = (angleControl.value * Math.PI) / 180;
            const band = bandControl.value;
            const top = bind.top.map(function (p) { return skin(p, forearmWeight(p.x, band), angle); });
            const bottom = bind.bottom.map(function (p) { return skin(p, forearmWeight(p.x, band), angle); });
            const shape = pathOf(top) + pathOf(bottom.slice().reverse()).replace("M", "L") + "Z";
            lab.set(strip, { d: shape });
            lab.set(outline, { d: shape });
            let rungPath = "";
            for (let i = 0; i < COLUMNS; i++) {
                const a = toSvg(top[i]);
                const b = toSvg(bottom[i]);
                rungPath += `M${a.x.toFixed(1)},${a.y.toFixed(1)}L${b.x.toFixed(1)},${b.y.toFixed(1)}`;
            }
            lab.set(rungs, { d: rungPath });

            lab.clear(dots);
            for (let i = 0; i < COLUMNS; i++) {
                const w = forearmWeight(bind.top[i].x, band);
                [top[i], bottom[i]].forEach(function (p) {
                    const s = toSvg(p);
                    lab.el(dots, "circle", { cx: s.x, cy: s.y, r: 3.5, class: weightClass(w) });
                });
            }

            const s0 = toSvg({ x: 0, y: 0 });
            const s1 = toSvg({ x: BONE, y: 0 });
            const s2 = toSvg(forearm({ x: 2 * BONE, y: 0 }, angle));
            lab.set(upperBone, { x1: s0.x, y1: s0.y, x2: s1.x, y2: s1.y });
            lab.set(foreBone, { x1: s1.x, y1: s1.y, x2: s2.x, y2: s2.y });
            lab.set(shoulder, { cx: s0.x, cy: s0.y });
            lab.set(elbow, { cx: s1.x, cy: s1.y });
            lab.set(wrist, { cx: s2.x, cy: s2.y });
            lab.set(elbowLabel, { x: s1.x - 14, y: s1.y + 46 });

            // The column at the elbow: its weight, and the distance between its top and bottom vertex.
            const middle = (COLUMNS - 1) / 2;
            const w = forearmWeight(bind.top[middle].x, band);
            weightsOut.set(`${(1 - w).toFixed(2)} / ${w.toFixed(2)}`, w > 0.02 && w < 0.98 ? "hot" : "");
            const mixed = bind.top.filter(function (p) { const v = forearmWeight(p.x, band); return v > 0 && v < 1; }).length;
            mixedOut.set(`${mixed} of ${COLUMNS}`);
            const dx = top[middle].x - bottom[middle].x;
            const dy = top[middle].y - bottom[middle].y;
            const thickness = Math.sqrt(dx * dx + dy * dy) / (2 * HALF);
            thicknessOut.set(`${Math.round(thickness * 100)} %`, thickness < 0.75 ? "bad" : "ok");

            if (band === 0 && angleControl.value > 0)
                note.set("Rigid: each vertex follows one joint. The two halves overlap inside the bend and open a crack outside.", "bad");
            else if (thickness < 0.75)
                note.set("The mix of two matrices pulls the vertices toward each other: the elbow loses volume. Real rigs add joints or use dual quaternions.", "bad");
            else if (angleControl.value === 0)
                note.set("Elbow straight: both joint matrices are the identity, and every vertex stays at its bind pose.", "ok");
            else
                note.set("The blend band bends the skin smoothly: each vertex near the elbow is a weighted mix of where the two joints put it.", "ok");

            taskCrack.reach(band === 0 && angleControl.value > 0);
            taskHalf.reach(band > 0 && Math.abs(thickness - 0.5) < 0.01);
            taskNarrow.reach(angleControl.value === 90 && mixed === 1);
        });
    });

    // The same arm, which can also turn at the shoulder. Each joint has a circle around the bind-pose vertices it moves
    // (weight above 0). The joint matrix moves its circle's center, and the circle around all moved circles (the center
    // of their box, the radius to the farthest edge) must hold every skinned vertex: getJointSpheres at import and
    // getSkinnedBounds each frame, in 2D. The other choice keeps the circle of the bind pose.
    RasmLab.register("skinned-bounds", function (lab) {
        const svg = lab.svg(760, 340, "The posed arm and a large circle that should hold it. With the joints' circles, two dashed circles, one per joint, follow the arm, and the large circle surrounds both, so every vertex is inside. With the bind pose's circle, a raised arm leaves the circle and the vertices outside are red.");
        const boundControl = lab.choice({ label: "Cull with", options: [{ value: "joints", label: "the joints' circles" }, { value: "bind", label: "the bind pose's circle" }], value: "joints" });
        const shoulderControl = lab.slider({ label: "Shoulder angle", min: 0, max: 90, step: 1, value: 0, format: function (v) { return `${v}°`; } });
        const angleControl = lab.slider({ label: "Elbow angle", min: 0, max: 150, step: 1, value: 110, format: function (v) { return `${v}°`; } });
        const bandControl = lab.slider({ label: "Blend band", min: 0, max: 120, step: 2, value: 40, format: function (v) { return v === 0 ? "rigid" : `±${v} mm`; } });
        const radiusOut = lab.readout("bounding radius");
        const outsideOut = lab.readout("vertices outside");
        const note = lab.note();
        const taskLose = lab.task("Cull with the bind pose's circle, and raise the shoulder until 25 vertices or more are outside it.");
        const taskHold = lab.task("Keep an arm like that, and switch to the joints' circles. How many vertices are outside now?");
        const taskSmall = lab.task("With the joints' circles, make the radius smaller than 150 mm. Which joint has to turn?");

        const bind = bindVertices();
        const vertices = bind.top.concat(bind.bottom);
        const big = lab.el(svg, "circle", { class: "zone" });
        const bigEdge = lab.el(svg, "circle", {});
        const circleGroup = lab.el(svg, "g", {});
        const strip = lab.el(svg, "path", { class: "gpu o-50" });
        const dots = lab.el(svg, "g", {});
        const shoulderDot = lab.el(svg, "circle", { r: 5, class: "mem" });
        const elbowDot = lab.el(svg, "circle", { r: 5, class: "mem" });
        lab.el(svg, "text", { x: 20, y: 26, class: "title", text: "Does the circle hold the arm?" });
        const legend = [
            lab.el(svg, "text", { x: 20, y: 50, class: "small" }),
            lab.el(svg, "text", { x: 20, y: 68, class: "small" }),
        ];

        const SCALE = 0.5;
        function view(p) {
            return { x: 400 + p.x * SCALE, y: 226 - p.y * SCALE };
        }

        // The circle of some points: the center of their box, the radius to the farthest one.
        function circleOf(points) {
            let minX = Infinity, maxX = -Infinity, minY = Infinity, maxY = -Infinity;
            points.forEach(function (p) {
                minX = Math.min(minX, p.x); maxX = Math.max(maxX, p.x);
                minY = Math.min(minY, p.y); maxY = Math.max(maxY, p.y);
            });
            const c = { x: (minX + maxX) / 2, y: (minY + maxY) / 2 };
            let r = 0;
            points.forEach(function (p) { r = Math.max(r, Math.hypot(p.x - c.x, p.y - c.y)); });
            return { c: c, r: r };
        }

        // The circle around circles: the center of their box, the radius to the farthest edge.
        function circleAround(circles) {
            let minX = Infinity, maxX = -Infinity, minY = Infinity, maxY = -Infinity;
            circles.forEach(function (k) {
                minX = Math.min(minX, k.c.x - k.r); maxX = Math.max(maxX, k.c.x + k.r);
                minY = Math.min(minY, k.c.y - k.r); maxY = Math.max(maxY, k.c.y + k.r);
            });
            const c = { x: (minX + maxX) / 2, y: (minY + maxY) / 2 };
            let r = 0;
            circles.forEach(function (k) { r = Math.max(r, Math.hypot(k.c.x - c.x, k.c.y - c.y) + k.r); });
            return { c: c, r: r };
        }

        const bindCircle = circleOf(vertices);

        lab.draw(function () {
            const shoulder = (shoulderControl.value * Math.PI) / 180;
            const angle = (angleControl.value * Math.PI) / 180;
            const band = bandControl.value;
            const useJoints = boundControl.value === "joints";

            // The joint matrices: the upper arm's turns about the shoulder, the forearm's about the elbow and then with
            // the upper arm. Both are a turn and a move, so a circle keeps its radius (a stretch of 1).
            function turn(p) {
                const c = Math.cos(shoulder);
                const s = Math.sin(shoulder);
                return { x: c * p.x - s * p.y, y: s * p.x + c * p.y };
            }
            const joints = [turn, function (p) { return turn(forearm(p, angle)); }];

            const circles = joints.map(function (matrix, j) {
                const k = circleOf(vertices.filter(function (p) {
                    const w = forearmWeight(p.x, band);
                    return j === 0 ? w < 1 : w > 0;
                }));
                return { c: matrix(k.c), r: k.r };
            });
            const bound = useJoints ? circleAround(circles) : bindCircle;

            function pose(p) {
                const w = forearmWeight(p.x, band);
                const a = joints[0](p);
                const b = joints[1](p);
                return { x: (1 - w) * a.x + w * b.x, y: (1 - w) * a.y + w * b.y };
            }
            const posedTop = bind.top.map(pose);
            const posedBottom = bind.bottom.map(pose);
            const posed = posedTop.concat(posedBottom);
            function countOutside(k) {
                return posed.filter(function (p) { return Math.hypot(p.x - k.c.x, p.y - k.c.y) > k.r + 1e-6; }).length;
            }
            const outside = countOutside(bound);

            const cs = view(bound.c);
            lab.set(big, { cx: cs.x, cy: cs.y, r: bound.r * SCALE });
            lab.set(bigEdge, { cx: cs.x, cy: cs.y, r: bound.r * SCALE, class: `arrow ${outside === 0 ? "ok" : "bad"} thick nofill` });
            lab.clear(circleGroup);
            if (useJoints)
                circles.forEach(function (k, j) {
                    const s = view(k.c);
                    lab.el(circleGroup, "circle", { cx: s.x, cy: s.y, r: k.r * SCALE, class: `arrow ${j === 0 ? "cpu" : "shader"} dashed nofill` });
                });
            legend[0].textContent = useJoints ? "dashed: one circle per joint, moved by its matrix" : "one circle, made once from the bind pose";
            legend[1].textContent = useJoints ? "thick: the circle around both" : "";

            lab.set(strip, { d: posedTop.concat(posedBottom.slice().reverse()).map(function (p, i) {
                const s = view(p);
                return `${i === 0 ? "M" : "L"}${s.x.toFixed(1)},${s.y.toFixed(1)}`;
            }).join("") + "Z" });
            lab.clear(dots);
            posed.forEach(function (p) {
                const s = view(p);
                const inside = Math.hypot(p.x - bound.c.x, p.y - bound.c.y) <= bound.r + 1e-6;
                lab.el(dots, "circle", { cx: s.x, cy: s.y, r: 2.5, class: inside ? "ok" : "bad" });
            });
            const s0 = view({ x: 0, y: 0 });
            const s1 = view(turn({ x: BONE, y: 0 }));
            lab.set(shoulderDot, { cx: s0.x, cy: s0.y });
            lab.set(elbowDot, { cx: s1.x, cy: s1.y });

            radiusOut.set(`${Math.round(bound.r)} mm`, "gpu");
            outsideOut.set(`${outside} of ${posed.length}`, outside === 0 ? "ok" : "bad");
            if (outside > 0)
                note.set("Red vertices are outside the bound. When the circle is off the screen and they are not, the arm is culled though you should see it.", "bad");
            else if (useJoints)
                note.set("Every vertex is inside: it is a mix of a point in each dashed circle, and the thick circle holds both circles and all that lies between them.", "ok");
            else
                note.set("This pose still fits the bind pose's circle. Nothing makes sure that the next one does.");

            const raised = countOutside(bindCircle) >= 25;
            taskLose.reach(!useJoints && raised);
            taskHold.reach(useJoints && raised && outside === 0);
            taskSmall.reach(useJoints && bound.r < 150);
        });
    });
})();
