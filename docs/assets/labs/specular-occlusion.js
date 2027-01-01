// Labs of docs/guides/specular-occlusion.html.

(function () {
    const clamp01 = function (v) { return Math.min(Math.max(v, 0), 1); };

    // The page's rule (getSpecularOcclusion in RASM's shaders, without its margin for the depth image's errors): a cone
    // for a pit, a plane for a wall, the lean says which. leanTo is the lean's direction on the surface.
    function getShare(visibility, lean, leanTo, reflected, NoV, roughness) {
        const width = 2 * (0.1 + 1.2 * Math.pow(roughness, 1.5));
        const cone = NoV - Math.sqrt(clamp01(1 - visibility));
        const plane = (leanTo[0] * reflected[0] + leanTo[1] * reflected[1]) * 2 * Math.sqrt(clamp01(visibility * (1 - visibility))) + NoV * (2 * visibility - 1);
        const wall = clamp01(lean / Math.max(1 - visibility, 1e-3));
        const whole = clamp01(NoV / width + 0.5);
        const inside = Math.min(clamp01((cone + (plane - cone) * wall) / width + 0.5) / whole, 1) * clamp01(visibility / (0.02 + 0.8 * roughness * roughness));
        return inside + (visibility - inside) * roughness * roughness;
    }

    // Directions of a GGX reflection with their weights (visible normals, Heitz 2018). The normal is +z.
    function sampleLobe(v, roughness, count) {
        const a = roughness * roughness;
        const lambda = function (c) { return (Math.sqrt(1 + a * a * (1 / Math.max(c * c, 1e-9) - 1)) - 1) / 2; };
        let h = [a * v[0], a * v[1], v[2]];
        const hl = Math.hypot(h[0], h[1], h[2]);
        h = [h[0] / hl, h[1] / hl, h[2] / hl];
        const t = Math.hypot(h[0], h[1]);
        const t1 = t > 1e-6 ? [-h[1] / t, h[0] / t, 0] : [1, 0, 0];
        const t2 = [h[1] * t1[2] - h[2] * t1[1], h[2] * t1[0] - h[0] * t1[2], h[0] * t1[1] - h[1] * t1[0]];
        const samples = [];
        for (let i = 0; i < count; i++) {
            const r = Math.sqrt((i + 0.5) / count);
            const phi = 2 * Math.PI * ((i * 0.6180339887) % 1);
            const x = r * Math.cos(phi);
            const s = 0.5 * (1 + h[2]);
            const y = (1 - s) * Math.sqrt(Math.max(1 - x * x, 0)) + s * r * Math.sin(phi);
            const z = Math.sqrt(Math.max(1 - x * x - y * y, 0));
            let m = [0, 1, 2].map(function (k) { return x * t1[k] + y * t2[k] + z * h[k]; });
            m = [a * m[0], a * m[1], Math.max(m[2], 1e-6)];
            const ml = Math.hypot(m[0], m[1], m[2]);
            const d = 2 * (v[0] * m[0] + v[1] * m[1] + v[2] * m[2]) / ml;
            const l = [d * m[0] / ml - v[0], d * m[1] / ml - v[1], d * m[2] / ml - v[2]];
            if (l[2] > 0) samples.push({ l: l, weight: (1 + lambda(v[2])) / (1 + lambda(v[2]) + lambda(l[2])) });
        }
        return samples;
    }

    // A point beside a long wall, from the side: the lobe of its reflection, the part the wall hides, and three answers for
    // the share that arrives. The page's worked example uses the start values.
    RasmLab.register("one-wall", function (lab) {
        const svg = lab.svg(760, 330, "A shiny floor beside a wall, from the side. The lobe of the reflection points at the wall or away from it, and the part of it that the wall hides is red.");
        const wall = lab.slider({ label: "Wall up to", min: 0, max: 85, step: 1, value: 45, format: function (v) { return `${v}°`; } });
        const aim = lab.slider({ label: "Reflection at", min: 5, max: 175, step: 1, value: 30, format: function (v) { return v <= 90 ? `${v}°, to the wall` : `${180 - v}°, away`; } });
        const rough = lab.slider({ label: "Roughness", min: 0.05, max: 1, step: 0.05, value: 0.2, format: function (v) { return v.toFixed(2); } });
        const truthOut = lab.readout("of the reflection really arrives");
        const shareOut = lab.readout("this page's rule");
        const aoOut = lab.readout("ambient occlusion alone");
        const note = lab.note();
        const taskOff = lab.task("Turn the reflection away from the wall. What does ambient occlusion alone say now, and what is right?");
        const taskHidden = lab.task("Hide 95 % of the reflection while more than 90 % of the diffuse light still arrives.");
        const taskRough = lab.task("Keep the reflection at the wall, and find a roughness at which ambient occlusion alone is right within 5 %.");

        const X = 380;
        const Y = 290;
        const R = 230;
        lab.el(svg, "path", { d: `M${X - R},${Y}A${R},${R} 0 0 1 ${X + R},${Y}z`, class: "zone" });
        const hidden = lab.el(svg, "path", { class: "shade o-50" });
        const block = lab.el(svg, "rect", { class: "solid", x: X + 130, width: 28 });
        const edge = lab.el(svg, "line", { x1: X, y1: Y, class: "arrow hot dashed" });
        const openLobe = lab.el(svg, "path", { class: "light" });
        const hiddenLobe = lab.el(svg, "path", { class: "bad" });
        const toEye = lab.el(svg, "line", { x1: X, y1: Y, class: "arrow", "marker-end": "url(#ah)" });
        const mirror = lab.el(svg, "line", { x1: X, y1: Y, class: "arrow light thick", "marker-end": "url(#ah-light)" });
        lab.el(svg, "line", { x1: 60, y1: Y, x2: 700, y2: Y, class: "surface" });
        lab.el(svg, "circle", { cx: X, cy: Y, r: 5, class: "accent" });
        const eyeText = lab.el(svg, "text", { class: "mid small", text: "to the eye" });
        lab.el(svg, "text", { x: 60, y: Y + 24, class: "small", text: "yellow: the part of the reflection that arrives · red: the part the wall hides" });

        function at(angle, r) { return [X + r * Math.cos(angle), Y - r * Math.sin(angle)]; }
        function path(points) { return points.length < 2 ? "M0,0" : `M${X},${Y}L` + points.map(function (p) { return `${p[0].toFixed(1)},${p[1].toFixed(1)}`; }).join("L") + "z"; }

        lab.draw(function () {
            const H = wall.value * Math.PI / 180;
            const E = aim.value * Math.PI / 180;
            const reflected = [Math.cos(E), 0, Math.sin(E)];
            const v = [-reflected[0], 0, reflected[2]];
            const NoV = reflected[2];
            const visibility = (1 + Math.cos(H)) / 2;       // exact for a wall without an end
            // The mean direction of the light that arrives, for the same wall.
            const mean = [-Math.sin(H) * Math.sin(H) / 2, (Math.PI - H) / 2 + Math.sin(2 * H) / 4];
            const lean = -mean[0] / Math.hypot(mean[0], mean[1]);

            let arrives = 0;
            let all = 0;
            sampleLobe(v, rough.value, 4096).forEach(function (s) {
                all += s.weight;
                if (s.l[0] <= 0 || Math.atan2(s.l[2], s.l[0]) >= H) arrives += s.weight;
            });
            const truth = arrives / all;
            const share = getShare(visibility, lean, [-1, 0], reflected, NoV, rough.value);

            // The lobe in the picture's plane: the light a direction adds, D G cos / (4 n.l n.v) without the constants.
            const a = rough.value * rough.value;
            const lobe = [];
            for (let k = 1; k < 360; k++) {
                const angle = k * Math.PI / 360;
                const l = [Math.cos(angle), Math.sin(angle)];
                const h = [l[0] + v[0], l[1] + v[2]];
                const nh = h[1] / Math.max(Math.hypot(h[0], h[1]), 1e-6);
                const d = nh * nh * (a * a - 1) + 1;
                const vis = l[1] / (NoV * Math.sqrt(a * a + (1 - a * a) * l[1] * l[1]) + l[1] * Math.sqrt(a * a + (1 - a * a) * NoV * NoV));
                lobe.push({ angle: angle, value: vis / (d * d) });
            }
            const top = lobe.reduce(function (m, p) { return Math.max(m, p.value); }, 0);
            const points = function (keep) { return lobe.filter(keep).map(function (p) { return at(p.angle, 175 * p.value / top); }); };
            lab.set(openLobe, { d: path(points(function (p) { return p.angle >= H; })) });
            lab.set(hiddenLobe, { d: path(points(function (p) { return p.angle <= H; })) });

            const height = Math.min(130 * Math.tan(H), Y - 20);
            lab.set(block, { y: Y - height, height: height });
            const q = at(H, R);
            lab.set(hidden, { d: `M${X},${Y}L${X + R},${Y}A${R},${R} 0 0 0 ${q[0].toFixed(1)},${q[1].toFixed(1)}z` });
            lab.set(edge, { x2: q[0], y2: q[1] });
            const m = at(E, 205);
            lab.set(mirror, { x2: m[0], y2: m[1] });
            const e = at(Math.PI - E, 205);
            lab.set(toEye, { x2: e[0], y2: e[1] });
            const t = at(Math.PI - E, 250);
            lab.set(eyeText, { x: Math.min(Math.max(t[0], 90), 670), y: Math.max(Math.min(t[1] + 4, Y - 8), 16) });

            const percent = function (x) { return `${(100 * x).toFixed(0)} %`; };
            truthOut.set(percent(truth));
            shareOut.set(percent(share), Math.abs(share - truth) < 0.1 ? "ok" : "bad");
            aoOut.set(percent(visibility), Math.abs(visibility - truth) < 0.1 ? "ok" : "bad");
            if (Math.abs(visibility - truth) < 0.05) note.set("Here both answers are right. A rough surface, or a low wall, does not care much where the wall stands.", "ok");
            else if (visibility > truth) note.set("The reflection looks at the wall, and ambient occlusion alone lets most of the sky through it.", "bad");
            else note.set("The wall is behind the reflection's back. Ambient occlusion alone darkens it for nothing.", "bad");
            taskOff.reach(aim.value >= 110 && wall.value >= 30);
            taskHidden.reach(truth < 0.05 && visibility > 0.9);
            taskRough.reach(aim.value <= 40 && wall.value >= 30 && Math.abs(visibility - truth) < 0.05);
        });
    });

    // A box on a shiny floor under a sky, traced. Every pixel of the floor knows how open it is and where the open part
    // lies (from rays), as the occlusion passes of a renderer do, and shades its reflection in one of four ways.
    RasmLab.register("shiny-floor", function (lab) {
        const W = 152;
        const H = 84;
        const ZOOM = 5;
        const ctx = lab.canvas(W * ZOOM, H * ZOOM, "A dark box on a shiny floor under a sky, with the box's reflection in the floor.");
        const way = lab.choice({ label: "The reflection", options: [{ value: "none", label: "no occlusion" }, { value: "ao", label: "ambient occlusion" }, { value: "share", label: "this page" }, { value: "traced", label: "traced" }], value: "none" });
        const rough = lab.slider({ label: "Roughness", min: 0.05, max: 0.9, step: 0.05, value: 0.2, format: function (v) { return v.toFixed(2); } });
        const errorOut = lab.readout("mean error against the traced floor");
        const aoOut = lab.readout("the same with ambient occlusion");
        const shareOut = lab.readout("the same with this page's rule");
        const note = lab.note();
        const taskSee = lab.task("Look at the traced floor, then at the three others. Which one makes the box stand on the floor?");
        const taskRough = lab.task("Raise the roughness until ambient occlusion alone is less than 2 % wrong. What does the reflection look like by then?");

        const EYE = [2.3, 1.25, 3.1];
        const BOX = [[-0.7, 0, -0.45], [0.7, 1.05, 0.45]];
        function normalize(a) { const l = Math.hypot(a[0], a[1], a[2]); return [a[0] / l, a[1] / l, a[2] / l]; }
        function cross(a, b) { return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]; }
        function hitBox(o, d) {             // the distance, or 0
            let enter = -Infinity;
            let leave = Infinity;
            for (let k = 0; k < 3; k++) {
                const inverse = 1 / (Math.abs(d[k]) < 1e-9 ? 1e-9 : d[k]);
                const t0 = (BOX[0][k] - o[k]) * inverse;
                const t1 = (BOX[1][k] - o[k]) * inverse;
                enter = Math.max(enter, Math.min(t0, t1));
                leave = Math.min(leave, Math.max(t0, t1));
            }
            return enter < leave && leave > 1e-4 ? Math.max(enter, 1e-4) : 0;
        }
        function sky(d) {                   // bright at the horizon, blue above
            const t = Math.sqrt(Math.max(d[1], 0));
            return [1.0 - 0.72 * t, 0.94 - 0.52 * t, 0.86 - 0.16 * t];
        }
        const BOX_LIGHT = [0.20, 0.19, 0.19];

        const forward = normalize([0.1 - EYE[0], 0.3 - EYE[1], -EYE[2]]);
        const right = normalize(cross(forward, [0, 1, 0]));
        const up = cross(right, forward);
        const around = [];                  // cosine-weighted directions, up is +y
        for (let i = 0; i < 256; i++) {
            const r = Math.sqrt((i + 0.5) / 256);
            const phi = 2 * Math.PI * ((i * 0.6180339887) % 1);
            around.push([r * Math.cos(phi), Math.sqrt(1 - r * r), r * Math.sin(phi)]);
        }
        function trace(x, y) {              // the view ray of a point of the picture, in pixels of the floor's image
            const u = (x - W / 2) / H * 0.95;
            const w = (H / 2 - y) / H * 0.95;
            const d = normalize([0, 1, 2].map(function (k) { return forward[k] + right[k] * u + up[k] * w; }));
            const floor = d[1] < -1e-4 ? -EYE[1] / d[1] : Infinity;
            const box = hitBox(EYE, d);
            return { d: d, floor: floor, box: box > 0 && box < floor ? box : 0 };
        }
        // The box and the sky, sharp: they do not change. The floor shows through the rest.
        const front = document.createElement("canvas");
        front.width = W * ZOOM;
        front.height = H * ZOOM;
        const frontImage = front.getContext("2d").createImageData(W * ZOOM, H * ZOOM);
        for (let y = 0; y < H * ZOOM; y++) {
            for (let x = 0; x < W * ZOOM; x++) {
                const ray = trace((x + 0.5) / ZOOM, (y + 0.5) / ZOOM);
                if (!ray.box && ray.floor <= 14) continue;
                let color = sky(ray.d);
                if (ray.box) {
                    const p = [0, 1, 2].map(function (k) { return EYE[k] + ray.d[k] * ray.box; });
                    const light = Math.abs(p[1] - BOX[1][1]) < 1e-3 ? 1.9 : (Math.abs(p[2] - BOX[1][2]) < 1e-3 ? 1.0 : 1.35);
                    color = BOX_LIGHT.map(function (c) { return c * light; });
                }
                const i = (y * W * ZOOM + x) * 4;
                for (let k = 0; k < 3; k++) frontImage.data[i + k] = 255 * Math.pow(clamp01(color[k]), 1 / 2.2);
                frontImage.data[i + 3] = 255;
            }
        }
        front.getContext("2d").putImageData(frontImage, 0, 0);

        const pixels = [];
        for (let y = 0; y < H; y++) {
            for (let x = 0; x < W; x++) {
                const ray = trace(x + 0.5, y + 0.5);
                const d = ray.d;
                const floor = ray.floor;
                if (floor > 20) pixels.push({ color: sky(d) });
                else {
                    const p = [EYE[0] + d[0] * floor, 0, EYE[2] + d[2] * floor];
                    let open = 0;
                    const mean = [0, 0, 0];
                    around.forEach(function (l) {
                        if (hitBox(p, l) > 0) return;
                        open++;
                        for (let k = 0; k < 3; k++) mean[k] += l[k];
                    });
                    const length = Math.hypot(mean[0], mean[1], mean[2]) || 1;
                    const lean = Math.hypot(mean[0], mean[2]) / length;
                    const flat = Math.hypot(mean[0], mean[2]) || 1;
                    pixels.push({ point: p, hidden: ray.box > 0 || floor > 14, v: [-d[0], -d[2], -d[1]], visibility: open / 256, lean: open < 256 ? lean : 0, leanTo: [mean[0] / flat, mean[2] / flat] });
                }
            }
        }

        // The four answers for every floor pixel, for one roughness. In the lobe's space the normal is z.
        function shade(roughness) {
            pixels.forEach(function (pixel) {
                if (!pixel.point) return;
                const traced = [0, 0, 0];
                const plain = [0, 0, 0];
                let all = 0;
                sampleLobe(pixel.v, roughness, 32).forEach(function (s) {
                    const l = [s.l[0], s.l[2], s.l[1]];
                    const color = sky(l);
                    const seen = hitBox(pixel.point, l) > 0 ? BOX_LIGHT : color;
                    for (let k = 0; k < 3; k++) { traced[k] += seen[k] * s.weight; plain[k] += color[k] * s.weight; }
                    all += s.weight;
                });
                const NoV = pixel.v[2];
                const share = getShare(pixel.visibility, pixel.lean, pixel.leanTo, [-pixel.v[0], -pixel.v[1]], NoV, roughness);
                // A dark, varnished floor: a little diffuse light, and a reflection that grows at low angles.
                const mirror = 0.2 + 0.8 * Math.pow(1 - NoV, 5);
                const finish = function (light) { return light.map(function (c) { return 0.16 * pixel.visibility + mirror * c; }); };
                pixel.none = finish(plain.map(function (c) { return c / all; }));
                pixel.ao = finish(plain.map(function (c) { return c / all * pixel.visibility; }));
                pixel.share = finish(plain.map(function (c, k) { return BOX_LIGHT[k] * (1 - share) + c / all * share; }));
                pixel.traced = finish(traced.map(function (c) { return c / all; }));
            });
        }
        function getError(name) {
            let sum = 0;
            let count = 0;
            pixels.forEach(function (pixel) {
                if (!pixel.point || pixel.hidden || pixel.visibility > 0.999 && Math.abs(pixel.traced[1] - pixel.none[1]) < 1e-3) return;    // open floor is right in every way
                sum += Math.abs(pixel[name][1] - pixel.traced[1]) / pixel.traced[1];
                count++;
            });
            return sum / Math.max(count, 1);
        }

        const small = document.createElement("canvas");
        small.width = W;
        small.height = H;
        const target = small.getContext("2d");
        const image = target.createImageData(W, H);
        const seen = {};
        let shaded = -1;
        lab.draw(function () {
            if (shaded !== rough.value) { shade(rough.value); shaded = rough.value; }
            pixels.forEach(function (pixel, i) {
                const color = pixel.point ? pixel[way.value] : pixel.color;
                for (let k = 0; k < 3; k++) image.data[i * 4 + k] = 255 * Math.pow(clamp01(color[k]), 1 / 2.2);
                image.data[i * 4 + 3] = 255;
            });
            target.putImageData(image, 0, 0);
            ctx.drawImage(small, 0, 0, W * ZOOM, H * ZOOM);
            ctx.drawImage(front, 0, 0);

            const error = { none: getError("none"), ao: getError("ao"), share: getError("share"), traced: 0 };
            const percent = function (x) { return `${(100 * x).toFixed(1)} %`; };
            errorOut.set(percent(error[way.value]), error[way.value] < 0.04 ? "ok" : "bad");
            aoOut.set(percent(error.ao));
            shareOut.set(percent(error.share));
            if (way.value === "none") note.set("The floor reflects the sky through the box. The box seems to float.", "bad");
            else if (way.value === "ao") note.set("The floor is darker all around the box, also where its reflection should not be, and there is no reflection to see.", "bad");
            else if (way.value === "share") note.set("The dark lies where the reflection lies. It has no exact shape: a share is one number, not a picture.", "ok");
            else note.set("This is the answer: 32 rays for each pixel of the floor.", "ok");
            seen[way.value] = true;
            taskSee.reach(seen.none && seen.ao && seen.share && seen.traced);
            taskRough.reach(error.ao < 0.02);
        });
    });
})();
