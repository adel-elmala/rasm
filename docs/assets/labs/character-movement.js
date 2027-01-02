// Labs of docs/guides/character-movement.html.

// Seen from above: a circle that a step leads into walls, and the pushes that bring it out.
RasmLab.register("push-out", function (lab) {
    const METER = 80;
    const RADIUS = 0.55 * METER;
    const BOXES = [
        { x: 110, y: 30, w: 420, h: 45 },                       // the long wall
        { x: 110, y: 30, w: 45, h: 250 },                       // the one around the corner
        { x: 300, y: 142, w: 50, h: 50 },                       // a column near the wall, with no room behind it
        { x: 560, y: 190, w: 90, h: 70 },                       // a block
    ];
    const svg = lab.svg(760, 310, "Walls, a column and a block from above. A dashed circle shows where a step leads. Arrows push it out of what it touches, and a green circle shows where it ends.");
    const passes = lab.slider({ label: "Times through the list of boxes", min: 1, max: 4, step: 1, value: 1 });
    const distanceOut = lab.readout("from the middle to the nearest box");
    const pushOut = lab.readout("pushed in all");
    const leftOut = lab.readout("still inside a box after that");
    const note = lab.note();
    const taskTwo = lab.task("Find a place from which two boxes push.");
    const taskInside = lab.task("Put the middle itself into a wall. Why does no arrow appear?");
    const taskAgain = lab.task("Find a place where one time through the list leaves the circle in a box, and two times do not.");

    const offsetFrom = function (box, p) {
        const nearest = { x: Math.min(Math.max(p.x, box.x), box.x + box.w), y: Math.min(Math.max(p.y, box.y), box.y + box.h) };
        const dx = p.x - nearest.x;
        const dy = p.y - nearest.y;
        return { nearest: nearest, dx: dx, dy: dy, length: Math.hypot(dx, dy) };
    };
    // The rule of the page: out of each box along the line from its nearest point, one box after the other.
    const pushAll = function (start, count) {
        const p = { x: start.x, y: start.y };
        const pushes = [];
        for (let pass = 0; pass < count; pass++) {
            BOXES.forEach(function (box) {
                const o = offsetFrom(box, p);
                if (o.length >= RADIUS || o.length <= 0) return;
                const scale = (RADIUS - o.length) / o.length;
                const from = { x: p.x, y: p.y };
                p.x += o.dx * scale;
                p.y += o.dy * scale;
                if (Math.hypot(p.x - from.x, p.y - from.y) > 0.05) pushes.push({ box: box, from: from, to: { x: p.x, y: p.y }, nearest: o.nearest });
            });
        }
        const left = Math.max.apply(null, BOXES.map(function (box) { return RADIUS - offsetFrom(box, p).length; }).concat([0]));
        return { p: p, pushes: pushes, left: left < 0.5 ? 0 : left };
    };

    BOXES.forEach(function (box) { lab.el(svg, "rect", { x: box.x, y: box.y, width: box.w, height: box.h, class: "solid" }); });
    const wanted = lab.el(svg, "circle", { r: RADIUS, class: "arrow dashed" });
    const result = lab.el(svg, "circle", { r: RADIUS, class: "gpu" });
    const marks = lab.el(svg, "g");
    lab.el(svg, "text", { x: 12, y: 302, class: "small", text: "dashed: where the step leads" });
    lab.el(svg, "text", { x: 748, y: 302, class: "small end t-gpu", text: "green: where the fox stands" });
    const step = lab.handle(svg, { x: 440, y: 102, minX: 20, maxX: 740, minY: 20, maxY: 285, label: "Where the step leads" });

    lab.draw(function () {
        const end = pushAll(step, passes.value);
        lab.set(wanted, { cx: step.x, cy: step.y });
        lab.set(result, { cx: end.p.x, cy: end.p.y });
        lab.clear(marks);
        end.pushes.forEach(function (push) {
            lab.el(marks, "circle", { cx: push.nearest.x, cy: push.nearest.y, r: 3, class: "hot" });
            // From the deepest point of the circle to the nearest point of the box: as long as the push.
            const depth = { x: push.nearest.x - (push.to.x - push.from.x), y: push.nearest.y - (push.to.y - push.from.y) };
            lab.el(marks, "line", { x1: depth.x, y1: depth.y, x2: push.nearest.x, y2: push.nearest.y, class: "arrow hot", "marker-end": "url(#ah-hot)" });
        });
        const nearest = Math.min.apply(null, BOXES.map(function (box) { return offsetFrom(box, step).length; }));
        const moved = Math.hypot(end.p.x - step.x, end.p.y - step.y);
        const boxes = new Set(end.pushes.map(function (push) { return push.box; })).size;
        distanceOut.set(`${(nearest / METER).toFixed(2)} m`);
        pushOut.set(`${(moved / METER).toFixed(2)} m`);
        leftOut.set(`${(end.left / METER).toFixed(2)} m`, end.left > 0 ? "bad" : "ok");
        if (nearest <= 0) note.set("The middle is in the box. The nearest point is the middle itself, so there is no direction to push. A step must never lead this far.", "bad");
        else if (end.left > 0) note.set("The way out of one box led into another one. Go through the list once more.", "bad");
        else if (boxes === 0) note.set("Free: no box is nearer than the radius, 0.55 m.", "ok");
        else note.set(boxes === 1 ? "One box pushes, straight away from its nearest point. What is left of the step goes along the wall." : "Two boxes push, one after the other.", "ok");
        taskTwo.reach(boxes >= 2 && end.left === 0);
        taskInside.reach(nearest <= 0);
        taskAgain.reach(nearest > 0 && pushAll(step, 1).left > 0 && pushAll(step, 2).left === 0);
    });
});

// A jump over a gap from the side, stepped 60 times a second as the game does it.
RasmLab.register("jump", function (lab) {
    const METER = 62;
    const TOP = 190;
    const EDGE = 180;
    const GAP = 3.2;
    const RISE = 0.7;
    const FRAME = 1 / 60;
    const svg = lab.svg(760, 300, "Two blocks with a gap of 3.2 meters. The second one is 0.7 meters higher. Dots show the jump at each step of a sixtieth of a second.");
    const speed = lab.slider({ label: "Running", min: 2, max: 9, step: 0.5, value: 5, format: function (v) { return `${v.toFixed(1)} m/s`; } });
    const up = lab.slider({ label: "Speed up at the start", min: 3, max: 9, step: 0.1, value: 5.6, format: function (v) { return `${v.toFixed(1)} m/s`; } });
    const gravity = lab.slider({ label: "Gravity", min: 8, max: 40, step: 1, value: 15, format: function (v) { return `${v} m/s²`; } });
    const heightOut = lab.readout("highest point");
    const timeOut = lab.readout("in the air");
    const reachOut = lab.readout("far, until it is 0.7 m high again");
    const note = lab.note();
    const taskLand = lab.task("Land on the second block.");
    const taskQuick = lab.task("Land on it after less than half a second in the air.");

    const farEdge = EDGE + GAP * METER;
    lab.el(svg, "rect", { x: 0, y: TOP, width: EDGE, height: 300 - TOP, class: "solid" });
    lab.el(svg, "rect", { x: farEdge, y: TOP - RISE * METER, width: 760 - farEdge, height: 300 - TOP + RISE * METER, class: "solid" });
    lab.el(svg, "line", { x1: EDGE, y1: 276, x2: farEdge, y2: 276, class: "arrow", "marker-start": "url(#ah)", "marker-end": "url(#ah)" });
    lab.el(svg, "text", { x: (EDGE + farEdge) / 2, y: 268, class: "mid small", text: "3.2 m" });
    lab.el(svg, "text", { x: 748, y: TOP - RISE * METER - 8, class: "small end", text: "0.7 m higher" });
    const path = lab.el(svg, "g");
    const body = lab.el(svg, "circle", { r: 9, class: "hot" });

    lab.draw(function () {
        lab.clear(path);
        // The speed changes first, then the place, as in the page's formula.
        let x = 0;
        let y = 0;
        let v = up.value;
        let time = 0;
        let highest = 0;
        let landed = "";
        while (landed === "" && time < 4) {
            v -= gravity.value * FRAME;
            const before = y;
            x += speed.value * FRAME;
            y += v * FRAME;
            time += FRAME;
            highest = Math.max(highest, y);
            const overSecond = x >= GAP;
            if (overSecond && before >= RISE && y <= RISE) { y = RISE; landed = "second"; }
            else if (overSecond && y < RISE && x - speed.value * FRAME < GAP) { landed = "wall"; }
            else if (y < -1.7) { landed = "gap"; }
            if (x * METER + EDGE < 756) lab.el(path, "circle", { cx: EDGE + x * METER, cy: TOP - y * METER, r: 2.5, class: "accent" });
            else landed = landed || "over";
        }
        lab.set(body, { cx: Math.min(EDGE + x * METER, 750), cy: TOP - y * METER - 9 });
        const root = up.value * up.value - 2 * gravity.value * RISE;
        heightOut.set(`${highest.toFixed(2)} m`, highest >= RISE ? "ok" : "bad");
        timeOut.set(`${time.toFixed(2)} s`);
        reachOut.set(root < 0 ? "never" : `${(speed.value * (up.value + Math.sqrt(root)) / gravity.value).toFixed(2)} m`, root >= 0 && speed.value * (up.value + Math.sqrt(root)) / gravity.value >= GAP ? "ok" : "bad");
        if (landed === "second") note.set("It lands.", "ok");
        else if (landed === "over") note.set("It flies over the whole block. Good for a bird.", "bad");
        else if (highest < RISE) note.set("It never gets as high as the block. More speed up, or less gravity.", "bad");
        else if (landed === "wall") note.set("It is too low when it gets there, and hits the side.", "bad");
        else note.set("It falls into the gap. It must stay up longer, or run faster.", "bad");
        taskLand.reach(landed === "second");
        taskQuick.reach(landed === "second" && time < 0.5);
    });
});

// Seen from above: a camera on a line behind the fox, and the walls that pull it in.
RasmLab.register("camera-ray", function (lab) {
    const METER = 50;
    const DISTANCE = 5.2;
    const MARGIN = 0.25;
    const BOXES = [
        { x: 60, y: 20, w: 420, h: 34 }, { x: 60, y: 20, w: 34, h: 280 }, { x: 446, y: 20, w: 34, h: 110 }, { x: 446, y: 210, w: 34, h: 90 },
        { x: 240, y: 200, w: 40, h: 40 }, { x: 600, y: 90, w: 50, h: 50 },
    ];
    const svg = lab.svg(760, 330, "A room with a door and two columns from above. A line leads from the fox to the camera. It stops at the first wall.");
    const turn = lab.slider({ label: "Turn the camera", min: 0, max: 360, step: 2, value: 30, format: function (v) { return `${v}°`; } });
    const margin = lab.toggle({ label: "Keep 0.25 m from the walls", value: true });
    const distanceOut = lab.readout("from the fox to the camera");
    const wallOut = lab.readout("from the camera to the nearest wall");
    const note = lab.note();
    const taskNear = lab.task("Get the camera nearer than 1.5 m to the fox.");
    const taskTouch = lab.task("Switch the distance to the walls off, and pull the camera in. Where is it now?");
    const taskDoor = lab.task("Stand in the room and look in through the door: the camera is outside, at its full 5.2 m.");

    // Where the line is between the two sides of the box, on both axes at once: the slab test.
    const cast = function (from, way, grow) {
        let nearest = 1;
        BOXES.forEach(function (box) {
            let enter = 0;
            let leave = nearest;
            [[from.x, way.x, box.x - grow, box.x + box.w + grow], [from.y, way.y, box.y - grow, box.y + box.h + grow]].forEach(function (axis) {
                if (Math.abs(axis[1]) < 1e-6) {
                    if (axis[0] < axis[2] || axis[0] > axis[3]) leave = -1;
                    return;
                }
                const a = (axis[2] - axis[0]) / axis[1];
                const b = (axis[3] - axis[0]) / axis[1];
                enter = Math.max(enter, Math.min(a, b));
                leave = Math.min(leave, Math.max(a, b));
            });
            if (enter < leave) nearest = enter;
        });
        return nearest;
    };
    const wallDistance = function (p) {
        return Math.min.apply(null, BOXES.map(function (box) {
            return Math.hypot(p.x - Math.min(Math.max(p.x, box.x), box.x + box.w), p.y - Math.min(Math.max(p.y, box.y), box.y + box.h));
        })) / METER;
    };

    BOXES.forEach(function (box) { lab.el(svg, "rect", { x: box.x, y: box.y, width: box.w, height: box.h, class: "solid" }); });
    const full = lab.el(svg, "line", { class: "arrow dashed" });
    const ghost = lab.el(svg, "circle", { r: 8, class: "arrow dashed" });
    const free = lab.el(svg, "line", { class: "arrow ok thick" });
    const view = lab.el(svg, "path", { class: "light o-50" });
    const eye = lab.el(svg, "circle", { r: 8, class: "cpu" });
    lab.el(svg, "text", { x: 12, y: 322, class: "small", text: "dashed: where the camera wants to be" });
    const fox = lab.handle(svg, { x: 350, y: 120, minX: 20, maxX: 740, minY: 20, maxY: 300, label: "The fox" });

    lab.draw(function () {
        const angle = turn.value * Math.PI / 180;
        const way = { x: Math.cos(angle) * DISTANCE * METER, y: Math.sin(angle) * DISTANCE * METER };
        const share = cast(fox, way, margin.value ? MARGIN * METER : 0);
        const at = { x: fox.x + way.x * share, y: fox.y + way.y * share };
        lab.set(full, { x1: fox.x, y1: fox.y, x2: fox.x + way.x, y2: fox.y + way.y });
        lab.set(ghost, { cx: fox.x + way.x, cy: fox.y + way.y });
        lab.set(free, { x1: fox.x, y1: fox.y, x2: at.x, y2: at.y });
        lab.set(eye, { cx: at.x, cy: at.y });
        const side = function (turned) { return `${at.x - Math.cos(angle + turned) * 60},${at.y - Math.sin(angle + turned) * 60}`; };
        lab.set(view, { d: `M${at.x},${at.y}L${side(-0.48)}L${side(0.48)}z` });
        const wall = wallDistance(at);
        distanceOut.set(`${(share * DISTANCE).toFixed(2)} m`);
        wallOut.set(`${wall.toFixed(2)} m`, wall < 0.05 ? "bad" : "ok");
        const inRoom = fox.x > 94 && fox.x < 446 && fox.y > 54 && fox.y < 300;
        if (share === 1) note.set("Nothing is in the way: the camera has its full distance.", "ok");
        else if (wall < 0.05) note.set("The camera lies on the wall. Half of what is near to it is inside the stone, and the picture shows the room behind it.", "bad");
        else note.set("The first wall stops the line. The camera waits in front of it, so it never looks out of a wall.", "ok");
        taskNear.reach(share * DISTANCE < 1.5 && margin.value);
        taskTouch.reach(!margin.value && share < 1 && wall < 0.05);
        taskDoor.reach(inRoom && share === 1 && at.x > 480);
    });
});
