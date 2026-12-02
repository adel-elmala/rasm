// Labs of docs/guides/gpu-particles.html.

// The ring of one emitter: particle n goes into slot n mod capacity. With rate * lifetime above the capacity, a new
// particle takes the slot of one still alive: the oldest one goes first. No free list is kept, and no slot is searched.
RasmLab.register("particle-ring", function (lab) {
    const svg = lab.svg(760, 260, "The ring of an emitter: a row of slots. Each spawned particle takes the slot of its spawn index modulo the capacity. Live particles are drawn by their age; a slot taken while its particle was still alive is marked.");
    const rate = lab.slider({ label: "Rate", min: 2, max: 40, step: 1, value: 12, format: function (v) { return `${v} / s`; } });
    const lifetime = lab.slider({ label: "Lifetime", min: 0.5, max: 4, step: 0.1, value: 1.5, format: function (v) { return `${v.toFixed(1)} s`; } });
    const capacity = lab.choice({ label: "Capacity", options: ["16", "32"], value: "32" });
    const aliveOut = lab.readout("alive");
    const cutOut = lab.readout("cut short");
    const note = lab.note();

    const TIME = 6.0;
    const LEFT = 30;
    const TOP = 70;
    const WIDTH = 700;
    lab.el(svg, "text", { x: LEFT, y: 28, class: "title", text: "slot = spawn index mod capacity" });
    const caption = lab.el(svg, "text", { x: LEFT, y: 48, class: "small t-faint" });
    const cells = lab.el(svg, "g", {});
    const labels = lab.el(svg, "g", {});
    lab.el(svg, "text", { x: LEFT, y: 230, class: "small t-faint", text: "bar: the share of its lifetime still ahead. Red edge: the one before it here was cut short." });

    lab.draw(function () {
        const count = Number(capacity.value);
        const spawned = Math.floor(rate.value * TIME);
        const cell = WIDTH / count;
        lab.clear(cells);
        lab.clear(labels);
        let alive = 0;
        let cut = 0;
        for (let slot = 0; slot < count; ++slot) {
            // The newest spawn index that landed in this slot, born at index / rate.
            let index = -1;
            for (let n = slot; n < spawned; n += count)
                index = n;
            const x = LEFT + slot * cell;
            if (index < 0) {
                lab.el(cells, "rect", { x: x + 1, y: TOP, width: cell - 2, height: 110, rx: 3, class: "zone" });
                continue;
            }
            const age = TIME - (index + 1) / rate.value;
            const live = age < lifetime.value;
            alive += live ? 1 : 0;
            // The particle this one replaced, if any, was still alive when it was overwritten.
            const before = index - count;
            const overwritten = before >= 0 && (index + 1) / rate.value - (before + 1) / rate.value < lifetime.value;
            cut += overwritten ? 1 : 0;
            lab.el(cells, "rect", { x: x + 1, y: TOP, width: cell - 2, height: 110, rx: 3, class: "zone" });
            // A live particle's bar: the share of its lifetime still ahead of it.
            if (live) {
                const left = 110 * (1 - age / lifetime.value);
                lab.el(cells, "rect", { x: x + 1, y: TOP + 110 - left, width: cell - 2, height: left, rx: 3, class: "gpu" });
            }
            if (overwritten)
                lab.el(cells, "rect", { x: x + 2, y: TOP + 1, width: cell - 4, height: 108, rx: 3, class: "bad nofill thick" });
            if (count <= 16 || slot % 2 === 0)
                lab.el(labels, "text", { x: x + cell / 2, y: TOP + 130, class: "mid small mono", text: String(index) });
        }
        lab.set(caption, { text: `${spawned} particles spawned in ${TIME} s; each slot shows the newest spawn index it holds` });
        aliveOut.set(String(alive), "gpu");
        cutOut.set(String(cut), cut > 0 ? "bad" : "ok");
        const need = Math.ceil(rate.value * lifetime.value);
        if (need > count)
            note.set(`rate × lifetime = ${need} particles want to live at once, more than ${count} slots: each new one takes the oldest one's slot.`, "bad");
        else
            note.set(`rate × lifetime = ${need} particles live at once: they fit in ${count} slots, and every one lives its full lifetime.`, "ok");
    });
});

// An emitter that moves fast. Born all at the end of each frame, a frame's particles stand in a clump where the emitter
// is at that moment. Born each at its own time, where the emitter was then, they lie evenly along its path.
RasmLab.register("particle-trail", function (lab) {
    const svg = lab.svg(760, 240, "An emitter moves along a curve from left to right. Its particles stand still where they were born: in clumps, one per frame, or evenly along the path.");
    const speed = lab.slider({ label: "Emitter speed", min: 1, max: 12, step: 0.5, value: 6, format: function (v) { return `${v.toFixed(1)} m/s`; } });
    const ownTime = lab.toggle({ label: "Each particle at its own time", value: true });
    const gapOut = lab.readout("largest gap");
    const note = lab.note();

    const RATE = 240;
    const FRAME = 1 / 30;
    const SECONDS = 0.6;
    const SCALE = 100;
    lab.el(svg, "text", { x: 20, y: 24, class: "title", text: "particles born in one frame" });
    const path = lab.el(svg, "path", { class: "arrow cpu dashed nofill" });
    const dots = lab.el(svg, "g", {});
    const ticks = lab.el(svg, "g", {});

    // The emitter's place at a time: along a gentle wave.
    function place(t) {
        const s = Math.min(t * speed.value * SCALE, 700);
        return [30 + s, 140 - 50 * Math.sin(s / 140)];
    }

    lab.draw(function () {
        lab.clear(dots);
        lab.clear(ticks);
        let d = "";
        for (let t = 0; t <= SECONDS; t += 0.01) {
            const p = place(t);
            d += `${d === "" ? "M" : " L"}${p[0].toFixed(1)},${p[1].toFixed(1)}`;
        }
        lab.set(path, { d: d });
        // The rate's births n / RATE, each frame's at the frame's end or at their own time.
        const points = [];
        for (let n = 1; n <= RATE * SECONDS; ++n) {
            const born = n / RATE;
            const frameEnd = Math.ceil(born / FRAME) * FRAME;
            points.push(place(ownTime.value ? born : frameEnd));
        }
        for (let f = FRAME; f <= SECONDS + 1e-6; f += FRAME) {
            const p = place(f);
            lab.el(ticks, "circle", { cx: p[0], cy: p[1], r: 6, class: "cpu nofill" });
        }
        let gap = 0;
        for (let i = 0; i < points.length; ++i) {
            lab.el(dots, "circle", { cx: points[i][0], cy: points[i][1], r: 2.5, class: "hot" });
            if (i > 0)
                gap = Math.max(gap, Math.hypot(points[i][0] - points[i - 1][0], points[i][1] - points[i - 1][1]) / SCALE);
        }
        gapOut.set(`${(gap * 100).toFixed(1)} cm`, gap > 0.1 ? "bad" : "ok");
        if (ownTime.value)
            note.set("Each particle starts where the emitter was at its own birth time: an even line, at any speed.", "ok");
        else
            note.set(`All ${Math.round(RATE * FRAME)} particles of a frame start where the emitter is at the frame's end: clumps ${(speed.value * FRAME * 100).toFixed(0)} cm apart.`, "bad");
    });
});

// A particle near a wall: its alpha fades by the gap between the scene's depth behind it and its own depth, over the
// softness distance. Hard (softness 0), the quad shows a cut line where it enters the wall.
RasmLab.register("soft-particles", function (lab) {
    const svg = lab.svg(760, 280, "Seen from the side: a camera on the left, a wall on the right, and a camera-facing quad that crosses the wall. The quad's alpha along its height is drawn as a strip: cut hard at the wall, or faded over the softness distance.");
    const softness = lab.slider({ label: "Softness", min: 0, max: 1.5, step: 0.05, value: 0.5, format: function (v) { return v === 0 ? "0 (hard)" : `${v.toFixed(2)} m`; } });
    const depth = lab.slider({ label: "Particle depth", min: 3, max: 7, step: 0.05, value: 5.6, format: function (v) { return `${v.toFixed(2)} m`; } });
    const edgeOut = lab.readout("alpha at the wall's edge");
    const note = lab.note();

    const EYE_X = 40;
    const Y0 = 150;
    const M = 90;
    const WALL = 6;
    lab.el(svg, "circle", { cx: EYE_X, cy: Y0, r: 7, class: "cpu" });
    lab.el(svg, "text", { x: EYE_X, y: Y0 + 26, class: "mid small", text: "camera" });
    // A wall leaning towards the camera at the top: its depth changes along the quad's height.
    function wallDepth(y) {
        return WALL + (y - Y0) / 120;
    }
    const wall = lab.el(svg, "path", { class: "surface" });
    const quad = lab.el(svg, "g", {});
    lab.el(svg, "text", { x: 600, y: 30, class: "small t-faint", text: "the strip: the quad's alpha" });

    lab.el(svg, "rect", { x: 619, y: 69, width: 42, height: 162, class: "zone" });

    lab.draw(function () {
        lab.clear(quad);
        const accent = lab.css("--accent");
        const topY = 50;
        const bottomY = 250;
        lab.set(wall, { d: `M${(EYE_X + wallDepth(topY) * M).toFixed(1)},${topY} L${(EYE_X + wallDepth(bottomY) * M).toFixed(1)},${bottomY}` });
        const x = EYE_X + depth.value * M;
        const steps = 40;
        let atEdge = 1;
        for (let i = 0; i < steps; ++i) {
            const y = 70 + i * 4;
            const scene = wallDepth(y);
            // Hidden behind the wall: the depth test drops the fragment. In front: alpha fades with the gap.
            const gap = scene - depth.value;
            let alpha = gap < 0 ? 0 : (softness.value > 0 ? Math.min(1, gap / softness.value) : 1);
            // The alpha is the data here, so it is the fill's opacity.
            lab.el(quad, "rect", { x: x - 4, y: y, width: 8, height: 4, fill: accent, "fill-opacity": alpha.toFixed(2) });
            lab.el(quad, "rect", { x: 620, y: y, width: 40, height: 4, fill: accent, "fill-opacity": alpha.toFixed(2) });
            if (gap >= 0 && gap < 0.05)
                atEdge = alpha;
        }
        lab.el(quad, "text", { x: x, y: 60, class: "mid small t-hot", text: "quad" });
        edgeOut.set(atEdge.toFixed(2), atEdge < 0.2 ? "ok" : "bad");
        if (softness.value === 0)
            note.set("Hard: the quad is full until the depth test cuts it, so a sharp line shows where it enters the wall.", "bad");
        else
            note.set(`Soft: alpha = (scene depth − particle depth) / ${softness.value.toFixed(2)} m, so it reaches 0 at the wall and the line is gone.`, "ok");
    });
});
