// Labs of docs/guides/shadow-mapping.html.

// A side view of a thin wall on the ground, a sun and a 1D shadow map. The ground is tested point by point against
// the map, like a fragment shader does, and colored by the result against the exact answer. The page's worked example
// uses the start values (40 degrees, 24 texels), so its numbers change with them.
RasmLab.register("shadow-bias", function (lab) {
    const svg = lab.svg(760, 330, "A side view of a thin wall on the ground under a sun. The ground is colored by the shadow test: lit, in shadow, wrongly in shadow (acne) or wrongly lit (peter-panning).");
    const angle = lab.slider({ label: "Sun angle", min: 10, max: 70, value: 40, format: function (v) { return `${v}°`; } });
    const texels = lab.slider({ label: "Map texels", min: 8, max: 96, step: 4, value: 24 });
    const bias = lab.slider({ label: "Depth bias", min: 0, max: 1.5, step: 0.01, value: 0, format: function (v) { return v.toFixed(2); } });
    const acneOut = lab.readout("lit ground wrongly dark (acne)");
    const gapOut = lab.readout("gap between the wall and its shadow");
    const needOut = lab.readout("bias that just removes the acne");
    const note = lab.note();
    const taskClean = lab.task("Remove every stripe with the smallest bias that does it. Compare it with the last number above.");
    const taskDetach = lab.task("Make the shadow detach from the wall by 0.5 units or more.");
    const taskFix = lab.task("Turn the sun to 65° or more, then get a clean picture with a bias below 0.30.");

    const SCALE = 32;
    const HALF = 11;
    const WALL = { x0: -3, x1: -2.8, height: 3 };
    function sx(x) { return 380 + x * SCALE; }
    function sy(y) { return 262 - y * SCALE; }

    const rays = lab.el(svg, "g");
    const volume = lab.el(svg, "polygon", { class: "shade o-25" });
    const steps = lab.el(svg, "path", { class: "arrow" });
    const biased = lab.el(svg, "path", { class: "arrow hot dashed" });
    lab.el(svg, "rect", { x: sx(WALL.x0), y: sy(WALL.height), width: (WALL.x1 - WALL.x0) * SCALE, height: WALL.height * SCALE, class: "solid" });
    lab.el(svg, "line", { x1: sx(-HALF), y1: sy(0), x2: sx(HALF), y2: sy(0), class: "surface" });
    const band = lab.el(svg, "g");
    const sun = lab.el(svg, "circle", { r: 13, class: "light" });
    lab.el(svg, "text", { x: 20, y: 300, class: "small", text: "the band under the ground is the test's result: yellow lit, dark in shadow, red wrongly dark, orange wrongly lit" });
    lab.el(svg, "text", { x: 20, y: 320, class: "small", text: "the steps are the stored depths, one per texel; dashed: the same with the bias added" });

    lab.draw(function () {
        const a = angle.value * Math.PI / 180;
        const dir = [Math.sin(a), -Math.cos(a)];     // the way light travels
        const side = [Math.cos(a), Math.sin(a)];     // the shadow map's axis
        function u(x, y) { return x * side[0] + y * side[1]; }
        function depth(x, y) { return x * dir[0] + y * dir[1]; }
        function point(uu, dd) { return [sx(side[0] * uu + dir[0] * dd), sy(side[1] * uu + dir[1] * dd)]; }
        // Where the light's ray at uu enters the wall: the box test, one slab per axis.
        function wallDepth(uu) {
            const x = [(WALL.x0 - side[0] * uu) / dir[0], (WALL.x1 - side[0] * uu) / dir[0]];
            const y = [(WALL.height - side[1] * uu) / dir[1], (0 - side[1] * uu) / dir[1]];
            const enter = Math.max(x[0], y[0]);
            return enter < Math.min(x[1], y[1]) ? enter : Infinity;
        }
        function groundDepth(uu) { return depth(uu / side[0], 0); }

        const n = texels.value;
        const uMin = u(-HALF, 0);
        const du = (u(HALF, 0) - uMin) / n;
        const stored = [];
        const fromWall = [];
        let stepPath = "";
        let biasPath = "";
        for (let i = 0; i < n; i++) {
            const center = uMin + (i + 0.5) * du;
            fromWall.push(wallDepth(center) < groundDepth(center) - 1e-9);
            stored.push(Math.min(groundDepth(center), wallDepth(center)));
            const p0 = point(uMin + i * du, stored[i]);
            const p1 = point(uMin + (i + 1) * du, stored[i]);
            stepPath += `M${p0[0].toFixed(1)},${p0[1].toFixed(1)}L${p1[0].toFixed(1)},${p1[1].toFixed(1)}`;
            const b0 = point(uMin + i * du, stored[i] + bias.value);
            const b1 = point(uMin + (i + 1) * du, stored[i] + bias.value);
            biasPath += `M${b0[0].toFixed(1)},${b0[1].toFixed(1)}L${b1[0].toFixed(1)},${b1[1].toFixed(1)}`;
        }
        lab.set(steps, { d: stepPath });
        lab.set(biased, { d: bias.value > 0 ? biasPath : "M0,0" });

        // The ground, point by point: what the test says against the exact answer. A texel that straddles the shadow's
        // edge is wrong for part of its width whatever the bias is; that is the map's resolution, not acne or a gap.
        const SAMPLES = 440;
        const CLASSES = { lit: "lit", shadow: "shade", acne: "bad", gap: "accent" };
        lab.clear(band);
        let run = null;
        let acne = 0;
        let litTotal = 0;
        let gapTotal = 0;
        for (let k = 0; k < SAMPLES; k++) {
            const x = -HALF + (k + 0.5) * (2 * HALF) / SAMPLES;
            if (x >= WALL.x0 && x <= WALL.x1) { run = null; continue; }
            const d = depth(x, 0);
            const i = lab.clamp(Math.floor((u(x, 0) - uMin) / du), 0, n - 1);
            const dark = d > stored[i] + bias.value + 1e-9;
            const reallyDark = wallDepth(u(x, 0)) < d - 1e-6;
            let kind = dark ? "shadow" : "lit";
            if (dark && !reallyDark && !fromWall[i]) kind = "acne";
            if (!dark && reallyDark && fromWall[i]) kind = "gap";
            if (!reallyDark) litTotal += 1;
            if (kind === "acne") acne += 1;
            if (kind === "gap") gapTotal += 1;
            if (!run || run.kind !== kind) {
                run = { kind: kind, el: lab.el(band, "rect", { x: sx(x) - 0.9, y: sy(0) + 5, width: 0, height: 12, class: CLASSES[kind] }), from: sx(x) - 0.9 };
            }
            lab.set(run.el, { width: (sx(x) + 0.9 - run.from).toFixed(1) });
        }

        // the sun, its rays and the exact shadow
        lab.clear(rays);
        for (let k = -3; k <= 3; k++) {
            const from = point(k * 2.6 * Math.cos(a), -7.4);
            const to = point(k * 2.6 * Math.cos(a), -5.9);
            lab.el(rays, "line", { x1: from[0], y1: from[1], x2: to[0], y2: to[1], class: "arrow light", "marker-end": "url(#ah-light)" });
        }
        const sunAt = point(-8.4 * Math.cos(a), -7.6);
        lab.set(sun, { cx: lab.clamp(sunAt[0], 16, 744), cy: lab.clamp(sunAt[1], 16, 200) });
        lab.set(volume, {
            points: `${sx(WALL.x1)},${sy(WALL.height)} ${sx(WALL.x1)},${sy(0)} ${sx(WALL.x1 + WALL.height * Math.tan(a))},${sy(0)}`,
        });

        const need = du * Math.tan(a) / 2;
        const acneShare = 100 * acne / litTotal;
        const gap = gapTotal * (2 * HALF) / SAMPLES;
        const clean = acneShare < 0.5 && gap <= 0.15;
        acneOut.set(`${acneShare.toFixed(0)} %`, acneShare >= 0.5 ? "bad" : "ok");
        gapOut.set(`${gap.toFixed(2)} units`, gap > 0.15 ? "bad" : "ok");
        needOut.set(need.toFixed(2));
        if (acneShare >= 0.5) note.set("Acne: the tilted ground changes depth inside one texel, so part of each texel is behind its stored step. Raise the bias, or use more texels.", "bad");
        else if (gap > 0.15) note.set("Peter-panning: near its foot the wall is closer to the ground, along the light, than the bias. The test misses it, and the shadow starts away from the wall.", "bad");
        else note.set("Clean: the bias is past half a texel's depth change, and the shadow still starts at the wall.", "ok");

        taskClean.reach(acneShare < 0.5 && bias.value <= need + 0.03);
        taskDetach.reach(gap >= 0.5);
        taskFix.reach(angle.value >= 65 && clean && bias.value < 0.3);
    });
});
