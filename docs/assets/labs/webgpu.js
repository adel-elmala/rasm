// Labs of docs/guides/webgpu.html.

// Section 3: the uniform ring in place of push constants. Each draw whose 16 bytes changed takes the next slot; slots are
// "spacing" bytes apart, blocks hold 256 slots (RASM's UNIFORM_BLOCK_SLOTS), and a dynamic offset must be a multiple of
// the adapter's minUniformBufferOffsetAlignment.
RasmLab.register("webgpu-uniform-ring", function (lab) {
    const SLOTS_PER_BLOCK = 256;
    const DATA_BYTES = 16;
    const SHOWN_SLOTS = 32;
    const svg = lab.svg(760, 250, "The first block of the uniform ring as a row of slots, each with its 16 bytes of data and its padding, the draws' slots filled; under it the blocks the draws take, and the last draw's offset.");

    lab.el(svg, "text", { x: 20, y: 22, class: "small t-faint", text: "block 0, its first 32 slots (16 bytes of data each, then padding)" });
    const slotCells = [];
    const CELL = 720 / SHOWN_SLOTS;
    for (let i = 0; i < SHOWN_SLOTS; ++i) {
        const x = 20 + i * CELL;
        const pad = lab.el(svg, "rect", { x: x + 1, y: 32, width: CELL - 2, height: 40, rx: 2 });
        const data = lab.el(svg, "rect", { x: x + 1, y: 32, width: CELL - 2, height: 40, rx: 2 });
        slotCells.push({ pad: pad, data: data });
    }
    const offsets = lab.el(svg, "text", { x: 20, y: 90, class: "small mono" });

    lab.el(svg, "text", { x: 20, y: 126, class: "small t-faint", text: "blocks of 256 slots the draws fill" });
    const blocks = lab.el(svg, "g", {});
    const summary = lab.el(svg, "text", { x: 380, y: 236, class: "mid small" });

    const adapter = lab.choice({
        label: "Adapter (minUniformBufferOffsetAlignment)",
        options: [{ value: "256", label: "D3D12: 256" }, { value: "64", label: "NVIDIA Vulkan: 64" }, { value: "16", label: "lavapipe: 16" }],
        value: "256"
    });
    const spacing = lab.slider({ label: "Slot spacing (bytes)", min: 16, max: 512, step: 16, value: 256, format: function (v) { return String(v); } });
    const draws = lab.slider({ label: "Draws whose push constants change", min: 1, max: 1200, step: 1, value: 300, format: function (v) { return String(v); } });
    const blockOut = lab.readout("blocks of 256 slots");
    const lastOut = lab.readout("last draw: block, offset");
    const dataOut = lab.readout("bytes that hold data");
    const note = lab.note();

    lab.draw(function () {
        const alignment = Number(adapter.value);
        const slot = Number(spacing.value);
        const count = Number(draws.value);
        const valid = slot >= DATA_BYTES && slot % alignment === 0;
        const blockCount = Math.ceil(count / SLOTS_PER_BLOCK);
        const last = count - 1;
        const lastBlock = Math.floor(last / SLOTS_PER_BLOCK);
        const lastOffset = (last % SLOTS_PER_BLOCK) * slot;

        const dataWidth = Math.max(2, (CELL - 2) * Math.min(1, DATA_BYTES / slot));
        slotCells.forEach(function (cell, i) {
            const used = i < count;
            lab.set(cell.pad, { class: used ? "box" : "paper" });
            lab.set(cell.data, { width: dataWidth, class: used ? (valid ? "hot" : "bad") : "paper" });
        });
        const shown = [];
        for (let i = 0; i < 4 && i < count; ++i)
            shown.push(String(i * slot));
        lab.set(offsets, { text: "offsets: " + shown.join(", ") + (count > 4 ? ", ..." : "") + `   (each a multiple of ${alignment}? ${valid ? "yes" : "no"})` });

        lab.clear(blocks);
        const shownBlocks = Math.min(blockCount, 5);
        const width = 140;
        for (let b = 0; b < shownBlocks; ++b) {
            const x = 20 + b * (width + 8);
            const filled = Math.min(SLOTS_PER_BLOCK, count - b * SLOTS_PER_BLOCK);
            lab.el(blocks, "rect", { x: x, y: 136, width: width, height: 40, rx: 4, class: "mem o-25" });
            lab.el(blocks, "rect", { x: x, y: 136, width: width * filled / SLOTS_PER_BLOCK, height: 40, rx: 4, class: b === lastBlock ? "accent" : "mem" });
            lab.el(blocks, "text", { x: x + width / 2, y: 196, class: "mid small", text: `block ${b}: ${filled} slots` });
            lab.el(blocks, "text", { x: x + width / 2, y: 212, class: "mid small t-faint", text: `${(slot * SLOTS_PER_BLOCK / 1024).toFixed(slot * SLOTS_PER_BLOCK % 1024 ? 1 : 0)} KiB` });
        }
        if (blockCount > shownBlocks)
            lab.el(blocks, "text", { x: 20 + shownBlocks * (width + 8), y: 160, class: "small", text: `+${blockCount - shownBlocks}` });
        lab.set(summary, { text: `${count} draws: ${blockCount} block${blockCount > 1 ? "s" : ""} of ${slot * SLOTS_PER_BLOCK} bytes, ${count * DATA_BYTES} bytes of data` });

        blockOut.set(String(blockCount));
        lastOut.set(`${lastBlock}, ${lastOffset}`, valid ? "ok" : "bad");
        dataOut.set(`${Math.round(100 * DATA_BYTES / slot)} %`);
        if (slot < DATA_BYTES)
            note.set("Wrong: a slot is smaller than the 16 bytes the shader reads.", "bad");
        else if (!valid)
            note.set(`Wrong: ${slot} is not a multiple of ${alignment}, so offsets like ${slot} are refused when the group is bound. Use the adapter's alignment.`, "bad");
        else if (slot > alignment)
            note.set(`Works, but slots ${slot} bytes apart waste memory: ${alignment} is enough on this adapter.`, "ok");
        else
            note.set(`Right: every offset is a multiple of ${alignment}. Only ${DATA_BYTES} of each ${slot} bytes hold data.`, "ok");
    });
});

// Section 10: the storage pools (WebGPUBindings::allocate, createPool). Buffers take 256-byte-aligned ranges of the first
// pool with room; a new pool k holds at least 128 MiB << k and the request, at most the adapter's largest storage
// binding. Pool 0 never hands out its first 256 bytes, so a reference of 0 is null. The buffers are the renderer's first
// ones at its defaults: the geometry pool's streams, then a few tables.
RasmLab.register("webgpu-pools", function (lab) {
    const MIB = 1024 * 1024;
    const ALIGN = 256;
    const POOLS = 6;
    const FIRST_POOL = 128 * MIB;
    const BUFFERS = [
        { name: "vertices", bytes: 128 * MIB }, { name: "indices", bytes: 64 * MIB }, { name: "colors", bytes: 4 * MIB },
        { name: "skins", bytes: 16 * MIB }, { name: "morphs", bytes: 24 * MIB }, { name: "meshlets", bytes: 6 * MIB },
        { name: "meshlet data", bytes: 32 * MIB }, { name: "points", bytes: 8 * MIB }, { name: "geometry table", bytes: 3.2 * MIB },
        { name: "scene tables", bytes: 2 * MIB }, { name: "your buffer", bytes: 0 }
    ];
    const svg = lab.svg(760, 300, "The storage pools as bars, each as long as its size, with the buffers placed in them; under them each buffer's GPU reference, its pool's slot and its offset.");
    const bars = lab.el(svg, "g", {});
    const summary = lab.el(svg, "text", { x: 380, y: 290, class: "mid small" });

    const adapter = lab.choice({
        label: "Adapter (largest storage binding)",
        options: [{ value: "128", label: "lavapipe: 128 MiB" }, { value: "2048", label: "D3D12: 2 GiB" }, { value: "4096", label: "NVIDIA Vulkan: 4 GiB" }],
        value: "2048"
    });
    const extra = lab.slider({ label: "Your buffer (MiB)", min: 0, max: 2048, step: 8, value: 0, format: function (v) { return v + " MiB"; } });
    const poolsOut = lab.readout("pools made");
    const bytesOut = lab.readout("pool memory");
    const refOut = lab.readout("your buffer's reference");
    const note = lab.note();

    lab.draw(function () {
        const largest = Number(adapter.value) * MIB;
        const pools = [];
        const placed = [];
        let failed = null;
        BUFFERS.forEach(function (buffer) {
            const bytes = buffer.name === "your buffer" ? extra.value * MIB : buffer.bytes;
            if (bytes === 0)
                return;
            const size = Math.ceil(bytes / ALIGN) * ALIGN;
            if (size > largest) {
                failed = failed || `${buffer.name} (${Math.round(bytes / MIB)} MiB) is larger than the adapter's largest binding`;
                return;
            }
            let slot = 0;
            for (; slot < POOLS; ++slot) {
                if (slot === pools.length)
                    pools.push({ size: Math.min(Math.max(size, FIRST_POOL * Math.pow(2, slot)), largest), used: slot === 0 ? ALIGN : 0 });
                if (pools[slot].size - pools[slot].used >= size)
                    break;
            }
            if (slot === POOLS) {
                failed = failed || `the ${POOLS} pools are full: ${buffer.name} does not fit`;
                return;
            }
            placed.push({ name: buffer.name, slot: slot, offset: pools[slot].used, size: size });
            pools[slot].used += size;
        });

        lab.clear(bars);
        const biggest = Math.max.apply(null, pools.map(function (p) { return p.size; }).concat([FIRST_POOL]));
        const scale = 600 / biggest;
        pools.forEach(function (pool, k) {
            const y = 14 + k * 42;
            lab.el(bars, "text", { x: 20, y: y + 22, class: "small", text: `pool ${k}` });
            lab.el(bars, "rect", { x: 80, y: y, width: Math.max(4, pool.size * scale), height: 30, rx: 3, class: "mem o-25" });
            lab.el(bars, "text", { x: 84 + Math.max(4, pool.size * scale), y: y + 20, class: "small t-faint", text: `${Math.round(pool.size / MIB)} MiB` });
            placed.filter(function (b) { return b.slot === k; }).forEach(function (b) {
                const w = Math.max(2, b.size * scale - 1);
                lab.el(bars, "rect", { x: 80 + b.offset * scale, y: y, width: w, height: 30, class: b.name === "your buffer" ? "accent" : "mem" });
                if (w > 46)
                    lab.el(bars, "text", { x: 80 + b.offset * scale + w / 2, y: y + 20, class: "mid small", text: b.name });
            });
        });
        const total = pools.reduce(function (s, p) { return s + p.size; }, 0);
        lab.set(summary, { text: `${placed.length} buffers in ${pools.length} pool${pools.length === 1 ? "" : "s"}; a reference is (slot << 32) + offset` });
        poolsOut.set(`${pools.length} of ${POOLS}`);
        bytesOut.set(`${Math.round(total / MIB)} MiB`);
        const mine = placed.find(function (b) { return b.name === "your buffer"; });
        refOut.set(mine ? `slot ${mine.slot}, offset ${mine.offset}` : "-", mine ? "ok" : "");
        if (failed)
            note.set(`Refused: ${failed}. On lavapipe a buffer shaders reach is at most 128 MiB (DeviceFacts::maxStorageBufferBytes).`, "bad");
        else
            note.set(`Each pool is at most the adapter's largest binding (${Math.round(largest / MIB)} MiB), so on lavapipe the same buffers take more pools.`, "ok");
    });
});

// Section 10: a pass's texture group (WebGPUBindings::getPassGroup, gpuPtr.slang). Each texture the pass names takes the
// next slot of its kind: words 0-5 the 2D textures, 6-9 the raw ones (one nearest sampler), 10-12 the cubes, 13-14 the
// storage images. gPassSlots holds the slots' bindless indices; getTexture(index) finds the slot whose index matches,
// and a texture the pass did not name samples as 0. A depth cube (a point light's shadow) does not filter and has no
// slot yet (D78).
RasmLab.register("webgpu-pass-slots", function (lab) {
    // WebGPUBindings::getPassGroup: 12 2D slots (slot k reads with sampler k % 6), 8 raw, 3 cubes, 4 raw cubes, 3
    // multisampled colors, 2 storage images: 32 words of gPassSlots.
    const SAMPLERS = 6;
    const KINDS = { color: { first: 0, count: 12 }, raw: { first: 12, count: 8 }, cube: { first: 20, count: 3 }, rawCube: { first: 23, count: 4 }, ms: { first: 27, count: 3 } };
    const TEXTURES = [
        { name: "BRDF LUT", index: 1, kind: "color", sampler: "clamp" }, { name: "terrain heights (R16)", index: 15, kind: "raw" },
        { name: "shadow cascade 0 (D32)", index: 4, kind: "raw" }, { name: "shadow cascade 1 (D32)", index: 5, kind: "raw" },
        { name: "shadow cascade 2 (D32)", index: 6, kind: "raw" }, { name: "shadow cascade 3 (D32)", index: 9, kind: "raw" },
        { name: "environment cube", index: 20, kind: "cube" }, { name: "irradiance cube", index: 21, kind: "cube" },
        { name: "point light shadow cube (D32)", index: 23, kind: "rawCube" },
        { name: "decal albedo", index: 12, kind: "color", sampler: "repeat" }, { name: "decal normal", index: 13, kind: "color", sampler: "repeat" },
        { name: "decal ORM", index: 14, kind: "color", sampler: "repeat" }, { name: "UI font atlas", index: 2, kind: "color", sampler: "clamp" },
        { name: "grid decal", index: 16, kind: "color", sampler: "mirror" }
    ];
    const CELL = 22.5;
    const svg = lab.svg(760, 240, "The pass group's 32 slot words: twelve 2D slots, each with its sampler, eight raw ones, three cubes, four raw cubes, three multisampled colors and two storage images; each slot filled with the bindless index of the texture that took it; under it the shader's lookup of the asked index.");
    const cells = lab.el(svg, "g", {});
    const lookup = lab.el(svg, "text", { x: 380, y: 222, class: "mid small mono" });

    const toggles = TEXTURES.map(function (t, i) { return lab.toggle({ label: `${t.name} (index ${t.index}${t.sampler ? ", " + t.sampler : ""})`, value: i < 3 || i === 9 }); });
    const asked = lab.slider({ label: "getTexture(index) asks for", min: 0, max: 24, step: 1, value: 4 });
    const slotOut = lab.readout("slot found");
    const leftOut = lab.readout("left out");
    const note = lab.note();

    lab.draw(function () {
        const words = new Array(32).fill(null);
        const samplers = new Array(SAMPLERS).fill(null);
        const next = { raw: 0, cube: 0, rawCube: 0, ms: 0 };
        const left = [];
        TEXTURES.forEach(function (t, i) {
            if (!toggles[i].value)
                return;
            if (t.kind === "color") {
                // The first free 2D slot whose sampler is unset or this texture's.
                for (let k = 0; k < KINDS.color.count; ++k) {
                    if (!words[k] && (!samplers[k % SAMPLERS] || samplers[k % SAMPLERS] === t.sampler)) {
                        samplers[k % SAMPLERS] = t.sampler;
                        words[k] = t;
                        return;
                    }
                }
                left.push(t.name);
                return;
            }
            const kind = KINDS[t.kind];
            if (next[t.kind] >= kind.count) {
                left.push(t.name);
                return;
            }
            words[kind.first + next[t.kind]++] = t;
        });
        lab.clear(cells);
        lab.el(cells, "text", { x: 20, y: 20, class: "small t-faint", text: "gPassSlots: a bindless index per slot (- for none); under a 2D slot, its sampler" });
        for (let w = 0; w < 32; ++w) {
            const x = 20 + w * CELL;
            const kind = w < 12 ? "color" : w < 20 ? "raw" : w < 23 ? "cube" : w < 27 ? "rawCube" : w < 30 ? "ms" : "storage";
            const t = words[w];
            lab.el(cells, "rect", { x: x, y: 34, width: CELL - 2, height: 40, rx: 3, class: t ? (kind === "raw" || kind === "rawCube" ? "mem" : kind === "cube" ? "accent" : "shader") : "box o-50" });
            lab.el(cells, "text", { x: x + CELL / 2 - 1, y: 59, class: "mid small mono", text: t ? String(t.index) : "-" });
            lab.el(cells, "text", { x: x + CELL / 2 - 1, y: 90, class: "mid small t-faint", text: String(w) });
            if (w < 12)
                lab.el(cells, "text", { x: x + CELL / 2 - 1, y: 106, class: "mid small", text: "s" + (w % SAMPLERS) });
        }
        lab.el(cells, "text", { x: 20 + 6 * CELL, y: 128, class: "mid small", text: "2D: samplers s0-s5" });
        lab.el(cells, "text", { x: 20 + 16 * CELL, y: 128, class: "mid small", text: "raw" });
        lab.el(cells, "text", { x: 20 + 21.5 * CELL, y: 128, class: "mid small", text: "cubes" });
        lab.el(cells, "text", { x: 20 + 25 * CELL, y: 146, class: "mid small", text: "raw cubes" });
        lab.el(cells, "text", { x: 20 + 28.5 * CELL, y: 128, class: "mid small", text: "MS" });
        lab.el(cells, "text", { x: 20 + 31 * CELL, y: 146, class: "mid small t-faint", text: "storage" });
        lab.el(cells, "text", { x: 20, y: 176, class: "small mono", text: "samplers: " + samplers.map(function (sm, i) { return `s${i} ${sm || "-"}`; }).join(" · ") });

        let found = -1;
        for (let w = 0; w < 27; ++w) {
            if (words[w] && words[w].index === asked.value)
                found = w;
        }
        const cube = found >= 20;
        lab.set(lookup, { text: found < 0 ? `getTexture(${asked.value}): no slot holds ${asked.value}, the sample is float4(0)` : `get${cube ? "Cube" : ""}Texture(${asked.value}) -> slot ${found}: switch (slot) { case ${found}: ... }` });
        slotOut.set(found < 0 ? "none" : String(found), found < 0 ? "bad" : "ok");
        leftOut.set(String(left.length), left.length ? "bad" : "ok");
        if (left.length)
            note.set(`No slot for ${left.join(", ")}: the device logs an error and those samples read 0. A 2D texture finds no slot when every free one reads with another texture's sampler. Materials' textures do not count here: a draw slot binds them as group 2.`, "bad");
        else if (found < 0)
            note.set("The pass did not name that texture: tier B samples only what the pass binds (RenderContext::setPassTextures) and the draw slot's material (setMaterialTextures).", "bad");
        else
            note.set("The index stays the bindless one the CPU wrote: the shader compares it with the slots' words, a row of four at a time at fixed places, then a switch picks the bound texture.", "ok");
    });
});
