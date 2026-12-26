// Labs of docs/guides/d3d12.html.

// Section 5: one 32-bit index carries a texture's heap slot in bits 15..0 and its sampler's heap slot in bits 31..16.
// The shader splits it with index & 0xFFFF and index >> 16. The reader picks both slots; a texture slot above 65535
// spills its 17th bit into the sampler's half. The start values are the page's worked example.
RasmLab.register("d3d12-texture-index", function (lab) {
    const svg = lab.svg(760, 270, "The 32 bits of the index, the sampler's slot in the high half and the texture's slot in the low half. Under them, a window of the resource heap and of the sampler heap, with the slot the shader reads marked.");
    const CELL = 20;
    const LEFT = 60;

    lab.el(svg, "text", { x: 20, y: 20, class: "small t-faint", text: "the 32-bit index, bit 31 on the left" });
    lab.el(svg, "rect", { x: LEFT - 4, y: 28, width: 16 * CELL + 4, height: 34, rx: 4, class: "accent o-25" });
    lab.el(svg, "rect", { x: LEFT + 16 * CELL, y: 28, width: 16 * CELL + 4, height: 34, rx: 4, class: "mem o-25" });
    const bits = [];
    for (let i = 0; i < 32; ++i) {
        const x = LEFT + i * CELL;
        const rect = lab.el(svg, "rect", { x: x + 1, y: 32, width: CELL - 2, height: 26, rx: 2 });
        const text = lab.el(svg, "text", { x: x + CELL / 2, y: 50, class: "mid mono" });
        bits.push({ rect: rect, text: text });
    }
    lab.el(svg, "text", { x: LEFT + 8 * CELL, y: 80, class: "mid small", text: "bits 31..16: the sampler's slot" });
    lab.el(svg, "text", { x: LEFT + 24 * CELL, y: 80, class: "mid small", text: "bits 15..0: the texture's slot" });
    const hex = lab.el(svg, "text", { x: 380, y: 104, class: "mid mono" });

    function heapRow(y, title, expr) {
        lab.el(svg, "text", { x: 20, y: y + 16, class: "small title", text: title });
        lab.el(svg, "text", { x: 20, y: y + 32, class: "small mono", text: expr });
        const cells = [];
        for (let k = 0; k < 7; ++k) {
            const x = 190 + k * 78;
            const rect = lab.el(svg, "rect", { x: x, y: y, width: 72, height: 38, rx: 3 });
            const text = lab.el(svg, "text", { x: x + 36, y: y + 24, class: "mid small mono" });
            cells.push({ rect: rect, text: text });
        }
        return cells;
    }
    const resourceCells = heapRow(126, "resource heap", "index & 0xFFFF");
    const samplerCells = heapRow(196, "sampler heap", "index >> 16");
    const reads = lab.el(svg, "text", { x: 380, y: 258, class: "mid small" });

    const textureSlot = lab.slider({ label: "Texture's heap slot", min: 0, max: 70000, step: 1, value: 5, format: function (v) { return String(v); } });
    const samplerSlot = lab.slider({ label: "Sampler's heap slot", min: 0, max: 2047, step: 1, value: 2, format: function (v) { return String(v); } });
    const indexOut = lab.readout("32-bit index");
    const textureOut = lab.readout("shader reads texture");
    const samplerOut = lab.readout("shader reads sampler");
    const note = lab.note();
    const taskOne = lab.task("Make the number exactly 65,536, with slots that the shader reads right.");
    const taskSpill = lab.task("Keep the sampler on slot 2, and make the shader read sampler 3.");

    function drawRow(cells, read, wanted) {
        const first = Math.max(0, read - 3);
        cells.forEach(function (cell, k) {
            const slot = first + k;
            const isRead = slot === read;
            lab.set(cell.rect, { class: isRead ? (read === wanted ? "ok" : "bad") : slot === wanted ? "hot" : "mem o-50" });
            lab.set(cell.text, { text: String(slot) });
        });
    }

    lab.draw(function () {
        const texture = Number(textureSlot.value);
        const sampler = Number(samplerSlot.value);
        const index = (texture | (sampler << 16)) >>> 0;
        const readTexture = index & 0xFFFF;
        const readSampler = index >>> 16;

        bits.forEach(function (bit, i) {
            const value = (index >>> (31 - i)) & 1;
            const high = i < 16;
            lab.set(bit.rect, { class: value ? (high ? "accent" : "mem") : "paper" });
            lab.set(bit.text, { text: String(value), class: value ? "mid mono" : "mid mono t-faint" });
        });
        const hexText = index.toString(16).toUpperCase().padStart(8, "0");
        lab.set(hex, { text: `= 0x${hexText.slice(0, 4)}_${hexText.slice(4)} = ${index.toLocaleString("en-US")}` });
        drawRow(resourceCells, readTexture, texture);
        drawRow(samplerCells, readSampler, sampler);

        const right = readTexture === texture && readSampler === sampler;
        lab.set(reads, { text: `the shader reads texture slot ${readTexture} with sampler slot ${readSampler}`, class: right ? "mid small t-ok" : "mid small t-bad" });
        indexOut.set(`0x${hexText}`);
        textureOut.set(String(readTexture), readTexture === texture ? "ok" : "bad");
        samplerOut.set(String(readSampler), readSampler === sampler ? "ok" : "bad");
        taskOne.reach(index === 65536 && right);
        taskSpill.reach(sampler === 2 && readSampler === 3);
        if (right)
            note.set(`Right: both slots fit their 16 bits, so the shader gets back texture ${texture} and sampler ${sampler}.`, "ok");
        else
            note.set(`Wrong: slot ${texture} needs 17 bits. Its top bit falls into the sampler's half, so the shader reads texture ${readTexture} with sampler ${readSampler}. Keep texture slots below 65536.`, "bad");
    });
});
