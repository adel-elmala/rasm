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
    const fullTask = lab.task("With 32 slots, make every slot hold a live particle, and cut none of them short.");
    const smallTask = lab.task("Keep a rate of 30 per second or more in only 16 slots, and cut none short.");
    const quarterTask = lab.task("Make the ring so small that a particle gets less than a quarter of its lifetime.");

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
        fullTask.reach(count === 32 && alive === count && cut === 0);
        smallTask.reach(count === 16 && rate.value >= 30 && cut === 0);
        quarterTask.reach(count / rate.value < lifetime.value / 4);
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
    const wideTask = lab.task("Make gaps of more than 30 cm, at the same rate.");
    const slowTask = lab.task("Let all particles of a frame start at its end, and still keep the largest gap below 4 cm.");

    const RATE = 90;
    const FPS = 30;
    const FRAME = 1 / FPS;
    const SECONDS = 0.6;
    const SCALE = 100;
    lab.el(svg, "text", { x: 20, y: 24, class: "title", text: "Circle: the emitter at the end of a frame. Dot: a particle where it was born." });
    const path = lab.el(svg, "path", { class: "arrow cpu dashed nofill" });
    const dots = lab.el(svg, "g", {});
    const ticks = lab.el(svg, "g", {});

    // A gentle wave, and the length of the way to each of its points, so the emitter moves along it at its speed.
    function wave(x) {
        return [30 + x, 140 - 50 * Math.sin(x / 140)];
    }
    const lengths = [0];
    for (let x = 1; x <= 720; ++x)
        lengths.push(lengths[x - 1] + Math.hypot(1, wave(x)[1] - wave(x - 1)[1]));
    function place(t) {
        const way = t * speed.value * SCALE;
        let x = 1;
        while (x < 720 && lengths[x] < way)
            ++x;
        return wave(x - 1 + (way - lengths[x - 1]) / (lengths[x] - lengths[x - 1]));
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
            const frame = Math.ceil(n * FPS / RATE);
            const through = ownTime.value ? n * FPS / RATE - (frame - 1) : 1;
            const from = place((frame - 1) * FRAME);
            const to = place(frame * FRAME);
            points.push([from[0] + (to[0] - from[0]) * through, from[1] + (to[1] - from[1]) * through]);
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
        gapOut.set(`${(gap * 100).toFixed(1)} cm`, ownTime.value ? "ok" : "bad");
        wideTask.reach(gap > 0.3);
        slowTask.reach(!ownTime.value && gap < 0.04);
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
    const edgeOut = lab.readout("alpha next to the wall");
    const mostOut = lab.readout("highest alpha of the quad");
    const note = lab.note();
    const hardTask = lab.task("Show the sharp line: a quad that crosses the wall with full alpha next to it.");
    const nearTask = lab.task("Fade a part of a quad that does not touch the wall.");
    const faintTask = lab.task("Keep at least half of the quad in front of the wall, and make it so soft that no part of it reaches an alpha of 0.5.");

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
    lab.el(svg, "text", { x: 492, y: 48, class: "end small", text: "wall" });
    lab.el(svg, "text", { x: 740, y: 30, class: "end small t-faint", text: "the quad's alpha" });
    lab.el(svg, "rect", { x: 689, y: 69, width: 42, height: 162, class: "zone" });
    const quad = lab.el(svg, "g", {});

    lab.draw(function () {
        lab.clear(quad);
        const accent = lab.css("--accent");
        const topY = 40;
        const bottomY = 240;
        lab.set(wall, { d: `M${(EYE_X + wallDepth(topY) * M).toFixed(1)},${topY} L${(EYE_X + wallDepth(bottomY) * M).toFixed(1)},${bottomY}` });
        const x = EYE_X + depth.value * M;
        const steps = 40;
        let nearest = Infinity;
        let atEdge = 0;
        let most = 0;
        let least = 1;
        let hidden = false;
        for (let i = 0; i < steps; ++i) {
            const y = 70 + i * 4;
            const scene = wallDepth(y);
            // Hidden behind the wall: the depth test drops the fragment. In front: alpha fades with the gap.
            const gap = scene - depth.value;
            let alpha = gap < 0 ? 0 : (softness.value > 0 ? Math.min(1, gap / softness.value) : 1);
            // The alpha is the data here, so it is the fill's opacity.
            lab.el(quad, "rect", { x: x - 4, y: y, width: 8, height: 4, fill: accent, "fill-opacity": alpha.toFixed(2) });
            lab.el(quad, "rect", { x: 690, y: y, width: 40, height: 4, fill: accent, "fill-opacity": alpha.toFixed(2) });
            hidden = hidden || gap < 0;
            most = Math.max(most, alpha);
            least = Math.min(least, alpha);
            if (gap >= 0 && gap < nearest) {
                nearest = gap;
                atEdge = alpha;
            }
        }
        lab.el(quad, "text", { x: x, y: 250, class: "mid small t-hot", text: "quad" });
        const crosses = hidden && nearest < Infinity;
        if (crosses)
            edgeOut.set(atEdge.toFixed(2), atEdge < 0.2 ? "ok" : "bad");
        else
            edgeOut.set("no contact");
        mostOut.set(most.toFixed(2));
        hardTask.reach(crosses && atEdge === 1);
        nearTask.reach(!hidden && least < 0.9);
        faintTask.reach(depth.value <= wallDepth(Y0) && most < 0.5);
        if (nearest === Infinity)
            note.set("The whole quad is behind the wall, so the depth test drops all of it.");
        else if (!hidden && least === 1)
            note.set("The quad is in front of the wall, and farther from it than the softness: nothing fades.");
        else if (!hidden)
            note.set("The quad does not touch the wall, but its upper part is closer to it than the softness, so it fades already.");
        else if (softness.value === 0)
            note.set("Hard: the quad is full until the depth test cuts it, so a sharp line shows where it goes into the wall.", "bad");
        else
            note.set(`Soft: alpha = (scene depth − particle depth) / ${softness.value.toFixed(2)} m. It is 0 at the wall, so there is no line.`, "ok");
    });
});
