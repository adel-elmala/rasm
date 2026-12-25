// Labs of docs/guides/shader-warmup.html.

// A run of 1 s with a cold cache. The program knows 8 sources with 16 shaders and queues them at time 0. The rules are
// ShaderCompiler's: a free worker takes the front of the queue together with every other queued shader of the same
// source, and parses the source once; a compile needs a compiler session (60 ms to make, 100 MB), taken from the idle
// ones or made; the sessions go when the last queued shader is done. Frames start every 16 ms. A frame that asks for a
// shader: ready, it draws; a worker compiles it, it waits for that one; still queued, the main thread takes it off the
// queue and compiles it in its own session. With 0 workers nothing is queued, as without a warm-up. The page's worked
// example uses the start values (1 worker, the order of need), so its numbers change with them.
RasmLab.register("warmup-queue", function (lab) {
    const svg = lab.svg(760, 312, "Top: the main thread over time, with the time each frame waited for a worker or compiled by itself. Below: a lane per worker with the sessions it made and the shaders it compiled.");
    const workers = lab.slider({ label: "Workers", min: 0, max: 8, value: 1 });
    const order = lab.choice({ label: "Queue", options: [{ value: "need", label: "in the order of need" }, { value: "reverse", label: "reversed" }], value: "need" });
    const firstOut = lab.readout("the first frame waits");
    const longestOut = lab.readout("longest wait of a later frame");
    const memoryOut = lab.readout("most memory in worker sessions");
    const note = lab.note();
    const taskSmooth = lab.task("Let no later frame wait more than 10 ms, with at most 200 MB of sessions.");
    const taskFirst = lab.task("Make the first frame as short as it can be, 210 ms, with as few workers as possible.");
    const taskReverse = lab.task("Reverse the queue, and get the 210 ms back. Compare the memory.");

    const FRAME = 16;
    const SESSION = 60;
    const SESSION_MB = 100;
    const END = 1000;
    // name, ms to parse the source, ms of code per entry point, when a frame asks first (ms); Infinity: never in this run
    const SOURCES = [
        ["tone map", 20, [10, 10], 0],
        ["culling", 30, [20, 20], 0],
        ["opaque", 60, [40, 50], 0],
        ["see-through", 60, [40, 50], 400],
        ["shadow", 20, [20, 20], 300],
        ["animate", 40, [30], 600],
        ["skin", 40, [30], 600],
        ["picking", 60, [40, 50], Infinity],
    ];

    function simulate(n, reverse) {
        const shaders = [];
        SOURCES.forEach(function (s, source) {
            s[2].forEach(function (cost) { shaders.push({ source: source, cost: cost, asked: s[3], end: Infinity, taken: false }); });
        });
        const queue = n > 0 ? shaders.slice() : [];
        if (reverse) queue.reverse();
        const blocks = [];                   // what each thread did: worker (-1: main), kind, start, end
        const free = [];                     // when each worker is free again
        for (let w = 0; w < n; w++) free.push(0);
        const sessions = [];                 // the workers' sessions: { parsed, idleAt }
        const mainParsed = {};
        let mainSession = false;

        // One compile in a session: the source once per session, then the entry point's code.
        function compile(shader, parsed, worker, t) {
            if (!parsed[shader.source]) {
                parsed[shader.source] = true;
                const parse = SOURCES[shader.source][1];
                blocks.push({ worker: worker, kind: "parse", source: shader.source, start: t, end: t + parse });
                t += parse;
            }
            blocks.push({ worker: worker, kind: "code", source: shader.source, start: t, end: t + shader.cost });
            shader.end = t + shader.cost;
            return shader.end;
        }
        // The workers' jobs that start up to now, in time order.
        function runWorkers(now) {
            while (queue.length > 0 && n > 0) {
                let w = 0;
                for (let i = 1; i < n; i++) if (free[i] < free[w]) w = i;
                if (free[w] > now) return;
                let t = free[w];
                const group = queue.filter(function (s) { return s.source === queue[0].source; });
                group.forEach(function (s) { queue.splice(queue.indexOf(s), 1); });
                let session = null;
                sessions.forEach(function (s) { if (s.idleAt <= t) session = s; });
                if (!session) {
                    session = { parsed: {}, idleAt: 0 };
                    sessions.push(session);
                    blocks.push({ worker: w, kind: "session", start: t, end: t + SESSION });
                    t += SESSION;
                }
                group.forEach(function (s) { t = compile(s, session.parsed, w, t); });
                session.idleAt = t;
                free[w] = t;
            }
        }

        const waits = [];
        for (let start = 0; start < END;) {
            let t = start;
            runWorkers(t);
            shaders.forEach(function (s) {
                if (s.taken || s.asked > start) return;
                s.taken = true;
                if (s.end === Infinity) {
                    if (queue.indexOf(s) >= 0) queue.splice(queue.indexOf(s), 1);
                    if (!mainSession) {
                        mainSession = true;
                        blocks.push({ worker: -1, kind: "session", start: t, end: t + SESSION });
                        t += SESSION;
                    }
                    t = compile(s, mainParsed, -1, t);
                } else if (s.end > t) {
                    const last = blocks[blocks.length - 1];
                    if (last && last.kind === "wait" && last.source === s.source) last.end = s.end;
                    else blocks.push({ worker: -1, kind: "wait", source: s.source, start: t, end: s.end });
                    t = s.end;
                }
                runWorkers(t);
            });
            waits.push({ start: start, wait: t - start });
            start = t + FRAME;
        }
        runWorkers(Infinity);
        return { blocks: blocks, waits: waits, sessions: sessions.length };
    }

    const X = 96;
    const WIDTH = 650;
    const MAIN = { y: 30, height: 46 };
    const LANES = { y: 104, height: 176 };
    const LANE_MAX = 60;
    const NAMES = 13;                        // the row of source names over a lane's blocks
    function xAt(ms) { return X + Math.min(ms, END) / END * WIDTH; }
    lab.el(svg, "text", { x: 14, y: 18, class: "title", text: "Main thread" });
    lab.el(svg, "text", { x: 14, y: 96, class: "title", text: "Workers" });
    lab.el(svg, "rect", { x: X, y: MAIN.y, width: WIDTH, height: MAIN.height, class: "zone" });
    lab.el(svg, "rect", { x: X, y: LANES.y, width: WIDTH, height: LANES.height, class: "zone" });
    lab.el(svg, "text", { x: X - 8, y: MAIN.y + 30, class: "end small", text: "frames" });
    const picture = lab.el(svg, "g");
    let grid = "";
    for (let ms = 0; ms <= END; ms += 100) {
        grid += `M${xAt(ms)},${LANES.y + LANES.height}v6`;
        lab.el(svg, "text", { x: xAt(ms), y: 302, class: ms === END ? "end small" : "mid small", text: ms === END ? `${ms} ms` : String(ms) });
    }
    lab.el(svg, "path", { d: grid, class: "grid" });

    const CLASSES = { session: "mem", parse: "shader o-50", code: "shader", wait: "bad" };
    lab.draw(function () {
        const n = workers.value;
        const run = simulate(n, order.value === "reverse");
        lab.clear(picture);
        const laneHeight = Math.min(LANE_MAX, LANES.height / Math.max(1, n));
        if (n === 0) lab.el(picture, "text", { x: X + WIDTH / 2, y: LANES.y + LANES.height / 2, class: "mid t-faint", text: "no workers: each shader is compiled in the frame that asks for it" });
        for (let w = 0; w < n; w++) lab.el(picture, "text", { x: X - 8, y: (LANES.y + w * laneHeight + (NAMES + laneHeight) / 2 + 3).toFixed(1), class: "end small", text: `worker ${w + 1}` });
        run.waits.forEach(function (f) {
            if (f.start < END) lab.el(picture, "line", { x1: xAt(f.start).toFixed(1), y1: MAIN.y + MAIN.height - 8, x2: xAt(f.start).toFixed(1), y2: MAIN.y + MAIN.height, class: "arrow cpu" });
        });
        run.blocks.forEach(function (b) {
            if (b.start >= END) return;
            const main = b.worker < 0;
            const y = (main ? MAIN.y : LANES.y + b.worker * laneHeight) + NAMES;
            const h = main ? 22 : laneHeight - NAMES - 3;
            lab.el(picture, "rect", { x: xAt(b.start).toFixed(1), y: y.toFixed(1), width: Math.max(1, xAt(b.end) - xAt(b.start)).toFixed(1), height: h.toFixed(1), class: CLASSES[b.kind] });
        });
        // one name per source and thread, over its blocks
        run.blocks.forEach(function (b, i) {
            if (b.kind !== "parse" || b.start >= END) return;
            let end = b.end;
            for (let k = i + 1; k < run.blocks.length; k++) {
                const next = run.blocks[k];
                if (next.worker === b.worker && next.kind === "code" && next.source === b.source && next.start === end) end = next.end;
            }
            const main = b.worker < 0;
            const name = SOURCES[b.source][0];
            if (xAt(end) - xAt(b.start) + 12 < name.length * 5.6) return;
            const y = (main ? MAIN.y : LANES.y + b.worker * laneHeight) + NAMES - 3;
            lab.el(picture, "text", { x: ((xAt(b.start) + xAt(end)) / 2).toFixed(1), y: y.toFixed(1), class: "mid small", text: name });
        });

        const first = run.waits[0].wait;
        let longest = 0;
        run.waits.forEach(function (f, i) { if (i > 0) longest = Math.max(longest, f.wait); });
        const memory = run.sessions * SESSION_MB;
        firstOut.set(`${first} ms`, first <= 210 ? "ok" : "bad");
        longestOut.set(`${longest} ms`, longest > FRAME ? "bad" : "ok");
        memoryOut.set(`${memory} MB`, "mem");
        if (n === 0) note.set(`No warm-up: every first use stops its frame for the whole compile, ${longest} ms in the worst later frame.`, "bad");
        else if (longest > FRAME) note.set(`A later frame loses ${longest} ms: it asks for a shader the workers have not finished.`, "bad");
        else if (first > 210) note.set("The later frames are smooth. Only the first one waits longer than it must: the shaders it asks for are not all started at once.");
        else note.set("The first frame waits only for its longest source and a session, and no later frame waits. More workers cannot make it shorter.", "ok");

        taskSmooth.reach(longest <= 10 && n > 0 && memory <= 200);
        taskFirst.reach(first <= 210 && order.value === "need" && n === 3);
        taskReverse.reach(first <= 210 && order.value === "reverse");
    });
});
