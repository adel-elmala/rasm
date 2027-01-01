// The labs of docs/guides/fog.html. They compute the rules of shaders/lib/fog.slang: the share of light that is left
// after a way through the fog, and the mean of a density that falls with the height. Lengths are in meters.
(function () {
    const AT_VISIBILITY = -Math.log(0.05);

    function getDensity(visibility) { return AT_VISIBILITY / visibility; }

    // The mean density along a straight ray, in parts of the density at the base: from one height to the other.
    function getMean(scaleHeight, from, to) {
        const falloff = scaleHeight > 0 ? 1 / scaleHeight : 0;
        const x = falloff * (to - from);
        const start = Math.exp(-falloff * from);
        if (Math.abs(x) < 0.01) return start * (1 - 0.5 * x);
        return (start - Math.exp(-falloff * to)) / x;
    }

    function getPercent(share) { return (share * 100).toFixed(share < 0.1 ? 1 : 0) + " %"; }

    // A row of houses that go into the fog. Each keeps the same share of what the one before it had.
    RasmLab.register("fog-distance", function (lab) {
        const svg = lab.svg(760, 250, "Eight towers in a row, each 100 meters behind the last, that fade into the gray of the fog. Under them a curve of the share of their light that is left.");
        const visibility = lab.slider({ label: "Visibility", min: 100, max: 2000, step: 20, value: 400, format: function (v) { return v + " m"; } });
        const near = lab.readout("House at 100 m");
        const far = lab.readout("Tower at 800 m");
        const note = lab.note();
        const task = lab.task("Hide the tower at 800 m (5 % or less), and keep 65 % or more of the house at 100 m.");
        const fog = [176, 184, 192];
        const thing = [38, 44, 58];
        lab.el(svg, "rect", { x: 20, y: 10, width: 720, height: 120, fill: "rgb(" + fog.join(",") + ")" });
        const towers = [];
        for (let i = 8; i >= 1; i--) {
            const x = 20 + 80 * i;
            const height = i === 1 ? 34 : (i === 8 ? 104 : 46 + (i * 37) % 30);
            towers.push({ distance: i * 100, body: lab.el(svg, "rect", { x: x - 22, y: 130 - height, width: 44, height: height }) });
        }
        lab.el(svg, "line", { x1: 20, y1: 130, x2: 740, y2: 130, class: "surface" });
        const curve = lab.el(svg, "path", { class: "arrow gpu thick" });
        const marks = [];
        for (let i = 1; i <= 8; i++) {
            marks.push({ distance: i * 100, text: lab.el(svg, "text", { x: 20 + 80 * i, class: "mid small halo" }), dot: lab.el(svg, "circle", { cx: 20 + 80 * i, r: 3, class: "gpu" }) });
            lab.el(svg, "text", { x: 20 + 80 * i, y: 242, class: "mid small t-faint", text: i * 100 + " m" });
        }
        lab.el(svg, "line", { x1: 20, y1: 224, x2: 740, y2: 224, class: "grid" });
        lab.draw(function () {
            const density = getDensity(visibility.value);
            const at = function (d) { return Math.exp(-density * d); };
            towers.forEach(function (tower) {
                const share = at(tower.distance);
                lab.set(tower.body, { fill: "rgb(" + thing.map(function (v, i) { return Math.round(v * share + fog[i] * (1 - share)); }).join(",") + ")" });
            });
            let path = "";
            for (let x = 0; x <= 720; x += 8) path += (x === 0 ? "M" : "L") + (20 + x) + "," + (224 - 66 * at(x / 0.8)).toFixed(1);
            lab.set(curve, { d: path });
            marks.forEach(function (mark) {
                const y = 224 - 66 * at(mark.distance);
                lab.set(mark.dot, { cy: y });
                lab.set(mark.text, { y: y - 8, text: getPercent(at(mark.distance)) });
            });
            near.set(getPercent(at(100)), at(100) >= 0.65 ? "ok" : "bad");
            far.set(getPercent(at(800)), at(800) <= 0.0501 ? "ok" : "bad");
            note.set("Every 100 m keep " + getPercent(at(100)) + " of what arrived there. At " + visibility.value + " m it is 5 %: that is what visibility means.");
            task.reach(at(800) <= 0.0501 && at(100) >= 0.65);
        });
    });

    // Fog with a height, from the side: the density along one ray, its mean, and what is left at its end.
    RasmLab.register("fog-height", function (lab) {
        const SCALE = 1.6;
        const LEFT = 60;
        const GROUND = 276;
        const svg = lab.svg(760, 410, "A valley from the side. The fog is thick at the ground and thin above. A ray goes from the eye on the left to a point on a tower at the right. Under it, the density along the ray and its mean.");
        const scaleHeight = lab.slider({ label: "Scale height", min: 0, max: 200, step: 5, value: 50, format: function (v) { return v === 0 ? "0: the same everywhere" : v + " m"; } });
        const visibility = lab.slider({ label: "Visibility at the ground", min: 50, max: 1000, step: 10, value: 200, format: function (v) { return v + " m"; } });
        const meanOut = lab.readout("Mean density on the ray");
        const wayOut = lab.readout("Length of the ray");
        const shareOut = lab.readout("Light that arrives");
        const note = lab.note();
        const over = lab.task("Get over the fog: see a point that is 300 m away or more with 80 % of its light, without a change of the sliders.");
        const level = lab.task("Make the ray level: the eye and the point at the same height, within 1 m.");
        const bands = [];
        for (let h = 0; h < 160; h += 5) bands.push({ height: h + 2.5, rect: lab.el(svg, "rect", { x: LEFT, y: GROUND - (h + 5) * SCALE, width: 660, height: 5 * SCALE, class: "shade" }) });
        lab.el(svg, "line", { x1: LEFT, y1: GROUND, x2: 720, y2: GROUND, class: "surface" });
        [0, 50, 100, 150].forEach(function (h) { lab.el(svg, "text", { x: LEFT - 8, y: GROUND - h * SCALE + 4, class: "end small t-faint", text: h + " m" }); });
        const tower = lab.el(svg, "rect", { x: LEFT + 300 * SCALE, y: GROUND - 120 * SCALE, width: 26, height: 120 * SCALE, class: "box" });
        lab.el(svg, "text", { x: LEFT + 300 * SCALE + 34, y: GROUND - 120 * SCALE + 12, class: "small halo", text: "a tower, 120 m" });
        const ray = lab.el(svg, "line", { class: "arrow hot thick" });
        const plot = lab.el(svg, "path", { class: "mem" });
        const meanLine = lab.el(svg, "line", { class: "arrow hot dashed" });
        const meanText = lab.el(svg, "text", { class: "small t-hot halo" });
        lab.el(svg, "line", { x1: LEFT, y1: 388, x2: 720, y2: 388, class: "grid" });
        lab.el(svg, "text", { x: LEFT, y: 404, class: "small t-faint", text: "the eye" });
        lab.el(svg, "text", { x: 720, y: 404, class: "end small t-faint", text: "the point" });
        lab.el(svg, "text", { x: LEFT, y: 302, class: "small", text: "how thick the fog is along the ray" });
        const eye = lab.handle(svg, { x: LEFT, y: GROUND - 20 * SCALE, label: "The eye", minX: LEFT, maxX: LEFT, minY: GROUND - 155 * SCALE, maxY: GROUND });
        const point = lab.handle(svg, { x: LEFT + 300 * SCALE, y: GROUND - 120 * SCALE, label: "The point it looks at", minX: LEFT + 20 * SCALE, maxX: LEFT + 400 * SCALE, minY: GROUND - 155 * SCALE, maxY: GROUND });
        lab.draw(function () {
            const H = scaleHeight.value;
            const from = (GROUND - eye.y) / SCALE;
            const to = (GROUND - point.y) / SCALE;
            const way = Math.hypot((point.x - eye.x) / SCALE, to - from);
            const mean = getMean(H, from, to);
            const share = Math.exp(-getDensity(visibility.value) * way * mean);
            const at = function (h) { return H > 0 ? Math.exp(-h / H) : 1; };
            bands.forEach(function (band) { lab.set(band.rect, { opacity: (0.75 * at(band.height)).toFixed(3) }); });
            lab.set(ray, { x1: eye.x, y1: eye.y, x2: point.x, y2: point.y });
            let path = "M" + LEFT + ",388";
            for (let i = 0; i <= 60; i++) path += "L" + (LEFT + 660 * i / 60).toFixed(1) + "," + (388 - 74 * at(from + (to - from) * i / 60)).toFixed(1);
            lab.set(plot, { d: path + "L720,388z" });
            const y = 388 - 74 * mean;
            lab.set(meanLine, { x1: LEFT, y1: y, x2: 720, y2: y });
            lab.set(meanText, { x: 560, y: y - 6, text: "the mean: " + mean.toFixed(3) });
            meanOut.set(mean.toFixed(3));
            wayOut.set(way.toFixed(0) + " m");
            shareOut.set(getPercent(share), share > 0.5 ? "ok" : (share < 0.05 ? "bad" : "gpu"));
            const isLevel = Math.abs(to - from) < 1;
            if (isLevel) note.set("A level ray: the same density all the way. The formula would divide 0 by 0 here, so it needs its second form.");
            else note.set("The area under the curve is the fog on the ray. The mean line has the same area under it, and the formula gives it at once: no steps.");
            over.reach(share >= 0.8 && way >= 300 && H === 50 && visibility.value === 200);
            level.reach(isLevel);
        });
    });
})();
