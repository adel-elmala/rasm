// Labs of docs/guides/image-based-lighting.html.

// The math of the page: the equirectangular mapping, the cube face table, GGX and its importance sampling, the
// split-sum BRDF table. The same formulas as the page's text.
const Ibl = (function () {
    // Cube faces in the usual order (+X, -X, +Y, -Y, +Z, -Z): the axis a face looks along, and the directions in which
    // its texel coordinates s (right) and t (down) grow.
    const FACES = ["+X", "−X", "+Y", "−Y", "+Z", "−Z"];
    const FORWARD = [[1, 0, 0], [-1, 0, 0], [0, 1, 0], [0, -1, 0], [0, 0, 1], [0, 0, -1]];
    const S = [[0, 0, -1], [0, 0, 1], [1, 0, 0], [1, 0, 0], [1, 0, 0], [-1, 0, 0]];
    const T = [[0, -1, 0], [0, -1, 0], [0, 0, 1], [0, 0, -1], [0, -1, 0], [0, -1, 0]];

    function dot(a, b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

    // Azimuth from -Z toward +X, elevation up from the horizon, both in degrees.
    function direction(azimuth, elevation) {
        const a = azimuth * Math.PI / 180;
        const e = elevation * Math.PI / 180;
        return [Math.cos(e) * Math.sin(a), Math.sin(e), -Math.cos(e) * Math.cos(a)];
    }
    // -Z at the image's centre, +X a quarter to its right, +Y at the top row.
    function equirect(d) {
        return [0.5 + Math.atan2(d[0], -d[2]) / (2 * Math.PI), Math.acos(Math.max(-1, Math.min(1, d[1]))) / Math.PI];
    }
    function cubeFace(d) {
        const a = d.map(Math.abs);
        let face;
        if (a[0] >= a[1] && a[0] >= a[2]) face = d[0] >= 0 ? 0 : 1;
        else if (a[1] >= a[2]) face = d[1] >= 0 ? 2 : 3;
        else face = d[2] >= 0 ? 4 : 5;
        const depth = dot(d, FORWARD[face]);
        return { face: face, s: (dot(d, S[face]) / depth + 1) / 2, t: (dot(d, T[face]) / depth + 1) / 2 };
    }

    function ggx(NoH, alpha) {
        const a = NoH * alpha;
        const k = alpha / (1 - NoH * NoH + a * a);
        return k * k / Math.PI;
    }
    function visibility(NoV, NoL, alpha) {
        const a2 = alpha * alpha;
        const l = NoV * Math.sqrt((-NoL * a2 + NoL) * NoL + a2);
        const v = NoL * Math.sqrt((-NoV * a2 + NoV) * NoV + a2);
        return 0.5 / Math.max(v + l, 1e-8);
    }
    function radicalInverse(i) {
        let bits = i >>> 0;
        bits = ((bits << 16) | (bits >>> 16)) >>> 0;
        bits = (((bits & 0x55555555) << 1) | ((bits & 0xAAAAAAAA) >>> 1)) >>> 0;
        bits = (((bits & 0x33333333) << 2) | ((bits & 0xCCCCCCCC) >>> 2)) >>> 0;
        bits = (((bits & 0x0F0F0F0F) << 4) | ((bits & 0xF0F0F0F0) >>> 4)) >>> 0;
        bits = (((bits & 0x00FF00FF) << 8) | ((bits & 0xFF00FF00) >>> 8)) >>> 0;
        return bits * 2.3283064365386963e-10;
    }
    function hammersley(i, n) { return [(i + 0.5) / n, radicalInverse(i)]; }
    // A half vector with the GGX distribution around +Z: its angle from the normal, and its turn around it.
    function sampleGgx(xi, alpha) {
        const cosTheta = Math.sqrt((1 - xi[1]) / (1 + (alpha * alpha - 1) * xi[1]));
        return { theta: Math.acos(Math.min(1, cosTheta)), phi: 2 * Math.PI * xi[0] };
    }
    // The mip of a cube of size² texels per face that one sample of pdf stands for, one mip coarser.
    function sampleMip(pdf, count, size, mips) {
        const texel = 4 * Math.PI / (6 * size * size);
        const sample = 1 / (count * pdf + 1e-6);
        return Math.max(0, Math.min(mips - 1, 0.5 * Math.log2(sample / texel) + 1));
    }
    // The split-sum table at (n.v, roughness): f0's scale and bias.
    function brdf(NoV, roughness, count) {
        const alpha = roughness * roughness;
        const v = [Math.sqrt(1 - NoV * NoV), 0, NoV];
        let a = 0;
        let b = 0;
        for (let i = 0; i < count; i++) {
            const s = sampleGgx(hammersley(i, count), alpha);
            const h = [Math.sin(s.theta) * Math.cos(s.phi), Math.sin(s.theta) * Math.sin(s.phi), Math.cos(s.theta)];
            const VoH = Math.max(0, dot(v, h));
            const NoL = Math.max(0, 2 * VoH * h[2] - v[2]);
            if (NoL <= 0) continue;
            const g = visibility(NoV, NoL, alpha) * 4 * NoL * VoH / Math.max(h[2], 1e-6);
            const fc = Math.pow(1 - VoH, 5);
            a += (1 - fc) * g;
            b += fc * g;
        }
        return [a / count, b / count];
    }
    return { FACES: FACES, direction: direction, equirect: equirect, cubeFace: cubeFace, ggx: ggx, hammersley: hammersley, sampleGgx: sampleGgx, sampleMip: sampleMip, brdf: brdf };
})();

// A direction, where it lands in the 2:1 image and on which face of the cube.
RasmLab.register("env-lookup", function (lab) {
    const svg = lab.svg(760, 300, "Left, an equirectangular image with a dot where the chosen direction lands. Right, the six faces of a cube map, with the face the direction falls on marked and the dot on it.");
    const azimuth = lab.slider({ label: "Turn (azimuth)", min: -180, max: 180, step: 5, value: 20, format: function (v) { return `${v}°`; } });
    const elevation = lab.slider({ label: "Up (elevation)", min: -85, max: 85, step: 5, value: 5, format: function (v) { return `${v}°`; } });
    const uvOut = lab.readout("place in the image (u, v)");
    const faceOut = lab.readout("cube face, place on it (s, t)");
    const rowOut = lab.readout("width of one image texel, at this row");
    const note = lab.note();
    const topTask = lab.task("Land on the top face with an elevation of 40° or less.");
    const poleTask = lab.task("Find a row of the image where one texel is less than a quarter as wide as at the horizon.");

    const IX = 20;
    const IY = 40;
    const IW = 400;
    const IH = 200;
    lab.el(svg, "text", { x: IX, y: 24, class: "title", text: "the image: 360° across, 180° down" });
    lab.el(svg, "rect", { x: IX, y: IY, width: IW, height: IH, class: "paper" });
    lab.el(svg, "path", { d: `M${IX + IW / 4},${IY}V${IY + IH}M${IX + IW / 2},${IY}V${IY + IH}M${IX + 3 * IW / 4},${IY}V${IY + IH}M${IX},${IY + IH / 2}H${IX + IW}M${IX},${IY + IH / 4}H${IX + IW}M${IX},${IY + 3 * IH / 4}H${IX + IW}`, class: "grid" });
    [["+Z", 0], ["−X", 0.25], ["−Z", 0.5], ["+X", 0.75], ["+Z", 1]].forEach(function (p) {
        lab.el(svg, "text", { x: IX + p[1] * IW, y: IY + IH + 16, class: "mid small", text: p[0] });
    });
    lab.el(svg, "text", { x: IX - 4, y: IY + 10, class: "end small", text: "up" });
    lab.el(svg, "text", { x: IX + IW / 2, y: IY + IH + 34, class: "mid small t-faint", text: "u →   (v: down from the top row)" });
    const imageDot = lab.el(svg, "circle", { r: 7, class: "accent" });

    const CX = 470;
    const CY = 40;
    const CS = 80;
    const faces = [];
    lab.el(svg, "text", { x: CX, y: 24, class: "title", text: "the cube: six square faces" });
    for (let f = 0; f < 6; f++) {
        const x = CX + (f % 3) * (CS + 10);
        const y = CY + Math.floor(f / 3) * (CS + 36);
        const rect = lab.el(svg, "rect", { x: x, y: y, width: CS, height: CS, class: "paper" });
        lab.el(svg, "text", { x: x + CS / 2, y: y + CS + 16, class: "mid small mono", text: Ibl.FACES[f] });
        faces.push({ x: x, y: y, rect: rect });
    }
    const faceDot = lab.el(svg, "circle", { r: 6, class: "accent" });
    lab.el(svg, "text", { x: CX, y: 280, class: "small t-faint", text: "each face: s → right, t → down" });

    lab.draw(function () {
        const d = Ibl.direction(azimuth.value, elevation.value);
        const uv = Ibl.equirect(d);
        lab.set(imageDot, { cx: IX + uv[0] * IW, cy: IY + uv[1] * IH });
        const c = Ibl.cubeFace(d);
        faces.forEach(function (f, i) { lab.set(f.rect, { class: i === c.face ? "mem" : "paper" }); });
        lab.set(faceDot, { cx: faces[c.face].x + c.s * CS, cy: faces[c.face].y + c.t * CS });
        uvOut.set(`${uv[0].toFixed(3)}, ${uv[1].toFixed(3)}`);
        faceOut.set(`${Ibl.FACES[c.face]}: ${c.s.toFixed(2)}, ${c.t.toFixed(2)}`, "mem");
        // A texel of a W-wide image covers 360 / W degrees of longitude, which at this latitude is that times cos.
        const width = Math.cos(elevation.value * Math.PI / 180);
        rowOut.set(`${(width * 100).toFixed(0)}% of one at the horizon`, width < 0.5 ? "bad" : "ok");
        if (c.face === 2 || c.face === 3)
            note.set("The top and bottom faces get the image's first and last rows, where one texel of the image covers a sliver of the sphere. Many image texels fall on one cube texel there: average them, or the cube aliases.", "bad");
        else
            note.set("The four side faces each hold a quarter of the image's width, so a cube face as wide as a quarter of the image has about as many texels for the same piece of the sky.", "ok");
        topTask.reach(c.face === 2 && elevation.value <= 40);
        poleTask.reach(width < 0.25);
    });
});

// Roughness: how wide the reflected light is, which mip holds it, and which mip each sample reads.
RasmLab.register("ggx-lobe", function (lab) {
    const svg = lab.svg(760, 300, "A surface seen from the side, with the reflected direction straight up. The GGX lobe around it gets wider with roughness. Dots on the arc are importance samples, at their angle from the mirror direction. On the right, the six mips of a prefiltered cube, with the one this roughness reads marked.");
    const rough = lab.slider({ label: "Roughness", min: 0, max: 1, step: 0.05, value: 0.4, format: function (v) { return v.toFixed(2); } });
    const count = lab.choice({ label: "Samples", value: 64, options: [{ value: 16, label: "16" }, { value: 64, label: "64" }, { value: 256, label: "256" }] });
    const mipOut = lab.readout("mip of the prefiltered cube");
    const widthOut = lab.readout("lobe width (half of its peak)");
    const sampleOut = lab.readout("source mip a sample reads (512² cube)");
    const note = lab.note();
    const oneMipTask = lab.task("Not a mirror, but a lobe narrower than ±10°, and a roughness that one mip holds alone, with nothing to blend.");
    const sharpTask = lab.task("Make the samples read the sharpest mip (below 0.5). Does that need more samples, or fewer?");

    const OX = 230;
    const OY = 260;
    const R = 200;
    lab.el(svg, "line", { x1: OX - R - 10, y1: OY, x2: OX + R + 10, y2: OY, class: "surface" });
    lab.el(svg, "line", { x1: OX, y1: OY, x2: OX, y2: OY - R - 10, class: "arrow dashed" });
    lab.el(svg, "text", { x: OX + 6, y: OY - R - 14, class: "small", text: "mirror direction" });
    lab.el(svg, "text", { x: OX + R + 14, y: OY - 6, class: "small t-faint", text: "dots: samples" });
    const lobe = lab.el(svg, "path", { class: "light" });
    const dots = lab.el(svg, "g", {});

    const MX = 500;
    const mips = [];
    lab.el(svg, "text", { x: MX, y: 24, class: "title", text: "prefiltered cube, one roughness per mip" });
    for (let m = 0; m < 6; m++) {
        const size = 64 >> m;
        const x = MX + [0, 72, 112, 136, 152, 164][m];
        const rect = lab.el(svg, "rect", { x: x, y: 40, width: Math.max(size, 6), height: Math.max(size, 6), class: "paper" });
        lab.el(svg, "text", { x: x + Math.max(size, 6) / 2, y: 124, class: "mid small mono", text: `${m}` });
        mips.push(rect);
    }
    lab.el(svg, "text", { x: MX, y: 144, class: "small t-faint", text: "mip m holds roughness m / 5" });

    lab.draw(function () {
        const roughness = rough.value;
        const alpha = Math.max(roughness * roughness, 1e-3);
        const n = count.value;
        // The lobe of reflected directions, with n = v: the half vector is halfway between n and l.
        const peak = Ibl.ggx(1, alpha);
        let d = "";
        let halfWidth = 0;
        for (let deg = -90; deg <= 90; deg += 1) {
            const theta = deg * Math.PI / 180;
            const value = Ibl.ggx(Math.cos(theta / 2), alpha) / peak;
            if (value >= 0.5) halfWidth = Math.max(halfWidth, Math.abs(deg));
            const r = R * value;
            d += `${d ? "L" : "M"}${(OX + r * Math.sin(theta)).toFixed(1)},${(OY - r * Math.cos(theta)).toFixed(1)}`;
        }
        lab.set(lobe, { d: d + "Z" });

        lab.clear(dots);
        let pdfs = [];
        for (let i = 0; i < n; i++) {
            const s = Ibl.sampleGgx(Ibl.hammersley(i, n), alpha);
            const thetaL = 2 * s.theta;
            if (thetaL >= Math.PI / 2) continue;
            // Each sample on an arc, at its angle from the mirror direction, on the side its turn around it points to.
            const angle = Math.cos(s.phi) >= 0 ? thetaL : -thetaL;
            lab.el(dots, "circle", { cx: OX + 1.04 * R * Math.sin(angle), cy: OY - 1.04 * R * Math.cos(angle), r: 3, class: "accent" });
            pdfs.push(Ibl.ggx(Math.cos(s.theta), alpha) / 4);
        }
        pdfs.sort(function (a, b) { return a - b; });
        const median = pdfs[Math.floor(pdfs.length / 2)];

        const lod = roughness * 5;
        mips.forEach(function (rect, m) {
            lab.set(rect, { class: Math.abs(m - lod) < 1 ? (m === Math.round(lod) ? "hot" : "mem") : "paper" });
        });
        mipOut.set(lod.toFixed(2), "mem");
        oneMipTask.reach(roughness > 0 && halfWidth < 10 && Math.abs(lod - Math.round(lod)) < 1e-6);
        sharpTask.reach(false);
        widthOut.set(roughness === 0 ? "0° (a mirror)" : (halfWidth === 0 ? "under ±1°" : `±${halfWidth}°`));
        if (roughness === 0) {
            sampleOut.set("copy, no samples", "ok");
            note.set("Roughness 0 is a mirror: its mip is a copy of the environment at the same size, with no sampling at all.", "ok");
            return;
        }
        const mip = Ibl.sampleMip(median, n, 512, 10);
        sampleOut.set(mip.toFixed(1), "gpu");
        sharpTask.reach(mip < 0.5);
        if (mip < 0.5)
            note.set(`The lobe is so narrow, and the ${n} samples so close together, that each stands for about one texel of the cube. The sharpest mip is right here: no texel falls between two samples.`, "ok");
        else
            note.set(`Each of the ${n} samples stands for about 1/${n} of the lobe, so it reads a mip whose texels are that big: the bright light is spread out, not hit or missed.`, "ok");
    });
});

// The split-sum table: what the BRDF does to f0, by viewing angle and roughness.
RasmLab.register("brdf-lut", function (lab) {
    const svg = lab.svg(760, 344, "Two square tables, 32 by 32 cells, computed here. Across: n dot v from 0 to 1. Down: roughness from 0 to 1. Left table: the scale of f0. Right table: the bias. A handle picks a cell.");
    const scaleOut = lab.readout("scale (x)");
    const biasOut = lab.readout("bias (y)");
    const plasticOut = lab.readout("reflected, f0 = 0.04 (plastic)");
    const note = lab.note();
    const plasticTask = lab.task("Find a view and a roughness with which plastic reflects more than half of the light.");
    const lossTask = lab.task("Find where even a white metal (f0 = 1) reflects less than half: scale + bias below 0.5.");

    const N = 32;
    const CELL = 8;
    const LX = 60;
    const RX = 420;
    const TY = 40;
    const table = [];
    for (let j = 0; j < N; j++) {
        for (let i = 0; i < N; i++)
            table.push(Ibl.brdf(Math.max((i + 0.5) / N, 1e-4), (j + 0.5) / N, 64));
    }
    function cells(x0, k) {
        for (let j = 0; j < N; j++) {
            for (let i = 0; i < N; i++) {
                const v = Math.round(255 * Math.pow(Math.min(1, table[j * N + i][k]), 1 / 2.2));
                lab.el(svg, "rect", { x: x0 + i * CELL, y: TY + j * CELL, width: CELL, height: CELL, fill: `rgb(${v},${v},${v})` });
            }
        }
        lab.el(svg, "text", { x: x0 + N * CELL / 2, y: TY + N * CELL + 18, class: "mid small", text: "n · v →  (0: grazing, 1: facing)" });
        lab.el(svg, "text", { x: x0 - 8, y: TY + 10, class: "end small", text: "0" });
        lab.el(svg, "text", { x: x0 - 8, y: TY + N * CELL, class: "end small", text: "1" });
        lab.el(svg, "text", { x: x0 - 8, y: TY + N * CELL / 2, class: "end small", text: "rough" });
    }
    lab.el(svg, "text", { x: LX, y: 26, class: "title", text: "scale of f0" });
    lab.el(svg, "text", { x: RX, y: 26, class: "title", text: "bias, added" });
    cells(LX, 0);
    cells(RX, 1);
    const mark = lab.el(svg, "rect", { width: CELL, height: CELL, class: "hot" });
    lab.el(svg, "text", { x: 380, y: 338, class: "mid small t-faint", text: "drag the handle on the left table" });
    const handle = lab.handle(svg, { x: LX + 0.5 * N * CELL, y: TY + 0.5 * N * CELL, label: "Pick n·v and roughness", minX: LX, maxX: LX + N * CELL - 1, minY: TY, maxY: TY + N * CELL - 1 });

    lab.draw(function () {
        const i = Math.min(N - 1, Math.floor((handle.x - LX) / CELL));
        const j = Math.min(N - 1, Math.floor((handle.y - TY) / CELL));
        lab.set(mark, { x: RX + i * CELL, y: TY + j * CELL });
        const NoV = lab.clamp((handle.x - LX) / (N * CELL), 0.01, 1);
        const roughness = lab.clamp((handle.y - TY) / (N * CELL), 0.02, 1);
        const v = Ibl.brdf(NoV, roughness, 1024);
        scaleOut.set(v[0].toFixed(3));
        biasOut.set(v[1].toFixed(3));
        plasticOut.set((0.04 * v[0] + v[1]).toFixed(3), "gpu");
        plasticTask.reach(0.04 * v[0] + v[1] > 0.5);
        lossTask.reach(v[0] + v[1] < 0.5);
        const at = `n · v ${NoV.toFixed(2)}, roughness ${roughness.toFixed(2)}. `;
        if (NoV < 0.2 && roughness < 0.5)
            note.set(at + "At a grazing angle on a smooth surface the bias is large: Fresnel makes even plastic reflect much of the light, like a lake seen from its shore.", "ok");
        else if (roughness > 0.75)
            note.set(at + `A rough surface reflects less in total: scale + bias is ${(v[0] + v[1]).toFixed(2)}. Light that bounces between the tiny facets is lost in this model.`, "bad");
        else
            note.set(at + `Specular light = prefiltered light × (f0 × scale + bias). A white metal (f0 = 1) reflects ${(v[0] + v[1]).toFixed(2)} of it.`, "ok");
    });
});

// A sphere under a small sky, shaded with the three reads. The sky, its two filtered maps and the table are made here,
// with the page's formulas. The sun is a small disk whose share is added on its own, so it makes no sparkles.
RasmLab.register("ibl-sphere", function (lab) {
    const SIZE = 300;
    const RADIUS = 118;
    const BALL = { x: 0, y: 8 };
    const IRRADIANCE = { x: 340, y: 30, w: 200, h: 100 };
    const PREFILTERED = { x: 340, y: 176, w: 200, h: 100 };
    const TABLE = { x: 590, y: 30, w: 128, h: 128 };
    const SUN = [0.8954, 0.4175, -0.155];      // in the mirror direction of the point at n · v = 0.65
    const SUN_LIGHT = [60, 54, 42];
    const SUN_RADIUS = 5 * Math.PI / 180;
    const MIPS = 6;
    const TURN = 25 * Math.PI / 180;        // the line the marked point moves along
    const MATERIALS = {
        plastic: { f0: [0.04, 0.04, 0.04], diffuse: [0.5, 0.5, 0.5] },
        gold: { f0: [1.0, 0.71, 0.29], diffuse: [0, 0, 0] },
    };
    const ctx = lab.canvas(740, 320, "Left: a sphere in front of a sky, lit by that sky, with one marked point. Right: the three pictures it is shaded from, each with a dot where the marked point reads it: the irradiance map at the normal, the prefiltered map at the mirror direction, and the BRDF table.");
    const rough = lab.slider({ label: "Roughness", min: 0, max: 1, step: 0.05, value: 0.5, format: function (v) { return v.toFixed(2); } });
    const mark = lab.slider({ label: "Marked point, n · v", min: 0.05, max: 1, step: 0.05, value: 0.5, format: function (v) { return v.toFixed(2); } });
    const material = lab.choice({ label: "Material", value: "plastic", options: [{ value: "plastic", label: "gray plastic" }, { value: "gold", label: "gold" }] });
    const irradianceOut = lab.readout("read at n: irradiance (R, G, B)");
    const prefilteredOut = lab.readout("read at r: prefiltered (R, G, B)");
    const eyeOut = lab.readout("to the eye (R, G, B)");
    const note = lab.note();
    const edgeTask = lab.task("Gray plastic: make the marked point send more mirrored light than diffuse light to the eye.");
    const sunTask = lab.task("The sun is a small spot in the reflection. Find it with the marked point, and keep its red above 10 with a roughness of 0.20 or more.");

    function dot(a, b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    function normalize(a) {
        const length = Math.sqrt(dot(a, a));
        return [a[0] / length, a[1] / length, a[2] / length];
    }
    // The sky without its sun: blue above, pale at the horizon, brown ground.
    function getSky(d) {
        if (d[1] < 0) return [0.24, 0.2, 0.16];
        const t = Math.sqrt(d[1]);
        return [0.95 - 0.75 * t, 0.9 - 0.5 * t, 0.85 + 0.05 * t];
    }
    function getFrame(n) {
        const s = n[2] >= 0 ? 1 : -1;
        const a = -1 / (s + n[2]);
        const c = n[0] * n[1] * a;
        return [[1 + s * n[0] * n[0] * a, s * c, -s * n[0]], [c, s + n[1] * n[1] * a, -n[1]]];
    }
    const sun = normalize(SUN);
    const sunFrame = getFrame(sun);
    const sunPoints = [];
    for (let i = 0; i < 4; i++) {
        for (let j = 0; j < 8; j++) {
            const r = SUN_RADIUS * Math.sqrt((i + 0.5) / 4);
            const p = 2 * Math.PI * (j + 0.5 * (i % 2)) / 8;
            sunPoints.push(normalize(sun.map(function (c, k) { return c + Math.tan(r) * (Math.cos(p) * sunFrame[0][k] + Math.sin(p) * sunFrame[1][k]); })));
        }
    }
    const sunSolidAngle = 2 * Math.PI * (1 - Math.cos(SUN_RADIUS));

    // The sky's light around n, and the sum of its weights: GGX of this roughness. Roughness 1 is the irradiance map
    // too: D is then a constant, and the weight n·l is left.
    const COUNT = 1024;
    function filterSky(n, roughness) {
        const frame = getFrame(n);
        const color = [0, 0, 0];
        let weight = 0;
        for (let i = 0; i < COUNT; i++) {
            const s = Ibl.sampleGgx(Ibl.hammersley(i, COUNT), roughness * roughness);
            const theta = 2 * s.theta;
            const NoL = Math.cos(theta);
            if (NoL <= 0) continue;
            const x = Math.sin(theta) * Math.cos(s.phi);
            const y = Math.sin(theta) * Math.sin(s.phi);
            const sky = getSky([0, 1, 2].map(function (k) { return x * frame[0][k] + y * frame[1][k] + NoL * n[k]; }));
            for (let k = 0; k < 3; k++) color[k] += sky[k] * NoL;
            weight += NoL;
        }
        return { color: color.map(function (c) { return c / weight; }), weight: weight };
    }
    // The sun's share: the mean over its disk of the lobe, D / 4 · n·l, over the lobe's own sum.
    function getSunShare(n, roughness, weight) {
        let share = 0;
        sunPoints.forEach(function (l) {
            const NoL = dot(n, l);
            if (NoL > 0) share += Ibl.ggx(Math.sqrt((1 + NoL) / 2), roughness * roughness) / 4 * NoL / sunPoints.length;
        });
        return share * sunSolidAngle * COUNT / weight;
    }

    // Each map as a small 2:1 image. Mip 0 is the sky itself, so it is computed and not stored.
    const W = 64;
    const H = 32;
    const maps = [];
    for (let m = 1; m < MIPS; m++) {
        const texels = [];
        const roughness = m / (MIPS - 1);
        for (let y = 0; y < H; y++) {
            // The sky without its sun is the same all around, so one result serves a row.
            const elevation = 90 - (y + 0.5) / H * 180;
            const sky = filterSky(Ibl.direction(0, elevation), roughness);
            for (let x = 0; x < W; x++) {
                const share = getSunShare(Ibl.direction((x + 0.5) / W * 360 - 180, elevation), roughness, sky.weight);
                texels.push(sky.color.map(function (c, k) { return c + share * SUN_LIGHT[k]; }));
            }
        }
        maps.push(texels);
    }
    function readMap(m, d) {
        if (m === 0) return dot(d, sun) > Math.cos(SUN_RADIUS) ? SUN_LIGHT : getSky(d);
        const uv = Ibl.equirect(d);
        const x = uv[0] * W - 0.5;
        const y = lab.clamp(uv[1] * H - 0.5, 0, H - 1);
        const x0 = Math.floor(x);
        const y0 = Math.min(Math.floor(y), H - 2);
        const fx = x - x0;
        const fy = y - y0;
        const texels = maps[m - 1];
        const a = texels[y0 * W + (x0 + W) % W];
        const b = texels[y0 * W + (x0 + 1) % W];
        const c = texels[(y0 + 1) * W + (x0 + W) % W];
        const e = texels[(y0 + 1) * W + (x0 + 1) % W];
        return [0, 1, 2].map(function (k) { return (a[k] * (1 - fx) + b[k] * fx) * (1 - fy) + (c[k] * (1 - fx) + e[k] * fx) * fy; });
    }
    function readPrefiltered(d, roughness) {
        const lod = roughness * (MIPS - 1);
        const m = Math.min(Math.floor(lod + 1e-6), MIPS - 1);
        const f = Math.max(0, lod - m);
        const a = readMap(m, d);
        if (f < 1e-6) return a;
        const b = readMap(m + 1, d);
        return a.map(function (c, k) { return c * (1 - f) + b[k] * f; });
    }
    function encode(c) {
        const t = c / (c + 1);
        return 255 * (t <= 0.0031308 ? 12.92 * t : 1.055 * Math.pow(t, 1 / 2.4) - 0.055);
    }
    function paint(image, read) {
        for (let y = 0; y < image.height; y++) {
            for (let x = 0; x < image.width; x++) {
                const color = read(x, y);
                const at = 4 * (y * image.width + x);
                for (let k = 0; k < 3; k++) image.data[at + k] = encode(color[k]);
                image.data[at + 3] = 255;
            }
        }
    }
    function readImage(box, read) {
        return function (x, y) { return read(Ibl.direction((x + 0.5) / box.w * 360 - 180, 90 - (y + 0.5) / box.h * 180)); };
    }

    const ball = ctx.createImageData(SIZE, SIZE);
    const irradianceImage = ctx.createImageData(IRRADIANCE.w, IRRADIANCE.h);
    const prefilteredImage = ctx.createImageData(PREFILTERED.w, PREFILTERED.h);
    const tableImage = ctx.createImageData(TABLE.w, TABLE.h);
    paint(irradianceImage, readImage(IRRADIANCE, function (d) { return readMap(MIPS - 1, d); }));
    // The table, 32 x 32, shown as colors: red is the scale, green the bias.
    const CELLS = 32;
    const table = [];
    for (let j = 0; j < CELLS; j++) {
        for (let i = 0; i < CELLS; i++) table.push(Ibl.brdf((i + 0.5) / CELLS, (j + 0.5) / CELLS, 64));
    }
    for (let y = 0; y < TABLE.h; y++) {
        for (let x = 0; x < TABLE.w; x++) {
            const v = table[Math.floor(y * CELLS / TABLE.h) * CELLS + Math.floor(x * CELLS / TABLE.w)];
            const at = 4 * (y * TABLE.w + x);
            tableImage.data[at] = 255 * Math.pow(v[0], 1 / 2.2);
            tableImage.data[at + 1] = 255 * Math.pow(v[1], 1 / 2.2);
            tableImage.data[at + 3] = 255;
        }
    }

    function shade(n, NoV, roughness, surface, ab) {
        const r = [2 * NoV * n[0], 2 * NoV * n[1], 2 * NoV * n[2] - 1];
        const irradiance = readMap(MIPS - 1, n);
        const prefiltered = readPrefiltered(r, roughness);
        const diffuse = irradiance.map(function (c, k) { return c * surface.diffuse[k]; });
        const specular = prefiltered.map(function (c, k) { return c * (surface.f0[k] * ab[0] + ab[1]); });
        return { r: r, irradiance: irradiance, prefiltered: prefiltered, diffuse: diffuse, specular: specular };
    }
    function triple(c) { return c.map(function (x) { return x.toFixed(2); }).join(", "); }
    function luma(c) { return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]; }
    function drawDot(x, y) {
        ctx.beginPath();
        ctx.arc(x, y, 6, 0, 2 * Math.PI);
        ctx.lineWidth = 4;
        ctx.strokeStyle = lab.css("--bg");
        ctx.stroke();
        ctx.lineWidth = 2;
        ctx.strokeStyle = lab.css("--accent");
        ctx.stroke();
    }

    lab.draw(function () {
        const roughness = rough.value;
        const surface = MATERIALS[material.value];
        // The table's row for this roughness, at 33 values of n · v, blended between.
        const row = [];
        for (let i = 0; i <= 32; i++) row.push(Ibl.brdf(Math.max(i / 32, 0.005), Math.max(roughness, 0.02), 128));
        paint(ball, function (px, py) {
            const x = (px + 0.5 - SIZE / 2) / RADIUS;
            const y = (SIZE / 2 - py - 0.5) / RADIUS;
            const d = x * x + y * y;
            if (d >= 1) return readMap(0, normalize([0.55 * x, 0.55 * y, -1]));
            const z = Math.sqrt(1 - d);
            const i = Math.min(31, Math.floor(z * 32));
            const f = z * 32 - i;
            const c = shade([x, y, z], z, roughness, surface, [row[i][0] * (1 - f) + row[i + 1][0] * f, row[i][1] * (1 - f) + row[i + 1][1] * f]);
            return c.diffuse.map(function (v, k) { return v + c.specular[k]; });
        });
        paint(prefilteredImage, readImage(PREFILTERED, function (d) { return readPrefiltered(d, roughness); }));

        ctx.clearRect(0, 0, 740, 320);
        ctx.putImageData(ball, BALL.x, BALL.y);
        ctx.putImageData(irradianceImage, IRRADIANCE.x, IRRADIANCE.y);
        ctx.putImageData(prefilteredImage, PREFILTERED.x, PREFILTERED.y);
        ctx.putImageData(tableImage, TABLE.x, TABLE.y);

        const NoV = mark.value;
        const side = Math.sqrt(Math.max(0, 1 - NoV * NoV));
        const n = [side * Math.cos(TURN), side * Math.sin(TURN), NoV];
        const ab = Ibl.brdf(NoV, Math.max(roughness, 0.02), 1024);
        const c = shade(n, NoV, roughness, surface, ab);
        drawDot(BALL.x + SIZE / 2 + RADIUS * n[0], BALL.y + SIZE / 2 - RADIUS * n[1]);
        const atN = Ibl.equirect(n);
        const atR = Ibl.equirect(c.r);
        drawDot(IRRADIANCE.x + atN[0] * IRRADIANCE.w, IRRADIANCE.y + atN[1] * IRRADIANCE.h);
        drawDot(PREFILTERED.x + atR[0] * PREFILTERED.w, PREFILTERED.y + atR[1] * PREFILTERED.h);
        drawDot(TABLE.x + NoV * TABLE.w, TABLE.y + roughness * TABLE.h);

        ctx.fillStyle = lab.css("--fg-soft");
        ctx.font = `13px ${lab.css("--sans") || "sans-serif"}`;
        ctx.textAlign = "left";
        ctx.fillText("1. irradiance, read at n", IRRADIANCE.x, IRRADIANCE.y - 10);
        ctx.fillText(`2. prefiltered, mip ${(roughness * (MIPS - 1)).toFixed(2)}, read at r`, PREFILTERED.x, PREFILTERED.y - 10);
        ctx.fillText("3. BRDF table", TABLE.x, TABLE.y - 10);
        ctx.fillText("across: n · v", TABLE.x, TABLE.y + TABLE.h + 20);
        ctx.fillText("down: roughness", TABLE.x, TABLE.y + TABLE.h + 38);
        ctx.fillText(`A = ${ab[0].toFixed(3)}`, TABLE.x, TABLE.y + TABLE.h + 64);
        ctx.fillText(`B = ${ab[1].toFixed(3)}`, TABLE.x, TABLE.y + TABLE.h + 82);

        const eye = c.diffuse.map(function (v, k) { return v + c.specular[k]; });
        irradianceOut.set(triple(c.irradiance));
        prefilteredOut.set(triple(c.prefiltered));
        eyeOut.set(triple(eye), "gpu");
        const diffuse = luma(c.diffuse);
        const specular = luma(c.specular);
        edgeTask.reach(material.value === "plastic" && specular > diffuse);
        sunTask.reach(roughness >= 0.2 - 1e-6 && c.prefiltered[0] > 10);
        if (material.value === "gold") note.set(`Gold has no diffuse light: the irradiance map is not used. Each channel of the prefiltered light is multiplied by its own f0 · A + B.`);
        else note.set(`At the marked point ${Math.round(100 * specular / (specular + diffuse))} % of the light is mirrored, the rest is diffuse. A mirror would see ${triple(readMap(0, c.r))} there.`);
    });
});
