// Labs of docs/guides/benchmarking.html.

// The CPU and the GPU as two rows of boxes on one time line, with or without a display. Each frame's times follow from
// the rules a real frame loop has: the GPU starts a frame when the CPU has recorded it, the CPU may be two frames ahead,
// and with vsync three images go round, so the GPU also waits until a refresh gives one back. The frame time is read from
// the simulated frames, not from a formula. The page's worked example uses the start values (4 ms, 9 ms, 60 Hz).
RasmLab.register("frame-time", function (lab) {
    const svg = lab.svg(760, 214, "A time line of 80 milliseconds: the CPU's frames in blue, the GPU's frames in green, and the moments each frame is done or shown.");
    const cpu = lab.slider({ label: "CPU work", min: 1, max: 30, step: 0.5, value: 4, format: function (v) { return `${v.toFixed(1)} ms`; } });
    const gpu = lab.slider({ label: "GPU work", min: 1, max: 30, step: 0.5, value: 9, format: function (v) { return `${v.toFixed(1)} ms`; } });
    const display = lab.choice({
        label: "Display",
        options: [{ value: 0, label: "None" }, { value: 60, label: "60 Hz, vsync" }, { value: 120, label: "120 Hz, vsync" }],
        value: 60,
    });
    const timeOut = lab.readout("time per frame");
    const fpsOut = lab.readout("frames per second");
    const limitOut = lab.readout("what sets it");
    const note = lab.note();
    const taskHidden = lab.task("Keep vsync on. Change the GPU work by 5 ms or more, and the time per frame does not move.");
    const taskCpu = lab.task("Pick no display. Make the frame CPU bound: the GPU row has gaps.");
    const taskEven = lab.task("Still with no display: find a state where making only the CPU faster, or only the GPU, gains nothing.");

    const SPAN = 80;            // milliseconds shown
    const FRAMES = 960;
    const AHEAD = 2;            // frames in flight
    const IMAGES = 3;
    function sx(ms) { return 100 + ms * 8; }

    lab.el(svg, "text", { x: 16, y: 58, class: "title t-cpu", text: "CPU" });
    lab.el(svg, "text", { x: 16, y: 108, class: "title t-gpu", text: "GPU" });
    const doneLabel = lab.el(svg, "text", { x: 16, y: 154, class: "small" });
    const refreshes = lab.el(svg, "g");
    const boxes = lab.el(svg, "g");
    lab.el(svg, "line", { x1: sx(0), y1: 180, x2: sx(SPAN), y2: 180, class: "arrow" });
    for (let ms = 0; ms <= SPAN; ms += 10) {
        lab.el(svg, "line", { x1: sx(ms), y1: 176, x2: sx(ms), y2: 184, class: "arrow" });
        lab.el(svg, "text", { x: sx(ms), y: 202, class: "mid small", text: ms === SPAN ? `${ms} ms` : String(ms) });
    }

    function simulate(c, g, refresh) {
        const frames = [];
        for (let i = 0; i < FRAMES; i++) {
            const before = frames[i - 1];
            const slot = frames[i - AHEAD];
            const f = {};
            f.cpuStart = Math.max(before ? before.cpuEnd : 0, slot ? slot.gpuEnd : 0);
            f.cpuEnd = f.cpuStart + c;
            // the image of frame i - 3 comes back when frame i - 2 replaces it on the screen
            const image = refresh > 0 ? frames[i - IMAGES + 1] : null;
            f.gpuStart = Math.max(f.cpuEnd, before ? before.gpuEnd : 0, image ? image.done : 0);
            f.gpuEnd = f.gpuStart + g;
            if (refresh > 0) f.done = Math.max(Math.ceil(f.gpuEnd / refresh - 1e-6), before ? Math.round(before.done / refresh) + 1 : 0) * refresh;
            else f.done = f.gpuEnd;
            frames.push(f);
        }
        return frames;
    }

    function box(from, to, y, cls, label) {
        if (from >= SPAN) return;
        const end = Math.min(to, SPAN);
        lab.el(boxes, "rect", { x: sx(from).toFixed(1), y: y, width: Math.max(1, (end - from) * 8 - 1).toFixed(1), height: 34, rx: 3, class: cls });
        if (end - from >= 2.5) lab.el(boxes, "text", { x: sx((from + end) / 2).toFixed(1), y: y + 22, class: "mid small", text: label });
    }

    lab.draw(function () {
        const c = cpu.value;
        const g = gpu.value;
        const refresh = display.value > 0 ? 1000 / display.value : 0;
        const frames = simulate(c, g, refresh);
        lab.clear(boxes);
        lab.clear(refreshes);
        for (let k = 0; refresh > 0 && k * refresh <= SPAN; k++) lab.el(refreshes, "line", { x1: sx(k * refresh).toFixed(1), y1: 28, x2: sx(k * refresh).toFixed(1), y2: 170, class: "dashed" });
        frames.forEach(function (f, i) {
            box(f.cpuStart, f.cpuEnd, 36, "cpu", String(i + 1));
            box(f.gpuStart, f.gpuEnd, 86, "gpu", String(i + 1));
            if (f.done <= SPAN) lab.el(boxes, "circle", { cx: sx(f.done).toFixed(1), cy: 150, r: 4, class: "accent" });
        });
        lab.set(doneLabel, { text: refresh > 0 ? "shown" : "done" });

        // the second half of the run: the start-up is over
        const half = FRAMES / 2;
        const time = (frames[FRAMES - 1].done - frames[half - 1].done) / (FRAMES - half);
        const slower = Math.max(c, g);
        const held = refresh > slower + 1e-6;
        timeOut.set(`${time.toFixed(1)} ms`);
        fpsOut.set((1000 / time).toFixed(0));
        if (held) limitOut.set("the display");
        else if (c === g) limitOut.set("both");
        else if (c > g) limitOut.set("the CPU", "cpu");
        else limitOut.set("the GPU", "gpu");

        if (held) note.set(`The display hides the work: the slower side needs ${slower.toFixed(1)} ms, but each frame waits for the next refresh. This number says nothing about the renderer.`, "bad");
        else if (c === g) note.set("Both sides need the same time. A faster CPU then waits for the GPU, and a faster GPU waits for the CPU.");
        else if (c > g) note.set(`CPU bound: the GPU waits ${(c - g).toFixed(1)} ms in each frame. A faster GPU would change nothing here.`);
        else note.set(`GPU bound: the CPU waits ${(g - c).toFixed(1)} ms in each frame. Faster CPU code would change nothing here.`);

        taskHidden.reach(display.value === 60 && held && Math.abs(g - 9) >= 5);
        taskCpu.reach(display.value === 0 && c > g);
        taskEven.reach(display.value === 0 && c === g);
    });
});

// 400 benchmarks of the same two versions. B is really 2 % faster. A run's time is its version's true time, more by the
// machine's heat (which rises with each run and levels off), by a little noise, and in one run of ten by another program.
// The top shows benchmark 1 run by run; the bottom counts what all 400 would report. The random numbers are seeded, so a
// setting always gives the same picture, and the page's worked example (3 rounds, A first, mean) is benchmark 1.
RasmLab.register("who-wins", function (lab) {
    const svg = lab.svg(760, 400, "Top: the runs of one benchmark in the order they ran, version A and version B, rising with the heat. Bottom: a histogram of the difference that 400 benchmarks report, with the wrong winners in red.");
    const order = lab.choice({ label: "Order", options: [{ value: "blocks", label: "All A, then all B" }, { value: "turns", label: "In turns" }], value: "blocks" });
    const middle = lab.choice({ label: "Value of a version", options: [{ value: "mean", label: "Mean" }, { value: "median", label: "Median" }], value: "mean" });
    const rounds = lab.slider({ label: "Rounds", min: 3, max: 15, value: 3 });
    const oneOut = lab.readout("benchmark 1 says about B");
    const wrongOut = lab.readout("benchmarks with the wrong winner");
    const halfOut = lab.readout("the middle half of them says");
    const note = lab.note();
    const taskMore = lab.task("Keep \"All A, then all B\" and raise the rounds to 15. More runs do not repair the wrong order.");
    const taskGood = lab.task("Get the wrong winner in fewer than 1 of 20 benchmarks (5 %).");
    const taskMean = lab.task("From there, change one setting, not the order, so that the wrong winner is back in 1 of 10 or more.");

    const TRUTH = [2.0, 1.96];
    const BENCHMARKS = 400;
    const MAX_ROUNDS = 15;
    const HEAT = 0.10;          // the most the heat adds
    const WARMING = 8;          // runs until it is at 63 % of that
    const NOISE = 0.01;
    const OTHER = 0.25;         // what another program adds to the run it falls in

    let seed = 39;
    function random() {
        seed = (seed * 1664525 + 1013904223) % 4294967296;
        return seed / 4294967296;
    }
    function gauss() { return Math.sqrt(-2 * Math.log(1 - random())) * Math.cos(2 * Math.PI * random()); }
    // luck[benchmark][version][round]: the part of a run that no setting changes
    const luck = [];
    for (let b = 0; b < BENCHMARKS; b++) {
        luck.push([0, 1].map(function () {
            const runs = [];
            for (let i = 0; i < MAX_ROUNDS; i++) {
                const noise = gauss() * NOISE;
                runs.push({ noise: noise, other: random() < 0.1 });
            }
            return runs;
        }));
    }

    function heat(slot) { return HEAT * (1 - Math.exp(-slot / WARMING)); }
    function value(values) {
        if (middle.value === "mean") return values.reduce(function (a, b) { return a + b; }, 0) / values.length;
        const s = values.slice().sort(function (a, b) { return a - b; });
        const m = Math.floor(s.length / 2);
        return s.length % 2 ? s[m] : (s[m - 1] + s[m]) / 2;
    }
    // One benchmark: its runs in time order, and what it reports for each version.
    function measure(b, n) {
        const runs = [];
        const times = [[], []];
        for (let slot = 0; slot < 2 * n; slot++) {
            const round = order.value === "turns" ? Math.floor(slot / 2) : slot % n;
            const version = order.value === "turns" ? (slot + round) % 2 : Math.floor(slot / n);
            const run = luck[b][version][round];
            const ms = TRUTH[version] * (1 + heat(slot) + run.noise + (run.other ? OTHER : 0));
            runs.push({ version: version, ms: ms });
            times[version].push(ms);
        }
        const result = [value(times[0]), value(times[1])];
        return { runs: runs, result: result, change: 100 * (result[1] - result[0]) / result[0] };
    }
    function percent(v) {
        const text = Math.abs(v).toFixed(1);
        return text === "0.0" ? "0.0 %" : `${v < 0 ? "−" : "+"}${text} %`;
    }

    // the runs of benchmark 1
    const LOW = 1.9;
    const HIGH = 2.8;
    function sy(ms) { return 176 - (lab.clamp(ms, LOW, HIGH) - LOW) / (HIGH - LOW) * 140; }
    lab.el(svg, "text", { x: 16, y: 20, class: "title", text: "Benchmark 1, run by run" });
    lab.el(svg, "rect", { x: 480, y: 9, width: 12, height: 12, class: "box" });
    lab.el(svg, "text", { x: 498, y: 20, class: "small", text: "A" });
    lab.el(svg, "rect", { x: 530, y: 9, width: 12, height: 12, class: "accent" });
    lab.el(svg, "text", { x: 548, y: 20, class: "small", text: "B, really 2 % faster" });
    [2.0, 2.2, 2.4, 2.6].forEach(function (ms) {
        lab.el(svg, "path", { d: `M70,${sy(ms)}H740`, class: "grid" });
        lab.el(svg, "text", { x: 62, y: sy(ms) + 4, class: "end small", text: `${ms.toFixed(1)} ms` });
    });
    lab.el(svg, "text", { x: 70, y: 194, class: "small", text: "first run" });
    lab.el(svg, "text", { x: 740, y: 194, class: "end small", text: "last run: the machine is hot" });
    const dots = lab.el(svg, "g");

    // what all of them report
    const EDGE = 10;
    const BINS = 40;
    const FLOOR = 366;
    function bx(change) { return 400 + change * 34; }
    lab.el(svg, "text", { x: 16, y: 226, class: "title", text: "What 400 such benchmarks say about B" });
    const bars = lab.el(svg, "g");
    lab.el(svg, "line", { x1: bx(-EDGE), y1: FLOOR, x2: bx(EDGE), y2: FLOOR, class: "arrow" });
    lab.el(svg, "line", { x1: bx(-2), y1: 252, x2: bx(-2), y2: FLOOR, class: "arrow ok dashed" });
    lab.el(svg, "text", { x: bx(-2) - 6, y: 250, class: "end small t-ok", text: "the truth: −2 %" });
    lab.el(svg, "line", { x1: bx(0), y1: 252, x2: bx(0), y2: FLOOR, class: "surface" });
    lab.el(svg, "text", { x: bx(0) + 8, y: 250, class: "small t-bad", text: "past this line: \"B is slower\"" });
    [-10, -5, 0, 5, 10].forEach(function (c) {
        lab.el(svg, "text", { x: bx(c), y: FLOOR + 18, class: "mid small", text: c === 0 ? "0" : `${c < 0 ? "−" : "+"}${Math.abs(c)} %` });
    });

    let wasGood = false;
    lab.draw(function () {
        const n = rounds.value;
        const first = measure(0, n);
        lab.clear(dots);
        const step = 660 / (2 * n);
        first.runs.forEach(function (run, slot) {
            lab.el(dots, "circle", { cx: (75 + (slot + 0.5) * step).toFixed(1), cy: sy(run.ms).toFixed(1), r: 6, class: run.version === 0 ? "box" : "accent" });
        });

        const changes = [];
        const counts = new Array(BINS).fill(0);
        let wrong = 0;
        for (let b = 0; b < BENCHMARKS; b++) {
            const change = measure(b, n).change;
            changes.push(change);
            if (change >= 0) wrong += 1;
            counts[lab.clamp(Math.floor((change + EDGE) / (2 * EDGE) * BINS), 0, BINS - 1)] += 1;
        }
        lab.clear(bars);
        const most = Math.max.apply(null, counts);
        counts.forEach(function (count, k) {
            if (count === 0) return;
            const from = -EDGE + k * 2 * EDGE / BINS;
            const height = count / most * 100;
            lab.el(bars, "rect", { x: (bx(from) + 1).toFixed(1), y: (FLOOR - height).toFixed(1), width: 15, height: height.toFixed(1), class: from >= 0 ? "bad" : "ok" });
        });
        changes.sort(function (a, b) { return a - b; });

        const share = 100 * wrong / BENCHMARKS;
        oneOut.set(percent(first.change), first.change < 0 ? "ok" : "bad");
        wrongOut.set(`${share.toFixed(share < 10 ? 1 : 0)} %`, share < 5 ? "ok" : "bad");
        halfOut.set(`${percent(changes[BENCHMARKS / 4])} to ${percent(changes[3 * BENCHMARKS / 4])}`);
        if (order.value === "blocks") note.set("All runs of B come when the machine is hot, so the heat is counted as B's fault. More rounds repeat the same mistake.", "bad");
        else if (share < 5) note.set("Each round has both versions, so both get the same heat, and few benchmarks name the wrong winner.", "ok");
        else if (middle.value === "mean") note.set("The heat now falls on both. But one run that another program slowed down moves a mean, and it moves only one version's.", "bad");
        else note.set("The heat falls on both, and one slow run does not move the median. What is left is noise: more rounds make it smaller.");

        taskMore.reach(order.value === "blocks" && n === MAX_ROUNDS);
        if (share < 5) wasGood = true;
        taskGood.reach(share < 5);
        taskMean.reach(wasGood && order.value === "turns" && share >= 10);
    });
});
