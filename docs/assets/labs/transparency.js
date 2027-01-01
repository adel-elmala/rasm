// Labs of docs/guides/transparency.html.

// Three see-through panes on one view ray, seen from the side. The panes are mixed into the background with the
// over operator, in the list's order or sorted back to front, and the result is compared with the sorted one.
RasmLab.register("blend-order", function (lab) {
    const svg = lab.svg(760, 250, "A side view: an eye on the left looks right through three see-through panes, red, green and blue, at the depths you drag them to. On the right, the color the eye sees when they are mixed in the chosen order, and the right color.");
    const order = lab.choice({ label: "Draw the panes", options: [{ value: "list", label: "in list order" }, { value: "sorted", label: "sorted, back to front" }], value: "list" });
    const alpha = lab.slider({ label: "Alpha of each pane", min: 0.05, max: 1, step: 0.05, value: 0.5, format: function (v) { return v.toFixed(2); } });
    const orderOut = lab.readout("draw order");
    const errorOut = lab.readout("difference from the right color");
    const note = lab.note();
    const moveTask = lab.task("In list order, move the panes until the difference is 0 %.");
    const thinTask = lab.task("In list order, keep red nearest and blue farthest, and bring the difference to 5 % or less.");

    const EYE_X = 40;
    const NEAR = 90;
    const FAR = 440;
    const Y = 120;
    const BACKGROUND = [0.85, 0.85, 0.85];
    const panes = [
        { name: "red", color: [0.9, 0.15, 0.1], x: 150 },
        { name: "green", color: [0.15, 0.75, 0.2], x: 260 },
        { name: "blue", color: [0.1, 0.25, 0.9], x: 370 },
    ];

    lab.el(svg, "text", { x: 20, y: 24, class: "title", text: "seen from the side" });
    lab.el(svg, "circle", { cx: EYE_X, cy: Y, r: 10, class: "box" });
    lab.el(svg, "text", { x: EYE_X, y: Y + 30, class: "mid small", text: "eye" });
    lab.el(svg, "line", { x1: EYE_X + 10, y1: Y, x2: FAR + 30, y2: Y, class: "arrow light dashed" });
    lab.el(svg, "rect", { x: FAR + 30, y: 40, width: 18, height: 160, class: "solid" });
    lab.el(svg, "text", { x: FAR + 39, y: 222, class: "mid small", text: "background" });

    const paneEls = panes.map(function (pane, i) {
        const rect = lab.el(svg, "rect", { y: 50, width: 12, height: 140, fill: rgb(pane.color), "fill-opacity": 0.75 });
        const label = lab.el(svg, "text", { y: 214, class: "mid small" });
        const index = lab.el(svg, "text", { y: 44, class: "mid small t-faint" });
        const handle = lab.handle(svg, { x: pane.x, y: Y + 40 + i * 16, label: `Move the ${pane.name} pane`, minX: NEAR, maxX: FAR, minY: Y + 40 + i * 16, maxY: Y + 40 + i * 16 });
        return { rect: rect, label: label, index: index, handle: handle };
    });

    lab.el(svg, "text", { x: 540, y: 60, class: "title", text: "the eye sees" });
    const seen = lab.el(svg, "rect", { x: 540, y: 70, width: 90, height: 60, rx: 4 });
    lab.el(svg, "text", { x: 650, y: 60, class: "title", text: "right" });
    const right = lab.el(svg, "rect", { x: 650, y: 70, width: 90, height: 60, rx: 4 });
    const verdict = lab.el(svg, "text", { x: 540, y: 156, class: "small" });
    lab.el(svg, "text", { x: 540, y: 184, class: "small", text: "result = C · a + B · (1 − a)," });
    const rule = lab.el(svg, "text", { x: 540, y: 200, class: "small" });

    function rgb(c) {
        const to = function (v) { return Math.round(255 * Math.pow(lab.clamp(v, 0, 1), 1 / 2.2)); };
        return `rgb(${to(c[0])}, ${to(c[1])}, ${to(c[2])})`;
    }
    function mix(sequence) {
        let c = BACKGROUND.slice();
        sequence.forEach(function (pane) {
            for (let k = 0; k < 3; k++) c[k] = pane.color[k] * alpha.value + c[k] * (1 - alpha.value);
        });
        return c;
    }
    function backToFront(list) {
        return list.slice().sort(function (a, b) { return b.x - a.x; });
    }

    lab.draw(function () {
        panes.forEach(function (pane, i) {
            pane.x = paneEls[i].handle.x;
            lab.set(paneEls[i].rect, { x: pane.x - 6 });
            lab.set(paneEls[i].label, { x: pane.x, text: pane.name });
        });
        const drawn = order.value === "sorted" ? backToFront(panes) : panes.slice();
        drawn.forEach(function (pane, k) {
            const i = panes.indexOf(pane);
            lab.set(paneEls[i].index, { x: pane.x, text: `#${k + 1}` });
        });
        const got = mix(drawn);
        const want = mix(backToFront(panes));
        const error = Math.max(Math.abs(got[0] - want[0]), Math.abs(got[1] - want[1]), Math.abs(got[2] - want[2]));
        lab.set(seen, { fill: rgb(got) });
        lab.set(right, { fill: rgb(want) });
        lab.set(rule, { text: `one pane at a time, a = ${alpha.value.toFixed(2)}` });
        const sorted = drawn.every(function (pane, k) { return k === 0 || drawn[k - 1].x >= pane.x; });
        const redFirst = panes[0].x < panes[1].x && panes[1].x < panes[2].x;
        moveTask.reach(order.value === "list" && sorted);
        thinTask.reach(order.value === "list" && redFirst && error <= 0.05);
        orderOut.set(drawn.map(function (p) { return p.name; }).join(", "));
        const ok = error < 0.005;
        errorOut.set(`${Math.round(error * 100)} %`, ok ? "ok" : "bad");
        lab.set(verdict, { text: sorted ? "right: back to front" : "wrong: not back to front", class: sorted ? "small t-ok" : "small t-bad" });
        if (sorted)
            note.set("Each pane was mixed over everything behind it, so the result is right.", "ok");
        else if (alpha.value === 1)
            note.set("With alpha 1 the last pane drawn hides the others. The wrong order shows the wrong pane.", "bad");
        else if (error <= 0.05)
            note.set("The order is wrong, but the panes are so thin that none hides much of another. The mistake is hard to see.", "ok");
        else
            note.set("A pane was mixed before a pane behind it, so the far pane covers the near one.", "bad");
    });
});

// A pane's shadow with hashed alpha: 16 x 8 texels of a shadow map. A texel keeps the pane where alpha is at least its
// threshold, a PCG hash of its cell (hashCell in passes/shadow.slang, one noise cell per texel, so the blend of two
// scales has no part). The filter's answer at a texel is the mean of the n x n texels around it.
RasmLab.register("hashed-shadow", function (lab) {
    const svg = lab.svg(760, 210, "Left, 16 by 8 texels of a shadow map: a dark texel keeps the pane. Right, the shadow after the filter has averaged the texels around each point: smoother with a wider filter.");
    const alpha = lab.slider({ label: "Alpha of the pane", min: 0.05, max: 1, step: 0.05, value: 0.5, format: function (v) { return v.toFixed(2); } });
    const filter = lab.choice({ label: "Filter", options: [{ value: 1, label: "1 texel" }, { value: 3, label: "3 × 3" }, { value: 5, label: "5 × 5" }, { value: 9, label: "9 × 9" }], value: 3 });
    const meanOut = lab.readout("mean density of the shadow");
    const noiseOut = lab.readout("noise: darkest minus lightest point");
    const readsOut = lab.readout("texels read per point");
    const note = lab.note();
    const calmTask = lab.task("At alpha 0.5, bring the noise below 0.3.");
    const fullTask = lab.task("Find a pane whose shadow has no noise with a filter of 1 texel.");

    const COLUMNS = 16;
    const ROWS = 8;
    const MARGIN = 4;       // the widest filter's reach, 9 x 9
    const CELL = 20;
    const LEFT = 40;
    const RIGHT = 400;
    const TOP = 34;
    function hash(x, y) {
        let a = (Math.imul(x, 1664525) + 1013904223) >>> 0;
        let b = (Math.imul(y, 1664525) + 1013904223) >>> 0;
        let c = 1013904223;
        a = (a + Math.imul(b, c)) >>> 0;
        b = (b + Math.imul(c, a)) >>> 0;
        c = (c + Math.imul(a, b)) >>> 0;
        a = (a ^ (a >>> 16)) >>> 0;
        b = (b ^ (b >>> 16)) >>> 0;
        c = (c ^ (c >>> 16)) >>> 0;
        a = (a + Math.imul(b, c)) >>> 0;
        return (a >>> 8) / 16777216;
    }
    function shade(density) {
        const gray = Math.round(235 - 190 * density);
        return `rgb(${gray}, ${gray}, ${gray})`;
    }
    const thresholds = [];
    for (let y = 0; y < ROWS + 2 * MARGIN; y++) {
        thresholds.push([]);
        for (let x = 0; x < COLUMNS + 2 * MARGIN; x++) thresholds[y].push(hash(x, y));
    }
    lab.el(svg, "text", { x: LEFT, y: 22, class: "title", text: "texels that keep the pane" });
    lab.el(svg, "text", { x: RIGHT, y: 22, class: "title", text: "the shadow after the filter" });
    const texels = [];
    const points = [];
    for (let y = 0; y < ROWS; y++) {
        for (let x = 0; x < COLUMNS; x++) {
            texels.push(lab.el(svg, "rect", { x: LEFT + x * CELL, y: TOP + y * CELL, width: CELL - 1, height: CELL - 1 }));
            points.push(lab.el(svg, "rect", { x: RIGHT + x * CELL, y: TOP + y * CELL, width: CELL - 1, height: CELL - 1 }));
        }
    }

    lab.draw(function () {
        const reach = (filter.value - 1) / 2;
        function keeps(x, y) { return alpha.value >= thresholds[y + MARGIN][x + MARGIN]; }
        let low = 1;
        let high = 0;
        let sum = 0;
        for (let y = 0; y < ROWS; y++) {
            for (let x = 0; x < COLUMNS; x++) {
                let kept = 0;
                for (let j = -reach; j <= reach; j++)
                    for (let i = -reach; i <= reach; i++)
                        if (keeps(x + i, y + j)) kept++;
                const density = kept / (filter.value * filter.value);
                low = Math.min(low, density);
                high = Math.max(high, density);
                sum += density;
                lab.set(texels[y * COLUMNS + x], { fill: shade(keeps(x, y) ? 1 : 0) });
                lab.set(points[y * COLUMNS + x], { fill: shade(density) });
            }
        }
        const noise = high - low;
        meanOut.set((sum / (ROWS * COLUMNS)).toFixed(2), "ok");
        noiseOut.set(noise.toFixed(2), noise < 0.3 ? "ok" : "bad");
        readsOut.set(`${filter.value * filter.value}`);
        calmTask.reach(alpha.value === 0.5 && noise < 0.3);
        fullTask.reach(filter.value === 1 && noise === 0);
        if (noise === 0)
            note.set("Every texel keeps the pane: a solid surface casts a full shadow, with no noise to remove.", "ok");
        else if (filter.value === 1)
            note.set("Without a filter a point is in full shadow or in full light. Only from far away does this look like a light shadow.", "bad");
        else if (noise < 0.3)
            note.set("The filter reads many texels, so each point is near the mean. A wide filter also makes the edge of every shadow softer.", "ok");
        else
            note.set(`The mean is near alpha, but single points go from ${low.toFixed(2)} to ${high.toFixed(2)}: the shadow is grainy.`, "bad");
    });
});
