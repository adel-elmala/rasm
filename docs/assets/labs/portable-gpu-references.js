// Labs of docs/guides/portable-gpu-references.html.

// The worked example: one 64-bit reference p into a buffer, and p + i. Adding i elements adds i × size to the 64 bits. Vulkan
// reads them as an address; D3D12 as a heap index (high 32 bits, the SRV; + 1 the UAV, which every access goes through)
// and a byte offset (low 32 bits); WebGPU as a pool slot and a byte offset, read as 4-byte words. A carry past 4 GB
// changes the high bits.
RasmLab.register("gpu-reference", function (lab) {
    const svg = lab.svg(760, 340, "The 64 bits of a reference p and of p + i, split into bits 63..32 and 31..0, and below them what the chosen graphics API reads: an address, a descriptor heap view and an offset, or a storage pool and a word.");
    const api = lab.choice({
        label: "Graphics API",
        options: [{ value: "vulkan", label: "Vulkan" }, { value: "d3d12", label: "D3D12" }, { value: "webgpu", label: "WebGPU" }],
        value: "d3d12",
    });
    const size = lab.choice({
        label: "Element size",
        options: [{ value: 4, label: "4 B" }, { value: 16, label: "16 B" }, { value: 20, label: "20 B" }, { value: 64, label: "64 B" }],
        value: 20,
    });
    const index = lab.slider({ label: "Index i", min: 0, max: 40, value: 5 });
    const refOut = lab.readout("p + i, 64 bits");
    const readOut = lab.readout("what the GPU reads");
    const addOut = lab.readout("bytes added");
    const note = lab.note();
    const wordTask = lab.task("Read the example's element on WebGPU: it starts at word 1049.");
    const lastTask = lab.task("On D3D12, find the last whole element before the 4 GB end.");
    const carryTask = lab.task("Make the add change the high half of the 64 bits.");

    const TWO32 = 4294967296;
    const VULKAN_BUFFER = 0x240100000n;     // a made-up device address of the buffer's start
    const HEAP_INDEX = 12n;                 // the buffer's SRV; its UAV is 13
    const POOL_SLOT = 2n;
    const BASES = [
        { offset: 0, label: "0" },
        { offset: 4096, label: "4096" },
        { offset: TWO32 - 64, label: "4 GB − 64" },
    ];
    let base = 1;

    function hex32(value) {
        return "0x" + value.toString(16).toUpperCase().padStart(8, "0");
    }
    function hex64(value) {
        const digits = value.toString(16).toUpperCase().padStart(16, "0");
        return `0x${digits.slice(0, 8)}_${digits.slice(8)}`;
    }
    function bitsOf(offset) {
        if (api.value === "vulkan") return VULKAN_BUFFER + BigInt(offset);
        return ((api.value === "d3d12" ? HEAP_INDEX : POOL_SLOT) << 32n) | BigInt(offset);
    }

    // Base offsets: clickable chips.
    lab.el(svg, "text", { x: 20, y: 22, class: "small", text: "p points this far into the buffer (click):" });
    const chips = BASES.map(function (b, k) {
        const g = lab.el(svg, "g");
        const rect = lab.el(g, "rect", { x: 300 + k * 110, y: 8, width: 100, height: 22, rx: 11 });
        lab.el(g, "text", { x: 350 + k * 110, y: 23, class: "mid small", text: b.label });
        lab.clickable(g, "Start " + b.label + " bytes into the buffer", function () { base = k; });
        return rect;
    });

    // Two rows of bits: p, then p + i.
    function bitRow(y, name) {
        lab.el(svg, "text", { x: 20, y: y + 23, class: "mono", text: name });
        const high = lab.el(svg, "rect", { x: 110, y: y, width: 315, height: 34, rx: 3 });
        const low = lab.el(svg, "rect", { x: 425, y: y, width: 315, height: 34, rx: 3 });
        const highText = lab.el(svg, "text", { x: 267, y: y + 22, class: "mid mono" });
        const lowText = lab.el(svg, "text", { x: 582, y: y + 22, class: "mid mono" });
        const whole = lab.el(svg, "text", { x: 425, y: y + 22, class: "mid mono" });
        return { high: high, low: low, highText: highText, lowText: lowText, whole: whole };
    }
    lab.el(svg, "text", { x: 267, y: 52, class: "mid small t-faint", text: "bits 63..32" });
    lab.el(svg, "text", { x: 582, y: 52, class: "mid small t-faint", text: "bits 31..0" });
    const rowP = bitRow(58, "p");
    const highMeaning = lab.el(svg, "text", { x: 267, y: 108, class: "mid small" });
    const lowMeaning = lab.el(svg, "text", { x: 582, y: 108, class: "mid small" });
    lab.el(svg, "line", { x1: 582, y1: 114, x2: 582, y2: 140, class: "arrow hot", "marker-end": "url(#ah-hot)" });
    const addText = lab.el(svg, "text", { x: 594, y: 132, class: "small t-hot" });
    const rowQ = bitRow(144, "p + i");

    // What the API reads: how it finds the buffer (left), the buffer's elements (right).
    const findTitle = lab.el(svg, "text", { x: 20, y: 202, class: "small title" });
    const finder = lab.el(svg, "g");
    const stripTitle = lab.el(svg, "text", { x: 330, y: 202, class: "small title" });
    const strip = lab.el(svg, "g");
    const STRIP_X = 330;
    const STRIP_W = 410;

    lab.draw(function () {
        const offset = BASES[base].offset;
        const elementSize = size.value;
        const i = index.value;
        const added = i * elementSize;
        const end = offset + added;                 // the element's first byte, as a 32-bit offset would need it
        const past = end + elementSize > TWO32;     // the element is not inside 4 GB
        const p = bitsOf(offset);
        const q = p + BigInt(added);
        const pHigh = p >> 32n;
        const qHigh = q >> 32n;
        const qLow = q & 0xFFFFFFFFn;
        const carried = qHigh !== pHigh;

        chips.forEach(function (rect, k) { lab.set(rect, { class: k === base ? "accent" : "box" }); });

        // The bits.
        // Vulkan: one 64-bit address in one bar; the others: two words.
        function fill(row, value, changed, changedHigh) {
            const vulkan = api.value === "vulkan";
            const changedClass = past ? "bad" : "hot";
            lab.set(row.high, { width: vulkan ? 630 : 315, class: vulkan ? (changed ? changedClass : "mem") : changedHigh ? "bad" : "paper" });
            lab.set(row.low, { class: vulkan ? "hide" : changed ? changedClass : "mem" });
            lab.set(row.highText, { text: vulkan ? "" : hex32(value >> 32n) });
            lab.set(row.lowText, { text: vulkan ? "" : hex32(value & 0xFFFFFFFFn) });
            lab.set(row.whole, { text: vulkan ? hex64(value) : "" });
        }
        fill(rowP, p, false, false);
        fill(rowQ, q, added > 0, carried);
        if (api.value === "vulkan") {
            lab.set(highMeaning, { x: 425, text: "one 64-bit buffer device address" });
            lab.set(lowMeaning, { text: "" });
        } else if (api.value === "d3d12") {
            lab.set(highMeaning, { x: 267, text: "heap index: the buffer's SRV (its UAV: + 1)" });
            lab.set(lowMeaning, { text: "byte offset in the buffer" });
        } else {
            lab.set(highMeaning, { x: 267, text: "storage pool slot" });
            lab.set(lowMeaning, { text: "byte offset in the pool" });
        }
        lab.set(addText, { text: `+ i × size = ${i} × ${elementSize} = ${added} bytes` });

        // How the API finds the buffer.
        lab.clear(finder);
        let target = null;      // where the arrow to the element starts
        if (api.value === "vulkan") {
            lab.set(findTitle, { text: "no table: the number is the place" });
            lab.el(finder, "rect", { x: 20, y: 222, width: 270, height: 56, rx: 6, class: "ghost" });
            lab.el(finder, "text", { x: 155, y: 246, class: "mid small", text: "loads, stores and atomics" });
            lab.el(finder, "text", { x: 155, y: 264, class: "mid small", text: "all go to the address" });
            target = { x: 155, y: 278 };
        } else if (api.value === "d3d12") {
            lab.set(findTitle, { text: "descriptor heap" });
            for (let k = 0; k < 5; k++) {
                const slot = 10 + k;
                const isSrv = BigInt(slot) === qHigh;
                const isUav = BigInt(slot) === qHigh + 1n;
                const cls = isSrv || isUav ? (carried ? "bad" : isUav ? "ok" : "box") : "paper";
                lab.el(finder, "rect", { x: 20 + k * 56, y: 222, width: 50, height: 32, rx: 3, class: cls });
                const kind = slot === 12 ? " SRV" : slot === 13 ? " UAV" : "";
                lab.el(finder, "text", { x: 45 + k * 56, y: 243, class: "mid small", text: slot + kind });
            }
            const k = Number(qHigh) + 1 - 10;
            target = { x: 45 + k * 56, y: 254 };
            lab.el(finder, "text", { x: 20, y: 310, class: "small", text: `load, store, atomic: heap[${qHigh + 1n}], the UAV` });
        } else {
            lab.set(findTitle, { text: "storage pools, bound once" });
            for (let k = 0; k < 4; k++) {
                const on = BigInt(k) === qHigh;
                lab.el(finder, "rect", { x: 20 + k * 70, y: 222, width: 62, height: 32, rx: 3, class: on ? (carried ? "bad" : "ok") : "mem" });
                lab.el(finder, "text", { x: 51 + k * 70, y: 243, class: "mid small", text: `pool ${k}` });
            }
            const k = Number(qHigh);
            target = { x: 51 + k * 70, y: 254 };
            lab.el(finder, "text", { x: 20, y: 310, class: "small", text: `pool ${qHigh}, word ${qLow} / 4 = ${qLow / 4n}` + (qLow % 4n ? " (not whole)" : "") });
        }

        // The buffer from p on: elements of the chosen size, the 4 GB end when it is in reach.
        lab.clear(strip);
        const count = Math.min(Math.max(i + 3, 8), 44);
        const cell = STRIP_W / count;
        const limit = (TWO32 - offset) / elementSize;   // elements that fit before 4 GB
        lab.set(stripTitle, { text: api.value === "webgpu" ? "the pool from p on, elements of " + elementSize + " bytes" : "the buffer from p on, elements of " + elementSize + " bytes" });
        for (let k = 0; k < count; k++) {
            const outside = k + 1 > limit;
            let cls = outside ? "ghost" : "mem";
            if (k === i) cls = past ? "bad" : "ok";
            lab.el(strip, "rect", { x: STRIP_X + k * cell, y: 222, width: cell, height: 32, class: cls });
        }
        if (limit < count) {
            const x = STRIP_X + limit * cell;
            lab.el(strip, "line", { x1: x, y1: 216, x2: x, y2: 260, class: "arrow bad thick" });
            lab.el(strip, "text", { x: Math.min(x + 4, 708), y: 216, class: "small t-bad", text: "4 GB" });
        }
        const cx = lab.clamp(STRIP_X + (i + 0.5) * cell, 380, 690);
        lab.el(strip, "text", { x: cx, y: 310, class: "mid small " + (past ? "t-bad" : "t-ok"), text: `element ${i}: byte ${end >= TWO32 ? end - TWO32 + " past 4 GB" : end}` });
        const elementX = STRIP_X + (i + 0.5) * cell;
        const bad = carried || past;
        lab.el(strip, "path", { d: `M${target.x},${target.y} V288 H${elementX.toFixed(1)} V260`, class: "arrow " + (bad ? "bad" : "ok"), "marker-end": bad ? "url(#ah-bad)" : "url(#ah-ok)" });

        wordTask.reach(api.value === "webgpu" && qLow === 4196n && elementSize === 20);
        lastTask.reach(api.value === "d3d12" && !past && end + 2 * elementSize > TWO32);
        carryTask.reach(api.value !== "vulkan" && carried);

        // Readouts and the note.
        refOut.set(hex64(q), past ? "bad" : "ok");
        addOut.set(`${i} × ${elementSize} = ${added}`);
        if (api.value === "vulkan") {
            readOut.set("address " + hex64(q), past ? "bad" : "ok");
            if (past) note.set("Past 4 GB from p: the address is past the end of any buffer, since buffers stay under 4 GB. The GPU reads whatever is there.", "bad");
            else note.set(`Right: the address is the buffer's address + ${end}. Vulkan does plain 64-bit math, and the shader code is the pointer code.`, "ok");
        } else if (api.value === "d3d12") {
            readOut.set(`heap[${qHigh + 1n}], byte ${qLow}`, carried || past ? "bad" : "ok");
            if (carried) note.set(`The add carried into the high bits: the shader reads heap[${qHigh + 1n}], past the buffer's two views, at byte ${qLow}. Another buffer: keep offsets under 4 GB.`, "bad");
            else if (past) note.set("The element starts inside 4 GB but runs past it: no buffer is that big.", "bad");
            else note.set(`Right: loads, stores and atomics use heap[${qHigh + 1n}] (the UAV) at byte ${qLow}; the reference names heap[${qHigh}], the SRV beside it. Only the low 32 bits changed.`, "ok");
        } else {
            readOut.set(`pool ${qHigh}, word ${qLow / 4n}`, carried || past ? "bad" : "ok");
            if (carried) note.set(`The add carried into the high bits: the shader now reads pool ${qHigh}, another pool. Keep offsets under 4 GB.`, "bad");
            else if (past) note.set("The element starts inside 4 GB but runs past it: no pool is that big.", "bad");
            else note.set(`Right: pool ${qHigh}, read as 4-byte words from word ${qLow / 4n}. Only the low 32 bits changed.`, "ok");
        }
    });
});
