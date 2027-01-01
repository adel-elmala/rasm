// Labs of docs/guides/enemy-behavior.html.

// Whether a shade sees the fox: near enough, no wall on the line, and, as a choice, in front of it.
RasmLab.register("sight", function (lab) {
    const METER = 50;
    const SIGHT = 7.5;
    const SHADE = { x: 140, y: 170 };
    const BOXES = [{ x: 260, y: 40, w: 40, h: 110 }, { x: 330, y: 220, w: 120, h: 36 }, { x: 520, y: 90, w: 44, h: 44 }];
    const svg = lab.svg(760, 340, "A shade at the left and walls from above. A line leads from its eyes to the fox. It is green when the shade sees the fox.");
    const front = lab.toggle({ label: "It sees only in front, 120° wide", value: false });
    const turn = lab.slider({ label: "It looks to", min: -180, max: 180, step: 5, value: 0, format: function (v) { return `${v}°`; } });
    const distanceOut = lab.readout("away, of 7.5 m");
    const angleOut = lab.readout("from where it looks");
    const lineOut = lab.readout("the line to the fox");
    const note = lab.note();
    const taskNear = lab.task("Stand nearer than 4 m to it, unseen.");
    const taskBack = lab.task("Stand nearer than 4 m with nothing in between, and still unseen.");

    const isFree = function (from, to) {
        return BOXES.every(function (box) {
            let enter = 0;
            let leave = 1;
            [[from.x, to.x - from.x, box.x, box.x + box.w], [from.y, to.y - from.y, box.y, box.y + box.h]].forEach(function (axis) {
                if (Math.abs(axis[1]) < 1e-6) {
                    if (axis[0] < axis[2] || axis[0] > axis[3]) leave = -1;
                    return;
                }
                const a = (axis[2] - axis[0]) / axis[1];
                const b = (axis[3] - axis[0]) / axis[1];
                enter = Math.max(enter, Math.min(a, b));
                leave = Math.min(leave, Math.max(a, b));
            });
            return enter >= leave;
        });
    };

    const reach = lab.el(svg, "path", { class: "light o-50" });
    BOXES.forEach(function (box) { lab.el(svg, "rect", { x: box.x, y: box.y, width: box.w, height: box.h, class: "solid" }); });
    const line = lab.el(svg, "line", {});
    lab.el(svg, "circle", { cx: SHADE.x, cy: SHADE.y, r: 16, class: "shader" });
    const look = lab.el(svg, "line", { class: "arrow shader", "marker-end": "url(#ah-shader)" });
    lab.el(svg, "text", { x: SHADE.x, y: SHADE.y + 34, class: "mid small", text: "the shade" });
    const fox = lab.handle(svg, { x: 400, y: 190, minX: 20, maxX: 740, minY: 20, maxY: 320, label: "The fox" });

    lab.draw(function () {
        const yaw = turn.value * Math.PI / 180;
        const half = front.value ? Math.PI / 3 : Math.PI - 0.0001;
        const at = function (angle, radius) { return `${SHADE.x + Math.cos(angle) * radius},${SHADE.y + Math.sin(angle) * radius}`; };
        const radius = SIGHT * METER;
        lab.set(reach, { d: `M${front.value ? `${SHADE.x},${SHADE.y}L` : ""}${at(yaw - half, radius)}A${radius},${radius} 0 ${front.value ? 0 : 1} 1 ${at(yaw + half, radius)}Z` });
        lab.set(look, { x1: SHADE.x + Math.cos(yaw) * 18, y1: SHADE.y + Math.sin(yaw) * 18, x2: SHADE.x + Math.cos(yaw) * 46, y2: SHADE.y + Math.sin(yaw) * 46 });
        const distance = Math.hypot(fox.x - SHADE.x, fox.y - SHADE.y) / METER;
        const away = Math.abs(Math.atan2(Math.sin(Math.atan2(fox.y - SHADE.y, fox.x - SHADE.x) - yaw), Math.cos(Math.atan2(fox.y - SHADE.y, fox.x - SHADE.x) - yaw)));
        const near = distance < SIGHT;
        const inFront = away <= half;
        const free = isFree(SHADE, fox);
        const sees = near && inFront && free;
        lab.set(line, { x1: SHADE.x, y1: SHADE.y, x2: fox.x, y2: fox.y, class: sees ? "arrow ok thick" : "arrow bad dashed" });
        distanceOut.set(`${distance.toFixed(1)} m`, near ? "ok" : "bad");
        angleOut.set(`${Math.round(away * 180 / Math.PI)}°`, inFront ? "ok" : "bad");
        lineOut.set(free ? "free" : "blocked", free ? "ok" : "bad");
        if (sees) note.set("It sees the fox: every test says yes.", "bad");
        else if (!near) note.set("Too far. This is the cheapest test, so it comes first, and the others are not even asked.", "ok");
        else if (!inFront) note.set("Behind its back.", "ok");
        else note.set("A wall is on the line. This test goes through all boxes, so it comes last.", "ok");
        taskNear.reach(distance < 4 && !sees);
        taskBack.reach(distance < 4 && free && !sees);
    });
});

// What the shade sees over ten seconds, and what it does with two timers.
RasmLab.register("timers", function (lab) {
    const SEEN = [[0.5, 0.8], [1.5, 3.1], [3.9, 5.0]];       // seconds the fox is in sight
    const LENGTH = 10;
    const LEFT = 120;
    const SCALE = 62;
    const STEP = 1 / 60;
    const svg = lab.svg(760, 190, "Two bars over ten seconds. The upper one shows when the fox is in sight, in three pieces. The lower one shows when the shade chases.");
    const notice = lab.slider({ label: "Seconds to notice", min: 0, max: 1.5, step: 0.05, value: 0.5, format: function (v) { return `${v.toFixed(2)} s`; } });
    const lose = lab.slider({ label: "Seconds to give up", min: 0, max: 3, step: 0.05, value: 1.5, format: function (v) { return `${v.toFixed(2)} s`; } });
    const chasesOut = lab.readout("chases");
    const lateOut = lab.readout("until it reacts to the long look");
    const blindOut = lab.readout("it chases without seeing");
    const note = lab.note();
    const taskTwitch = lab.task("Make it twitch: three chases in ten seconds.");
    const taskFair = lab.task("One chase, no reaction to the glimpse, and less than 1 s of blind chase in all after the last look.");

    lab.el(svg, "text", { x: LEFT - 12, y: 52, class: "end small", text: "fox in sight" });
    lab.el(svg, "text", { x: LEFT - 12, y: 107, class: "end small", text: "chases" });
    lab.el(svg, "line", { x1: LEFT, y1: 140, x2: LEFT + LENGTH * SCALE, y2: 140, class: "arrow" });
    for (let second = 0; second <= LENGTH; second += 1) {
        lab.el(svg, "line", { x1: LEFT + second * SCALE, y1: 136, x2: LEFT + second * SCALE, y2: 144, class: "arrow" });
        lab.el(svg, "text", { x: LEFT + second * SCALE, y: 162, class: "mid small", text: `${second} s` });
    }
    SEEN.forEach(function (span) { lab.el(svg, "rect", { x: LEFT + span[0] * SCALE, y: 32, width: (span[1] - span[0]) * SCALE, height: 32, class: "gpu" }); });
    const bars = lab.el(svg, "g");

    lab.draw(function () {
        // The shade's own rule, in steps of a sixtieth of a second.
        let noticed = 0;
        let sinceSeen = 0;
        let start = -1;
        const chases = [];
        let blindAfter = 0;
        for (let i = 0; i <= LENGTH * 60; i += 1) {
            const time = i * STEP;
            const sees = SEEN.some(function (span) { return time >= span[0] && time < span[1]; });
            if (start < 0) {
                noticed = sees ? noticed + STEP : 0;
                if (sees && noticed > notice.value) { start = time; sinceSeen = 0; }
            } else {
                sinceSeen = sees ? 0 : sinceSeen + STEP;
                if (sinceSeen > lose.value) { chases.push([start, time]); start = -1; noticed = 0; }
            }
            if (start >= 0 && !sees && time >= SEEN[2][1]) blindAfter += STEP;
        }
        if (start >= 0) chases.push([start, LENGTH]);
        lab.clear(bars);
        chases.forEach(function (chase) { lab.el(bars, "rect", { x: LEFT + chase[0] * SCALE, y: 87, width: Math.max((chase[1] - chase[0]) * SCALE, 2), height: 32, class: "bad" }); });
        const glimpse = chases.some(function (chase) { return chase[0] < SEEN[0][1]; });
        const first = chases.find(function (chase) { return chase[1] > SEEN[1][0]; });
        const late = first ? Math.max(first[0] - SEEN[1][0], 0) : -1;
        chasesOut.set(`${chases.length}`, chases.length === 1 ? "ok" : "bad");
        lateOut.set(late < 0 ? "never" : `${late.toFixed(2)} s`, late >= 0 && late < 0.8 ? "ok" : "bad");
        blindOut.set(`${blindAfter.toFixed(2)} s`);
        if (chases.length === 0) note.set("It never reacts. The player thinks that it is broken.", "bad");
        else if (chases.length > 1) note.set("It starts, stops and starts again. Each column the fox passes looks like a change of mind.", "bad");
        else if (glimpse) note.set("It jumps at a glimpse of 0.3 s. The player had no chance to step back.", "bad");
        else note.set("It ignores the glimpse, comes after the long look, and does not stop at the short gap.", "ok");
        taskTwitch.reach(chases.length === 3);
        taskFair.reach(chases.length === 1 && !glimpse && blindAfter < 1);
    });
});

// The game's shade, live. The fox runs to where the handle is.
RasmLab.register("hunt", function (lab) {
    const METER = 34;
    const FOX_SPEED = 5;
    const PATROL = 1.2;
    const SIGHT = 7.5;
    const LIGHT = 4.5;
    const POST = [{ x: 90, y: 60 }, { x: 90, y: 290 }];
    const LANTERN = { x: 650, y: 260 };
    const BOXES = [{ x: 190, y: 120, w: 34, h: 130 }, { x: 330, y: 30, w: 34, h: 120 }, { x: 330, y: 230, w: 110, h: 30 }, { x: 500, y: 150, w: 30, h: 90 }];
    const svg = lab.svg(760, 350, "A small level from above, with walls, a shade on patrol at the left and a lantern at the right. The fox runs to the point you drag.");
    const speed = lab.slider({ label: "Speed in a chase", min: 2, max: 7, step: 0.1, value: 3.9, format: function (v) { return `${v.toFixed(1)} m/s`; } });
    const stateOut = lab.readout("what it does");
    const distanceOut = lab.readout("from the fox");
    const caughtOut = lab.readout("times caught");
    const note = lab.note();
    const taskLose = lab.task("Get it to chase you, and lose it behind a wall.");
    const taskLight = lab.task("Lead it into the light of the lantern.");
    const taskFast = lab.task("Make it faster than the fox, and get caught on the run.");

    lab.el(svg, "circle", { cx: LANTERN.x, cy: LANTERN.y, r: LIGHT * METER, class: "light o-50" });
    BOXES.forEach(function (box) { lab.el(svg, "rect", { x: box.x, y: box.y, width: box.w, height: box.h, class: "solid" }); });
    lab.el(svg, "circle", { cx: LANTERN.x, cy: LANTERN.y, r: 7, class: "hot" });
    lab.el(svg, "text", { x: LANTERN.x, y: LANTERN.y + 24, class: "mid small", text: "a lit lantern" });
    lab.el(svg, "line", { x1: POST[0].x, y1: POST[0].y, x2: POST[1].x, y2: POST[1].y, class: "arrow dashed" });
    lab.el(svg, "text", { x: POST[0].x - 14, y: POST[0].y - 16, class: "small", text: "its post" });
    const line = lab.el(svg, "line", {});
    const body = lab.el(svg, "circle", { r: 15, class: "shader" });
    const foxBody = lab.el(svg, "circle", { r: 13, class: "gpu" });
    const goal = lab.handle(svg, { x: 430, y: 60, minX: 20, maxX: 740, minY: 20, maxY: 330, label: "Where the fox runs to" });
    const fox = { x: 430, y: 60 };
    const shade = { x: POST[0].x, y: POST[0].y, state: "patrol", strength: 1, noticed: 0, sinceSeen: 0, goal: 1, vx: 0, vy: 0 };
    let caught = 0;
    let wasLost = false;
    let wasLit = false;
    let wasFast = false;

    const isFree = function (from, to) {
        return BOXES.every(function (box) {
            let enter = 0;
            let leave = 1;
            [[from.x, to.x - from.x, box.x, box.x + box.w], [from.y, to.y - from.y, box.y, box.y + box.h]].forEach(function (axis) {
                if (Math.abs(axis[1]) < 1e-6) {
                    if (axis[0] < axis[2] || axis[0] > axis[3]) leave = -1;
                    return;
                }
                const a = (axis[2] - axis[0]) / axis[1];
                const b = (axis[3] - axis[0]) / axis[1];
                enter = Math.max(enter, Math.min(a, b));
                leave = Math.min(leave, Math.max(a, b));
            });
            return enter >= leave;
        });
    };
    const pushOut = function (p, radius) {
        for (let pass = 0; pass < 2; pass += 1) {
            BOXES.forEach(function (box) {
                const dx = p.x - lab.clamp(p.x, box.x, box.x + box.w);
                const dy = p.y - lab.clamp(p.y, box.y, box.y + box.h);
                const distance = Math.hypot(dx, dy);
                if (distance >= radius || distance <= 0) return;
                p.x += dx * (radius - distance) / distance;
                p.y += dy * (radius - distance) / distance;
            });
        }
    };
    const walk = function (to, metersPerSecond, dt) {
        const dx = to.x - shade.x;
        const dy = to.y - shade.y;
        const distance = Math.hypot(dx, dy);
        const wanted = distance > 0.5 ? metersPerSecond * METER / distance : 0;
        const part = 1 - Math.exp(-5 * dt);
        shade.vx += (dx * wanted - shade.vx) * part;
        shade.vy += (dy * wanted - shade.vy) * part;
        shade.x += shade.vx * dt;
        shade.y += shade.vy * dt;
        pushOut(shade, 0.5 * METER);
    };
    const sees = function () { return Math.hypot(fox.x - shade.x, fox.y - shade.y) < SIGHT * METER && isFree(shade, fox); };

    lab.animate(function (dt) {
        const way = Math.hypot(goal.x - fox.x, goal.y - fox.y);
        if (way > 1) {
            const step = Math.min(FOX_SPEED * METER * dt, way);
            fox.x += (goal.x - fox.x) / way * step;
            fox.y += (goal.y - fox.y) / way * step;
            pushOut(fox, 0.4 * METER);
        }
        const seen = sees();
        const wasChasing = shade.state === "chase";
        if (Math.hypot(shade.x - LANTERN.x, shade.y - LANTERN.y) < LIGHT * METER && isFree(LANTERN, shade)) {
            if (wasChasing) wasLit = true;
            shade.state = "fade";
        }
        if (shade.state === "patrol") {
            walk(POST[shade.goal], PATROL, dt);
            if (Math.hypot(POST[shade.goal].x - shade.x, POST[shade.goal].y - shade.y) < 0.4 * METER) shade.goal = 1 - shade.goal;
            shade.strength = Math.min(shade.strength + dt / 1.5, 1);
            shade.noticed = seen ? shade.noticed + dt : 0;
            if (shade.noticed > 0.5 && shade.strength === 1) { shade.state = "chase"; shade.sinceSeen = 0; }
        } else if (shade.state === "chase") {
            walk(fox, speed.value, dt);
            shade.sinceSeen = seen ? 0 : shade.sinceSeen + dt;
            if (shade.sinceSeen > 1.5) { shade.state = "fade"; wasLost = true; }
        } else {
            shade.strength = Math.max(shade.strength - dt / 0.8, 0);
            if (shade.strength === 0) Object.assign(shade, { x: POST[0].x, y: POST[0].y, state: "patrol", noticed: 0, goal: 1, vx: 0, vy: 0 });
        }
        if (shade.state === "chase" && shade.strength > 0.7 && Math.hypot(fox.x - shade.x, fox.y - shade.y) < 0.9 * METER) {
            caught += 1;
            if (speed.value > FOX_SPEED && way > 1) wasFast = true;
            shade.state = "fade";
        }
    });

    lab.draw(function () {
        const seen = sees();
        lab.set(foxBody, { cx: fox.x, cy: fox.y });
        lab.set(body, { cx: shade.x, cy: shade.y, r: 15 * Math.max(shade.strength, 0.05), class: shade.state === "chase" ? "bad" : "shader" });
        lab.set(line, { x1: shade.x, y1: shade.y, x2: fox.x, y2: fox.y, class: seen && shade.state !== "fade" ? "arrow bad" : "arrow dashed o-25" });
        stateOut.set(shade.state === "chase" ? "chases" : shade.state === "fade" ? "fades" : "patrols", shade.state === "chase" ? "bad" : "ok");
        distanceOut.set(`${(Math.hypot(fox.x - shade.x, fox.y - shade.y) / METER).toFixed(1)} m`);
        caughtOut.set(`${caught}`);
        if (shade.state === "chase") note.set(seen ? "It sees the fox and comes straight for it." : `It lost sight. ${(1.5 - Math.min(shade.sinceSeen, 1.5)).toFixed(1)} s until it gives up.`, "bad");
        else if (shade.state === "fade") note.set("It dissolves, and will stand at its post again.", "ok");
        else note.set(shade.noticed > 0 ? "It has noticed something." : "It walks up and down at its post.", "ok");
        taskLose.reach(wasLost);
        taskLight.reach(wasLit);
        taskFast.reach(wasFast);
    });
});
