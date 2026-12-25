// Labs of docs/guides/texture-uploads.html.

// The host-copy rule for one format on a few kinds of GPU. Each device lists its memory types (heap, flags) and the
// types an image may use when it is filled by a copy and when it is made for host copy. Host copy is used only when
// the device has the feature, the format keeps its best layout (optimalDeviceAccess), and a device-local type is in
// both sets: the same rule as the page's checklist.
RasmLab.register("host-copy-rule", function (lab) {
    const DEVICES = {
        bar: {
            label: "discrete, resizable BAR",
            feature: true,
            heaps: ["video memory, 12 GiB", "system RAM, 16 GiB"],
            types: [
                { heap: 1, local: false, host: false },
                { heap: 0, local: true, host: false },
                { heap: 0, local: true, host: false },
                { heap: 1, local: false, host: true },
                { heap: 1, local: false, host: true },
                { heap: 0, local: true, host: true },
            ],
            copy: [1, 2],
            hostCopy: [3, 4, 5],
        },
        smallBar: {
            label: "discrete, 256 MiB BAR",
            feature: true,
            heaps: ["video memory, 12 GiB", "system RAM, 16 GiB", "BAR, 256 MiB"],
            types: [
                { heap: 1, local: false, host: false },
                { heap: 0, local: true, host: false },
                { heap: 1, local: false, host: true },
                { heap: 2, local: true, host: true },
            ],
            copy: [1],
            hostCopy: [2, 3],
        },
        same: {
            label: "discrete, same types",
            feature: true,
            heaps: ["video memory, 8 GiB", "system RAM, 16 GiB"],
            types: [
                { heap: 0, local: true, host: false },
                { heap: 1, local: false, host: true },
                { heap: 0, local: true, host: true },
            ],
            copy: [0, 1, 2],
            hostCopy: [0, 1, 2],
        },
        unified: {
            label: "unified memory",
            feature: true,
            heaps: ["one memory for CPU and GPU"],
            types: [{ heap: 0, local: true, host: true }],
            copy: [0],
            hostCopy: [0],
        },
        none: {
            label: "no host image copy",
            feature: false,
            heaps: ["video memory, 4 GiB", "system RAM, 8 GiB"],
            types: [
                { heap: 0, local: true, host: false },
                { heap: 1, local: false, host: true },
            ],
            copy: [0],
            hostCopy: [],
        },
    };

    const taskSafe = lab.task("Find a GPU with memory of its own (a discrete one) where host copy is safe.");
    const taskLayout = lab.task("Stay on that GPU and make the answer staging again.");
    const taskWindow = lab.task("Find the GPU where host-copied images could reach only 256 MiB of video memory.");

    const svg = lab.svg(760, 250, "The device's memory types, grouped by heap. Green bars mark the types an image filled by a copy may use, red bars the types an image made for host copy may use. A type in both, in video memory, can hold a host-copied texture.");
    const layer = lab.el(svg, "g", {});

    const device = lab.choice({
        label: "GPU",
        options: Object.keys(DEVICES).map(function (key) { return { value: key, label: DEVICES[key].label }; }),
        value: "bar",
    });
    const layout = lab.toggle({ label: "the format keeps its best layout", value: true });
    const pathOut = lab.readout("path");
    const typesOut = lab.readout("host-copy types");
    const note = lab.note();

    lab.draw(function () {
        lab.clear(layer);
        const d = DEVICES[device.value];
        const heapCount = d.heaps.length;
        const heapWidth = (720 - (heapCount - 1) * 16) / heapCount;
        const shared = d.copy.filter(function (t) { return d.hostCopy.indexOf(t) >= 0 && d.types[t].local; });

        d.heaps.forEach(function (name, h) {
            const x = 20 + h * (heapWidth + 16);
            const inHeap = [];
            d.types.forEach(function (type, t) { if (type.heap === h) inHeap.push(t); });
            lab.el(layer, "rect", { x: x, y: 30, width: heapWidth, height: 150, rx: 8, class: "zone" });
            lab.el(layer, "text", { x: x + 10, y: 22, class: "small title", text: "heap " + h + " · " + name });
            const cell = Math.min(110, (heapWidth - 16) / Math.max(1, inHeap.length) - 8);
            inHeap.forEach(function (t, i) {
                const type = d.types[t];
                const cx = x + 10 + i * (cell + 8);
                const cls = type.local ? "gpu" : type.host ? "cpu" : "paper";
                lab.el(layer, "rect", { x: cx, y: 44, width: cell, height: 60, rx: 5, class: cls });
                if (shared.indexOf(t) >= 0 && layout.value && d.feature)
                    lab.el(layer, "rect", { x: cx, y: 44, width: cell, height: 60, rx: 5, class: "hot" });
                lab.el(layer, "text", { x: cx + cell / 2, y: 66, class: "mid title", text: "type " + t });
                const flags = (type.local ? "local" : "") + (type.local && type.host ? " + " : "") + (type.host ? "host" : "");
                lab.el(layer, "text", { x: cx + cell / 2, y: 86, class: "mid small", text: flags || "none" });
                if (d.copy.indexOf(t) >= 0)
                    lab.el(layer, "rect", { x: cx, y: 116, width: cell, height: 10, rx: 3, class: "ok" });
                if (d.hostCopy.indexOf(t) >= 0)
                    lab.el(layer, "rect", { x: cx, y: 134, width: cell, height: 10, rx: 3, class: "bad" });
            });
        });
        lab.el(layer, "rect", { x: 20, y: 200, width: 14, height: 10, rx: 3, class: "ok" });
        lab.el(layer, "text", { x: 40, y: 209, class: "small", text: "an image filled by a copy may use it" });
        lab.el(layer, "rect", { x: 330, y: 200, width: 14, height: 10, rx: 3, class: "bad" });
        lab.el(layer, "text", { x: 350, y: 209, class: "small", text: "an image made for host copy may use it" });
        lab.el(layer, "text", { x: 20, y: 236, class: "small t-faint", text: "outlined: a type that can hold a host-copied texture" });

        const host = d.feature && layout.value && shared.length > 0;
        taskSafe.reach(device.value === "same" && host);
        taskLayout.reach(device.value === "same" && !host);
        taskWindow.reach(device.value === "smallBar");
        pathOut.set(host ? "host copy" : "staging", host ? "gpu" : "cpu");
        typesOut.set(host ? shared.join(", ") : "none", host ? "ok" : "bad");

        if (!d.feature)
            note.set("Staging: the device has no host image copy. It still starts and draws; every texture comes through the staging buffer.", "ok");
        else if (!layout.value)
            note.set("Staging: a host-copied image of this format would be stored in a layout the GPU reads more slowly, for the texture's whole life.", "ok");
        else if (host)
            note.set("Host copy: type " + shared.join(" and ") + " is video memory that ordinary textures use too, so the texture is no different once it is filled.", "ok");
        else if (d.hostCopy.some(function (t) { return d.types[t].local; }))
            note.set("Staging: host-copied images could only go to memory ordinary textures never use (the BAR window). On a real GPU with resizable BAR that stalled the GPU while textures loaded.", "bad");
        else
            note.set("Staging: host-copied images could only live in system RAM, so every read would cross the bus.", "bad");
    });
});

// Loads filled under a budget per frame. Each frame copies parts of the waiting textures, one texture after the
// other, until its time is used. The part's rows are counted as RASM's UploadManager::uploadTexture counts them, and
// the time is checked between parts, never inside one, as finishReadyLoads does. 4 MiB take 0.6 ms.
RasmLab.register("fill-budget", function (lab) {
    const MIB = 1024 * 1024;
    const MS_PER_BYTE = 0.6 / (4 * MIB);
    const TEXTURES = 3;
    const TOP = 14; // ms

    const taskSpike = lab.task("Make one frame copy for more than 12 ms. Keep the budget at 4 ms.");
    const taskFit = lab.task("Now load the 4096² textures in 7 frames or fewer, with no frame above 7 ms.");

    const svg = lab.svg(760, 270, "One bar per frame. Its height is the time the frame spends copying textures. Each block is one part. The dashed line is the budget.");
    const layer = lab.el(svg, "g", {});

    const size = lab.choice({
        label: "three textures of",
        options: [1024, 2048, 4096].map(function (n) { return { value: n, label: n + "²" }; }),
        value: 2048,
    });
    const part = lab.choice({
        label: "part",
        options: [{ value: "4", label: "4 MiB" }, { value: "all", label: "a whole texture" }],
        value: "4",
    });
    const budget = lab.slider({ label: "budget per frame", min: 0, max: 8, step: 1, value: 4, format: function (v) { return v + " ms"; } });
    const longOut = lab.readout("longest frame");
    const framesOut = lab.readout("frames");
    const note = lab.note();

    // The bytes one part copies, from where the last one stopped. progress moves on.
    function fillPart(side, progress, maxBytes) {
        let left = maxBytes;
        let copied = 0;
        for (; side >> progress.mip > 0; ++progress.mip, progress.row = 0) {
            const rows = side >> progress.mip;
            const rowBytes = rows * 4;
            while (progress.row < rows) {
                if (left < rowBytes && left !== maxBytes)
                    return copied;
                const count = Math.min(rows - progress.row, Math.max(1, Math.floor(left / rowBytes)));
                progress.row += count;
                copied += count * rowBytes;
                left -= Math.min(left, count * rowBytes);
            }
        }
        progress.done = true;
        return copied;
    }

    lab.draw(function () {
        lab.clear(layer);
        const side = Number(size.value);
        const maxBytes = part.value === "all" ? 1e12 : 4 * MIB;
        const frames = [];
        let texture = 0;
        let progress = { mip: 0, row: 0, done: false };
        while (texture < TEXTURES) {
            const parts = [];
            let time = 0;
            while (texture < TEXTURES && (parts.length === 0 || time < budget.value - 1e-9)) {
                const ms = fillPart(side, progress, maxBytes) * MS_PER_BYTE;
                parts.push({ texture: texture, start: time, ms: ms });
                time += ms;
                if (progress.done) {
                    ++texture;
                    progress = { mip: 0, row: 0, done: false };
                }
            }
            frames.push({ parts: parts, time: time });
        }

        const bottom = 220;
        const y = function (ms) { return bottom - ms / TOP * 190; };
        [0, 4, 8, 12].forEach(function (ms) {
            lab.el(layer, "line", { x1: 60, y1: y(ms), x2: 740, y2: y(ms), class: "grid" });
            lab.el(layer, "text", { x: 52, y: y(ms) + 4, class: "small end", text: ms + " ms" });
        });
        const step = Math.min(80, 680 / frames.length);
        const width = step * 0.75;
        const classes = ["cpu", "mem", "shader"];
        frames.forEach(function (frame, f) {
            const x = 60 + step * (f + 0.125);
            frame.parts.forEach(function (p) {
                lab.el(layer, "rect", { x: x, y: y(p.start + p.ms), width: width, height: Math.max(1, y(p.start) - y(p.start + p.ms)), class: classes[p.texture] });
            });
            if (step >= 40) {
                lab.el(layer, "text", { x: x + width / 2, y: y(frame.time) - 6, class: "mid small", text: frame.time.toFixed(1) });
                lab.el(layer, "text", { x: x + width / 2, y: 238, class: "mid small", text: "frame " + (f + 1) });
            }
        });
        lab.el(layer, "line", { x1: 60, y1: y(budget.value), x2: 740, y2: y(budget.value), class: "arrow hot dashed" });
        classes.forEach(function (cls, t) {
            lab.el(layer, "rect", { x: 60 + t * 110, y: 252, width: 14, height: 10, class: cls });
            lab.el(layer, "text", { x: 80 + t * 110, y: 261, class: "small", text: "texture " + (t + 1) });
        });
        lab.el(layer, "line", { x1: 400, y1: 257, x2: 430, y2: 257, class: "arrow hot dashed" });
        lab.el(layer, "text", { x: 438, y: 261, class: "small", text: "budget" });

        const longest = frames.reduce(function (most, frame) { return Math.max(most, frame.time); }, 0);
        const over = longest - budget.value;
        longOut.set(longest.toFixed(1) + " ms", longest <= budget.value + 0.6 ? "ok" : "bad");
        framesOut.set(String(frames.length));
        taskSpike.reach(budget.value === 4 && longest > 12);
        taskFit.reach(side === 4096 && frames.length <= 7 && longest <= 7);

        if (budget.value === 0)
            note.set("No time at all, and still every frame copies one part. So a load always ends, also when other work uses up the budget.", "ok");
        else if (over <= 0)
            note.set("Everything fits in the budget.", "ok");
        else if (part.value === "all")
            note.set("The clock is checked only between textures, so a frame can pass its budget by almost a whole texture: here by " + over.toFixed(1) + " ms.", over > 0.6 ? "bad" : "ok");
        else
            note.set("The clock is checked after each part, so a frame passes its budget by less than one part (0.6 ms): here by " + over.toFixed(1) + " ms.", "ok");
    });
});
