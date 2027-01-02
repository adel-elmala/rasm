// Labs of docs/guides/webgpu.html.

// Section 4: slots of a uniform buffer in place of push constants. Each draw's 16 bytes take the next slot; slots are
// "spacing" bytes apart, blocks hold 256 slots (RASM's UNIFORM_BLOCK_SLOTS), and a dynamic offset must be a multiple of
// the adapter's minUniformBufferOffsetAlignment. The start values are the page's worked example.
RasmLab.register("webgpu-uniform-ring", function (lab) {
    const SLOTS_PER_BLOCK = 256;
    const DATA_BYTES = 16;
    const SHOWN_SLOTS = 32;
    const svg = lab.svg(760, 250, "The first block of the uniform ring as a row of slots, each with its 16 bytes of data and its padding, the draws' slots filled; under it the blocks the draws take.");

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

    lab.el(svg, "text", { x: 20, y: 126, class: "small t-faint", text: "the blocks (256 slots each)" });
    const blocks = lab.el(svg, "g", {});
    const summary = lab.el(svg, "text", { x: 380, y: 236, class: "mid small" });

    const adapter = lab.choice({
        label: "Adapter and its alignment",
        options: [{ value: "256", label: "D3D12: 256" }, { value: "64", label: "NVIDIA Vulkan: 64" }, { value: "16", label: "lavapipe: 16" }],
        value: "256"
    });
    const spacing = lab.slider({ label: "Slot size (bytes)", min: 16, max: 512, step: 16, value: 256, format: function (v) { return String(v); } });
    const draws = lab.slider({ label: "Draws", min: 1, max: 1200, step: 1, value: 300, format: function (v) { return String(v); } });
    const blockOut = lab.readout("blocks");
    const lastOut = lab.readout("last draw: block, offset");
    const dataOut = lab.readout("of the memory is data");
    const note = lab.note();
    const taskSmall = lab.task("Make slots of 64 bytes, on an adapter that allows them.");
    const taskFull = lab.task("Waste nothing: every byte of the slots holds data.");

    lab.draw(function () {
        const alignment = Number(adapter.value);
        const slot = Number(spacing.value);
        const count = Number(draws.value);
        const valid = slot % alignment === 0;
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
        lab.set(summary, { text: `last draw: ${last} = ${lastBlock} × ${SLOTS_PER_BLOCK} + ${last % SLOTS_PER_BLOCK}, so byte ${last % SLOTS_PER_BLOCK} × ${slot} = ${lastOffset.toLocaleString("en-US")} of block ${lastBlock}` });

        blockOut.set(String(blockCount));
        lastOut.set(`${lastBlock}, ${lastOffset.toLocaleString("en-US")}`, valid ? "ok" : "bad");
        dataOut.set(`${Math.round(100 * DATA_BYTES / slot)} %`);
        if (!valid)
            note.set(`Wrong: ${slot} is not a multiple of ${alignment}, so the second draw's offset, ${slot}, is refused. A slot must be a multiple of the alignment.`, "bad");
        else if (slot > alignment)
            note.set(`Allowed, but slots of ${slot} bytes waste memory: ${alignment} is enough on this adapter.`, "ok");
        else
            note.set(`Right: every offset is a multiple of ${alignment}. The slots take ${(count * slot).toLocaleString("en-US")} bytes for ${(count * DATA_BYTES).toLocaleString("en-US")} bytes of data.`, "ok");
        taskSmall.reach(valid && slot === 64);
        taskFull.reach(valid && slot === DATA_BYTES);
    });
});

// Section 11: the storage pools (WebGPUBindings::allocate, createPool). Buffers take 256-byte-aligned ranges of the first
// pool with room; a new pool k holds at least 128 MiB << k and the request, at most the adapter's largest storage
// binding. Pool 0 never hands out its first 256 bytes, so a reference of 0 is null. The buffers are the
// geometry pool's at RendererConfig's defaults, in the order GeometryPool::create makes them: each stream starts at
// FIRST_STREAM_BYTES (2 MiB) and grows with the meshes. The streams that only some meshes have (colors, skins, morph
// targets, points) are made later, with the first mesh that needs one.
RasmLab.register("webgpu-pools", function (lab) {
    const MIB = 1024 * 1024;
    const ALIGN = 256;
    const POOLS = 6;
    const FIRST_POOL = 128 * MIB;
    const BUFFERS = [
        { name: "vertices", bytes: 2 * MIB }, { name: "positions", bytes: 2 * MIB }, { name: "indices", bytes: 2 * MIB },
        { name: "meshlets", bytes: 2 * MIB }, { name: "mesh table", bytes: 16384 * 200 }, { name: "your buffer", bytes: 0 }
    ];
    const svg = lab.svg(760, 176, "The storage pools as bars, each as long as its size, with the buffers placed in them; under them each buffer's GPU reference, its pool's slot and its offset.");
    const bars = lab.el(svg, "g", {});
    const summary = lab.el(svg, "text", { x: 380, y: 164, class: "mid small" });

    const adapter = lab.choice({
        label: "Adapter and its largest binding",
        options: [{ value: "128", label: "lavapipe: 128 MiB" }, { value: "2048", label: "D3D12: 2 GiB" }, { value: "4096", label: "NVIDIA Vulkan: 4 GiB" }],
        value: "2048"
    });
    const extra = lab.slider({ label: "Your buffer (MiB)", min: 0, max: 2048, step: 8, value: 64, format: function (v) { return v + " MiB"; } });
    const poolsOut = lab.readout("pools made");
    const bytesOut = lab.readout("pool memory");
    const refOut = lab.readout("your buffer's reference");
    const note = lab.note();
    const taskPool = lab.task("On D3D12, make your buffer so large that it needs a second pool.");
    const taskFit = lab.task("On lavapipe, find the largest buffer that still fits.");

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
        lab.set(summary, { text: `${placed.length} buffers in ${pools.length} pool${pools.length === 1 ? "" : "s"}; a reference is (pool << 32) + byte` });
        poolsOut.set(`${pools.length} of ${POOLS}`);
        bytesOut.set(`${Math.round(total / MIB)} MiB`);
        const mine = placed.find(function (b) { return b.name === "your buffer"; });
        refOut.set(mine ? `pool ${mine.slot}, + ${Number((mine.offset / MIB).toFixed(1))} MiB` : "-", mine ? "ok" : "");
        const ownBytes = placed.filter(function (b) { return b !== mine; }).reduce(function (s, b) { return s + b.size; }, 0);
        if (failed)
            note.set(`Refused: ${failed}.`, "bad");
        else
            note.set(`A buffer takes the first pool with room. The renderer's own buffers take about ${Math.round(ownBytes / MIB)} MiB of pool 0${mine && mine.slot > 0 ? ", so yours does not fit there and gets a new pool" : ""}.`, "ok");
        taskPool.reach(adapter.value === "2048" && !!mine && mine.slot === 1);
        taskFit.reach(adapter.value === "128" && !!mine && mine.size === largest);
    });
});
