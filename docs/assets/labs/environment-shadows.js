// Labs of docs/guides/environment-shadows.html.

// A house cut from the side. Every cell of a grid asks one direction a frame whether it sees the sky there, and keeps
// the share of open answers. In the picture's plane there are 32 directions; the engine has 64 over a sphere.
RasmLab.register("ask-the-sky", function (lab) {
    const CELL = 20;
    const COLUMNS = 38;
    const ROWS = 15;
    const DIRECTIONS = 32;
    const svg = lab.svg(COLUMNS * CELL, ROWS * CELL + 24, "A house and a tree cut from the side, on a grid of cells. A cell is bright when it sees much of the sky and dark when roofs and walls hide it.");
    const frames = lab.slider({ label: "Frames", min: 1, max: DIRECTIONS, step: 1, value: 4, format: function (v) { return String(v); } });
    const order = lab.choice({ label: "Order", options: [{ value: "row", label: "one after the other" }, { value: "spread", label: "spread" }], value: "row" });
    const hatch = lab.toggle({ label: "A hole in the roof", value: false });
    const openOut = lab.readout("of the directions are open at the point");
    const errorOut = lab.readout("mean error of a cell, against all 32");
    const frameOut = lab.readout("questions in this frame");
    const note = lab.note();
    const taskRow = lab.task("Keep the order, and bring the mean error under 3 points. How many frames does it take?");
    const taskSpread = lab.task("Do it in at most 8 frames.");
    const taskHatch = lab.task("Find a place inside that the hole makes at least twice as bright, with all 32 directions asked.");

    const GROUND = ROWS * CELL;
    function boxes(hole) {
        const list = [
            { x: 200, y: 120, w: 10, h: 180 },                  // the left wall
            { x: 430, y: 120, w: 10, h: 100 },                  // the right wall, over a door
            { x: 300, y: 210, w: 130, h: 10 },                  // a floor inside
            { x: 600, y: 110, w: 110, h: 80 },                  // a tree's crown
            { x: 650, y: 190, w: 10, h: 110 },                  // and its stem
        ];
        if (hole) list.push({ x: 180, y: 110, w: 70, h: 10 }, { x: 310, y: 110, w: 150, h: 10 });
        else list.push({ x: 180, y: 110, w: 280, h: 10 });
        return list;
    }
    function angleOf(k) { return (k + 0.5) * 2 * Math.PI / DIRECTIONS; }
    // Does the ray from a point to the sky meet the ground or a box?
    function isOpen(x, y, k, list) {
        const dx = Math.cos(angleOf(k));
        const dy = -Math.sin(angleOf(k));
        if (dy > 0) return false;                               // down: the ground, which has no end here
        return !list.some(function (b) {
            const tx = [(b.x - x) / dx, (b.x + b.w - x) / dx];
            const ty = [(b.y - y) / dy, (b.y + b.h - y) / dy];
            const enter = Math.max(Math.min(tx[0], tx[1]), Math.min(ty[0], ty[1]));
            const leave = Math.min(Math.max(tx[0], tx[1]), Math.max(ty[0], ty[1]));
            return leave > Math.max(enter, 0);
        });
    }
    // The bits of i turned around: any few in a row are far apart.
    function directionOf(i) {
        if (order.value === "row") return i;
        let turned = 0;
        for (let bit = 0; bit < 5; bit++) turned |= ((i >> bit) & 1) << (4 - bit);
        return turned;
    }
    function shareAt(x, y, count, list) {
        let open = 0;
        for (let i = 0; i < count; i++) open += isOpen(x, y, directionOf(i), list) ? 1 : 0;
        return open / count;
    }
    // By hole: what each cell knows with every direction asked.
    const complete = [false, true].map(function (hole) {
        const list = boxes(hole);
        return Array.from({ length: COLUMNS * ROWS }, function (_, i) {
            let open = 0;
            for (let k = 0; k < DIRECTIONS; k++) open += isOpen((i % COLUMNS + 0.5) * CELL, (Math.floor(i / COLUMNS) + 0.5) * CELL, k, list) ? 1 : 0;
            return open / DIRECTIONS;
        });
    });

    const cells = lab.el(svg, "g");
    const rects = Array.from({ length: COLUMNS * ROWS }, function (_, i) {
        return lab.el(cells, "rect", { x: i % COLUMNS * CELL, y: Math.floor(i / COLUMNS) * CELL, width: CELL - 1, height: CELL - 1 });
    });
    const rays = lab.el(svg, "g");
    const walls = lab.el(svg, "g");
    lab.el(svg, "line", { x1: 0, y1: GROUND, x2: COLUMNS * CELL, y2: GROUND, class: "surface" });
    const now = lab.el(svg, "text", { x: 8, y: GROUND + 18, class: "small" });
    const point = lab.handle(svg, { x: 330, y: 270, minX: 12, maxX: COLUMNS * CELL - 12, minY: 12, maxY: GROUND - 10, label: "The place to look from" });

    lab.draw(function () {
        const list = boxes(hatch.value);
        const count = frames.value;
        lab.clear(walls);
        list.forEach(function (b) { lab.el(walls, "rect", { x: b.x, y: b.y, width: b.w, height: b.h, class: "solid" }); });
        let error = 0;
        rects.forEach(function (rect, i) {
            const value = shareAt((i % COLUMNS + 0.5) * CELL, (Math.floor(i / COLUMNS) + 0.5) * CELL, count, list);
            error += Math.abs(value - complete[hatch.value ? 1 : 0][i]);
            const gray = Math.round(255 * Math.pow(Math.min(2 * value, 1), 1 / 2.2));
            lab.set(rect, { fill: `rgb(${gray},${gray},${gray})` });
        });
        error = 100 * error / rects.length;
        lab.clear(rays);
        for (let i = 0; i < count; i++) {
            const k = directionOf(i);
            const open = isOpen(point.x, point.y, k, list);
            const last = i === count - 1;
            const far = last ? 70 : 46;
            lab.el(rays, "line", { x1: point.x, y1: point.y, x2: (point.x + far * Math.cos(angleOf(k))).toFixed(1), y2: (point.y - far * Math.sin(angleOf(k))).toFixed(1), class: `arrow ${open ? "ok" : "bad"}${last ? " thick" : ""}` });
        }
        lab.set(now, { text: `Frame ${count}: every cell asks the direction ${(angleOf(directionOf(count - 1)) * 180 / Math.PI).toFixed(0)}° (the thick line). Drag the point.` });
        const open = shareAt(point.x, point.y, count, list);
        openOut.set(`${(100 * open).toFixed(0)} %`);
        errorOut.set(`${error.toFixed(1)} points`, error < 3 ? "ok" : "bad");
        frameOut.set(String(COLUMNS * ROWS));
        if (error < 3 && count <= 8) note.set("A few directions that are far apart already say what all of them say. The rest only makes it finer.", "ok");
        else if (error < 3) note.set("Every cell has asked nearly the whole circle, so the order no longer matters.", "ok");
        else if (order.value === "row") note.set("The cells have asked only one side so far. They take it for the whole sky.", "bad");
        else note.set("The directions are spread, but there are too few of them yet.", "bad");
        taskRow.reach(order.value === "row" && error < 3);
        taskSpread.reach(order.value === "spread" && count <= 8 && error < 3);
        const inside = point.x > 212 && point.x < 428 && point.y > 122;
        const before = shareAt(point.x, point.y, DIRECTIONS, boxes(false));
        taskHatch.reach(hatch.value && count === DIRECTIONS && inside && open > 0 && open >= 2 * before);
        lab.probe = { error: error, open: open };
    });
});

// What a cell keeps of its sky: the share that is open and the mean open direction. An opening between two long edges
// has an exact answer for every surface, so the guess from those four numbers can be held against it.
RasmLab.register("lean", function (lab) {
    const svg = lab.svg(760, 330, "A cell in the middle with the open part of its sky as a light fan. An arrow shows where the open part leans to. A small surface at the cell faces the direction of its normal.");
    const normal = lab.slider({ label: "The surface faces", min: 0, max: 355, step: 5, value: 90, format: function (v) { return `${v}°`; } });
    const exactOut = lab.readout("of the sky's light arrives, exactly");
    const guessOut = lab.readout("arrives by the formula");
    const keptOut = lab.readout("what the cell keeps: open share, lean");
    const note = lab.note();
    const taskDown = lab.task("Open the whole upper half, 0° to 180°. What does a ceiling get, which faces 270°?");
    const taskOff = lab.task("Find an opening and a surface for which the formula is wrong by 9 points or more.");

    const CX = 380;
    const CY = 170;
    const R = 122;
    const fan = lab.el(svg, "path", { class: "light o-50" });
    const rest = lab.el(svg, "path", { class: "shade o-25" });
    const leanLine = lab.el(svg, "line", { class: "arrow hot thick", "marker-end": "url(#ah-hot)" });
    const leanText = lab.el(svg, "text", { class: "small t-hot halo" });
    const surface = lab.el(svg, "line", { class: "surface" });
    const normalLine = lab.el(svg, "line", { class: "arrow", "marker-end": "url(#ah)" });
    lab.el(svg, "circle", { cx: CX, cy: CY, r: 5, class: "accent" });
    lab.el(svg, "text", { x: 20, y: 26, class: "small", text: "Drag the two edges of the opening." });
    function at(angle, r) { return [CX + r * Math.cos(angle), CY - r * Math.sin(angle)]; }
    const first = lab.handle(svg, { x: CX + R, y: CY, label: "The first edge of the opening" });
    const second = lab.handle(svg, { x: CX, y: CY - R, label: "The second edge of the opening" });
    const TURN = 2 * Math.PI;
    function angleOf(handle) { return Math.round(Math.atan2(CY - handle.y, handle.x - CX) * 36 / Math.PI) * Math.PI / 36; }
    function sector(from, to) {
        const p = at(from, R);
        const q = at(to, R);
        return `M${CX},${CY}L${p[0].toFixed(1)},${p[1].toFixed(1)}A${R},${R} 0 ${to - from > Math.PI ? 1 : 0} 0 ${q[0].toFixed(1)},${q[1].toFixed(1)}z`;
    }
    // The light through an opening between two long edges on a surface that faces angle n: half of the sines' difference.
    function exact(from, to, n) {
        let sum = 0;
        for (let turn = -2; turn <= 2; turn++) {
            const a = Math.max(from - n + turn * TURN, -Math.PI / 2);
            const b = Math.min(to - n + turn * TURN, Math.PI / 2);
            if (b > a) sum += (Math.sin(b) - Math.sin(a)) / 2;
        }
        return sum;
    }

    lab.draw(function () {
        const from = angleOf(first);
        const to = from + ((angleOf(second) - from) % TURN + TURN) % TURN;
        const n = normal.value * Math.PI / 180;
        lab.set(fan, { d: sector(from, to) });
        lab.set(rest, { d: sector(to, from + TURN) });
        const open = (to - from) / TURN;
        const lean = [(Math.sin(to) - Math.sin(from)) / 8, (Math.cos(from) - Math.cos(to)) / 8];
        const length = Math.hypot(lean[0], lean[1]);
        const guess = lab.clamp(open + 2 * (lean[0] * Math.cos(n) + lean[1] * Math.sin(n)), 0, 1);
        const truth = exact(from, to, n);
        const tip = [CX + lean[0] * 360, CY - lean[1] * 360];
        lab.set(leanLine, { x1: CX, y1: CY, x2: tip[0].toFixed(1), y2: tip[1].toFixed(1), opacity: length > 0.01 ? 1 : 0 });
        lab.set(leanText, { x: (tip[0] + 8).toFixed(1), y: (tip[1] - 4).toFixed(1), text: length > 0.01 ? "lean" : "" });
        const side = [Math.sin(n) * 40, Math.cos(n) * 40];
        lab.set(surface, { x1: CX - side[0], y1: CY - side[1], x2: CX + side[0], y2: CY + side[1] });
        const end = at(n, 74);
        lab.set(normalLine, { x1: CX, y1: CY, x2: end[0].toFixed(1), y2: end[1].toFixed(1) });
        exactOut.set(`${(100 * truth).toFixed(0)} %`);
        const off = 100 * Math.abs(guess - truth);
        guessOut.set(`${(100 * guess).toFixed(0)} %`, off < 5 ? "ok" : "bad");
        keptOut.set(`${open.toFixed(2)}, ${length.toFixed(2)}`);
        if (off < 1) note.set("Exact. An opening that ends at a wall or at the ground is the formula's best case.", "ok");
        else if (off < 5) note.set("Close. Four numbers stand for the whole sky of the cell.", "ok");
        else if (guess < truth) note.set("The opening is narrow and the surface faces it. The smooth formula spreads its light over more directions, so this surface gets too little.", "bad");
        else note.set("The smooth formula sends some of the light to where the opening is not.", "bad");
        taskDown.reach(Math.abs(from) < 0.01 && Math.abs(to - Math.PI) < 0.01 && normal.value === 270);
        taskOff.reach(off >= 9);
        lab.probe = { exact: truth, guess: guess };
    });
});
