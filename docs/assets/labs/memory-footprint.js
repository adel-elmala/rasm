// Labs of docs/guides/memory-footprint.html.

// A model with a number of images is loaded: every image is decoded into memory of its own, then each is copied to a
// GPU texture of the same size and its decoded data is freed. Two choices set the peak: when the textures are made, and
// whether a freed block goes back to the system or stays with the allocator.
RasmLab.register("load-peak", function (lab) {
    const svg = lab.svg(760, 300, "One bar per step of a load: the GPU textures at the bottom, the decoded images above them, and the freed memory the allocator keeps on top. A dashed line marks the peak.");
    const images = lab.slider({ label: "Images of 20 MiB", min: 2, max: 20, step: 1, value: 10 });
    const create = lab.choice({ label: "Make the GPU textures", options: [{ value: "first", label: "all before the first copy" }, { value: "late", label: "each when its copy starts" }], value: "first" });
    const pages = lab.toggle({ label: "Freed blocks go back to the system", value: false });
    const peakOut = lab.readout("peak");
    const steadyOut = lab.readout("after the load");
    const needOut = lab.readout("the textures alone");
    const note = lab.note();
    const taskPeak = lab.task("With 10 images or more, get the peak to at most 10 % above the textures alone.");
    const taskTwice = lab.task("Find the case where the memory looks fine after the load, but the peak was twice as high.");

    const MIB = 20;
    const X0 = 56;
    const W = 690;
    const TOP = 46;
    const BOTTOM = 250;
    const bars = lab.el(svg, "g");
    lab.el(svg, "path", { d: `M${X0},${BOTTOM}H${X0 + W}`, class: "arrow" });
    const peakLine = lab.el(svg, "path", { class: "arrow hot dashed" });
    const peakText = lab.el(svg, "text", { x: X0 + W, class: "end small t-hot halo", text: "" });
    const phaseText = lab.el(svg, "g");

    lab.draw(function () {
        const n = images.value;
        const late = create.value === "late";
        const steps = [];
        let decoded = 0;
        let textures = 0;
        let kept = 0;
        function record() { steps.push({ textures: textures, decoded: decoded, kept: kept }); }
        for (let i = 0; i < n; i++) {
            decoded += MIB;
            record();
        }
        if (!late) textures = n * MIB;
        for (let i = 0; i < n; i++) {
            if (late) textures += MIB;
            record(); // the image and its texture both exist while the copy runs
            decoded -= MIB;
            if (!pages.value) kept += MIB;
        }
        record();

        const sums = steps.map(function (s) { return s.textures + s.decoded + s.kept; });
        const peak = Math.max.apply(null, sums);
        const steady = sums[sums.length - 1];
        const need = n * MIB;
        const scale = (BOTTOM - TOP) / (2 * need * 1.02);
        const slot = W / steps.length;
        lab.clear(bars);
        steps.forEach(function (s, i) {
            let y = BOTTOM;
            [["textures", "mem"], ["decoded", "cpu"], ["kept", "hot"]].forEach(function (part) {
                const h = s[part[0]] * scale;
                y -= h;
                if (h > 0) lab.el(bars, "rect", { x: X0 + i * slot + 1, y: y, width: Math.max(1, slot - 2), height: h, class: part[1] });
            });
        });
        const peakY = BOTTOM - peak * scale;
        lab.set(peakLine, { d: `M${X0},${peakY}H${X0 + W}` });
        lab.set(peakText, { y: peakY - 6, text: `peak ${peak} MiB` });
        lab.clear(phaseText);
        const middle = X0 + n * slot;
        lab.el(phaseText, "text", { x: (X0 + middle) / 2, y: BOTTOM + 20, class: "mid small", text: "decode every image" });
        lab.el(phaseText, "text", { x: (middle + X0 + W - slot) / 2, y: BOTTOM + 20, class: "mid small", text: "copy and free, one by one" });
        lab.el(phaseText, "path", { d: `M${middle},${TOP - 4}V${BOTTOM + 26}`, class: "arrow dashed" });
        lab.el(phaseText, "rect", { x: X0, y: 8, width: 12, height: 12, class: "mem" });
        lab.el(phaseText, "text", { x: X0 + 18, y: 18, class: "small", text: "GPU textures" });
        lab.el(phaseText, "rect", { x: X0 + 120, y: 8, width: 12, height: 12, class: "cpu" });
        lab.el(phaseText, "text", { x: X0 + 138, y: 18, class: "small", text: "decoded images" });
        lab.el(phaseText, "rect", { x: X0 + 252, y: 8, width: 12, height: 12, class: "hot" });
        lab.el(phaseText, "text", { x: X0 + 270, y: 18, class: "small", text: "freed, but kept by the allocator" });

        peakOut.set(`${peak} MiB`, peak <= need * 1.1 ? "ok" : "bad");
        steadyOut.set(`${steady} MiB`, steady === need ? "ok" : "bad");
        needOut.set(`${need} MiB`);
        taskPeak.reach(n >= 10 && peak <= need * 1.1);
        taskTwice.reach(steady === need && peak === 2 * need);
        if (!late && !pages.value) note.set("Everything exists at once, and the freed images never leave: the program stays at its peak.", "bad");
        else if (!late) note.set("The images leave as they are copied. But all the textures were made while all the images were still there, so the peak is the sum of both.", "bad");
        else if (!pages.value) note.set("Each texture comes late, but the image it replaces stays with the allocator. So the sum still grows to twice the textures.", "bad");
        else note.set("One image leaves as the next texture comes. The sum is never more than the textures and one image.", "ok");
    });
});

// A pool for models of 12 MiB each, loaded one after another. Its buffer is made at its limit at once, grows to what is
// needed, doubles, or doubles with a largest step. Each growth makes a new buffer and copies the old one into it.
RasmLab.register("pool-growth", function (lab) {
    const svg = lab.svg(760, 290, "One bar per model loaded: how much of the pool is used, and how much it holds beyond that. Small marks show where the pool grew.");
    const models = lab.slider({ label: "Models of 12 MiB", min: 1, max: 40, step: 1, value: 10 });
    const policy = lab.choice({ label: "The pool", options: [{ value: "fixed", label: "full size at once" }, { value: "exact", label: "grows to what is needed" }, { value: "double", label: "doubles" }, { value: "capped", label: "doubles, by at most 64 MiB" }], value: "fixed" });
    const heldOut = lab.readout("the pool holds");
    const unusedOut = lab.readout("of it unused");
    const copiedOut = lab.readout("copied while growing");
    const note = lab.note();
    const taskGood = lab.task("Load 17 models with at most 64 MiB unused and at most 500 MiB copied.");
    const taskHalf = lab.task("Let doubling waste at least 45 % of what the pool holds.");

    const MODEL = 12;
    const LIMIT = 512;
    const FIRST = 2;
    const STEP = 64;
    const X0 = 56;
    const W = 690;
    const TOP = 40;
    const BOTTOM = 240;
    const bars = lab.el(svg, "g");
    lab.el(svg, "path", { d: `M${X0},${BOTTOM}H${X0 + W}`, class: "arrow" });
    lab.el(svg, "path", { d: `M${X0},${TOP}H${X0 + W}`, class: "arrow dashed" });
    lab.el(svg, "text", { x: X0 - 6, y: TOP + 4, class: "end small", text: "512" });
    lab.el(svg, "text", { x: X0 - 6, y: BOTTOM + 4, class: "end small", text: "0" });
    lab.el(svg, "text", { x: X0, y: 22, class: "small", text: "MiB. The dashed line is the pool's limit; a mark under a bar is a growth." });
    lab.el(svg, "text", { x: X0 + W / 2, y: 280, class: "mid small", text: "models loaded, one after another" });

    function grow(size, needed) {
        if (policy.value === "exact") return Math.min(LIMIT, needed);
        const step = policy.value === "capped" ? Math.min(size, STEP) : size;
        return Math.min(LIMIT, Math.max(needed, size + step));
    }

    lab.draw(function () {
        const n = models.value;
        let size = policy.value === "fixed" ? LIMIT : FIRST;
        let copied = 0;
        let growths = 0;
        const scale = (BOTTOM - TOP) / LIMIT;
        const slot = W / n;
        const width = Math.min(60, slot * 0.8);
        lab.clear(bars);
        for (let i = 1; i <= n; i++) {
            const used = i * MODEL;
            const grew = used > size;
            if (grew) {
                copied += size;
                growths++;
                size = grow(size, used);
            }
            const x = X0 + (i - 0.5) * slot - width / 2;
            lab.el(bars, "rect", { x: x, y: BOTTOM - used * scale, width: width, height: used * scale, class: "mem" });
            if (size > used) lab.el(bars, "rect", { x: x, y: BOTTOM - size * scale, width: width, height: (size - used) * scale, class: "paper" });
            if (grew) lab.el(bars, "rect", { x: x, y: BOTTOM + 6, width: width, height: 5, class: "hot" });
        }
        const used = n * MODEL;
        const unused = size - used;
        heldOut.set(`${size} MiB`);
        unusedOut.set(`${unused} MiB`, unused <= STEP ? "ok" : "bad");
        copiedOut.set(`${copied} MiB`, copied <= 500 ? "ok" : "bad");
        taskGood.reach(n === 17 && unused <= STEP && copied <= 500);
        taskHalf.reach(policy.value === "double" && unused >= 0.45 * size);
        if (policy.value === "fixed") note.set(`No copy ever, but ${unused} MiB lie unused, and every program pays for the biggest scene.`, unused <= STEP ? "ok" : "bad");
        else if (policy.value === "exact") note.set(`Nothing is unused, but each model makes a new buffer and copies all that came before: ${growths} growths.`, copied <= 500 ? "ok" : "bad");
        else if (unused > STEP) note.set("Few copies, but just after a big step almost half of the pool is empty.", "bad");
        else note.set(`${growths} growths, and little is unused.`, "ok");
    });
});
