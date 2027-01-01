// The lab of docs/guides/cutout-mips.html. It computes the rule of keepCoverage in src/rhi/mipChain.cpp on a 64 x 64 leaf
// texture: box-filtered mips, then each level's alpha scaled until its share of texels at the cutoff is level 0's. It
// counts texels, as the page does; RASM counts bilinear samples between them.
(function () {
    const SIZE = 64;
    const LEVELS = 7;

    // Leaves: small ellipses at fixed random places. 4 x 4 samples per texel give the edges their in-between alpha.
    function makeLeaves() {
        let seed = 11;
        function random() { seed = (seed * 16807) % 2147483647; return seed / 2147483647; }
        const leaves = [];
        for (let i = 0; i < 74; i++) leaves.push({ x: random() * SIZE, y: random() * SIZE, long: 3.2 + random() * 2.4, wide: 1 + random() * 0.9, turn: random() * Math.PI });
        const alpha = [];
        for (let y = 0; y < SIZE; y++) {
            for (let x = 0; x < SIZE; x++) {
                let inside = 0;
                for (let s = 0; s < 16; s++) {
                    const px = x + (s % 4 + 0.5) / 4;
                    const py = y + (Math.floor(s / 4) + 0.5) / 4;
                    for (const leaf of leaves) {
                        const dx = px - leaf.x;
                        const dy = py - leaf.y;
                        const u = (dx * Math.cos(leaf.turn) + dy * Math.sin(leaf.turn)) / leaf.long;
                        const v = (dy * Math.cos(leaf.turn) - dx * Math.sin(leaf.turn)) / leaf.wide;
                        if (u * u + v * v < 1) { inside++; break; }
                    }
                }
                alpha.push(inside / 16);
            }
        }
        return alpha;
    }

    function makeMips(alpha) {
        const levels = [alpha];
        for (let size = SIZE / 2; size >= 1; size /= 2) {
            const last = levels[levels.length - 1];
            const next = [];
            for (let y = 0; y < size; y++) {
                for (let x = 0; x < size; x++) {
                    const at = y * 2 * size * 2 + x * 2;
                    next.push((last[at] + last[at + 1] + last[at + size * 2] + last[at + size * 2 + 1]) / 4);
                }
            }
            levels.push(next);
        }
        return levels;
    }

    function getShare(level, cutoff) {
        return level.filter(function (a) { return a >= cutoff - 1e-9; }).length / level.length;
    }

    // The alpha that as many texels reach as level 0 has at the cutoff, and the factor that moves it to the cutoff.
    function getScale(level, share, cutoff) {
        const sorted = level.slice().sort(function (a, b) { return b - a; });
        const count = Math.round(share * sorted.length);
        if (count === 0) return 0.98 * cutoff / Math.max(sorted[0], 1e-3);
        return cutoff / Math.max(sorted[count - 1], 1e-3);
    }

    RasmLab.register("leaf-mips", function (lab) {
        const TILE = 220;
        const STEP = 250;       // from one tile to the next
        const svg = lab.svg(760, 430, "The leaves cut out at the cutoff three times: from the full texture, from the chosen mip, and from the chosen mip with its coverage kept. Below, the share of the texels that each level draws, plain and kept.");
        const level = lab.slider({ label: "Mip level", min: 0, max: LEVELS - 1, step: 1, value: 3, format: function (v) { return `${v} (${SIZE >> v} × ${SIZE >> v})`; } });
        const cutoff = lab.slider({ label: "Cutoff", min: 0.1, max: 0.9, step: 0.05, value: 0.5, format: function (v) { return v.toFixed(2); } });
        const fullOut = lab.readout("of the full texture is drawn");
        const plainOut = lab.readout("of the plain mip");
        const keptOut = lab.readout("of the mip that keeps its coverage");
        const scaleOut = lab.readout("its alpha is scaled by");
        const note = lab.note();
        const taskLost = lab.task("Find the first level where the plain mip draws nothing at all.");
        const taskThick = lab.task("Plain mips can also do the opposite. Find a cutoff where a small level draws half as much again as the full texture.");
        const taskOne = lab.task("Go to a level where keeping the coverage cannot work, and find out why.");

        const mips = makeMips(makeLeaves());
        // The drawn texels of a level as one path, a rectangle per run of them.
        function paint(x0, values, scale, title, cls) {
            const size = Math.sqrt(values.length);
            const cell = TILE / size;
            let d = "";
            for (let y = 0; y < size; y++) {
                for (let x = 0; x < size; x++) {
                    const first = x;
                    while (x < size && values[y * size + x] * scale >= cutoff.value - 1e-9) x++;
                    if (x > first) d += `M${(x0 + first * cell).toFixed(2)},${(30 + y * cell).toFixed(2)}h${((x - first) * cell).toFixed(2)}v${cell.toFixed(2)}h${(-(x - first) * cell).toFixed(2)}z`;
                }
            }
            lab.el(svg, "text", { x: x0 + TILE / 2, y: 18, class: `mid small ${cls}` }).textContent = title;
            lab.el(svg, "rect", { x: x0, y: 30, width: TILE, height: TILE, class: "paper" });
            lab.el(svg, "path", { d: d, fill: "rgb(86,142,80)" });
        }

        lab.draw(function () {
            const share = getShare(mips[0], cutoff.value);
            const plain = mips.map(function (m) { return getShare(m, cutoff.value); });
            const scales = mips.map(function (m, i) { return i === 0 ? 1 : getScale(m, share, cutoff.value); });
            const kept = mips.map(function (m, i) { return getShare(m.map(function (a) { return Math.min(a * scales[i], 1); }), cutoff.value); });
            const at = level.value;

            lab.clear(svg);
            paint(20, mips[0], 1, "the full texture", "");
            paint(20 + STEP, mips[at], 1, `level ${at}, plain`, "t-bad");
            paint(20 + STEP * 2, mips[at], scales[at], `level ${at}, coverage kept`, "t-ok");
            const H = 100;
            const base = 398;
            lab.el(svg, "line", { x1: 60, y1: base - H * share, x2: 740, y2: base - H * share, class: "arrow dashed" });
            lab.el(svg, "text", { x: 54, y: base - H * share + 4, class: "end small" }).textContent = `${Math.round(share * 100)} %`;
            lab.el(svg, "line", { x1: 60, y1: base, x2: 740, y2: base, class: "arrow" });
            for (let i = 0; i < LEVELS; i++) {
                const x = 80 + i * 94;
                lab.el(svg, "rect", { x: x, y: base - H * plain[i], width: 30, height: H * plain[i] + 0.01, class: "bad" });
                lab.el(svg, "rect", { x: x + 34, y: base - H * kept[i], width: 30, height: H * kept[i] + 0.01, class: "ok" });
                lab.el(svg, "text", { x: x + 32, y: base + 20, class: i === at ? "mid title" : "mid small" }).textContent = `level ${i}`;
            }

            const percent = function (v) { return `${Math.round(v * 100)} %`; };
            fullOut.set(percent(share));
            plainOut.set(percent(plain[at]), Math.abs(plain[at] - share) < 0.06 ? "ok" : "bad");
            keptOut.set(percent(kept[at]), Math.abs(kept[at] - share) < 0.06 ? "ok" : "bad");
            scaleOut.set(`× ${scales[at].toFixed(2)}`);
            if (at === LEVELS - 1) note.set("One texel is drawn or not: 0 % or 100 %. No factor makes it a third. Here only several samples per pixel help.", "bad");
            else if (plain[at] < share * 0.5) note.set("The mean of a leaf and the air around it is under the cutoff. The leaf is gone, although its alpha is still in the texture.", "bad");
            else if (plain[at] > share * 1.3) note.set("With a low cutoff even a texel with a little leaf in it is drawn, so the tree gets thicker.", "bad");
            else if (at === 0) note.set("Level 0 is the full texture. It stays as it is.", "ok");
            else note.set("The plain mip is still near the full texture.", "ok");
            let first = 1;
            while (first < LEVELS && plain[first] > 0) first++;
            taskLost.reach(at === first && cutoff.value >= 0.45);
            taskThick.reach(at >= 2 && at < LEVELS - 1 && plain[at] >= share * 1.5);
            taskOne.reach(at === LEVELS - 1);
        });
    });

    if (typeof window === "undefined") globalThis.cutoutMips = { makeLeaves, makeMips, getShare, getScale };
})();
