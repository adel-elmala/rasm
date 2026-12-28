// Labs of docs/guides/large-world-precision.html.

// A house a few metres from a camera that is far from the world's origin, seen from the camera (render space), two
// ways: with plain floats (each world position rounded to a float, then the camera subtracted) and with the high/low
// split (each position as a float plus the float of what it left over, subtracted part by part). Math.fround rounds
// to a 32-bit float, as the GPU does. The page's worked example uses the start values (the Earth's radius, the camera
// not moved, the roof's top), so its numbers change with them.
RasmLab.register("float-split", function (lab) {
    const svg = lab.svg(760, 340, "Two panels with the same house seen from the camera. Left: plain floats, where the house's corners snap to the float steps of its world position. Right: the high/low split, where the house keeps its shape.");
    const PLACES = [
        { d: 1, name: "1 m" },
        { d: 100, name: "100 m" },
        { d: 1e4, name: "10 km, a town" },
        { d: 1e5, name: "100 km" },
        { d: 1e6, name: "1000 km, a country" },
        { d: 6378137, name: "6378 km, the Earth's radius" },
        { d: 3.844e8, name: "384 400 km, the Moon" },
        { d: 1.496e11, name: "150 million km, the Sun" },
        { d: 1.43e12, name: "1.4 billion km, Saturn" }
    ];
    const place = lab.slider({ label: "Distance from the origin", min: 0, max: PLACES.length - 1, step: 1, value: 5, format: function (v) { return PLACES[v].name; } });
    const nudge = lab.slider({ label: "Move the camera (m)", min: 0, max: 1, step: 0.01, value: 0, format: function (v) { return v.toFixed(2) + " m"; } });
    const stepOut = lab.readout("largest float step there");
    const floatOut = lab.readout("plain floats: worst corner");
    const splitOut = lab.readout("high/low split: worst corner");
    const note = lab.note();
    const taskFirst = lab.task("Find the nearest place where plain floats are off by more than a centimetre.");
    const taskSplit = lab.task("Find a place where even the split is off by more than a millimetre.");

    const SCALE = 52;                                   // pixels per metre
    const PANELS = [{ x: 10, title: "Plain floats", cls: "bad" }, { x: 390, title: "High/low split", cls: "ok" }];
    const DIRECTION = [0.6, 0.8];                       // where the camera is, seen from the origin
    const HOUSE = [[-1, -1.1], [1, -1.1], [1, 0.3], [0, 1.1], [-1, 0.3]];
    const OFFSET = [3.37, 1.21];                        // the house's centre, from the camera

    const shapes = [];
    PANELS.forEach(function (panel, i) {
        lab.el(svg, "rect", { x: panel.x, y: 10, width: 360, height: 300, rx: 8, class: "zone" });
        lab.el(lab.el(lab.el(svg, "defs"), "clipPath", { id: "lab-split-clip-" + i }), "rect", { x: panel.x + 1, y: 40, width: 358, height: 269 });
        lab.el(svg, "text", { x: panel.x + 14, y: 30, class: "title", text: panel.title });
        const cx = panel.x + 180;
        const cy = 175;
        const group = lab.el(svg, "g", { "clip-path": "url(#lab-split-clip-" + i + ")" });
        lab.el(group, "polygon", { points: HOUSE.map(function (p) { return (cx + p[0] * SCALE) + "," + (cy - p[1] * SCALE); }).join(" "), class: "solid o-25" });
        const lattice = i === 0 ? lab.el(group, "path", { class: "grid" }) : null;
        shapes.push({ lattice: lattice, polygon: lab.el(group, "polygon", { class: "arrow thick " + panel.cls }), cx: cx, cy: cy });
    });
    lab.el(svg, "text", { x: 380, y: 330, class: "mid small t-faint", text: "filled: where the house is (2 m wide); outline: where the GPU draws it; thin lines: the only places plain floats can reach" });

    // The lines of the places a plain float can land on, seen from the camera: multiples of the float step of each
    // coordinate. None when they are too close together to draw.
    function setLattice(shape, steps) {
        const lines = [];
        const halves = [180, 131];
        for (let a = 0; a < 2; a++) {
            if (steps[a] < 0.1) continue;
            const reach = halves[a] / SCALE;
            for (let k = Math.ceil((OFFSET[a] - reach) / steps[a]); k * steps[a] < OFFSET[a] + reach; k++) {
                const at = (k * steps[a] - OFFSET[a]) * SCALE;
                lines.push(a === 0 ? "M" + (shape.cx + at) + ",44V306" : "M" + (shape.cx - 176) + "," + (shape.cy - at) + "H" + (shape.cx + 176));
            }
        }
        lab.set(shape.lattice, { d: lines.join("") });
    }

    function floatStep(v) {
        return Math.pow(2, Math.floor(Math.log2(Math.abs(v))) - 23);
    }

    function split(v) {
        const high = Math.fround(v);
        return [high, Math.fround(v - high)];
    }

    function length(v) {
        if (v >= 1) return v.toFixed(v < 10 ? 2 : 0) + " m";
        if (v >= 1e-2) return (v * 1e2).toFixed(1) + " cm";
        if (v >= 1e-3) return (v * 1e3).toFixed(1) + " mm";
        return (v * 1e6).toFixed(2) + " µm";
    }

    lab.draw(function () {
        const d = PLACES[place.value].d;
        const camera = [DIRECTION[0] * d + nudge.value, DIRECTION[1] * d];
        let floatError = 0;
        let splitError = 0;
        const plain = [];
        const pairs = [];
        HOUSE.forEach(function (corner) {
            const local = [corner[0] + OFFSET[0], corner[1] + OFFSET[1]];
            const p = [];
            const q = [];
            for (let a = 0; a < 2; a++) {
                const world = camera[a] + local[a];
                p.push(Math.fround(Math.fround(world) - Math.fround(camera[a])) - OFFSET[a]);
                const w = split(world);
                const c = split(camera[a]);
                const high = Math.fround(w[0] - c[0]);
                const low = Math.fround(w[1] - c[1]);
                q.push(Math.fround(high + low) - OFFSET[a]);
            }
            floatError = Math.max(floatError, Math.hypot(p[0] - corner[0], p[1] - corner[1]));
            splitError = Math.max(splitError, Math.hypot(q[0] - corner[0], q[1] - corner[1]));
            plain.push(p);
            pairs.push(q);
        });
        [plain, pairs].forEach(function (points, i) {
            const shape = shapes[i];
            lab.set(shape.polygon, { points: points.map(function (p) { return (shape.cx + p[0] * SCALE) + "," + (shape.cy - p[1] * SCALE); }).join(" ") });
        });
        const steps = [floatStep(camera[0]), floatStep(camera[1])];
        const step = Math.max(steps[0], steps[1]);
        setLattice(shapes[0], steps);
        stepOut.set(length(step), step > 1e-3 ? "bad" : "gpu");
        floatOut.set(length(floatError), floatError > 1e-3 ? "bad" : "ok");
        splitOut.set(length(splitError), splitError > 1e-3 ? "bad" : "ok");
        if (splitError > 1e-3)
            note.set("Even the split loses millimetres this far out: a world this big needs an origin per region.", "bad");
        else if (step > 8)
            note.set("The step is wider than the house: with plain floats every corner lands where the camera is or a whole step away. The split keeps it within " + length(splitError) + ".", "bad");
        else if (floatError > 1e-2)
            note.set("Plain floats are off by " + length(floatError) + ": the house breaks, and it jumps as the camera moves. The split keeps it within " + length(splitError) + ".", "bad");
        else if (floatError > 1e-3)
            note.set("Plain floats are off by millimetres: close to the camera you begin to see it.", "bad");
        else
            note.set("This near the origin, both ways are exact to well under a millimetre.", "ok");
        taskFirst.reach(d === 1e6);
        taskSplit.reach(splitError > 1e-3);
    });
});
