// Labs of docs/guides/graphics-apis-rhi.html.

// A texture upload: the engine writes the rows of a small picture into a staging buffer, and the copy command reads
// each row at the pitch its API asks for. Both sides are computed byte by byte, so a wrong pitch gives the picture
// it gives on a real GPU. The start values, 60 x 45 texels on Direct3D 12 with packed rows, are the worked example.
RasmLab.register("row-pitch", function (lab) {
    const HEIGHT = 45;
    const TEXEL = 4;            // bytes
    const SIZE = 3.6;           // a texel in the drawing
    const LEFT = 20;
    const RIGHT = 395;
    const TOP = 34;
    const BYTES = 1024;         // the strip shows the start of the staging buffer
    const COLORS = ["#8ec5e8", "#f2c14e", "#b5533c", "#e8d9b5", "#5b8c5a", "#3d3d46", "#9a9a9a", "#6f6f6f"];
    const SKY = 0, SUN = 1, ROOF = 2, WALL = 3, GRASS = 4, POLE = 5, NOISE = 6;

    const svg = lab.svg(760, 312, "Left, the picture in memory: a house, a pole and a sun. Right, the texture after the copy. Below, the first 1024 bytes of the staging buffer, with the places where the API reads each row.");
    const api = lab.choice({
        label: "API",
        options: [
            { value: 256, label: "Direct3D 12, WebGPU" },
            { value: 1, label: "Vulkan, Metal" },
        ],
        value: 256,
    });
    const width = lab.slider({ label: "picture width", min: 48, max: 96, step: 4, value: 60, format: function (v) { return `${v} texels`; } });
    const asks = lab.toggle({ label: "the engine asks for the row pitch", value: false });
    const rowOut = lab.readout("bytes in one row");
    const pitchOut = lab.readout("bytes from row to row, for the API");
    const shiftOut = lab.readout("each row is read this much too far");
    const note = lab.note();
    const taskFix = lab.task("Make the picture right on Direct3D 12 with a width of 60.");
    const taskLuck = lab.task("Now let the engine pack its rows again, and find a width where Direct3D 12 is right anyway.");

    function roundUp(value, multiple) {
        return Math.ceil(value / multiple) * multiple;
    }

    // The picture the engine has: the color of texel (x, y).
    function pictureTexel(x, y, w) {
        const sunX = w - 11;
        if ((x - sunX) * (x - sunX) + (y - 9) * (y - 9) < 30) return SUN;
        if (y >= 37) return GRASS;
        if (x >= w - 16 && x < w - 13 && y >= 18) return POLE;
        if (x >= 12 && x < 30 && y >= 24) return x >= 18 && x < 23 && y >= 29 ? POLE : WALL;
        if (y >= 13 && y < 24 && Math.abs(x + 0.5 - 21) <= y - 12) return ROOF;
        return SKY;
    }

    // What the copy finds at a byte of the staging buffer: a texel of the picture, or old bytes behind it.
    function stagingTexel(byte, w, writePitch) {
        const row = Math.floor(byte / writePitch);
        const x = (byte - row * writePitch) / TEXEL;
        if (row < HEIGHT && x < w) return pictureTexel(x, row, w);
        return NOISE + ((byte * 2654435761 >>> 7) & 1);
    }

    // One path per color, made of the runs of equal texels in each row.
    function drawPicture(paths, x0, w, texel) {
        const parts = COLORS.map(function () { return ""; });
        for (let y = 0; y < HEIGHT; y++) {
            let start = 0;
            for (let x = 1; x <= w; x++) {
                const color = texel(start, y);
                if (x < w && texel(x, y) === color) continue;
                parts[color] += `M${(x0 + start * SIZE).toFixed(1)},${(TOP + y * SIZE).toFixed(1)}h${((x - start) * SIZE).toFixed(1)}v${SIZE + 0.2}h${(-(x - start) * SIZE).toFixed(1)}z`;
                start = x;
            }
        }
        paths.forEach(function (path, k) { lab.set(path, { d: parts[k] || "M0,0" }); });
    }

    lab.el(svg, "text", { x: LEFT, y: 22, class: "title", text: "the picture" });
    lab.el(svg, "text", { x: RIGHT, y: 22, class: "title", text: "the texture after the copy" });
    const before = COLORS.map(function (color) { return lab.el(svg, "path", { fill: color }); });
    const after = COLORS.map(function (color) { return lab.el(svg, "path", { fill: color }); });
    const frame = lab.el(svg, "rect", { x: RIGHT, y: TOP, height: HEIGHT * SIZE, class: "nofill" });
    lab.el(svg, "text", { x: LEFT, y: 226, class: "small", text: `the first ${BYTES} bytes of the staging buffer` });
    const strip = lab.el(svg, "g", {});

    lab.draw(function () {
        const w = width.value;
        const rowBytes = w * TEXEL;
        const readPitch = roundUp(rowBytes, api.value);
        const writePitch = asks.value ? readPitch : rowBytes;
        const right = readPitch === writePitch;

        drawPicture(before, LEFT, w, function (x, y) { return pictureTexel(x, y, w); });
        drawPicture(after, RIGHT, w, function (x, y) { return stagingTexel(y * readPitch + x * TEXEL, w, writePitch); });
        lab.set(frame, { width: w * SIZE, class: right ? "ok nofill" : "bad nofill" });

        lab.clear(strip);
        const scale = 720 / BYTES;
        for (let row = 0; row * writePitch < BYTES; row++) {
            const x = LEFT + row * writePitch * scale;
            const end = Math.min(BYTES, row * writePitch + rowBytes);
            const px = LEFT + end * scale - x;
            lab.el(strip, "rect", { x: x, y: 236, width: px, height: 30, class: "mem" });
            if (px > 60) lab.el(strip, "text", { x: x + px / 2, y: 255, class: "mid small", text: `row ${row}` });
            const gapEnd = Math.min(BYTES, (row + 1) * writePitch);
            if (gapEnd > end) lab.el(strip, "rect", { x: LEFT + end * scale, y: 236, width: (gapEnd - end) * scale, height: 30, class: "ghost" });
        }
        for (let row = 0; row * readPitch < BYTES; row++) {
            const x = LEFT + row * readPitch * scale;
            lab.el(strip, "line", { x1: x, y1: 288, x2: x, y2: 268, class: "arrow hot", "marker-end": "url(#ah-hot)" });
            lab.el(strip, "text", { x: x + 5, y: 290, class: "small t-hot", text: `reads row ${row}` });
        }

        const gap = readPitch - writePitch;
        rowOut.set(String(rowBytes));
        pitchOut.set(String(readPitch));
        shiftOut.set(gap === 0 ? "0" : `${gap} bytes, ${gap / TEXEL} texels`, right ? "ok" : "bad");
        if (!right)
            note.set(`The rows are ${writePitch} bytes apart, but the API reads one every ${readPitch}. Every row starts ${gap / TEXEL} texels later than the row above it.`, "bad");
        else if (asks.value)
            note.set(`The engine writes a row every ${readPitch} bytes, as the API asked. Right on every API, at every width.`, "ok");
        else if (api.value === 1)
            note.set("This API reads packed rows, so an engine that always packs is right here. The mistake does not show.", "ok");
        else
            note.set(`Right by luck: a row of ${rowBytes} bytes is already a multiple of 256. A test with this width finds nothing.`, "ok");
        taskFix.reach(api.value === 256 && w === 60 && right);
        taskLuck.reach(api.value === 256 && !asks.value && right);
    });
});
