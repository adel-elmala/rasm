// The labs of docs/guides/soft-shadows.html. The first one computes the edge of a shadow under a light with a width, the
// second one the filter of shaders/lib/shadow.slang: a spiral of taps that each pixel may turn its own way.
(function () {
    // A lamp, a sign and the street under them, from the side. Lengths are in meters; the lamp hangs at 8 m.
    RasmLab.register("soft-penumbra", function (lab) {
        const SCALE = 40;
        const GROUND = 350;
        const LAMP = 8;
        const svg = lab.svg(760, 400, "A lamp over a street, from the side. Under it a sign throws a shadow. Lines from both ends of the lamp over both ends of the sign mark the full shadow and the soft edges on the street.");
        const width = lab.slider({ label: "Width of the lamp", min: 0, max: 3, step: 0.05, value: 0.5, format: function (v) { return v === 0 ? "0: a point" : v.toFixed(2) + " m"; } });
        const edgeOut = lab.readout("Soft edge");
        const fullOut = lab.readout("Full shadow");
        const note = lab.note();
        const wide = lab.task("Make the soft edge 1 m wide or more, and keep some full shadow.");
        const gone = lab.task("Make the full shadow go away: no place on the street is fully dark.");
        const sharp = lab.task("With a lamp of 0.5 m or more, make the soft edge narrower than 5 cm.");

        const partLeft = lab.el(svg, "polygon", { class: "shade o-25" });
        const full = lab.el(svg, "polygon", { class: "shade" });
        const rays = [0, 1, 2, 3].map(function () { return lab.el(svg, "line", { class: "arrow light thin" }); });
        const lamp = lab.el(svg, "rect", { y: GROUND - LAMP * SCALE - 8, height: 8, class: "light" });
        lab.el(svg, "text", { x: 380, y: GROUND - LAMP * SCALE - 14, class: "mid small", text: "the lamp, 8 m up" });
        const sign = lab.el(svg, "rect", { width: 80, height: 6, class: "solid" });
        const strip = [];
        for (let x = 20; x < 740; x += 4) strip.push({ x: x + 2, rect: lab.el(svg, "rect", { x: x, y: GROUND, width: 4, height: 18, "shape-rendering": "crispEdges" }) });
        const edgeMark = lab.el(svg, "line", { y1: GROUND + 26, y2: GROUND + 26, class: "arrow hot thick" });
        const edgeText = lab.el(svg, "text", { y: GROUND + 43, class: "mid small t-hot" });
        const heightLine = lab.el(svg, "line", { class: "arrow dashed" });
        const heightText = lab.el(svg, "text", { class: "small halo" });
        const handle = lab.handle(svg, { x: 380, y: GROUND - 3 * SCALE, label: "The sign", minX: 300, maxX: 460, minY: GROUND - 6.5 * SCALE, maxY: GROUND - 0.1 * SCALE });

        lab.draw(function () {
            const w = width.value;
            const above = (GROUND - handle.y) / SCALE;
            const toSign = LAMP - above;
            const left = (handle.x - 380) / SCALE - 1;
            const right = left + 2;
            // Where the line from a point of the lamp over an end of the sign meets the street.
            const meet = function (from, end) { return from + (end - from) * LAMP / toSign; };
            const px = function (x) { return 380 + x * SCALE; };
            const edge = w * above / toSign;
            const outerLeft = meet(w / 2, left);
            const innerLeft = meet(-w / 2, left);
            const innerRight = meet(w / 2, right);
            const outerRight = meet(-w / 2, right);
            const dark = Math.max(innerRight - innerLeft, 0);
            lab.set(lamp, { x: px(-w / 2) - 1, width: w * SCALE + 2 });
            lab.set(sign, { x: px(left), y: handle.y - 3 });
            const top = handle.y;
            lab.set(partLeft, { points: [px(left), top, px(right), top, px(outerRight), GROUND, px(outerLeft), GROUND].join(" ") });
            if (innerRight >= innerLeft) lab.set(full, { points: [px(left), top, px(right), top, px(innerRight), GROUND, px(innerLeft), GROUND].join(" ") });
            else {
                // The inner lines cross above the street: the full shadow is a triangle under the sign.
                const depth = 2 / (w - 2) * toSign;
                const y = top + Math.min(depth, above) * SCALE;
                const x = left + 1 + (left + 1) * Math.min(depth, above) / toSign;
                lab.set(full, { points: [px(left), top, px(right), top, px(x), y].join(" ") });
            }
            [[w / 2, outerLeft], [-w / 2, innerLeft], [w / 2, innerRight], [-w / 2, outerRight]].forEach(function (ray, i) {
                lab.set(rays[i], { x1: px(ray[0]), y1: GROUND - LAMP * SCALE, x2: px(ray[1]), y2: GROUND });
            });
            // The share of the lamp that each place on the street sees.
            strip.forEach(function (cell) {
                const x = (cell.x - 380) / SCALE;
                let share;
                const hides = function (end) { return x + (end - x) * LAMP / above; };
                const a = hides(left);
                const b = hides(right);
                if (w === 0) share = a < 0 && b > 0 ? 0 : 1;
                else share = 1 - Math.max(0, Math.min(b, w / 2) - Math.max(a, -w / 2)) / w;
                const value = Math.round(50 + 190 * share);
                lab.set(cell.rect, { fill: "rgb(" + value + "," + Math.round(value * 0.97) + "," + Math.round(value * 0.88) + ")" });
            });
            const markEnd = Math.max(px(outerRight) - px(innerRight), 1);
            lab.set(edgeMark, { x1: px(innerRight), x2: px(innerRight) + markEnd });
            lab.set(edgeText, { x: Math.min(Math.max(px(innerRight) + markEnd / 2, 60), 700), text: "soft edge" });
            lab.set(heightLine, { x1: px(left) - 14, y1: handle.y, x2: px(left) - 14, y2: GROUND });
            lab.set(heightText, { x: px(left) - 20, y: (handle.y + GROUND) / 2, class: "end small halo", text: above.toFixed(1) + " m" });
            edgeOut.set(edge < 0.1 ? (edge * 100).toFixed(1) + " cm" : edge.toFixed(2) + " m", "gpu");
            fullOut.set(dark > 0 ? dark.toFixed(2) + " m" : "none", dark > 0 ? "" : "bad");
            if (w === 0) note.set("A point hides at once. The edge is sharp at every height: this is the light of a plain shadow map.");
            else if (dark === 0) note.set("From every place on the street a part of the lamp is in view. So a wide lamp makes the shadow of a small thing go away.");
            else note.set("Soft edge = " + w.toFixed(2) + " · " + above.toFixed(1) + " / " + toSign.toFixed(1) + " = " + edge.toFixed(3) + " m. Move the sign down: the last number grows, the one before it shrinks.");
            wide.reach(edge >= 1 && dark > 0);
            gone.reach(dark === 0);
            sharp.reach(w >= 0.5 && edge < 0.05);
        });
    });

    // The edge of one shadow, sharp on the left and soft on the right. Each pixel averages its taps.
    RasmLab.register("soft-taps", function (lab) {
        const WIDTH = 380;
        const HEIGHT = 120;
        const MAX_RADIUS = 52;
        const GOLDEN = Math.PI * (3 - Math.sqrt(5));
        const ctx = lab.canvas(WIDTH * 2, HEIGHT * 2, "The edge of a shadow that is sharp on the left and soft on the right, drawn pixel by pixel with a few taps each.");
        const svg = lab.svg(240, 240, "The taps of one pixel: a spiral in a disc. The taps over the edge are in shadow.");
        const count = lab.slider({ label: "Taps per pixel", min: 4, max: 64, step: 4, value: 16 });
        const turned = lab.toggle({ label: "Each pixel turns its spiral", value: false });
        const averaged = lab.toggle({ label: "Average 8 frames", value: false });
        const errorOut = lab.readout("Mean error");
        const shadesOut = lab.readout("Shades in the widest edge");
        const note = lab.note();
        const bands = lab.task("Make the bands go away with 16 taps or fewer.");
        const clean = lab.task("Bring the mean error under 2 % with 16 taps or fewer.");

        lab.el(svg, "rect", { x: 10, y: 10, width: 220, height: 110, class: "shade" });
        lab.el(svg, "circle", { cx: 120, cy: 120, r: 100, class: "ghost" });
        lab.el(svg, "text", { x: 16, y: 26, class: "small", text: "in shadow" });
        lab.el(svg, "text", { x: 16, y: 226, class: "small", text: "lit" });
        const dots = [];
        for (let i = 0; i < 64; i++) dots.push(lab.el(svg, "circle", { r: 4 }));
        const sum = lab.el(svg, "text", { x: 224, y: 226, class: "end small" });

        // Interleaved gradient noise: neighbours get turns that are far apart.
        const getNoise = function (x, y) {
            const fract = function (v) { return v - Math.floor(v); };
            return fract(52.9829189 * fract(0.06711056 * x + 0.00583715 * y));
        };
        // The share of a disc of radius 1 that lies under a line at y.
        const getTrueShare = function (y) {
            const c = Math.min(Math.max(y, -1), 1);
            return 0.5 + (c * Math.sqrt(1 - c * c) + Math.asin(c)) / Math.PI;
        };

        lab.draw(function () {
            const n = count.value;
            const frames = averaged.value ? 8 : 1;
            const tapX = [];
            const tapY = [];
            for (let i = 0; i < n; i++) {
                const r = Math.sqrt((i + 0.5) / n);
                tapX.push(r * Math.cos(i * GOLDEN));
                tapY.push(r * Math.sin(i * GOLDEN));
            }
            const image = ctx.createImageData(WIDTH * 2, HEIGHT * 2);
            const shades = {};
            let error = 0;
            let pixels = 0;
            for (let x = 0; x < WIDTH; x++) {
                const radius = Math.max(1, MAX_RADIUS * x / WIDTH);
                for (let y = 0; y < HEIGHT; y++) {
                    const up = (y + 0.5 - HEIGHT / 2) / radius;
                    let lit = up >= 1 ? 1 : 0;
                    if (Math.abs(up) < 1) {
                        let hits = 0;
                        for (let f = 0; f < frames; f++) {
                            const angle = turned.value ? 2 * Math.PI * getNoise(x + 5.588238 * f, y + 5.588238 * f) : 0.4;
                            const s = Math.sin(angle);
                            const c = Math.cos(angle);
                            for (let i = 0; i < n; i++) if (up + s * tapX[i] + c * tapY[i] >= 0) hits++;
                        }
                        lit = hits / (n * frames);
                        error += Math.abs(lit - getTrueShare(up));
                        pixels++;
                        if (x === WIDTH - 1) shades[hits] = true;
                    }
                    const value = Math.round(56 + 184 * lit);
                    for (let k = 0; k < 4; k++) {
                        const at = ((y * 2 + (k >> 1)) * WIDTH * 2 + x * 2 + (k & 1)) * 4;
                        image.data[at] = value;
                        image.data[at + 1] = value;
                        image.data[at + 2] = Math.round(value * 0.96);
                        image.data[at + 3] = 255;
                    }
                }
            }
            ctx.putImageData(image, 0, 0);
            let inLight = 0;
            dots.forEach(function (dot, i) {
                const on = i < n;
                const s = Math.sin(0.4);
                const c = Math.cos(0.4);
                const dx = on ? c * tapX[i] - s * tapY[i] : 0;
                const dy = on ? s * tapX[i] + c * tapY[i] : 0;
                if (on && dy >= 0) inLight++;
                lab.set(dot, { cx: 120 + 100 * dx, cy: 120 + 100 * dy, class: on ? (dy >= 0 ? "ok" : "bad") : "o-0", visibility: on ? "visible" : "hidden" });
            });
            lab.set(sum, { text: inLight + " of " + n + " lit" });
            const mean = error / pixels;
            const steps = Object.keys(shades).length;
            errorOut.set((mean * 100).toFixed(1) + " %", mean < 0.02 ? "ok" : "");
            shadesOut.set(String(steps));
            if (!turned.value) note.set("Every pixel uses the same spiral, so neighbours jump together from one shade to the next: bands. " + (averaged.value ? "The 8 frames are the same too, so their average changes nothing." : "More taps make more, thinner bands."));
            else if (!averaged.value) note.set("Neighbours now make different errors. The bands became fine noise, which the eye, and every later filter, blurs well.");
            else note.set("Each frame turns the spirals again, and the average of 8 frames has the quality of 8 times the taps.");
            bands.reach(turned.value && n <= 16);
            clean.reach(mean < 0.02 && n <= 16);
        });
    });
})();
