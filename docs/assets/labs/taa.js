// Labs of docs/guides/taa.html.

// One pixel cut by an edge. Each frame the image is moved by RASM's getTaaJitter (Halton base 2 and 3 over 8 frames),
// so the pixel's center reads another point of the scene, inside or outside the edge; the history blends each frame in
// with weight alpha. The plot shows the pixel's value frame by frame against the share of the pixel the edge covers.
// 0 and 1 are the colors the blend works on, after taa.slang's compress. The clip to the neighbors is left out.
RasmLab.register("taa-converge", function (lab) {
    const svg = lab.svg(760, 260, "Left, one pixel with a slanted edge and this frame's jittered sample point. Right, a plot of the pixel's value over 48 frames: the history converges toward the share of the pixel the edge covers.");
    const edge = lab.slider({ label: "Edge position", min: -0.5, max: 0.5, step: 0.05, value: 0.15, format: function (v) { return v.toFixed(2); } });
    const alpha = lab.slider({ label: "This frame's weight", min: 0.05, max: 1, step: 0.05, value: 0.1, format: function (v) { return v.toFixed(2); } });
    const coverOut = lab.readout("true coverage");
    const valueOut = lab.readout("value after 48 frames");
    const swingOut = lab.readout("flicker (highest minus lowest, last 8 frames)");
    const note = lab.note();
    const flickerTask = lab.task("Make the pixel flicker by 0.5 or more.");
    const calmTask = lab.task("With the edge between the 8 points, bring the flicker below 0.06.");
    const missTask = lab.task("Find an edge that covers a part of the pixel, but that all 8 points miss.");

    const FRAMES = 48;
    function halton(index, base) {
        let result = 0;
        let fraction = 1;
        while (index > 0) {
            fraction /= base;
            result += fraction * (index % base);
            index = Math.floor(index / base);
        }
        return result;
    }
    // The point of the pixel that frame samples, from its center, x right and y down. The offset (Halton minus 0.5, y
    // up) moves the image, so the point moves the other way.
    function samplePoint(frame) {
        const index = frame % 8 + 1;
        return [-(halton(index, 2) - 0.5), halton(index, 3) - 0.5];
    }
    // The edge is the line x + 0.5 y = e: inside where x + 0.5 y < e.
    function inside(p, e) {
        return p[0] + 0.5 * p[1] < e;
    }
    function coverage(e) {
        let count = 0;
        const n = 64;
        for (let i = 0; i < n; i++)
            for (let j = 0; j < n; j++)
                if (inside([(i + 0.5) / n - 0.5, (j + 0.5) / n - 0.5], e)) count++;
        return count / (n * n);
    }

    const P = { x: 40, y: 40, s: 180 };
    lab.el(svg, "text", { x: P.x, y: 26, class: "title", text: "one pixel, 8 sample points" });
    lab.el(svg, "rect", { x: P.x, y: P.y, width: P.s, height: P.s, class: "paper" });
    const area = lab.el(svg, "polygon", { class: "solid o-50" });
    const dots = [];
    for (let i = 0; i < 8; i++) dots.push(lab.el(svg, "circle", { r: 5 }));

    const G = { x: 300, y: 40, w: 440, h: 180 };
    lab.el(svg, "rect", { x: G.x, y: G.y, width: G.w, height: G.h, class: "zone" });
    lab.el(svg, "text", { x: G.x, y: 26, class: "title", text: "the pixel's value, frame by frame" });
    const truth = lab.el(svg, "line", { class: "arrow ok dashed" });
    const raw = lab.el(svg, "path", { class: "arrow mem" });
    const smooth = lab.el(svg, "path", { class: "arrow gpu thick" });
    lab.el(svg, "text", { x: G.x, y: G.y + G.h + 18, class: "small", text: "frame 0" });
    lab.el(svg, "text", { x: G.x + G.w, y: G.y + G.h + 18, class: "end small", text: `frame ${FRAMES - 1}` });
    lab.el(svg, "text", { x: G.x - 6, y: G.y + 4, class: "end small", text: "1" });
    lab.el(svg, "text", { x: G.x - 6, y: G.y + G.h + 4, class: "end small", text: "0" });

    function gy(v) { return G.y + G.h * (1 - v); }
    function gx(f) { return G.x + G.w * f / (FRAMES - 1); }

    lab.draw(function () {
        const e = edge.value;
        // The polygon of the covered part, clipped to the pixel square: x < e - 0.5 y.
        const pts = [];
        for (let t = 0; t <= 20; t++) {
            const y = -0.5 + t / 20;
            pts.push([Math.max(-0.5, Math.min(0.5, e - 0.5 * y)), y]);
        }
        const poly = [[-0.5, -0.5]].concat(pts).concat([[-0.5, 0.5]]);
        lab.set(area, { points: poly.map(function (p) { return `${P.x + (p[0] + 0.5) * P.s},${P.y + (p[1] + 0.5) * P.s}`; }).join(" ") });
        let hits = 0;
        for (let i = 0; i < 8; i++) {
            const j = samplePoint(i);
            if (inside(j, e)) hits++;
            lab.set(dots[i], { cx: P.x + (j[0] + 0.5) * P.s, cy: P.y + (j[1] + 0.5) * P.s, class: inside(j, e) ? "ok" : "bad" });
        }
        const cover = coverage(e);
        let history = 0;
        let rawPath = "";
        let smoothPath = "";
        let low = 1;
        let high = 0;
        for (let f = 0; f < FRAMES; f++) {
            const sample = inside(samplePoint(f), e) ? 1 : 0;
            history = f === 0 ? sample : history + (sample - history) * alpha.value;
            if (f >= FRAMES - 8) {
                low = Math.min(low, history);
                high = Math.max(high, history);
            }
            rawPath += `${f === 0 ? "M" : "L"}${gx(f).toFixed(1)},${gy(sample).toFixed(1)}`;
            smoothPath += `${f === 0 ? "M" : "L"}${gx(f).toFixed(1)},${gy(history).toFixed(1)}`;
        }
        lab.set(truth, { x1: G.x, x2: G.x + G.w, y1: gy(cover), y2: gy(cover) });
        lab.set(raw, { d: rawPath });
        lab.set(smooth, { d: smoothPath });
        coverOut.set(cover.toFixed(2));
        const off = Math.abs(history - cover);
        valueOut.set(history.toFixed(2), off < 0.1 ? "ok" : "bad");
        const swing = high - low;
        swingOut.set(swing.toFixed(2), swing < 0.15 ? "ok" : "bad");
        flickerTask.reach(swing >= 0.5);
        calmTask.reach(hits > 0 && hits < 8 && swing < 0.06);
        missTask.reach(hits === 0 && cover > 0);
        if (hits === 0)
            note.set(`The edge covers ${Math.round(cover * 100)} % of the pixel, but none of the 8 points is inside. TAA cannot see it, whatever the weight.`, "bad");
        else if (alpha.value >= 0.95)
            note.set("Weight 1 keeps only this frame: the pixel jumps between 0 and 1. This is the jitter without a history.", "bad");
        else if (swing >= 0.15)
            note.set(`${hits} of 8 points are inside. The weight is large, so each new frame pulls the pixel: it flickers by ${swing.toFixed(2)}.`, "bad");
        else
            note.set(`${hits} of 8 points are inside, so the value settles near ${(hits / 8).toFixed(3)}. The edge covers ${cover.toFixed(2)} of the pixel.`, off < 0.1 ? "ok" : "bad");
    });
});

// A row of pixels: a bright object moves right over a dark, still background. The rule is taaMain's (taa.slang) for
// gray colors: compress, mean and standard deviation of the neighbors, the nearest surface's motion, clip, weight by
// speed, decompress. The rows above and below are the same, so 3 pixels give the mean and deviation of the 3 x 3. Whole
// pixels of motion read whole texels, where the Catmull-Rom filter returns the texel itself.
RasmLab.register("taa-clip", function (lab) {
    const svg = lab.svg(760, 190, "A row of 40 pixels. A bright object moves right over a dark background. Top row: this frame. Bottom row: TAA's output, with a ghost trail behind the object when the history is not clipped.");
    const speed = lab.slider({ label: "Object speed (pixels per frame)", min: 0, max: 6, step: 1, value: 2, format: function (v) { return `${v}`; } });
    const clip = lab.toggle({ label: "Clip the history to the neighbors' colors", value: false });
    const trailOut = lab.readout("ghost pixels in view");
    const brightOut = lab.readout("brightest ghost (background 0.10, object 1.00)");
    const weightOut = lab.readout("this frame's weight on the object");
    const note = lab.note();
    const cutTask = lab.task("Remove the trail of an object that moves 2 pixels a frame or more.");
    const slowTask = lab.task("Without clipping, find a moving object that leaves no trail.");
    const longTask = lab.task("Without clipping, get 20 ghost pixels or more.");

    const N = 40;           // the pixels in view
    const LEFT = 180;       // pixels left of them, where the object comes from
    const W = 17;
    const X = 40;
    const OBJECT = 6;
    const END = 30;         // where the object is in the last frame
    const FRAMES = 30;
    const BACKGROUND = 0.1;
    const BRIGHT = 1.0;
    const WEIGHT_STILL = 0.1;
    const WEIGHT_MOVING = 0.3;
    const MOVING_PIXELS = 8;
    lab.el(svg, "text", { x: X, y: 18, class: "small", text: "this frame" });
    lab.el(svg, "text", { x: X, y: 106, class: "small", text: "TAA output after 30 frames" });
    // A frame around each row, or the bright object would not show on a light page.
    lab.el(svg, "rect", { x: X - 4, y: 28, width: N * W + 7, height: 58, class: "solid" });
    lab.el(svg, "rect", { x: X - 4, y: 114, width: N * W + 7, height: 58, class: "solid" });
    lab.el(svg, "text", { x: X + (END + OBJECT / 2) * W, y: 18, class: "mid small", text: "the object, moving right" });
    const top = [];
    const bottom = [];
    for (let i = 0; i < N; i++) {
        top.push(lab.el(svg, "rect", { x: X + i * W, y: 32, width: W - 1, height: 50 }));
        bottom.push(lab.el(svg, "rect", { x: X + i * W, y: 118, width: W - 1, height: 50 }));
    }
    function gray(v) {
        const b = Math.round(255 * Math.pow(Math.max(0, Math.min(1, v)), 1 / 2.2));
        return `rgb(${b}, ${b}, ${b})`;
    }
    function compress(c) { return c / (1 + c); }
    function decompress(c) { return c / Math.max(1 - c, 1e-4); }

    lab.draw(function () {
        const count = LEFT + N;
        const weight = WEIGHT_STILL + (WEIGHT_MOVING - WEIGHT_STILL) * Math.min(1, speed.value / MOVING_PIXELS);
        let history = [];
        let frame = [];
        for (let f = 0; f < FRAMES; f++) {
            const start = LEFT + END - (FRAMES - 1 - f) * speed.value;
            frame = [];
            for (let i = 0; i < count; i++) frame.push(i >= start && i < start + OBJECT ? BRIGHT : BACKGROUND);
            const next = [];
            for (let i = 0; i < count; i++) {
                const around = [frame[Math.max(0, i - 1)], frame[i], frame[Math.min(count - 1, i + 1)]];
                // The object is the nearest surface: a pixel with the object around it takes the object's motion.
                const moves = around.indexOf(BRIGHT) >= 0;
                const from = moves ? i - speed.value : i;
                if (f === 0 || from < 0) {
                    next.push(frame[i]);
                    continue;
                }
                const c = around.map(compress);
                const mean = (c[0] + c[1] + c[2]) / 3;
                const sigma = Math.sqrt(Math.max((c[0] * c[0] + c[1] * c[1] + c[2] * c[2]) / 3 - mean * mean, 0));
                let h = compress(history[from]);
                if (clip.value) h = Math.max(mean - sigma, Math.min(mean + sigma, h));
                next.push(decompress(h + (compress(frame[i]) - h) * (moves ? weight : WEIGHT_STILL)));
            }
            history = next;
        }
        let ghosts = 0;
        let brightest = BACKGROUND;
        for (let i = 0; i < N; i++) {
            const now = frame[LEFT + i];
            const out = history[LEFT + i];
            lab.set(top[i], { fill: gray(now) });
            lab.set(bottom[i], { fill: gray(out) });
            if (now === BACKGROUND && out > BACKGROUND + 0.05) {
                ghosts++;
                brightest = Math.max(brightest, out);
            }
        }
        trailOut.set(`${ghosts}`, ghosts > 0 ? "bad" : "ok");
        brightOut.set(ghosts > 0 ? brightest.toFixed(2) : "none", ghosts > 0 ? "bad" : "ok");
        weightOut.set(weight.toFixed(3));
        cutTask.reach(speed.value >= 2 && ghosts === 0);
        slowTask.reach(!clip.value && speed.value > 0 && ghosts === 0);
        longTask.reach(!clip.value && ghosts >= 20);
        if (speed.value === 0)
            note.set("A still object: the history matches this frame everywhere. Nothing ghosts.", "ok");
        else if (ghosts > 0)
            note.set("The object has left these pixels, but their history still holds it and fades by only 10 % a frame. The dark gaps are pixels that were next to the object: they took its motion and read the background.", "bad");
        else if (clip.value)
            note.set("Behind the object, only background is around a pixel. The box of allowed colors is that one color, so the old light is cut at once.", "ok");
        else
            note.set("At 1 pixel a frame, the pixel the object just left is next to it. It takes the object's motion and reads the background, so there is no trail.", "ok");
    });
});
