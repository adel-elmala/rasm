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
