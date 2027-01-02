// Labs of docs/guides/section-fill.html.

// A side view of a case with an empty cavity, a ball in it and a pin pressed through its right wall, cut by a vertical
// plane. The camera is on the left, and its rays are horizontal. The handle E is where one pixel's ray meets the plane:
// the faces behind it are counted, +1 for a back face and -1 for a front face. The page's worked example uses the start
// values: E = (6, 5).
RasmLab.register("section-count", function (lab) {
    const svg = lab.svg(760, 340, "A side view of a case with a cavity, a ball inside it and a pin through its right wall. A vertical plane cuts them. A horizontal ray starts at the point E on the plane, and each face that it meets is marked with plus 1 or minus 1. The plane is drawn thick where the count says that the cut is filled.");
    const open = lab.toggle({ label: "A hole in the case: no right side of the cavity", value: false });
    const facesOut = lab.readout("back faces − front faces behind E");
    const partsOut = lab.readout("parts that really hold E");
    const wrongOut = lab.readout("of this cut's pixels, wrong");
    const note = lab.note();
    const taskOverlap = lab.task("Find the place where two parts overlap: a count of 2.");
    const taskEmpty = lab.task("Put E in the empty cavity, with six faces behind it that add up to 0.");
    const taskWrong = lab.task("Make the hole. Then find a place in empty space that gets filled.");

    const SCALE = 40;
    const HEIGHT = 8;
    function sx(x) { return x * SCALE; }
    function sy(y) { return 10 + (HEIGHT - y) * SCALE; }

    // the parts, in units: y up
    const CASE = { x0: 5, x1: 15, y0: 1, y1: 7 };
    const CAVITY = { x0: 7, x1: 13, y0: 2, y1: 6 };
    const BALL = { x: 10, y: 4, r: 1.5 };
    const PIN = { x0: 12, x1: 18, y0: 4.6, y1: 5.4 };
    function within(box, y) { return y > box.y0 && y < box.y1; }

    // The faces that the horizontal ray at y meets, in order: side 1 for a back face, -1 for a front face.
    function getFaces(y, hole) {
        const faces = [];
        function add(x, side) { faces.push({ x: x, side: side }); }
        if (within(CASE, y)) {
            add(CASE.x0, -1);
            if (within(CAVITY, y)) {
                add(CAVITY.x0, 1);
                if (!hole) add(CAVITY.x1, -1);
            }
            add(CASE.x1, 1);
        }
        if (Math.abs(y - BALL.y) < BALL.r) {
            const half = Math.sqrt(BALL.r * BALL.r - (y - BALL.y) * (y - BALL.y));
            add(BALL.x - half, -1);
            add(BALL.x + half, 1);
        }
        if (within(PIN, y)) {
            add(PIN.x0, -1);
            add(PIN.x1, 1);
        }
        return faces.sort(function (a, b) { return a.x - b.x; });
    }
    function countBehind(faces, x) {
        return faces.reduce(function (sum, face) { return face.x > x ? sum + face.side : sum; }, 0);
    }
    // The parts that hold a point, from their shapes alone.
    function getParts(x, y) {
        const names = [];
        if (x > CASE.x0 && x < CASE.x1 && within(CASE, y) && !(x > CAVITY.x0 && x < CAVITY.x1 && within(CAVITY, y))) names.push("the case");
        if (Math.hypot(x - BALL.x, y - BALL.y) < BALL.r) names.push("the ball");
        if (x > PIN.x0 && x < PIN.x1 && within(PIN, y)) names.push("the pin");
        return names;
    }

    function rect(box) { return `M${sx(box.x0)},${sy(box.y1)}H${sx(box.x1)}V${sy(box.y0)}H${sx(box.x0)}Z`; }
    lab.el(svg, "path", { class: "cpu", "fill-rule": "evenodd", d: rect(CASE) + rect(CAVITY) });
    lab.el(svg, "circle", { class: "mem", cx: sx(BALL.x), cy: sy(BALL.y), r: BALL.r * SCALE });
    lab.el(svg, "path", { class: "shader", d: rect(PIN) });
    const holeLine = lab.el(svg, "line", { class: "paper", x1: sx(CAVITY.x1), x2: sx(CAVITY.x1), y1: sy(CAVITY.y1) + 2, y2: sy(CAVITY.y0) - 2 });
    const holeMark = lab.el(svg, "line", { class: "arrow bad dashed thick", x1: sx(CAVITY.x1), x2: sx(CAVITY.x1), y1: sy(CAVITY.y1), y2: sy(CAVITY.y0) });
    lab.el(svg, "text", { x: sx(5.15), y: sy(6.4), class: "small", text: "case" });
    lab.el(svg, "text", { x: sx(BALL.x), y: sy(3.1), class: "mid small", text: "ball" });
    lab.el(svg, "text", { x: sx(17.6), y: sy(4.25), class: "mid small", text: "pin" });
    lab.el(svg, "text", { x: sx(9.9), y: sy(2.2), class: "mid small", text: "empty cavity" });
    const cutSide = lab.el(svg, "rect", { class: "shade", x: 0, y: 0, height: 340 });
    const eye = lab.el(svg, "g");
    lab.el(eye, "circle", { cx: 16, cy: 0, r: 7, class: "solid" });
    lab.el(eye, "text", { x: 8, y: -14, class: "small halo", text: "camera" });
    const plane = lab.el(svg, "line", { class: "hot", y1: 0, y2: 340 });
    const caps = lab.el(svg, "g");
    const ray = lab.el(svg, "line", { class: "arrow", x2: 748, "marker-end": "url(#ah)" });
    const marks = lab.el(svg, "g");
    const e = lab.handle(svg, { x: sx(6), y: sy(5), label: "Move E: the plane and the pixel's ray", minX: sx(2), maxX: sx(18.5), minY: sy(7.7), maxY: sy(0.3) });
    const labelE = lab.el(svg, "text", { class: "title halo t-hot", text: "E" });

    lab.draw(function () {
        const x = e.x / SCALE;
        const y = HEIGHT - (e.y - 10) / SCALE;
        const hole = open.value;
        const faces = getFaces(y, hole);
        const behind = faces.filter(function (face) { return face.x > x; });
        const count = countBehind(faces, x);
        const parts = getParts(x, y);

        lab.set(cutSide, { width: e.x });
        lab.set(plane, { x1: e.x, x2: e.x });
        lab.set(ray, { x1: e.x, y1: e.y, y2: e.y });
        lab.set(eye, { transform: `translate(0,${e.y.toFixed(1)})` });
        lab.set(labelE, { x: e.x - 12, y: e.y - 12, class: "end title halo t-hot" });
        lab.set(holeLine, { class: hole ? "paper" : "hide" });
        lab.set(holeMark, { class: hole ? "arrow bad dashed thick" : "hide" });

        // every pixel of the cut, a twentieth of a unit high: what its count fills, against the parts themselves
        lab.clear(caps);
        const STEP = 0.05;
        let wrong = 0;
        let pixels = 0;
        let run = null;
        for (let k = 0; k <= HEIGHT / STEP; k++) {
            const at = (k + 0.5) * STEP;
            const filled = k < HEIGHT / STEP && countBehind(getFaces(at, hole), x) > 0;
            const inside = getParts(x, at).length > 0;
            if (k < HEIGHT / STEP && (filled || inside)) pixels += 1;
            if (k < HEIGHT / STEP && filled !== inside) wrong += 1;
            const kind = filled ? (inside ? "hot" : "bad") : "";
            if (run !== null && run.kind !== kind) {
                lab.el(caps, "rect", { class: run.kind === "hot" ? "accent" : "bad", x: e.x - 5, width: 10, y: sy(at - STEP / 2), height: (at - STEP / 2 - run.from) * SCALE });
                run = null;
            }
            if (run === null && kind !== "") run = { kind: kind, from: at - STEP / 2 };
        }

        // the faces on the ray, with their numbers in two rows where they are close
        lab.clear(marks);
        let lastX = -100;
        let low = false;
        faces.forEach(function (face) {
            const fx = sx(face.x);
            const counted = face.x > x;
            low = fx - lastX < 26 ? !low : false;
            lastX = fx;
            const color = face.side > 0 ? "gpu" : "cpu";
            lab.el(marks, "line", { class: counted ? `arrow ${color} thick` : "ghost", x1: fx, x2: fx, y1: e.y - 11, y2: e.y + 11 });
            if (counted) lab.el(marks, "text", { class: `mid title halo t-${color}`, x: fx, y: low ? e.y + 27 : e.y - 17, text: face.side > 0 ? "+1" : "−1" });
        });

        const back = behind.filter(function (face) { return face.side > 0; }).length;
        const front = behind.length - back;
        const right = (count > 0) === (parts.length > 0);
        facesOut.set(`${back} − ${front} = ${String(count).replace("-", "−")}`, right ? "ok" : "bad");
        partsOut.set(parts.length === 0 ? "none" : parts.join(" and "));
        wrongOut.set(pixels === 0 ? "0 %" : `${Math.round(100 * wrong / pixels)} %`, wrong > 0 ? "bad" : "ok");
        if (!right && count > 0) note.set(`The count is ${count}, so the pixel is filled. But E is in empty space: the ray never met the side that is missing.`, "bad");
        else if (!right) note.set(`The count is ${String(count).replace("-", "−")}, so the pixel stays hollow, although E is in ${parts.join(" and in ")}.`, "bad");
        else if (count === 0) note.set("The ray enters as often as it leaves. E is in empty space, so the pixel stays empty.", "ok");
        else if (count < 0) note.set("The count is below 0, which no closed part can give. The pixel stays empty, and that is right only by luck.", "bad");
        else if (count === 1) note.set(`The ray leaves once more than it enters. E is in ${parts[0]}, so the pixel is filled.`, "ok");
        else note.set(`The ray leaves ${count} times more than it enters: E is in ${parts.join(" and in ")} at once. They overlap here.`, "ok");

        taskOverlap.reach(!hole && count === 2);
        taskEmpty.reach(!hole && parts.length === 0 && behind.length === 6 && count === 0);
        taskWrong.reach(hole && parts.length === 0 && count > 0);
    });
});
