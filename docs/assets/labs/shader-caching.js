// Labs of docs/guides/shader-caching.html.

// Six cache entries: a top file, an entry point, its defines, and the files it includes. One change to the inputs,
// then the next start looks up each entry by its key: the first 8 hex digits of a real 128-bit FNV-1a hash of the
// inputs, each hashed with its length first. An entry whose real inputs changed must be compiled again; one whose
// key did not change is read from the cache. Read with changed inputs, it is stale: the bug a missing input causes.
// The three keys: the top file, the entry point and the defines; every input the compiler read (a manifest); every
// input, with the whole include folder instead of the files each entry read.
RasmLab.register("cache-keys", function (lab) {
    const ENTRIES = [
        { file: "scene.slang", entry: "vertMain", defines: "", includes: ["common", "lighting"] },
        { file: "scene.slang", entry: "fragMain", defines: "", includes: ["common", "lighting"] },
        { file: "scene.slang", entry: "fragMain", defines: "MASK", includes: ["common", "lighting"] },
        { file: "shadow.slang", entry: "vertMain", defines: "", includes: ["common"] },
        { file: "cull.slang", entry: "main", defines: "", includes: ["common"] },
        { file: "post.slang", entry: "main", defines: "", includes: [] },
    ];
    const FOLDER = ["common", "lighting"];
    const CHANGES = [
        { value: "none", label: "nothing" },
        { value: "lighting", label: "edit lighting.slang" },
        { value: "common", label: "edit common.slang" },
        { value: "scene", label: "edit scene.slang" },
        { value: "define", label: "MASK gets a define" },
        { value: "compiler", label: "new compiler" },
        { value: "struct", label: "a CPU struct" },
    ];
    const COMPILE_MS = 60;
    const READ_MS = 1;

    const PRIME = (1n << 88n) + 0x13Bn;
    const BITS = (1n << 128n) - 1n;

    function hashText(key, text) {
        const bytes = [];
        for (let i = 0; i < 8; ++i) bytes.push(i === 0 ? text.length : 0);      // the length, as 8 bytes
        for (let i = 0; i < text.length; ++i) bytes.push(text.charCodeAt(i));
        bytes.forEach(function (byte) { key = ((key ^ BigInt(byte)) * PRIME) & BITS; });
        return key;
    }

    // The text of an input before or after the change: an edit makes version 2 of it.
    function textOf(name, change) {
        return name + (name === change ? " v2" : " v1");
    }

    function definesOf(item, change) {
        return item.defines + (change === "define" && item.defines ? " FAST" : "");
    }

    function keyOf(item, change, mode) {
        const top = item.file.split(".")[0];
        let key = 0x6c62272e07bb014262b821756295c58dn;
        const inputs = [item.file, item.entry, definesOf(item, change), textOf(top, change)];
        if (mode === "manifest") item.includes.forEach(function (name) { inputs.push(textOf(name, change)); });
        if (mode === "folder") FOLDER.forEach(function (name) { inputs.push(textOf(name, change)); });
        if (mode !== "top") inputs.push(textOf("compiler", change));
        inputs.forEach(function (text) { key = hashText(key, text); });
        return key.toString(16).padStart(32, "0");
    }

    const svg = lab.svg(760, 300, "Six cache entries as rows: top file, entry point, defines, included files, and the start of the key before and after the change. The last column says what the next start does with each: read it from the cache, compile it, or read stale code.");
    const header = ["top file", "entry point", "defines", "includes", "key: before → after", "next start"];
    const COLUMNS = [20, 112, 184, 262, 398, 548];
    header.forEach(function (text, i) {
        lab.el(svg, "text", { x: COLUMNS[i], y: 26, class: "small title", text: text });
    });
    const rows = ENTRIES.map(function (item, i) {
        const y = 44 + i * 40;
        const back = lab.el(svg, "rect", { x: 12, y: y, width: 736, height: 34, rx: 5, class: "paper" });
        const file = lab.el(svg, "text", { x: COLUMNS[0], y: y + 22, class: "small mono", text: item.file });
        lab.el(svg, "text", { x: COLUMNS[1], y: y + 22, class: "small mono", text: item.entry });
        const defines = lab.el(svg, "text", { x: COLUMNS[2], y: y + 22, class: "small mono", text: item.defines || "-" });
        const includes = lab.el(svg, "text", { x: COLUMNS[3], y: y + 22, class: "small mono" });
        const names = {};
        if (item.includes.length === 0) lab.el(includes, "tspan", { text: "-" });
        item.includes.forEach(function (name, n) {
            if (n > 0) lab.el(includes, "tspan", { text: ", " });
            names[name] = lab.el(includes, "tspan", { text: name });
        });
        const key = lab.el(svg, "text", { x: COLUMNS[4], y: y + 22, class: "small mono" });
        const status = lab.el(svg, "rect", { x: COLUMNS[5] - 8, y: y + 5, width: 200, height: 24, rx: 4 });
        const label = lab.el(svg, "text", { x: COLUMNS[5] + 92, y: y + 22, class: "mid small" });
        return { back: back, file: file, defines: defines, names: names, key: key, status: status, label: label };
    });

    const change = lab.choice({ label: "change", options: CHANGES, value: "lighting" });
    const keyMode = lab.choice({
        label: "the key holds",
        options: [
            { value: "top", label: "top file and defines" },
            { value: "manifest", label: "every input read" },
            { value: "folder", label: "whole include folder" },
        ],
        value: "top",
    });
    const compiledOut = lab.readout("compiled");
    const staleOut = lab.readout("stale hits");
    const timeOut = lab.readout("shader time at the start");
    const note = lab.note();
    const fixTask = lab.task("lighting.slang is edited, as at the start. Get 0 stale hits with the fewest compiles.");
    const luckyTask = lab.task("Find a change that the key \"top file and defines\" handles right.");
    const wasteTask = lab.task("Make a start that compiles an entry whose code did not change.");

    lab.draw(function () {
        let compiled = 0;
        let stale = 0;
        let wasted = 0;
        ENTRIES.forEach(function (item, i) {
            // The key of exactly the inputs the compiler reads tells whether the code changes.
            const real = keyOf(item, "none", "manifest") !== keyOf(item, change.value, "manifest");
            const before = keyOf(item, "none", keyMode.value);
            const after = keyOf(item, change.value, keyMode.value);
            const row = rows[i];
            let text = "read from the cache";
            let cls = "ok o-50";
            if (before !== after) {
                text = real ? "compiled" : "compiled, same code";
                cls = "gpu o-50";
                compiled += 1;
                if (!real) wasted += 1;
            } else if (real) {
                text = "stale: old code";
                cls = "bad o-50";
                stale += 1;
            } else if (change.value === "struct") {
                text = "read, layouts checked";
            }
            lab.set(row.status, { class: cls });
            lab.set(row.label, { text: text });
            lab.set(row.key, { text: before.slice(0, 8) + (before === after ? "  same" : "→" + after.slice(0, 8)), class: "small mono" + (before !== after ? " t-hot" : "") });
            lab.set(row.back, { class: real ? "zone" : "paper" });
            lab.set(row.file, { class: "small mono" + (change.value === "scene" && item.file === "scene.slang" ? " t-hot" : "") });
            lab.set(row.defines, { text: definesOf(item, change.value).replace(" ", ",") || "-", class: "small mono" + (change.value === "define" && item.defines ? " t-hot" : "") });
            Object.keys(row.names).forEach(function (name) {
                lab.set(row.names[name], { class: name === change.value ? "t-hot" : "" });
            });
        });
        const time = compiled * COMPILE_MS + (ENTRIES.length - compiled) * READ_MS;
        compiledOut.set(compiled + " of " + ENTRIES.length, "gpu");
        staleOut.set(String(stale), stale > 0 ? "bad" : "ok");
        timeOut.set(time + " ms");

        const real = change.value !== "none" && change.value !== "struct";
        fixTask.reach(change.value === "lighting" && stale === 0 && wasted === 0);
        luckyTask.reach(real && keyMode.value === "top" && stale === 0);
        wasteTask.reach(wasted > 0);

        if (stale > 0)
            note.set("Wrong: " + stale + " entries changed but kept their key, so the start reads old code. The edit does not show, with no error.", "bad");
        else if (change.value === "struct")
            note.set("Right: a CPU struct is not an input of the compiled code, so every entry is read. The stored layouts are checked against the new struct, so a mismatch is still caught.", "ok");
        else if (change.value === "none")
            note.set("Nothing changed: every entry is read from the cache.", "ok");
        else if (wasted > 0)
            note.set("Right, at a cost: the whole folder is in every key, so entries that never read the edited file are compiled too.", "ok");
        else
            note.set("Right: exactly the entries whose inputs changed are compiled again.", "ok");
    });
});
