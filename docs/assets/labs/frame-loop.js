// Labs of docs/guides/frame-loop.html.

// The reader plays the CPU and the GPU. The CPU walks the steps of a frame in its slot; the GPU finishes submitted
// frames in order. The rule is beginFrame's: the fence wait passes only when the GPU reached the slot's fenceValue.
RasmLab.register("frame-slots", function (lab) {
    const svg = lab.svg(760, 300, "The steps of one CPU frame, the two frame slots with the fence value each one waits for, and the frames the GPU still has to finish.");

    const STEPS = ["3 · fence wait", "4 · rewrite the slot", "6 · record the passes", "8 · submit, present"];
    const SLOT_X = [10, 385];
    const SLOT_W = 365;

    // the state of the page's example: frame 7 starts in slot 0, which last signaled 5, and the GPU has reached 4
    let frame = 7;
    let frameCount = 0;
    let step = 0;
    let reached = 4;                    // the value frameFence has reached
    let frameFenceValue = 6;            // the last value a submit signals
    const fenceValue = [5, 6];          // frameResources[slot].fenceValue
    let idle = false;

    function inFlight(slot) {
        return fenceValue[slot] > reached;
    }

    function cpuStep() {
        idle = false;
        if (step === 0) {
            if (!inFlight(frameCount)) step = 1;
        } else if (step === 1) {
            step = 2;
        } else if (step === 2) {
            // the submit signals the next value, and the slot remembers it
            frameFenceValue += 1;
            fenceValue[frameCount] = frameFenceValue;
            step = 3;
        } else {
            frameCount = (frameCount + 1) % 2;
            frame += 1;
            step = 0;
        }
    }

    function gpuFinish() {
        idle = reached >= frameFenceValue;
        if (!idle) reached += 1;
    }

    // ---- the picture
    const frameLabel = lab.el(svg, "text", { x: 10, y: 30, class: "title" });
    const strip = STEPS.map(function (label, k) {
        const x = 150 + k * 150;
        return {
            box: lab.el(svg, "rect", { x: x, y: 10, width: 140, height: 30, rx: 5 }),
            ring: lab.el(svg, "rect", { x: x - 2, y: 8, width: 144, height: 34, rx: 7, class: "hot" }),
            text: lab.el(svg, "text", { x: x + 70, y: 29, class: "mid small", text: label }),
        };
    });
    const slots = SLOT_X.map(function (x, i) {
        lab.el(svg, "rect", { x: x, y: 58, width: SLOT_W, height: 120, rx: 8, class: "zone" });
        const ring = lab.el(svg, "rect", { x: x, y: 58, width: SLOT_W, height: 120, rx: 8, class: "hot" });
        lab.el(svg, "text", { x: x + 14, y: 80, class: "title", text: `slot ${i}` });
        lab.el(svg, "text", { x: x + 14, y: 166, class: "small", text: "command buffer, scene tables, draw lists, SceneData" });
        return {
            ring: ring,
            current: lab.el(svg, "text", { x: x + SLOT_W - 14, y: 80, class: "end small t-hot", text: `frameCount = ${i}: this frame's slot` }),
            value: lab.el(svg, "text", { x: x + 14, y: 102, class: "mono" }),
            box: lab.el(svg, "rect", { x: x + 14, y: 112, width: SLOT_W - 28, height: 34, rx: 5 }),
            state: lab.el(svg, "text", { x: x + SLOT_W / 2, y: 134, class: "mid" }),
        };
    });
    lab.el(svg, "rect", { x: 10, y: 192, width: 740, height: 98, rx: 8, class: "zone" });
    lab.el(svg, "text", { x: 24, y: 214, class: "title", text: "GPU, graphics queue" });
    const queue = lab.el(svg, "g");
    const reachedText = lab.el(svg, "text", { x: 736, y: 244, class: "end mono" });
    const signaledText = lab.el(svg, "text", { x: 736, y: 266, class: "end mono" });

    lab.button("CPU: next step", cpuStep);
    lab.button("GPU: finish a frame", gpuFinish);
    const frameOut = lab.readout("the frame the CPU works on");
    const fenceOut = lab.readout("frame fence: reached / last submitted");
    const flightOut = lab.readout("frames the GPU still has");
    const note = lab.note();
    const taskAhead = lab.task("Submit frame 7, then get as far as you can without the GPU: the CPU stops in frame 8.");
    const taskIdle = lab.task("Let the GPU run out of work: it finishes every submitted frame.");

    lab.draw(function () {
        const blocked = step === 0 && inFlight(frameCount);
        const other = 1 - frameCount;

        lab.set(frameLabel, { text: `CPU · frame ${frame}` });
        strip.forEach(function (s, k) {
            const on = k === step;
            lab.set(s.box, { class: on ? (blocked ? "bad" : "cpu") : "ghost" });
            lab.set(s.ring, { class: on ? "hot" : "hide" });
            lab.set(s.text, { class: on ? "mid small title" : "mid small t-faint" });
        });

        slots.forEach(function (s, i) {
            const mine = i === frameCount;
            // a frame signals its own number here: frame N signals N
            const busy = inFlight(i);
            const running = fenceValue[i] === reached + 1;
            lab.set(s.ring, { class: mine ? "hot" : "hide" });
            lab.set(s.current, { class: mine ? "end small t-hot" : "hide" });
            lab.set(s.value, { text: `frameResources[${i}].fenceValue = ${fenceValue[i]}` });
            if (mine && blocked) {
                lab.set(s.box, { class: "bad" });
                lab.set(s.state, { text: `the CPU waits: the GPU still has frame ${fenceValue[i]}` });
            } else if (mine && step === 1) {
                lab.set(s.box, { class: "cpu" });
                lab.set(s.state, { text: "the CPU rewrites its buffers" });
            } else if (mine && step === 2) {
                lab.set(s.box, { class: "cpu" });
                lab.set(s.state, { text: "the CPU records its command buffer" });
            } else if (busy) {
                lab.set(s.box, { class: "gpu" });
                lab.set(s.state, { text: running ? `the GPU runs frame ${fenceValue[i]} from it` : `frame ${fenceValue[i]} waits in the queue with it` });
            } else {
                lab.set(s.box, { class: "box" });
                lab.set(s.state, { text: `free: the GPU finished frame ${fenceValue[i]}` });
            }
        });

        lab.clear(queue);
        for (let value = reached + 1; value <= frameFenceValue; value++) {
            const x = 24 + (value - reached - 1) * 200;
            const slot = fenceValue[0] === value ? 0 : 1;
            lab.el(queue, "rect", { x: x, y: 226, width: 190, height: 48, rx: 6, class: "gpu" });
            lab.el(queue, "text", { x: x + 95, y: 245, class: "mid title", text: `frame ${value} · slot ${slot}` });
            lab.el(queue, "text", { x: x + 95, y: 263, class: "mid small", text: value === reached + 1 ? `running: signals ${value} at its end` : `queued: signals ${value}` });
        }
        if (reached === frameFenceValue) lab.el(queue, "text", { x: 24, y: 254, class: "small", text: "idle: every submitted frame is finished" });
        lab.set(reachedText, { text: `frameFence reached ${reached}` });
        lab.set(signaledText, { text: `frameFenceValue = ${frameFenceValue}` });

        frameOut.set(`${frame} · slot ${frameCount}`, "cpu");
        fenceOut.set(`${reached} / ${frameFenceValue}`, "gpu");
        flightOut.set(String(frameFenceValue - reached), blocked ? "bad" : "");
        taskAhead.reach(frame === 8 && blocked);
        taskIdle.reach(reached === frameFenceValue);

        if (idle) note.set("The GPU has nothing to finish: no submitted frame is left. Let the CPU go on.");
        else if (blocked) note.set(`Blocked in beginFrame: slot ${frameCount} waits for ${fenceValue[frameCount]}, and the GPU has reached ${reached}. The CPU cannot get further ahead. Let the GPU finish a frame.`, "bad");
        else if (step === 0) note.set(`The wait passes: slot ${frameCount} waits for ${fenceValue[frameCount]}, and the GPU has reached ${reached}. Nothing on the GPU uses slot ${frameCount} now.`, "ok");
        else if (step === 1) note.set(`updateFrameStats, updateStatsOverlay and syncGpuScene write only slot ${frameCount}. ${inFlight(other) ? `The GPU still reads slot ${other}, and that is safe.` : `Slot ${other} is free too.`}`, "ok");
        else if (step === 2) note.set(`The passes go into slot ${frameCount}'s command buffer. They point the GPU at slot ${frameCount}'s tables. ${inFlight(other) ? `The GPU still works from slot ${other}.` : ""}`, "ok");
        else note.set(`Frame ${frame} is submitted. Its submit signals ${frameFenceValue} when the GPU finishes it, and slot ${frameCount} remembers ${frameFenceValue}. Next, frameCount flips to ${other}.`);
    });
});

// Steps frames with the waits of beginFrame and endFrame, from an idle start at 0 ms. CPU work is split over the steps: a
// quarter before the fence wait (input, loads), a quarter to rewrite the slot, half to record and submit. The page's
// worked example is the start state: 4 ms of CPU, 10 ms of GPU, vsync off.
RasmLab.register("frame-times", function (lab) {
    const svg = lab.svg(760, 236, "A timeline of the first frames: the CPU's work and its waits, what each of the two frame slots is used for, and with vsync the frame on the screen.");
    const cpuMs = lab.slider({ label: "CPU work", min: 1, max: 24, value: 4, format: function (v) { return `${v} ms`; } });
    const gpuMs = lab.slider({ label: "GPU per frame", min: 1, max: 24, value: 10, format: function (v) { return `${v} ms`; } });
    const display = lab.choice({ label: "Display", options: [{ value: "off", label: "vsync off" }, { value: "fifo", label: "vsync on" }, { value: "page", label: "web page" }], value: "off" });
    const frameOut = lab.readout("time per frame, on average");
    const fenceOut = lab.readout("waits for the slot's fence (step 3)");
    const displayOut = lab.readout("waits for the display (step 5 or 8)");
    const note = lab.note();
    const taskFree = lab.task("Vsync off: find times at which the CPU never waits.");
    const taskBack = lab.task("Vsync on: make the CPU wait for the fence again, not only for the display.");

    const REFRESH = 1000 / 60;
    const IMAGES = 3;           // of the swapchain
    const FRAMES = 240;
    const X0 = 80;
    const PX = 8;               // pixels per millisecond
    const END = 82;             // the last millisecond in view
    const EPS = 1e-6;

    // the first refresh at or after t
    function vblank(t) { return Math.ceil(t / REFRESH - EPS) * REFRESH; }

    function simulate(c, g, mode) {
        const frames = [null];
        for (let n = 1; n <= FRAMES; n++) {
            const before = frames[n - 1];
            const same = frames[n - 2];                         // the last frame of this slot
            const f = { start: before ? before.next : 0 };
            f.input = f.start + c / 4;
            f.fence = Math.max(f.input, same ? same.gpuEnd : 0);        // step 3
            f.sync = f.fence + c / 4;
            // Step 5. With vsync on, one image is free until all are taken; one comes back when the screen moves on to
            // the next frame.
            const freed = mode === "fifo" && n > IMAGES ? frames[n - IMAGES + 1].shown : 0;
            f.acquire = Math.max(f.sync, freed);
            f.submit = f.acquire + c / 2;
            f.gpuStart = Math.max(f.submit, before ? before.gpuEnd : 0);
            f.gpuEnd = f.gpuStart + g;
            f.shown = mode === "off" ? f.gpuEnd : vblank(Math.max(f.gpuEnd, before ? before.shown + REFRESH / 2 : 0));
            // Step 8 in a page: present gives the thread back until the browser asks for the next frame.
            f.next = mode === "page" ? vblank(f.submit + EPS * 100) : f.submit;
            frames.push(f);
        }
        return frames;
    }

    lab.el(svg, "text", { x: 70, y: 53, class: "end small t-cpu", text: "CPU" });
    lab.el(svg, "text", { x: 70, y: 99, class: "end small", text: "slot 0" });
    lab.el(svg, "text", { x: 70, y: 131, class: "end small", text: "slot 1" });
    const screenLabel = lab.el(svg, "text", { x: 70, y: 167, class: "end small", text: "screen" });
    lab.el(svg, "line", { x1: X0, y1: 192, x2: X0 + END * PX, y2: 192, class: "arrow" });
    for (let ms = 0; ms <= END; ms += 10) {
        lab.el(svg, "line", { x1: X0 + ms * PX, y1: 188, x2: X0 + ms * PX, y2: 196, class: "arrow" });
        lab.el(svg, "text", { x: X0 + ms * PX, y: 211, class: "mid small", text: String(ms) });
    }
    lab.el(svg, "text", { x: X0 + END * PX, y: 228, class: "end small", text: "time in ms" });
    const moving = lab.el(svg, "g");

    function box(from, to, y, cls, label) {
        const x0 = X0 + from * PX;
        const x1 = X0 + Math.min(to, END) * PX;
        if (from >= END || x1 - x0 < 0.5) return;
        lab.el(moving, "rect", { x: x0.toFixed(1), y: y, width: (x1 - x0).toFixed(1), height: 22, rx: 3, class: cls });
        if (label && x1 - x0 >= label.length * 5.5 + 10) {
            lab.el(moving, "text", { x: ((x0 + x1) / 2).toFixed(1), y: y + 15, class: "mid small", text: label });
        }
    }

    lab.draw(function () {
        const c = cpuMs.value;
        const g = gpuMs.value;
        const mode = display.value;
        const frames = simulate(c, g, mode);

        lab.clear(moving);
        lab.set(screenLabel, { class: mode === "off" ? "hide" : "end small" });
        for (let v = REFRESH; mode !== "off" && v < END; v += REFRESH) {
            const x = (X0 + v * PX).toFixed(1);
            lab.el(moving, "line", { x1: x, y1: 28, x2: x, y2: 188, class: "arrow dashed" });
        }
        for (let n = 1; n <= FRAMES && frames[n].start < END; n++) {
            const f = frames[n];
            const laneY = n % 2 === 1 ? 84 : 116;       // frame 1 is slot 0's
            const end = X0 + f.submit * PX;
            if (f.submit <= END && (f.submit - f.start) * PX >= 20) {
                lab.el(moving, "text", { x: ((X0 + f.start * PX + end) / 2).toFixed(1), y: 24, class: "mid small title", text: `F${n}` });
            }
            box(f.start, f.input, 38, "cpu");
            box(f.input, f.fence, 38, "bad", "fence");
            box(f.fence, f.sync, 38, "cpu");
            box(f.sync, f.acquire, 38, "accent", "display");
            box(f.acquire, f.submit, 38, "cpu");
            box(f.submit, f.next, 38, "accent", "display");
            // the slot is in use from the first write until the GPU is done
            box(f.fence, f.submit, laneY, "cpu", `F${n}`);
            box(f.submit, f.gpuStart, laneY, "ghost", "queued");
            box(f.gpuStart, f.gpuEnd, laneY, "gpu", `GPU: F${n}`);
            if (mode !== "off") box(f.shown, n < FRAMES ? frames[n + 1].shown : END, 152, "box", `F${n}`);
        }

        // averages, once the start has settled
        const from = 60;
        let fence = 0;
        let waits = 0;
        for (let n = from; n < FRAMES; n++) {
            fence += frames[n].fence - frames[n].input;
            waits += frames[n].acquire - frames[n].sync + frames[n].next - frames[n].submit;
        }
        const count = FRAMES - from;
        const perFrame = (frames[FRAMES].start - frames[from].start) / count;
        fence /= count;
        waits /= count;
        const ms = function (v) { return `${v.toFixed(1)} ms`; };
        frameOut.set(ms(perFrame));
        fenceOut.set(ms(fence), fence > 0.05 ? "bad" : "ok");
        displayOut.set(ms(waits), "");
        taskFree.reach(mode === "off" && fence < 0.05);
        taskBack.reach(mode === "fifo" && fence > 0.05);

        if (mode === "off" && fence > 0.05) note.set(`The GPU is the slower one. Each frame, the CPU waits ${ms(fence)} until the GPU gives the slot back, so a frame takes the GPU's ${g} ms.`);
        else if (mode === "off") note.set(`The CPU never waits: the slot is free each time it comes back to it. A frame takes the CPU's ${c} ms.`, "ok");
        else if (fence > 0.05) note.set("The GPU needs longer than a refresh, so it still uses the slot when the CPU comes back to it.", "bad");
        else if (waits > 0.05 && (mode !== "fifo" || c <= REFRESH)) note.set(mode === "fifo" ? `The display is the slowest. The CPU waits ${ms(waits)} a frame in acquire, until the screen gives an image back.` : `After present, the page's program sleeps ${ms(waits)} a frame, until the browser asks for the next frame.`, "ok");
        else note.set("The CPU is the slowest: it needs longer than a refresh, so some refreshes show the same frame again.", "bad");
    });
});
