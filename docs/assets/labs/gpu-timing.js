// Labs of docs/guides/gpu-timing.html.

// Frames in flight, one query pool per slot. Each new frame waits for its slot, reads the pool that the slot's
// last frame wrote, resets it and records into it. So the number on screen is some frames old.
RasmLab.register("query-readback", function (lab) {
    const svg = lab.svg(760, 236, "The last six frames as boxes, and one query pool per frame slot. The frame the CPU records now reads the pool that an older frame of the same slot wrote.");
    const slots = lab.slider({ label: "Frames in flight", min: 1, max: 3, value: 2 });
    let frame = 7;
    lab.button("Next frame", function () { frame += 1; });
    let wait = 0;
    lab.animate(function (dt) {
        wait += dt;
        while (wait >= 1.2) {
            wait -= 1.2;
            frame += 1;
        }
    });
    const recordOut = lab.readout("frame the CPU records now");
    const shownOut = lab.readout("frame whose GPU time is on screen");
    const ageOut = lab.readout("age of that number at 60 frames per second");
    const note = lab.note();

    // the GPU time of a frame: about 4 ms, with a slow frame now and then
    function gpuMs(f) {
        return f % 6 === 4 ? 9.5 : 4 + ((f * 37) % 10) * 0.1;
    }

    lab.el(svg, "text", { x: 20, y: 18, class: "small", text: "the last frames, the oldest on the left" });
    lab.el(svg, "text", { x: 20, y: 136, class: "small", text: "one query pool per slot" });
    const frames = lab.el(svg, "g");
    const pools = lab.el(svg, "g");
    const link = lab.el(svg, "line", { class: "arrow hot", "marker-end": "url(#ah-hot)" });

    lab.draw(function () {
        const n = slots.value;
        const source = frame - n;       // the frame that wrote the pool this frame reads
        lab.clear(frames);
        lab.clear(pools);
        for (let k = 0; k < 6; k++) {
            const f = frame - 5 + k;
            if (f < 0) continue;
            const x = 20 + k * 122;
            const read = f <= source;
            lab.el(frames, "rect", { x: x, y: 28, width: 112, height: 68, rx: 6, class: f === frame ? "cpu" : (read ? "box" : "gpu") });
            if (f === source) lab.el(frames, "rect", { x: x - 3, y: 25, width: 118, height: 74, rx: 8, class: "hot" });
            lab.el(frames, "text", { x: x + 56, y: 48, class: "mid title", text: `frame ${f}` });
            lab.el(frames, "text", { x: x + 56, y: 66, class: "mid small", text: `slot ${"ABC"[f % n]}` });
            const state = f === frame ? "the CPU records it" : (read ? `GPU: ${gpuMs(f).toFixed(1)} ms` : "in flight: not read");
            lab.el(frames, "text", { x: x + 56, y: 84, class: "mid small", text: state });
        }
        const current = frame % n;
        for (let s = 0; s < n; s++) {
            const x = 20 + s * 244;
            // the newest earlier frame that used this slot
            let holds = frame - 1;
            while (holds >= 0 && holds % n !== s) holds -= 1;
            lab.el(pools, "rect", { x: x, y: 146, width: 232, height: 78, rx: 6, class: "mem" });
            lab.el(pools, "text", { x: x + 116, y: 166, class: "mid title", text: `pool ${"ABC"[s]}` });
            let first = "empty: no frame wrote it yet";
            let second = "";
            if (s === current && source >= 0) {
                first = `1. read frame ${source}: ${gpuMs(source).toFixed(1)} ms`;
                second = `2. reset, record frame ${frame} into it`;
            } else if (s === current) {
                first = "nothing to read yet";
                second = `record frame ${frame} into it`;
            } else if (holds >= 0) {
                first = `frame ${holds} writes its timestamps`;
                second = "in flight: do not touch";
            }
            lab.el(pools, "text", { x: x + 116, y: 188, class: "mid small", text: first });
            lab.el(pools, "text", { x: x + 116, y: 206, class: "mid small", text: second });
        }
        if (source >= 0) {
            const from = 20 + (5 - n) * 122 + 56;
            lab.set(link, { class: "arrow hot", x1: from, y1: 101, x2: lab.clamp(from, 20 + current * 244 + 20, 20 + current * 244 + 212), y2: 143 });
        } else {
            lab.set(link, { class: "hide" });
        }

        recordOut.set(String(frame), "cpu");
        if (source >= 0) {
            shownOut.set(`${source}: ${gpuMs(source).toFixed(1)} ms`);
            ageOut.set(`${(n * 1000 / 60).toFixed(0)} ms`);
            note.set(`Frame ${frame} uses slot ${"ABC"[current]}. The CPU waits for the fence of frame ${source}, the slot's last frame. Then pool ${"ABC"[current]} is ready: it reads ${gpuMs(source).toFixed(1)} ms, with no extra wait. The number is ${n} ${n === 1 ? "frame" : "frames"} old.`, "ok");
        } else {
            shownOut.set("none yet");
            ageOut.set("–");
            note.set(`Frame ${frame} is the first frame of slot ${"ABC"[current]}. No frame wrote pool ${"ABC"[current]} yet, so there is nothing to show.`);
        }
    });
});

// A frame-time signal with noise and one slow frame, and four ways to turn it into a number to show.
RasmLab.register("smoothing", function (lab) {
    const svg = lab.svg(760, 250, "A graph of 120 frame times with one spike of 40 milliseconds, and the value an overlay would show for it.");
    const method = lab.choice({
        label: "Show",
        options: [{ value: "hold", label: "Sample and hold" }, { value: "mean", label: "Mean of n" }, { value: "ema", label: "Moving average" }, { value: "max", label: "Max of n" }],
        value: "ema",
    });
    const span = lab.slider({ label: "n frames (α = 1 / n)", min: 2, max: 40, value: 10 });
    const noisy = lab.toggle({ label: "Noise", value: true });
    const peakOut = lab.readout("largest value shown");
    const staysOut = lab.readout("frames the spike changes the value by 0.5 ms or more");
    const wobbleOut = lab.readout("wobble before the spike (max − min)");
    const note = lab.note();

    const COUNT = 120;
    const SPIKE_AT = 40;
    const BASE = 16.7;
    const SPIKE = 40;
    let seed = 5;
    function random() {
        seed = (seed * 1664525 + 1013904223) % 4294967296;
        return seed / 4294967296;
    }
    const noise = [];
    for (let i = 0; i < COUNT; i++) noise.push((random() - 0.5) * 3);

    function sx(i) { return 70 + i * 5.6; }
    function sy(ms) { return 216 - ms * 4.2; }

    lab.el(svg, "line", { x1: 70, y1: 216, x2: 742, y2: 216, class: "arrow" });
    lab.el(svg, "line", { x1: 70, y1: 216, x2: 70, y2: 24, class: "arrow" });
    lab.el(svg, "path", { d: `M66,${sy(BASE)}h8M66,${sy(SPIKE)}h8`, class: "arrow" });
    lab.el(svg, "text", { x: 60, y: sy(BASE) + 4, class: "end small", text: "16.7 ms" });
    lab.el(svg, "text", { x: 60, y: sy(SPIKE) + 4, class: "end small", text: "40 ms" });
    lab.el(svg, "text", { x: 60, y: 220, class: "end small", text: "0" });
    lab.el(svg, "text", { x: 406, y: 238, class: "mid small", text: "frames →" });
    lab.el(svg, "line", { x1: 520, y1: 34, x2: 550, y2: 34, class: "arrow o-50" });
    lab.el(svg, "text", { x: 558, y: 38, class: "small", text: "every frame's time" });
    lab.el(svg, "line", { x1: 520, y1: 54, x2: 550, y2: 54, class: "arrow hot thick" });
    lab.el(svg, "text", { x: 558, y: 58, class: "small", text: "the value shown" });
    const rawLine = lab.el(svg, "polyline", { class: "arrow o-50" });
    const shownLine = lab.el(svg, "polyline", { class: "arrow hot thick" });

    function shownValues(values, kind, n) {
        const out = [];
        let average = values[0];
        for (let i = 0; i < values.length; i++) {
            const from = Math.max(0, i - n + 1);
            if (kind === "hold") {
                out.push(values[Math.floor(i / n) * n]);
            } else if (kind === "mean") {
                let sum = 0;
                for (let k = from; k <= i; k++) sum += values[k];
                out.push(sum / (i - from + 1));
            } else if (kind === "max") {
                let most = values[from];
                for (let k = from; k <= i; k++) most = Math.max(most, values[k]);
                out.push(most);
            } else {
                average = average + (values[i] - average) / n;
                out.push(average);
            }
        }
        return out;
    }

    function points(values) {
        return values.map(function (v, i) { return `${sx(i).toFixed(1)},${sy(v).toFixed(1)}`; }).join(" ");
    }

    lab.draw(function () {
        const n = span.value;
        const calm = [];
        for (let i = 0; i < COUNT; i++) calm.push(BASE + (noisy.value ? noise[i] : 0));
        const raw = calm.slice();
        raw[SPIKE_AT] = SPIKE;
        const shown = shownValues(raw, method.value, n);
        const without = shownValues(calm, method.value, n);     // the same frames with no spike, to see what the spike changed
        lab.set(rawLine, { points: points(raw) });
        lab.set(shownLine, { points: points(shown) });

        let peak = 0;
        let stays = 0;
        let low = Infinity;
        let high = -Infinity;
        for (let i = 0; i < COUNT; i++) {
            peak = Math.max(peak, shown[i]);
            if (shown[i] - without[i] >= 0.5) stays += 1;
            if (i >= 10 && i < SPIKE_AT) {
                low = Math.min(low, shown[i]);
                high = Math.max(high, shown[i]);
            }
        }
        peakOut.set(`${peak.toFixed(1)} ms`);
        staysOut.set(String(stays), stays === 0 ? "bad" : "");
        wobbleOut.set(`${(high - low).toFixed(1)} ms`);

        const jump = (SPIKE - BASE) / n;
        if (method.value === "hold" && stays === 0) note.set(`Sample and hold shows one frame out of ${n}. The slow frame is not one of them, so the spike is missed.`, "bad");
        else if (method.value === "hold") note.set(`Sample and hold shows one frame out of ${n}. By luck the slow frame is one of them, so it shows 40 ms for ${n} frames.`);
        else if (method.value === "mean") note.set(`The mean spreads the spike over ${n} frames: a flat bump of about (40 − 16.7) / ${n} = ${jump.toFixed(1)} ms.`, "ok");
        else if (method.value === "max") note.set(`The max shows the full 40 ms for ${n} frames. It shows stutter well, but it hides the usual frame time.`);
        else note.set(`α = 1 / ${n} = ${(1 / n).toFixed(2)}. The value jumps by about α · (40 − 16.7) = ${jump.toFixed(1)} ms, then slides back slowly.`, "ok");
    });
});

// Two builds, many runs. Each run's time is the build's true time, plus noise, plus a slow period of the machine
// (another program, a hot GPU) for the runs that fall in it. The verdict uses tools/perf_compare.py's rule: head is a
// regression when its median is above base's by more than max(1 % of base, base's IQR), with Python's
// statistics.quantiles(n=4) for the IQR.
RasmLab.register("compare-builds", function (lab) {
    const svg = lab.svg(760, 230, "The runs of two builds as dots on a line of milliseconds, base above and head below, each with its median and its middle half, and the verdict of the 1 % rule.");
    const change = lab.slider({ label: "Head's real change (%)", min: -3, max: 3, step: 0.5, value: 0 });
    const noise = lab.slider({ label: "Noise per run (%)", min: 0.5, max: 4, step: 0.5, value: 1 });
    const runs = lab.slider({ label: "Runs of each build", min: 3, max: 20, value: 12 });
    const order = lab.choice({ label: "Order", options: [{ value: "interleaved", label: "Interleaved" }, { value: "blocks", label: "All base, then all head" }], value: "interleaved" });
    const slow = lab.toggle({ label: "A slow minute in the middle", value: true });
    const baseOut = lab.readout("base median");
    const headOut = lab.readout("head median");
    const verdictOut = lab.readout("verdict");
    const note = lab.note();

    const BASE = 2.15;
    const MAX_RUNS = 20;
    let seed = 11;
    function random() {
        seed = (seed * 1664525 + 1013904223) % 4294967296;
        return seed / 4294967296;
    }
    const jitter = [];
    for (let i = 0; i < 2 * MAX_RUNS; i++) jitter.push((random() + random() + random() - 1.5) / 1.5);

    function sx(ms) { return 410 + (ms - BASE) / (BASE * 0.1) * 330; }
    lab.el(svg, "line", { x1: 80, y1: 186, x2: 740, y2: 186, class: "arrow" });
    [-0.1, -0.05, 0, 0.05, 0.1].forEach(function (f) {
        const x = 410 + f * 3300;
        lab.el(svg, "line", { x1: x, y1: 182, x2: x, y2: 190, class: "arrow" });
        lab.el(svg, "text", { x: x, y: 206, class: "mid small", text: f === 0 ? "2.15 ms" : `${f > 0 ? "+" : "−"}${Math.abs(f * 100)} %` });
    });
    lab.el(svg, "text", { x: 20, y: 64, class: "small", text: "base" });
    lab.el(svg, "text", { x: 20, y: 134, class: "small", text: "head" });
    const bands = [lab.el(svg, "rect", { y: 44, height: 36, class: "zone" }), lab.el(svg, "rect", { y: 114, height: 36, class: "zone" })];
    const medians = [lab.el(svg, "line", { y1: 40, y2: 84, class: "surface" }), lab.el(svg, "line", { y1: 110, y2: 154, class: "hot" })];
    const limit = lab.el(svg, "line", { y1: 100, y2: 164, class: "arrow bad dashed" });
    const limitText = lab.el(svg, "text", { y: 176, class: "small t-bad", text: "regression past here" });
    const dots = [[], []];
    for (let row = 0; row < 2; row++) {
        for (let i = 0; i < MAX_RUNS; i++) dots[row].push(lab.el(svg, "circle", { cy: row === 0 ? 62 : 132, r: 5, class: row === 0 ? "box" : "accent" }));
    }

    function median(values) {
        const s = values.slice().sort(function (a, b) { return a - b; });
        const m = Math.floor(s.length / 2);
        return s.length % 2 ? s[m] : (s[m - 1] + s[m]) / 2;
    }
    // statistics.quantiles(values, n=4), its default "exclusive" method: q3 - q1.
    function iqr(values) {
        const s = values.slice().sort(function (a, b) { return a - b; });
        const m = s.length + 1;
        const q = [1, 3].map(function (i) {
            let j = Math.floor(i * m / 4);
            j = Math.min(Math.max(j, 1), s.length - 1);
            const delta = i * m - j * 4;
            return (s[j - 1] * (4 - delta) + s[j] * delta) / 4;
        });
        return { low: q[0], high: q[1] };
    }

    lab.draw(function () {
        const n = runs.value;
        const truth = [BASE, BASE * (1 + change.value / 100)];
        const total = 2 * n;
        const values = [[], []];
        for (let i = 0; i < n; i++) {
            for (let row = 0; row < 2; row++) {
                // the run's place in time: interleaved, the order turns each round; in blocks, all of base first
                const first = i % 2 === 0 ? row : 1 - row;
                const slot = order.value === "interleaved" ? 2 * i + first : row * n + i;
                const inSlowPart = slow.value && slot >= total * 0.5 && slot < total * 0.8;
                values[row].push(truth[row] * (1 + jitter[row * MAX_RUNS + i] * noise.value / 100 + (inSlowPart ? 0.04 : 0)));
            }
        }
        const med = [median(values[0]), median(values[1])];
        for (let row = 0; row < 2; row++) {
            dots[row].forEach(function (dot, i) {
                lab.set(dot, { cx: sx(i < n ? values[row][i] : BASE).toFixed(1), class: i < n ? (row === 0 ? "box" : "accent") : "hide" });
            });
            const band = iqr(values[row]);
            lab.set(bands[row], { x: sx(band.low).toFixed(1), width: Math.max(1, sx(band.high) - sx(band.low)).toFixed(1) });
            lab.set(medians[row], { x1: sx(med[row]).toFixed(1), x2: sx(med[row]).toFixed(1) });
        }
        const baseBand = iqr(values[0]);
        const allowed = Math.max(med[0] * 0.01, baseBand.high - baseBand.low);
        const edge = Math.min(sx(med[0] + allowed), 736);
        lab.set(limit, { x1: edge.toFixed(1), x2: edge.toFixed(1) });
        lab.set(limitText, { x: Math.min(edge + 6, 640).toFixed(1) });

        const diff = med[1] - med[0];
        const flagged = diff > allowed;
        baseOut.set(`${med[0].toFixed(3)} ms`);
        headOut.set(`${med[1].toFixed(3)} ms (${diff >= 0 ? "+" : "−"}${Math.abs(100 * diff / med[0]).toFixed(1)} %)`);
        verdictOut.set(flagged ? "REGRESSION" : "same", flagged ? "bad" : "ok");
        if (flagged && change.value <= 0) note.set("A false alarm: head is not slower, but its runs fell in the slow minute. Interleave the runs and it goes away.", "bad");
        else if (!flagged && change.value >= 1.5) note.set("A real loss is missed: the noise is wider than the change. More runs, or a quieter machine, make the band narrower.", "bad");
        else if (flagged) note.set(`Head is slower by more than max(1 %, base's IQR) = ${allowed.toFixed(3)} ms: flagged.`, "ok");
        else note.set(`The difference is inside max(1 %, base's IQR) = ${allowed.toFixed(3)} ms: noise, not flagged.`, "ok");
    });
});
