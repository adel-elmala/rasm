// Labs of docs/guides/asset-cooking.html.

// Section 4: each output's key is a hash of the settings, the source path and every file it reads (its path and its
// bytes; here a file's bytes are its name and how often it was edited). A cook skips an output whose key is in the
// manifest, deletes the outputs of inputs no longer listed, and finds encoded textures in a cache keyed by the image's
// bytes, its kind of slot and the settings. The hash is FNV-1a, 32 bits.
RasmLab.register("cook-incremental", function (lab) {
    const svg = lab.svg(760, 380, "Input files on the left, grouped by the output they feed; outputs on the right with the key stored in the manifest and the key now. An edited file and its arrow are highlighted; each output says whether it is up to date, cooks again, and how many textures it encodes or takes from the cache.");
    const JOBS = [
        {
            name: "helmet.gltf", label: "a model and the files it names", out: "cooked helmet",
            files: ["helmet.gltf", "helmet.bin", "albedo.jpg", "metalRough.jpg", "normal.jpg", "ao.jpg", "emissive.jpg"],
            textures: [["albedo.jpg", "color"], ["metalRough.jpg", "data"], ["normal.jpg", "normal"], ["ao.jpg", "occlusion"], ["emissive.jpg", "color"]],
        },
        { name: "bunny.obj", label: "a model", out: "cooked bunny", files: ["bunny.obj"], textures: [] },
        { name: "bunny-atlas.jpg", label: "a lone texture", out: "cooked bunny-atlas", files: ["bunny-atlas.jpg"], textures: [["bunny-atlas.jpg", "color"]] },
    ];

    const target = lab.choice({ label: "Texture target", options: [{ value: "bc", label: "bc" }, { value: "uastc", label: "uastc" }], value: "bc" });
    const listBunny = lab.toggle({ label: "bunny.obj in the input list", value: true });
    lab.button("Cook", function () { cook(); });
    const cookOut = lab.readout("cook again");
    const skipOut = lab.readout("up to date");
    const encodeOut = lab.readout("textures to encode");
    const note = lab.note();

    const edits = {};
    let cookedEdits = {};
    let manifest = {};
    const cache = {};
    JOBS.forEach(function (job) { job.files.forEach(function (file) { edits[file] = 0; }); });

    function fnv(text) {
        let h = 0x811c9dc5;
        for (let i = 0; i < text.length; i++) {
            h ^= text.charCodeAt(i);
            h = Math.imul(h, 0x01000193) >>> 0;
        }
        return ("00000000" + h.toString(16)).slice(-8);
    }
    function bytesOf(file) { return file + "#" + edits[file]; }
    function settings() { return "cook 1|format 1.0|layout key|zstd 18|textures " + target.value + "|quality default"; }
    function jobKey(job) {
        let text = settings() + "|" + job.name;
        job.files.forEach(function (file) { text += "|" + file + ":" + bytesOf(file).length + ":" + bytesOf(file); });
        return fnv(text);
    }
    function textureKey(texture) { return fnv(settings() + "|texture|" + texture[1] + "|" + bytesOf(texture[0])); }
    function listed(job) { return job.name !== "bunny.obj" || listBunny.value; }

    function cook() {
        const next = {};
        JOBS.forEach(function (job) {
            if (!listed(job)) return;
            next[job.name] = jobKey(job);
            if (manifest[job.name] !== next[job.name])
                job.textures.forEach(function (texture) { cache[textureKey(texture)] = true; });
        });
        manifest = next;
        cookedEdits = Object.assign({}, edits);
    }
    cook();

    lab.el(svg, "text", { x: 20, y: 22, class: "title", text: "inputs: click one to edit it" });
    lab.el(svg, "text", { x: 430, y: 22, class: "title", text: "outputs, by key" });
    lab.el(svg, "rect", { x: 430, y: 34, width: 310, height: 44, rx: 6, class: "zone" });
    const settingsText = lab.el(svg, "text", { x: 442, y: 52, class: "small" });
    const settingsKey = lab.el(svg, "text", { x: 442, y: 68, class: "small mono t-faint" });

    const arrows = lab.el(svg, "g", {});
    const rows = [];
    let y = 44;
    JOBS.forEach(function (job) {
        lab.el(svg, "text", { x: 20, y: y + 12, class: "small t-faint", text: job.label });
        const top = y + 18;
        job.boxes = job.files.map(function (file, i) {
            const g = lab.el(svg, "g", {});
            const rect = lab.el(g, "rect", { x: 20, y: top + i * 26, width: 180, height: 22, rx: 4 });
            lab.el(g, "text", { x: 30, y: top + i * 26 + 15, class: "small mono", text: file });
            const mark = lab.el(g, "text", { x: 192, y: top + i * 26 + 15, class: "end small t-hot" });
            lab.clickable(g, "Edit " + file, function () { edits[file] += 1; });
            return { file: file, rect: rect, mark: mark, cy: top + i * 26 + 11 };
        });
        const bottom = top + job.files.length * 26 - 4;
        const cy = (top + bottom) / 2;
        job.cy = cy;
        job.outRect = lab.el(svg, "rect", { x: 430, y: cy - 23, width: 310, height: 46, rx: 6 });
        job.outTitle = lab.el(svg, "text", { x: 442, y: cy - 7, class: "small title", text: job.out });
        job.outKeys = lab.el(svg, "text", { x: 728, y: cy - 7, class: "end small mono" });
        job.outState = lab.el(svg, "text", { x: 442, y: cy + 12, class: "small" });
        rows.push(job);
        y = bottom + 18;
    });

    lab.draw(function () {
        lab.clear(arrows);
        lab.set(settingsText, { text: `settings: textures ${target.value}, quality default, zstd 18, cook 1` });
        lab.set(settingsKey, { text: `part of every key: ${fnv(settings())}` });
        let again = 0;
        let fresh = 0;
        let encodes = 0;
        let removed = 0;
        let editedFiles = 0;
        rows.forEach(function (job) {
            const isListed = listed(job);
            const key = jobKey(job);
            const stored = manifest[job.name];
            job.boxes.forEach(function (box) {
                const edited = edits[box.file] !== cookedEdits[box.file];
                if (edited) editedFiles += 1;
                lab.set(box.rect, { class: !isListed ? "ghost" : edited ? "hot" : "box" });
                lab.set(box.mark, { text: edited ? "edited" : "" });
                lab.el(arrows, "line", { x1: 202, y1: box.cy, x2: 426, y2: job.cy, class: !isListed ? "arrow thin dashed o-25" : edited ? "arrow hot" : "arrow thin o-50" });
            });

            let state;
            let cls;
            if (!isListed) {
                state = stored ? "not listed: its output is deleted at the next cook" : "not listed: no output";
                cls = stored ? "bad" : "ghost";
                if (stored) removed += 1;
                lab.set(job.outKeys, { text: stored ? `stored ${stored}` : "" });
            } else if (stored === key) {
                state = "up to date: skipped";
                cls = "ok";
                fresh += 1;
                lab.set(job.outKeys, { text: `stored ${stored} = now` });
            } else {
                const toEncode = job.textures.filter(function (texture) { return !cache[textureKey(texture)]; }).length;
                const reused = job.textures.length - toEncode;
                encodes += toEncode;
                again += 1;
                cls = "hot";
                const what = job.textures.length === 0 ? "no textures" :
                    `${toEncode} texture${toEncode === 1 ? "" : "s"} to encode, ${reused} from the cache`;
                state = (stored ? "cooks again: " : "new, cooks: ") + what;
                lab.set(job.outKeys, { text: stored ? `stored ${stored} → ${key}` : `now ${key}` });
            }
            lab.set(job.outRect, { class: cls });
            lab.set(job.outState, { text: state });
        });

        cookOut.set(String(again), again > 0 ? "hot" : "ok");
        skipOut.set(String(fresh), "ok");
        encodeOut.set(String(encodes), encodes > 0 ? "hot" : "ok");
        if (again === 0 && removed === 0)
            note.set("Every key is in the manifest and every output is there: a cook now does nothing.", "ok");
        else if (removed > 0 && again === 0)
            note.set("bunny.obj left the list: the next cook deletes its output, so the package holds only what the list names.", "bad");
        else if (encodes === 0)
            note.set(`${again} output${again === 1 ? "" : "s"} cook${again === 1 ? "s" : ""} again, but no image changed: every texture comes from the cache, the slow part is skipped.`, "ok");
        else if (editedFiles === 0)
            note.set(`The settings changed, so every key changed: ${again} outputs cook again and ${encodes} textures are encoded, unless the cache has them from an earlier cook with these settings.`, "bad");
        else
            note.set(`${again} output${again === 1 ? "" : "s"} cook${again === 1 ? "s" : ""} again; ${encodes} texture${encodes === 1 ? " is" : "s are"} encoded: only the images whose bytes changed.`, "ok");
    });
});

// Section 6: the load's texture work on a pool of workers. UASTC is transcoded to BC7: 34 ms for one 2048² level on
// one worker, so about 45 ms for a whole mip chain (4/3 of the top level's texels). A BC7 file with zstd inflates in
// about 1 ms. Equal jobs on W workers end after ceil(n / W) jobs.
RasmLab.register("cook-textures", function (lab) {
    const svg = lab.svg(760, 350, "Two panels of load workers on one time axis. Top: BC files, each a tiny bar of about 1 millisecond. Bottom: UASTC files, each a bar of about 45 milliseconds. Each lane is a worker. On a GPU without BC the top panel is crossed out.");
    const TRANSCODE_MS = 34 * 4 / 3;
    const INFLATE_MS = 1;
    const count = lab.slider({ label: "2048² textures", min: 1, max: 48, step: 1, value: 12 });
    const workers = lab.slider({ label: "Load workers", min: 1, max: 8, step: 1, value: 4 });
    const gpu = lab.choice({ label: "GPU", options: [{ value: "bc", label: "samples BC" }, { value: "none", label: "no BC (phone)" }], value: "bc" });
    const bcOut = lab.readout("BC files: done after");
    const uastcOut = lab.readout("UASTC files: done after");
    const cpuOut = lab.readout("UASTC: CPU time, all workers");
    const note = lab.note();

    const X0 = 100;
    const X1 = 730;
    const PANELS = [
        { y: 34, title: "BC7, BC5, BC4 + zstd", sub: "inflate: about 1 ms each", ms: INFLATE_MS },
        { y: 184, title: "UASTC + zstd", sub: "transcode: 45 ms each", ms: TRANSCODE_MS },
    ];
    const PANEL_H = 110;
    const groups = PANELS.map(function (panel) {
        lab.el(svg, "text", { x: X0, y: panel.y - 8, class: "small title", text: panel.title });
        panel.subText = lab.el(svg, "text", { x: X0 + 150, y: panel.y - 8, class: "small", text: panel.sub });
        lab.el(svg, "rect", { x: X0, y: panel.y, width: X1 - X0, height: PANEL_H, class: "paper" });
        return lab.el(svg, "g", {});
    });
    const axis = lab.el(svg, "g", {});

    function fmt(ms) {
        return `${Math.round(ms)} ms`;
    }

    lab.draw(function () {
        const n = count.value;
        const w = workers.value;
        const rounds = Math.ceil(n / w);
        const spans = PANELS.map(function (panel) { return rounds * panel.ms; });
        const total = spans[1];
        const scale = (X1 - X0) / total;
        const lane = Math.min(14, (PANEL_H - 8) / w - 2);
        const noBc = gpu.value === "none";

        PANELS.forEach(function (panel, p) {
            const g = groups[p];
            lab.clear(g);
            for (let k = 0; k < w; k++)
                lab.el(g, "text", { x: X0 - 6, y: panel.y + 6 + k * (lane + 2) + lane - 2, class: "end small t-faint", text: w <= 6 || k === 0 || k === w - 1 ? `worker ${k + 1}` : "" });
            for (let i = 0; i < n; i++) {
                const k = i % w;
                const r = Math.floor(i / w);
                const x = X0 + r * panel.ms * scale;
                const width = Math.max(1.5, panel.ms * scale - (panel.ms * scale > 4 ? 1.5 : 0));
                lab.el(g, "rect", { x: x, y: panel.y + 6 + k * (lane + 2), width: width, height: lane, class: p === 0 && noBc ? "ghost" : "cpu" });
            }
            const end = X0 + spans[p] * scale;
            if (p === 0 && noBc) {
                lab.el(g, "rect", { x: X0 + 40, y: panel.y + 30, width: 420, height: 50, rx: 6, class: "bad" });
                lab.el(g, "text", { x: X0 + 250, y: panel.y + 52, class: "mid small title", text: "this GPU can't sample BC7, BC5 or BC4" });
                lab.el(g, "text", { x: X0 + 250, y: panel.y + 68, class: "mid small", text: "the load fails: cook this package with UASTC" });
                return;
            }
            lab.el(g, "line", { x1: end, y1: panel.y - 2, x2: end, y2: panel.y + PANEL_H + 2, class: "arrow hot" });
            const label = fmt(spans[p]);
            const right = end + 6 + label.length * 6 < X1 + 30;
            lab.el(g, "text", { x: right ? end + 6 : end - 6, y: panel.y + PANEL_H - 6, class: (right ? "" : "end ") + "small halo t-hot", text: label });
        });
        lab.set(PANELS[1].subText, { text: noBc ? "transcode to ASTC or ETC2" : "transcode: 45 ms each" });

        lab.clear(axis);
        const ay = 184 + PANEL_H + 18;
        lab.el(axis, "line", { x1: X0, y1: ay, x2: X1, y2: ay, class: "arrow" });
        for (let t = 0; t <= 4; t++) {
            const x = X0 + (X1 - X0) * t / 4;
            lab.el(axis, "line", { x1: x, y1: ay - 4, x2: x, y2: ay + 4, class: "arrow" });
            lab.el(axis, "text", { x: x, y: ay + 18, class: "mid small", text: fmt(total * t / 4) });
        }
        lab.el(axis, "text", { x: 20, y: ay + 4, class: "small t-faint", text: "time at load" });

        bcOut.set(noBc ? "fails" : fmt(spans[0]), noBc ? "bad" : "ok");
        uastcOut.set(fmt(spans[1]), "cpu");
        cpuOut.set(fmt(n * TRANSCODE_MS), "hot");
        if (noBc)
            note.set(`Without BC on the GPU only the UASTC package loads: ${n} textures take ${fmt(spans[1])} of transcoding on ${w} worker${w === 1 ? "" : "s"}. The times shown are those of a BC7 transcode.`, "bad");
        else
            note.set(`${n} textures on ${w} worker${w === 1 ? "" : "s"}: the BC files are in after ${fmt(spans[0])}, the UASTC ones after ${fmt(spans[1])}. The video memory is the same; UASTC buys a package every GPU reads.`, "ok");
    });
});
