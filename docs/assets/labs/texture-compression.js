// Labs of docs/guides/texture-compression.html.

// One BC4 block: 16 values, two endpoints of 8 bits and a 3-bit code per texel, packed and decoded as the format's
// specification says (the first endpoint above the second: 6 values between them; else 4 values, 0 and 255). The page's
// worked example uses the start values (endpoints 200 and 80, the smooth tile), so its numbers change with them.
RasmLab.register("bc4-block", function (lab) {
    const svg = lab.svg(760, 320, "Left, 16 values of a 4 by 4 tile. Middle, the block's 8 values on a line from 0 to 255 and the nearest one for each texel. Right, the decoded tile, each texel with its error. Below, the block's 8 bytes.");
    const TILES = {
        smooth: [96, 108, 122, 134, 104, 118, 130, 146, 116, 128, 144, 160, 124, 142, 164, 180],
        mask: [0, 0, 120, 255, 0, 110, 128, 255, 0, 104, 140, 255, 0, 116, 255, 255],
    };
    const tile = lab.choice({ label: "Tile", options: [{ value: "smooth", label: "smooth" }, { value: "mask", label: "mask with a soft edge" }], value: "smooth" });
    const first = lab.slider({ label: "First endpoint", min: 0, max: 255, value: 200 });
    const second = lab.slider({ label: "Second endpoint", min: 0, max: 255, value: 80 });
    const errorOut = lab.readout("largest error, in steps of 255");
    const stepOut = lab.readout("between two neighbour values");
    const modeOut = lab.readout("the 8 values");
    const note = lab.note();
    const taskFit = lab.task("Smooth tile: move the endpoints until no texel is off by more than 5.");
    const taskMask = lab.task("Mask tile: keep 0 and 255 exact, and no texel off by more than 4.");

    // The value of each 3-bit code.
    function getPalette(a, b) {
        const values = [a, b];
        if (a > b) for (let i = 1; i <= 6; i++) values.push(((7 - i) * a + i * b) / 7);
        else {
            for (let i = 1; i <= 4; i++) values.push(((5 - i) * a + i * b) / 5);
            values.push(0, 255);
        }
        return values;
    }
    // The endpoints, then 16 codes of 3 bits, texel 0 in the lowest bits.
    function pack(a, b, codes) {
        const bytes = [a, b, 0, 0, 0, 0, 0, 0];
        codes.forEach(function (code, texel) {
            for (let bit = 0; bit < 3; bit++) {
                const at = texel * 3 + bit;
                if (code >> bit & 1) bytes[2 + (at >> 3)] |= 1 << (at & 7);
            }
        });
        return bytes;
    }

    const CELL = 44;
    const LEFT = 20;
    const RIGHT = 564;
    const TOP = 40;
    const LINE = { x: 232, w: 296, codes: 112, texels: 196 };
    lab.el(svg, "text", { x: LEFT, y: 26, class: "title", text: "the tile" });
    lab.el(svg, "text", { x: LINE.x, y: 26, class: "title", text: "the block's 8 values, by code" });
    lab.el(svg, "text", { x: RIGHT, y: 26, class: "title", text: "decoded, and the error" });
    lab.el(svg, "text", { x: LINE.x, y: LINE.texels + 28, class: "small", text: "0" });
    lab.el(svg, "text", { x: LINE.x + LINE.w, y: LINE.texels + 28, class: "end small", text: "255" });
    lab.el(svg, "text", { x: LINE.x + LINE.w / 2, y: LINE.texels + 28, class: "mid small", text: "the 16 texels, by value" });
    lab.el(svg, "line", { x1: LINE.x, y1: LINE.codes, x2: LINE.x + LINE.w, y2: LINE.codes, class: "arrow" });
    lab.el(svg, "line", { x1: LINE.x, y1: LINE.texels, x2: LINE.x + LINE.w, y2: LINE.texels, class: "arrow" });
    lab.el(svg, "text", { x: LEFT, y: 262, class: "title", text: "the 8 bytes" });
    const picture = lab.el(svg, "g");

    function lineX(value) { return LINE.x + LINE.w * value / 255; }
    function drawTexel(x, y, value, text, cls) {
        lab.el(picture, "rect", { x: x, y: y, width: CELL, height: CELL, class: cls });
        const gray = Math.round(value);
        lab.el(picture, "rect", { x: x + 3, y: y + 3, width: CELL - 6, height: 18, fill: `rgb(${gray}, ${gray}, ${gray})` });
        lab.el(picture, "text", { x: x + CELL / 2, y: y + 36, class: "mid small", text: text });
    }

    lab.draw(function () {
        const values = TILES[tile.value];
        const a = first.value;
        const b = second.value;
        const palette = getPalette(a, b);
        const codes = values.map(function (value) {
            let best = 0;
            palette.forEach(function (p, code) { if (Math.abs(p - value) < Math.abs(palette[best] - value)) best = code; });
            return best;
        });

        lab.clear(picture);
        let largest = 0;
        values.forEach(function (value, i) {
            const decoded = palette[codes[i]];
            const error = decoded - value;
            largest = Math.max(largest, Math.abs(error));
            const x = (i % 4) * CELL;
            const y = TOP + Math.floor(i / 4) * CELL;
            drawTexel(LEFT + x, y, value, String(value), "paper");
            const rounded = Math.round(error);
            drawTexel(RIGHT + x, y, decoded, rounded === 0 ? "0" : `${rounded > 0 ? "+" : "−"}${Math.abs(rounded)}`, Math.abs(error) > 5 ? "bad" : "paper");
            lab.el(picture, "line", { x1: lineX(value), y1: LINE.texels, x2: lineX(decoded), y2: LINE.codes, class: Math.abs(error) > 5 ? "arrow bad" : "arrow gpu" });
            lab.el(picture, "circle", { cx: lineX(value), cy: LINE.texels, r: 3.5, class: "mem" });
        });
        const step = Math.abs(a - b) / (a > b ? 7 : 5);
        palette.forEach(function (p, code) {
            lab.el(picture, "circle", { cx: lineX(p), cy: LINE.codes, r: code < 2 ? 7 : 5, class: code < 2 ? "accent" : "gpu" });
            const inner = code < 2 || code >= 6 && a <= b;
            if (inner || step * LINE.w / 255 > 9) lab.el(picture, "text", { x: lineX(p), y: LINE.codes - (code < 2 ? 32 : 14), class: "mid small" + (code < 2 ? " t-hot" : ""), text: String(code) });
            if (code < 2) lab.el(picture, "line", { x1: lineX(p), y1: LINE.codes - 28, x2: lineX(p), y2: LINE.codes - 8, class: "arrow hot" });
        });
        pack(a, b, codes).forEach(function (byte, i) {
            lab.el(picture, "rect", { x: LEFT + i * 60, y: 274, width: 54, height: 30, class: i < 2 ? "accent" : "gpu" });
            lab.el(picture, "text", { x: LEFT + i * 60 + 27, y: 294, class: "mid mono", text: byte.toString(16).toUpperCase().padStart(2, "0") });
        });
        lab.el(picture, "text", { x: 510, y: 286, class: "small t-hot", text: "2 bytes: the endpoints" });
        lab.el(picture, "text", { x: 510, y: 302, class: "small t-gpu", text: "6 bytes: 16 codes of 3 bits" });

        errorOut.set(largest.toFixed(1), largest > 5 ? "bad" : "ok");
        stepOut.set(step.toFixed(1));
        modeOut.set(a > b ? "2 ends + 6 between" : "2 ends + 4 between + 0, 255");
        if (largest <= 5) note.set("Every texel has a value close to its own: the endpoints fit this tile.", "ok");
        else if (a <= b) note.set("The first endpoint is not above the second, so the block has 4 values between them, and 0 and 255 besides. Some texel has no value near it (red).", "bad");
        else note.set("The first endpoint is above the second, so the block has 6 values between them. Some texel has no value near it (red): the ends are too far apart, or do not reach it.", "bad");
        taskFit.reach(tile.value === "smooth" && largest <= 5);
        taskMask.reach(tile.value === "mask" && largest <= 4 && palette[codes[0]] === 0 && palette[codes[3]] === 255);
    });
});

// The format choice of section 6, the same lists as chooseKtxFormat in src/assets/ktxImage.cpp: per use, the formats
// best first, and the first one the GPU samples wins. The memory is the real one: whole 4x4 blocks per level, every
// level down to 1 x 1.
RasmLab.register("pick-format", function (lab) {
    const svg = lab.svg(760, 250, "For the chosen use, its list of formats best first, each marked as sampled by the GPU or not; the chosen one is highlighted. Below, bars compare the texture's memory with its mips in the chosen format and in RGBA8.");
    const GPUS = {
        desktop: { label: "desktop (BC)", has: ["BC7", "BC5", "BC4"] },
        apple: { label: "Apple silicon (all three)", has: ["BC7", "BC5", "BC4", "ASTC 4×4", "ETC2 RGBA8", "EAC R11", "EAC RG11"] },
        mobile: { label: "mobile (ASTC, ETC2)", has: ["ASTC 4×4", "ETC2 RGBA8", "EAC R11", "EAC RG11"] },
        old: { label: "old GPU (none)", has: [] },
    };
    const USES = {
        color: { label: "color", list: ["BC7", "ASTC 4×4", "ETC2 RGBA8", "RGBA8"], srgb: true },
        data: { label: "data, RGBA", list: ["BC7", "ASTC 4×4", "ETC2 RGBA8", "RGBA8"], srgb: false },
        normal: { label: "normal map, RG", list: ["BC5", "EAC RG11", "RGBA8"], srgb: false },
        mask: { label: "mask, R", list: ["BC4", "EAC R11", "RGBA8"], srgb: false },
    };
    // Bytes per block, and the block's side in texels.
    const BLOCK = {
        "BC7": [16, 4], "BC5": [16, 4], "BC4": [8, 4], "ASTC 4×4": [16, 4], "ETC2 RGBA8": [16, 4],
        "EAC RG11": [16, 4], "EAC R11": [8, 4], "RGBA8": [4, 1],
    };
    const gpu = lab.choice({
        label: "GPU",
        options: Object.keys(GPUS).map(function (key) { return { value: key, label: GPUS[key].label }; }),
        value: "desktop",
    });
    const use = lab.choice({
        label: "Use",
        options: Object.keys(USES).map(function (key) { return { value: key, label: USES[key].label }; }),
        value: "color",
    });
    const size = lab.slider({ label: "Texture size", min: 8, max: 12, step: 1, value: 11, format: function (v) { return `${1 << v} × ${1 << v}`; } });
    const formatOut = lab.readout("chosen format");
    const memoryOut = lab.readout("with mips");
    const savedOut = lab.readout("against RGBA8");
    const note = lab.note();
    const taskEac = lab.task("Make a normal map end up in EAC RG11.");
    const taskLarge = lab.task("Find a texture that takes more than 80 MiB with its mips.");
    const taskSmall = lab.task("Bring a 4096 × 4096 texture below 11 MiB.");

    const MIB = 1024 * 1024;

    function bytesWithMips(format, side) {
        const block = BLOCK[format];
        let total = 0;
        for (let s = side; ; s = Math.max(1, s >> 1)) {
            const blocks = Math.ceil(s / block[1]);
            total += blocks * blocks * block[0];
            if (s === 1) break;
        }
        return total;
    }
    function mib(bytes) {
        return bytes / MIB >= 10 ? (bytes / MIB).toFixed(1) : (bytes / MIB).toFixed(2);
    }

    const listGroup = lab.el(svg, "g", {});
    const barGroup = lab.el(svg, "g", {});
    lab.el(svg, "text", { x: 20, y: 24, class: "title", text: "the use's list, best first" });
    lab.el(svg, "text", { x: 20, y: 150, class: "title", text: "memory, with every mip" });

    lab.draw(function () {
        const g = GPUS[gpu.value];
        const u = USES[use.value];
        const side = 1 << size.value;
        lab.clear(listGroup);
        lab.clear(barGroup);

        let chosen = null;
        u.list.forEach(function (format, i) {
            const has = format === "RGBA8" || g.has.indexOf(format) >= 0;
            const pick = has && chosen === null;
            if (pick) chosen = format;
            const x = 20 + i * 180;
            lab.el(listGroup, "rect", { x: x, y: 40, width: 160, height: 50, rx: 6, class: pick ? "gpu" : has ? "box" : "ghost" });
            const name = format + (u.srgb && format !== "BC5" && format !== "BC4" ? " sRGB" : "");
            lab.el(listGroup, "text", { x: x + 80, y: 62, class: "mid" + (pick ? " title" : ""), text: name });
            lab.el(listGroup, "text", { x: x + 80, y: 80, class: "mid small " + (has ? "t-ok" : "t-bad"), text: pick ? "chosen" : has ? "sampled, not needed" : "not on this GPU" });
            if (i + 1 < u.list.length) lab.el(listGroup, "line", { x1: x + 162, y1: 65, x2: x + 176, y2: 65, class: "arrow", "marker-end": "url(#ah)" });
        });

        const rgba = bytesWithMips("RGBA8", side);
        const picked = bytesWithMips(chosen, side);
        const full = 560;
        [["RGBA8", rgba, "mem"], [chosen, picked, chosen === "RGBA8" ? "mem" : "gpu"]].forEach(function (row, i) {
            const y = 166 + i * 38;
            const w = Math.max(2, full * row[1] / rgba);
            lab.el(barGroup, "rect", { x: 150, y: y, width: w, height: 26, class: row[2] });
            lab.el(barGroup, "text", { x: 140, y: y + 18, class: "end small", text: row[0] });
            lab.el(barGroup, "text", { x: 150 + w + 8 > 700 ? 150 + w - 8 : 150 + w + 8, y: y + 18, class: (150 + w + 8 > 700 ? "end " : "") + "small mono", text: `${mib(row[1])} MiB` });
        });

        formatOut.set(chosen + (u.srgb && chosen !== "BC5" && chosen !== "BC4" ? " sRGB" : ""), chosen === "RGBA8" ? "bad" : "ok");
        memoryOut.set(`${mib(picked)} MiB`, "gpu");
        savedOut.set(`${(rgba / picked).toFixed(1)}× smaller`, chosen === "RGBA8" ? "bad" : "ok");
        if (chosen === "RGBA8")
            note.set("This GPU samples none of the block formats for this use, so the texture is transcoded to RGBA8: it works, at four times the memory of BC7.", "bad");
        else if (u.list[0] !== chosen)
            note.set(`The first choice is missing on this GPU, so ${chosen} is used: same size per texel, another family.`, "ok");
        else
            note.set(`The best format for this use is on this GPU: ${chosen}, ${(rgba / picked).toFixed(0)}× smaller than RGBA8.`, "ok");
        taskEac.reach(chosen === "EAC RG11");
        taskLarge.reach(picked > 80 * MIB);
        taskSmall.reach(side === 4096 && picked < 11 * MIB);
    });
});
