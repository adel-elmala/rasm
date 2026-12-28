// Labs of docs/guides/point-clouds.html.

// A seeded random number generator, so a lab draws the same points every time.
function makePointRandom(seed) {
    let state = seed >>> 0;
    return function () {
        state = (state + 0x6D2B79F5) >>> 0;
        let t = state;
        t = Math.imul(t ^ (t >>> 15), t | 1);
        t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
        return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
}

// The first k points of a chunk of 1024 in three orders: as a scanner wrote them (rows), shuffled at random, and the
// Morton order read in bit-reversed steps (the page's rule). An 8 x 8 grid counts the cells the prefix leaves empty.
RasmLab.register("prefix-order", function (lab) {
    const W = 760;
    const H = 330;
    const N = 1024;
    const BITS = 10;
    const SIDE = 300;
    const CELLS = 8;
    const svg = lab.svg(W, H, "A square chunk of 1024 points. The first k points of the chosen order are drawn full, the others faint, over an 8 by 8 grid whose empty cells are marked.");
    const order = lab.choice({ label: "Order", options: [{ value: "rows", label: "as scanned (rows)" }, { value: "random", label: "random shuffle" }, { value: "morton", label: "Morton, bit-reversed" }], value: "rows" });
    const count = lab.slider({ label: "Points drawn (the prefix k)", min: 16, max: N, step: 1, value: 64 });
    const emptyOut = lab.readout("empty cells of 64");
    const shareOut = lab.readout("share of the chunk drawn");
    const note = lab.note();
    const taskFew = lab.task("Leave no cell empty with only 64 points.");
    const taskRandom = lab.task("Do the same with the random shuffle. How many points does it take?");

    // Points on a jittered grid, written row by row, as a scan line would.
    const random = makePointRandom(7);
    const points = [];
    for (let y = 0; y < 32; ++y) {
        for (let x = 0; x < 32; ++x)
            points.push({ x: (x + 0.15 + 0.7 * random()) / 32, y: (y + 0.15 + 0.7 * random()) / 32 });
    }
    function spread(v) {
        let x = v & 0xFFFF;
        let result = 0;
        for (let i = 0; i < 16; ++i)
            result |= ((x >> i) & 1) << (2 * i);
        return result >>> 0;
    }
    function reverse(v, bits) {
        let r = 0;
        for (let i = 0; i < bits; ++i)
            r |= ((v >> i) & 1) << (bits - 1 - i);
        return r;
    }
    const orders = { rows: [], random: [], morton: [] };
    for (let i = 0; i < N; ++i)
        orders.rows.push(i);
    orders.random = orders.rows.slice();
    const shuffle = makePointRandom(11);
    for (let i = N - 1; i > 0; --i) {
        const j = Math.floor(shuffle() * (i + 1));
        const t = orders.random[i];
        orders.random[i] = orders.random[j];
        orders.random[j] = t;
    }
    const sorted = orders.rows.slice().sort(function (a, b) {
        const ca = spread(Math.round(points[a].x * 65535)) | (spread(Math.round(points[a].y * 65535)) << 1);
        const cb = spread(Math.round(points[b].x * 65535)) | (spread(Math.round(points[b].y * 65535)) << 1);
        return (ca >>> 0) - (cb >>> 0);
    });
    for (let i = 0; i < N; ++i)
        orders.morton.push(sorted[reverse(i, BITS)]);

    const left = (W - SIDE) / 2;
    const top = 15;
    lab.el(svg, "rect", { x: left, y: top, width: SIDE, height: SIDE, class: "paper" });
    const cellGroup = lab.el(svg, "g", {});
    let grid = "";
    for (let i = 1; i < CELLS; ++i)
        grid += "M" + (left + i * SIDE / CELLS) + "," + top + " V" + (top + SIDE) + " M" + left + "," + (top + i * SIDE / CELLS) + " H" + (left + SIDE) + " ";
    lab.el(svg, "path", { d: grid, class: "grid" });
    const dots = [];
    for (let i = 0; i < N; ++i)
        dots.push(lab.el(svg, "circle", { cx: left + points[i].x * SIDE, cy: top + points[i].y * SIDE, r: 2.2 }));
    lab.el(svg, "text", { x: left - 14, y: top + 14, class: "end small t-faint", text: "the chunk" });
    lab.el(svg, "text", { x: left + SIDE + 14, y: top + SIDE - 6, class: "small t-faint", text: "faint: not drawn" });

    lab.draw(function () {
        const list = orders[order.value];
        const k = Math.round(count.value);
        const drawn = new Array(N).fill(false);
        for (let i = 0; i < k; ++i)
            drawn[list[i]] = true;
        const counts = new Array(CELLS * CELLS).fill(0);
        for (let i = 0; i < N; ++i) {
            lab.set(dots[i], { class: drawn[i] ? "gpu" : "gpu o-25", r: drawn[i] ? 2.6 : 1.4 });
            if (drawn[i])
                ++counts[Math.min(CELLS - 1, Math.floor(points[i].y * CELLS)) * CELLS + Math.min(CELLS - 1, Math.floor(points[i].x * CELLS))];
        }
        lab.clear(cellGroup);
        let empty = 0;
        for (let c = 0; c < CELLS * CELLS; ++c) {
            if (counts[c] > 0)
                continue;
            ++empty;
            lab.el(cellGroup, "rect", { x: left + (c % CELLS) * SIDE / CELLS, y: top + Math.floor(c / CELLS) * SIDE / CELLS, width: SIDE / CELLS, height: SIDE / CELLS, class: "bad o-25" });
        }
        emptyOut.set(String(empty), empty === 0 ? "ok" : "bad");
        shareOut.set((100 * k / N).toFixed(1) + " %");
        if (empty === 0)
            note.set("Every cell has a point: the prefix is an even sample, so the chunk looks whole at this size.", "ok");
        else if (order.value === "morton")
            note.set("A prefix shorter than 64 points cannot fill 64 cells; from 64 points on this order leaves none empty.", "ok");
        else
            note.set(order.value === "rows" ? "The prefix is the first rows only: the rest of the chunk is missing." : "Random points clump and leave holes, even when there are many more points than cells.", "bad");
        taskFew.reach(empty === 0 && k === 64);
        taskRandom.reach(order.value === "random" && empty === 0);
    });
});

// How many points a chunk keeps, for a flat chunk of 32 x 32 m seen from above: k = density * D^2 / area, with D the
// chunk's sphere on screen (measured at its point nearest the camera) and area pi / 4 of a point's square, at most the
// chunk's points. The canvas draws the chunk's first k points in the page's order (Morton, bit-reversed) at their real
// pixels: a point of 2 pixels takes the pixels whose centre its square holds. The page's worked example uses the start
// values (200 m, density 2), so its numbers change with them.
RasmLab.register("point-density", function (lab) {
    const W = 760;
    const H = 330;
    const VIEW = 160;       // the canvas shows at most this many of the screen's pixels a side
    const ZOOM = 2;         // each drawn this large
    const SIDE = 256;
    const TOTAL = SIDE * SIDE;
    const CHUNK = 32;
    const RADIUS = CHUNK * Math.SQRT2 / 2;
    const PIXELS_PER_METRE = 1080 / (2 * Math.tan(Math.PI / 6));    // at 1 m, a window 1080 high with 60 degrees
    const SIZE = 2;
    const ctx = lab.canvas(W, H, "A flat square chunk of points seen from above, drawn with as many points as the density rule keeps. Pixels of the chunk that no point covers are marked.");
    const distance = lab.slider({ label: "Camera to the chunk's centre", min: 40, max: 600, step: 10, value: 200, format: function (v) { return v + " m"; } });
    const density = lab.choice({ label: "Density", options: ["0.5", "1", "2", "4"], value: "2" });
    const diameterOut = lab.readout("D, the chunk's sphere on screen");
    const keptOut = lab.readout("points the chunk draws, of 65 536");
    const holesOut = lab.readout("of its pixels are empty");
    const note = lab.note();
    const taskLow = lab.task("Move to 400 m and find the lowest density that leaves no hole.");
    const taskSparse = lab.task("Open holes that no density can close.");

    const random = makePointRandom(7);
    const xs = new Float64Array(TOTAL);
    const ys = new Float64Array(TOTAL);
    const codes = new Float64Array(TOTAL);
    function spread(v) {
        let result = 0;
        for (let i = 0; i < 16; ++i)
            result += ((v >> i) & 1) * Math.pow(4, i);
        return result;
    }
    for (let i = 0; i < TOTAL; ++i) {
        xs[i] = (i % SIDE + random()) / SIDE;
        ys[i] = (Math.floor(i / SIDE) + random()) / SIDE;
        codes[i] = spread(Math.round(xs[i] * 65535)) + 2 * spread(Math.round(ys[i] * 65535));
    }
    const sorted = new Uint32Array(TOTAL).map(function (value, i) { return i; });
    sorted.sort(function (a, b) { return codes[a] - codes[b]; });
    const order = new Uint32Array(TOTAL);
    for (let i = 0; i < TOTAL; ++i) {
        let reversed = 0;
        for (let bit = 0; bit < 16; ++bit)
            reversed |= ((i >> bit) & 1) << (15 - bit);
        order[i] = sorted[reversed];
    }

    lab.draw(function () {
        const D = 2 * RADIUS * PIXELS_PER_METRE / (distance.value - RADIUS);
        const wanted = Math.ceil(parseFloat(density.value) * D * D / (0.785398 * SIZE * SIZE));
        const kept = Math.min(TOTAL, Math.max(1, wanted));
        const side = CHUNK * PIXELS_PER_METRE / distance.value;
        const covered = new Uint16Array(VIEW * VIEW);     // how many points wrote the pixel
        for (let i = 0; i < kept; ++i) {
            const cx = (xs[order[i]] - 0.5) * side + VIEW / 2;
            const cy = (ys[order[i]] - 0.5) * side + VIEW / 2;
            for (let y = Math.ceil(cy - SIZE / 2 - 0.5); y <= cy + SIZE / 2 - 0.5; ++y)
                for (let x = Math.ceil(cx - SIZE / 2 - 0.5); x <= cx + SIZE / 2 - 0.5; ++x)
                    if (x >= 0 && y >= 0 && x < VIEW && y < VIEW)
                        ++covered[y * VIEW + x];
        }
        ctx.fillStyle = lab.css("--bg-soft");
        ctx.fillRect(0, 0, W, H);
        const left = (W - VIEW * ZOOM) / 2;
        const top = (H - VIEW * ZOOM) / 2;
        const fill = lab.css("--gpu");
        const hole = lab.css("--bad");
        let pixels = 0;
        let empty = 0;
        for (let y = 0; y < VIEW; ++y) {
            for (let x = 0; x < VIEW; ++x) {
                if (Math.max(Math.abs(x + 0.5 - VIEW / 2), Math.abs(y + 0.5 - VIEW / 2)) > side / 2)
                    continue;
                ++pixels;
                empty += covered[y * VIEW + x] ? 0 : 1;
                ctx.fillStyle = covered[y * VIEW + x] ? fill : hole;
                ctx.globalAlpha = covered[y * VIEW + x] ? Math.min(1, 0.3 + 0.07 * covered[y * VIEW + x]) : 1;
                ctx.fillRect(left + x * ZOOM, top + y * ZOOM, ZOOM, ZOOM);
            }
        }
        ctx.globalAlpha = 1;
        ctx.fillStyle = lab.css("--fg-soft");
        ctx.font = "13px " + lab.css("--sans");
        ctx.fillText(side <= VIEW ? "the whole chunk:" : "the middle of the chunk:", 20, 30);
        ctx.fillText(Math.min(VIEW, Math.round(side)) + " × " + Math.min(VIEW, Math.round(side)) + " pixels of the screen", 20, 50);
        const all = kept === TOTAL;
        const share = 100 * empty / pixels;
        diameterOut.set(D.toFixed(0) + " px");
        keptOut.set(kept.toLocaleString("en-US").replace(/,/g, "\u00a0") + (all ? " (all)" : ""));
        holesOut.set(share.toFixed(share > 0 && share < 0.1 ? 2 : 1) + " %", empty === 0 ? "ok" : "bad");
        if (empty === 0 && all)
            note.set("Every point is drawn, and they cover the chunk.", "ok");
        else if (empty === 0)
            note.set("The first points cover the chunk. The others would cost time and change nothing.", "ok");
        else if (all)
            note.set("Every point is drawn and holes remain: the scan is too sparse for points of 2 pixels this close. Only bigger points can fill it.", "bad");
        else
            note.set("Holes: the chunk draws too few points for its size on screen. Raise the density.", "bad");
        taskLow.reach(distance.value === 400 && empty === 0 && density.value === "2");
        taskSparse.reach(wanted >= TOTAL && share >= 1);
    });
});

// The compute path on a 12 x 8 pixel patch: each point writes the pixels whose centre its square holds (its own centre
// snapped to 1/256 of a pixel, as the rasterizer snaps a triangle's corners), with a 64-bit max of depth << 32 | id, so
// the nearest point wins whatever the order the threads ran in, and the higher id on a tie, as a later triangle would.
// The clicked point also shows its triangle (corners -1, -1; 3, -1; -1, 3 of its square): the pixel stage keeps the
// same pixels, so the two paths draw the same picture.
RasmLab.register("compute-raster", function (lab) {
    const W = 760;
    const H = 330;
    const COLS = 12;
    const ROWS = 8;
    const CELL = 36;
    const left = 30;
    const top = 20;
    const svg = lab.svg(W, H, "A patch of 12 by 8 pixels. Seven points, each with a depth and an id, write the pixels whose centre lies in their square with a 64-bit max. Each pixel shows the id of the point that won it.");
    const size = lab.slider({ label: "Point size (pixels)", min: 1, max: 8, step: 0.25, value: 2, format: function (v) { return v.toFixed(2); } });
    const written = lab.slider({ label: "Points written so far", min: 0, max: 7, step: 1, value: 7 });
    const order = lab.choice({ label: "Order of the threads", options: [{ value: "id", label: "by id" }, { value: "reversed", label: "reversed" }, { value: "shuffled", label: "shuffled" }], value: "shuffled" });
    const touchedOut = lab.readout("pixel writes, for 96 pixels");
    const sameOut = lab.readout("same picture as by triangles");
    const note = lab.note();
    const taskHide = lab.task("Write all 7 points so that the farthest one, point 2, wins no pixel at all.");
    const taskOverdraw = lab.task("Make the points write more pixels than the patch has (96). This is why big points are slow by compute.");
    let picked = 3;

    // The points: a centre in pixels, a depth (reversed-Z: nearer is larger). Their index is their id.
    const points = [
        { x: 2.3, y: 2.6, depth: 0.40 }, { x: 3.1, y: 3.2, depth: 0.55 }, { x: 5.6, y: 4.1, depth: 0.30 }, { x: 6.2, y: 4.7, depth: 0.62 },
        { x: 8.4, y: 2.4, depth: 0.48 }, { x: 8.9, y: 3.0, depth: 0.48 }, { x: 4.4, y: 6.3, depth: 0.35 },
    ];
    const orders = { id: [0, 1, 2, 3, 4, 5, 6], reversed: [6, 5, 4, 3, 2, 1, 0], shuffled: [3, 0, 5, 2, 6, 4, 1] };
    const hues = ["gpu", "cpu", "mem", "shader", "ok", "accent", "bad"];

    // The pixels the compute path writes for a point of diameter d (rasterPoint): x from ceil(c - d/2 - 0.5) to
    // floor(c + d/2 - 0.5), at most ceil(d) + 1 columns and ceil(d) rows: a centre on the bottom side is left out, as by
    // the triangle.
    function pixelsOf(p, d) {
        const cx = Math.round(p.x * 256) / 256;
        const cy = Math.round(p.y * 256) / 256;
        const list = [];
        const x0 = Math.ceil(cx - d / 2 - 0.5);
        const y0 = Math.ceil(cy - d / 2 - 0.5);
        const x1 = Math.min(Math.floor(cx + d / 2 - 0.5), x0 + Math.ceil(d));
        const y1 = Math.min(Math.floor(cy + d / 2 - 0.5), y0 + Math.ceil(d) - 1);
        for (let y = y0; y <= y1; ++y)
            for (let x = x0; x <= x1; ++x)
                if (x >= 0 && y >= 0 && x < COLS && y < ROWS)
                    list.push([x, y]);
        return list;
    }
    // The triangle path: every pixel its triangle covers runs the fragment test at its centre (the point's square, edges
    // included, but not a centre on the triangle's bottom side: the top-left rule), then the depth test with
    // GREATER_OR_EQUAL, drawn in id order.
    function byTriangles(d) {
        const winner = new Array(COLS * ROWS).fill(-1);
        for (let i = 0; i < points.length; ++i) {
            const cx = Math.round(points[i].x * 256) / 256;
            const cy = Math.round(points[i].y * 256) / 256;
            for (let c = 0; c < COLS * ROWS; ++c) {
                const dx = (c % COLS + 0.5 - cx) / (d / 2);
                const dy = (Math.floor(c / COLS) + 0.5 - cy) / (d / 2);
                if (Math.abs(dx) > 1 || dy < -1 || dy >= 1)
                    continue;
                if (winner[c] < 0 || points[i].depth >= points[winner[c]].depth)
                    winner[c] = i;
            }
        }
        return winner;
    }

    const cells = [];
    const labels = [];
    for (let y = 0; y < ROWS; ++y) {
        for (let x = 0; x < COLS; ++x) {
            cells.push(lab.el(svg, "rect", { x: left + x * CELL, y: top + y * CELL, width: CELL, height: CELL, class: "paper" }));
            labels.push(lab.el(svg, "text", { x: left + x * CELL + CELL / 2, y: top + y * CELL + CELL / 2 + 4, class: "mid small mono", text: "" }));
        }
    }
    const triangle = lab.el(svg, "path", { class: "hot" });
    const square = lab.el(svg, "rect", { class: "arrow dashed nofill" });
    const dots = points.map(function (p, i) {
        const dot = lab.el(svg, "circle", { cx: left + p.x * CELL, cy: top + p.y * CELL, r: 6 });
        lab.clickable(dot, "Show the triangle of point " + i, function () { picked = i; });
        return dot;
    });
    const legendX = left + COLS * CELL + 24;
    lab.el(svg, "text", { x: legendX, y: top + 12, class: "small title", text: "point" });
    lab.el(svg, "text", { x: legendX + 60, y: top + 12, class: "small title", text: "depth (larger is nearer)" });
    const rows = points.map(function (p, i) {
        lab.el(svg, "rect", { x: legendX + 14, y: top + 25 + i * 20, width: 11, height: 11, class: hues[i] });
        lab.el(svg, "text", { x: legendX + 60, y: top + 34 + i * 20, class: "small mono", text: p.depth.toFixed(2) });
        return lab.el(svg, "text", { x: legendX, y: top + 34 + i * 20, class: "small mono", text: String(i) });
    });
    lab.el(svg, "text", { x: legendX, y: top + 34 + 7 * 20 + 10, class: "small t-faint", text: "a pixel keeps max(depth << 32 | id):" });
    lab.el(svg, "text", { x: legendX, y: top + 34 + 7 * 20 + 26, class: "small t-faint", text: "the nearest point, then the higher id" });

    lab.draw(function () {
        const d = size.value;
        const list = orders[order.value];
        const k = Math.round(written.value);
        const all = k === points.length;
        const word = new Array(COLS * ROWS).fill(-1);
        let touched = 0;
        for (let n = 0; n < k; ++n) {
            const i = list[n];
            for (const [x, y] of pixelsOf(points[i], d)) {
                ++touched;
                const w = word[y * COLS + x];
                if (w < 0 || points[i].depth > points[w].depth || (points[i].depth === points[w].depth && i > w))
                    word[y * COLS + x] = i;
            }
        }
        const reference = byTriangles(d);
        let same = true;
        for (let c = 0; c < COLS * ROWS; ++c) {
            const w = word[c];
            lab.set(cells[c], { class: w < 0 ? "paper" : hues[w] });
            lab.set(labels[c], { text: w < 0 ? "" : String(w) });
            if (w !== reference[c])
                same = false;
        }
        points.forEach(function (p, i) {
            const done = list.indexOf(i) < k;
            lab.set(dots[i], { class: hues[i] + " pick" + (done ? "" : " o-25") });
            lab.set(rows[i], { class: done ? "small mono" : "small mono t-faint" });
        });
        const p = points[picked];
        const r = d / 2 * CELL;
        const cx = left + p.x * CELL;
        const cy = top + p.y * CELL;
        lab.set(square, { x: cx - r, y: cy - r, width: 2 * r, height: 2 * r });
        lab.set(triangle, { d: "M" + (cx - r) + "," + (cy + r) + " L" + (cx + 3 * r) + "," + (cy + r) + " L" + (cx - r) + "," + (cy - 3 * r) + " Z" });
        touchedOut.set(String(touched));
        sameOut.set(all ? (same ? "yes" : "no") : "–", same ? "ok" : "bad");
        if (!all)
            note.set("Each thread writes its point's pixels with one atomic each. Points still to run: " + (points.length - k) + ".", "");
        else if (order.value !== "id")
            note.set("Another order, the same picture: the max keeps the nearest point, and the higher id on a tie (points 4 and 5).", "ok");
        else
            note.set("Every pixel holds the nearest point: the same pixels that the triangles cover, cut to their squares.", "ok");
        taskHide.reach(all && word.indexOf(2) < 0);
        taskOverdraw.reach(touched > COLS * ROWS);
    });
});
