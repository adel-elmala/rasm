// Labs of docs/guides/auto-exposure.html. Both compute the rule of src/renderer/autoExposure.cpp: 64 x 36 tiles of mean
// log2 luminance, the darkest and brightest tenth left out, 0.18 as the goal, limits, and a step in stops per frame.
(function () {
    const MIDDLE_GRAY = 0.18;
    const MIN_LUMINANCE = 1e-4;

    // AgX for a gray, as in docs/assets/labs/tone-mapping.js: the matrices leave a gray as it is.
    function toScreen(x) {
        const ev = Math.max(-12.47393, Math.min(4.026069, Math.log2(Math.max(x, 1e-10))));
        const t = (ev + 12.47393) / 16.5;
        const t2 = t * t;
        const t4 = t2 * t2;
        const curve = 15.5 * t4 * t2 - 40.14 * t4 * t + 31.96 * t4 - 6.868 * t2 * t + 0.4298 * t2 + 0.1191 * t - 0.00232;
        const linear = Math.pow(Math.max(0, Math.min(1, curve)), 2.2);
        return 255 * (linear <= 0.0031308 ? 12.92 * linear : 1.055 * Math.pow(linear, 1 / 2.4) - 0.055);
    }
    function formatStops(stops) { return `${stops > 0 ? "+" : ""}${stops.toFixed(1)} stops`; }

    // Four places, each a picture of luminances, metered in three ways.
    RasmLab.register("light-meter", function (lab) {
        const COLUMNS = 64;
        const ROWS = 36;
        const ZOOM = 11;
        const ctx = lab.canvas(COLUMNS * ZOOM, ROWS * ZOOM, "The chosen place as the screen shows it, in gray.");
        const plot = lab.svg(380, 214, "How many of the tiles have which brightness, in stops, with the tiles that are left out and the mean.");
        function noise(x, y) { const s = Math.sin(x * 127.1 + y * 311.7) * 43758.5453; return s - Math.floor(s); }
        // x and y from 0 to 1. subject: the thing the picture is about.
        const PLACES = {
            room: { label: "room with a window", subject: "the wall", value: 0.05, light: function (x, y) {
                if (x > 0.62 && x < 0.84 && y > 0.17 && y < 0.53) return Math.abs(x - 0.73) < 0.008 || Math.abs(y - 0.35) < 0.014 ? 0.02 : 6;
                if (y > 0.8) return 0.03;
                if (x > 0.1 && x < 0.42 && y > 0.55) return y < 0.6 ? 0.09 : 0.012;
                return 0.05;
            } },
            night: { label: "street at night", subject: "the road", value: 0.03, light: function (x, y) {
                for (const lamp of [0.2, 0.5, 0.8]) {
                    if (Math.hypot((x - lamp) * 1.78, y - 0.3) < 0.03) return 60;
                    if (Math.abs(x - lamp) < 0.006 && y > 0.3 && y < 0.75) return 0.004;
                }
                if (y > 0.72) return 0.03;
                if (y > 0.25 + 0.25 * noise(Math.floor(x * 9), 1)) return noise(Math.floor(x * 32), Math.floor(y * 18)) > 0.94 ? 0.5 : 0.004;
                return 0.001;
            } },
            snow: { label: "snow in the sun", subject: "the snow", value: 3, light: function (x, y) {
                if (x > 0.66 && x < 0.84 && y > 0.42 && y < 0.72) return y < 0.5 ? 2.5 : 0.25;
                return y < 0.42 + 0.05 * Math.sin(x * 9) ? 1.4 : 3;
            } },
            statue: { label: "statue in the dark", subject: "the statue", value: 0.3, light: function (x, y) {
                const head = Math.hypot((x - 0.5) * 1.78, y - 0.25) < 0.11;
                const body = y > 0.34 && Math.abs(x - 0.5) < 0.05 + 0.1 * (y - 0.34);
                return head || body ? 0.3 : 0;
            } },
        };
        const place = lab.choice({ label: "Place", value: "room", options: Object.keys(PLACES).map(function (k) { return { value: k, label: PLACES[k].label }; }) });
        const way = lab.choice({ label: "Measure", value: "mean", options: [{ value: "mean", label: "mean" }, { value: "log", label: "log mean" }, { value: "trimmed", label: "log mean without extremes" }] });
        const limit = lab.slider({ label: "At most brighter by", min: 0, max: 8, step: 1, value: 8, format: function (v) { return `${v} stops`; } });
        const own = lab.slider({ label: "The camera's own exposure", min: -2, max: 4, step: 0.5, value: 0, format: formatStops });
        const meanOut = lab.readout("brightness the meter finds");
        const factorOut = lab.readout("factor it takes");
        const subjectOut = lab.readout("the subject on screen, 0 to 255");
        const note = lab.note();
        const taskRoom = lab.task("In the room, find a way to measure that shows the wall well (90 to 170).");
        const taskSnow = lab.task("Make the snow look white (over 210). Can a better way to measure do it?");
        const taskStatue = lab.task("Show the statue with its own gray (90 to 190), and leave the dark around it dark.");

        const tiles = {};
        Object.keys(PLACES).forEach(function (k) {
            tiles[k] = [];
            for (let y = 0; y < ROWS; y++) for (let x = 0; x < COLUMNS; x++) tiles[k].push(PLACES[k].light((x + 0.5) / COLUMNS, (y + 0.5) / ROWS));
        });
        const small = document.createElement("canvas");
        small.width = COLUMNS * 4;
        small.height = ROWS * 4;
        const target = small.getContext("2d");
        const image = target.createImageData(small.width, small.height);

        lab.draw(function () {
            const chosen = PLACES[place.value];
            const values = tiles[place.value].map(function (l) { return Math.log2(Math.max(l, MIN_LUMINANCE)); }).sort(function (a, b) { return a - b; });
            const ignored = way.value === "trimmed" ? Math.floor(values.length * 0.1) : 0;
            const kept = values.slice(ignored, values.length - ignored);
            const sum = kept.reduce(function (s, v) { return s + (way.value === "mean" ? Math.pow(2, v) : v); }, 0) / kept.length;
            const mean = way.value === "mean" ? sum : Math.pow(2, sum);
            const metered = Math.max(0.125, Math.min(Math.pow(2, limit.value), MIDDLE_GRAY / mean));
            const factor = metered * Math.pow(2, own.value);

            for (let y = 0; y < small.height; y++) {
                for (let x = 0; x < small.width; x++) {
                    const c = toScreen(chosen.light((x + 0.5) / small.width, (y + 0.5) / small.height) * factor);
                    const i = (y * small.width + x) * 4;
                    image.data[i] = image.data[i + 1] = image.data[i + 2] = c;
                    image.data[i + 3] = 255;
                }
            }
            target.putImageData(image, 0, 0);
            ctx.drawImage(small, 0, 0, COLUMNS * ZOOM, ROWS * ZOOM);

            // The histogram: one bar per half stop.
            lab.clear(plot);
            const X = function (stops) { return 20 + (stops + 14) * 15.5; };
            const bins = new Array(44).fill(0);
            const left = new Array(44).fill(0);
            values.forEach(function (v, k) {
                const bin = Math.max(0, Math.min(43, Math.floor((v + 14) * 2)));
                bins[bin]++;
                if (k < ignored || k >= values.length - ignored) left[bin]++;
            });
            const most = Math.sqrt(Math.max.apply(null, bins));
            bins.forEach(function (n, k) {
                if (n === 0) return;
                const h = 140 * Math.sqrt(n) / most;
                const share = h * left[k] / n;
                lab.el(plot, "rect", { x: X(k / 2 - 14) + 0.5, y: 170 - h, width: 6.6, height: h, class: "gpu" });
                if (share > 0) lab.el(plot, "rect", { x: X(k / 2 - 14) + 0.5, y: 170 - h, width: 6.6, height: share, class: "bad" });
            });
            lab.el(plot, "line", { x1: 14, y1: 170, x2: 368, y2: 170, class: "arrow" });
            [-12, -8, -4, 0, 4].forEach(function (s) {
                lab.el(plot, "text", { x: X(s), y: 186, class: "mid small" }).textContent = s === 0 ? "1" : (s > 0 ? String(Math.pow(2, s)) : `1/${Math.pow(2, -s)}`);
            });
            const at = X(Math.log2(mean));
            lab.el(plot, "line", { x1: at, y1: 12, x2: at, y2: 170, class: "arrow hot thick" });
            lab.el(plot, "text", { x: at + 6, y: 20, class: "small t-hot" }).textContent = "found";
            lab.el(plot, "text", { x: 190, y: 206, class: "mid small" }).textContent = "brightness of the tiles" + (ignored ? " · red: left out" : "");

            const shown = toScreen(chosen.value * factor);
            const good = shown >= 90 && shown <= 170;
            meanOut.set(mean.toPrecision(2));
            factorOut.set(`× ${metered.toPrecision(2)}  (${formatStops(Math.log2(metered))})`);
            subjectOut.set(`${Math.round(shown)}`, good || (place.value === "snow" && shown > 170) ? "ok" : "bad");
            if (place.value === "room") note.set(own.value !== 0 ? "Set the camera's own exposure back to 0: the meter should find the room by itself." : way.value === "mean" ? "The bright window pulls the mean up, and the room goes dark." : good ? "The window is a small part of the image, but far brighter than the rest. In stops it counts no more than its area." : "The limit holds the factor back, and the room stays dark.", own.value === 0 && good ? "ok" : "bad");
            else if (place.value === "night") note.set(shown > 100 ? "The road looks like a cloudy day. A meter does not know that it is night: the limit does." : "It still looks like night.", shown > 100 ? "bad" : "ok");
            else if (place.value === "snow") note.set(shown > 210 ? "White snow: you told the camera something it cannot measure." : "Gray snow. A meter thinks that every place is middle gray.", shown > 210 ? "ok" : "bad");
            else note.set(shown > 190 ? "Most of the image is black, so the meter asks for all the light it can get." : "The statue is as bright as it should be.", shown > 190 ? "bad" : "ok");
            taskRoom.reach(place.value === "room" && own.value === 0 && good);
            taskSnow.reach(place.value === "snow" && shown > 210);
            taskStatue.reach(place.value === "statue" && shown >= 90 && shown <= 190);
        });
    });

    // A drive through a tunnel: the factor the meter asks for, and the exposure that follows it, frame by frame.
    RasmLab.register("tunnel", function (lab) {
        const svg = lab.svg(760, 330, "Twelve seconds of a drive through a tunnel: the exposure the meter asks for and the one the camera has, and under it how a gray wall looks at each moment.");
        const brighten = lab.slider({ label: "Brighten in", min: 0, max: 3, step: 0.1, value: 1, format: function (v) { return `${v.toFixed(1)} s`; } });
        const darken = lab.slider({ label: "Darken in", min: 0, max: 3, step: 0.1, value: 0.3, format: function (v) { return `${v.toFixed(1)} s`; } });
        const rate = lab.choice({ label: "Frames per second", value: 60, options: [{ value: 30, label: "30" }, { value: 60, label: "60" }, { value: 144, label: "144" }] });
        const wrong = lab.toggle({ label: "the same share every frame (wrong)", value: false });
        const inOut = lab.readout("until the eye sees in the tunnel");
        const outOut = lab.readout("until it sees outside again");
        const note = lab.note();
        const taskEye = lab.task("Be more like an eye: at least 3 s to see in the tunnel, less than half a second to see outside again.");
        const taskRate = lab.task("Turn the wrong rule on and try 30 and 144 frames per second. What happens to the two times?");

        const SECONDS = 12;
        const IN = 2;
        const OUT = 8;
        const SUN = 0.72;       // the wall's luminance outside, and in the tunnel: 4 stops darker
        const DARK = 0.045;
        const X = function (t) { return 60 + t * 56; };
        const Y = function (stops) { return 130 - stops * 42; };
        const seen = {};
        // The exposure of each frame. The wrong rule takes the share that is right at 60 frames per second.
        function run(fps) {
            let exposure = MIDDLE_GRAY / SUN;
            const frames = [];
            for (let f = 0; f <= SECONDS * fps; f++) {
                const t = f / fps;
                const light = t >= IN && t < OUT ? DARK : SUN;
                const goal = MIDDLE_GRAY / light;
                const time = goal > exposure ? brighten.value : darken.value;
                const step = wrong.value ? 1 / 60 : 1 / fps;
                const share = time > 0 ? 1 - Math.exp(-step / time) : 1;
                exposure *= Math.pow(2, Math.log2(goal / exposure) * share);
                frames.push({ t: t, light: light, goal: goal, exposure: exposure });
            }
            return frames;
        }
        // From a moment on, how long until the exposure is within half a stop of the goal.
        function wait(frames, from) {
            const found = frames.find(function (f) { return f.t >= from && Math.abs(Math.log2(f.exposure / f.goal)) < 0.5; });
            return found ? found.t - from : Infinity;
        }
        lab.draw(function () {
            const frames = run(rate.value);
            lab.clear(svg);
            lab.el(svg, "rect", { x: X(IN), y: 22, width: X(OUT) - X(IN), height: 216, class: "shade o-50" });
            lab.el(svg, "text", { x: (X(IN) + X(OUT)) / 2, y: 16, class: "mid small" }).textContent = "in the tunnel";
            [-2, -1, 0, 1, 2].forEach(function (s) {
                lab.el(svg, "line", { x1: 60, y1: Y(s), x2: 732, y2: Y(s), class: "grid" });
                lab.el(svg, "text", { x: 52, y: Y(s) + 4, class: "end small" }).textContent = s > 0 ? `+${s}` : String(s);
            });
            lab.el(svg, "path", { d: `M${X(0)},${Y(-2)}H${X(IN)}V${Y(2)}H${X(OUT)}V${Y(-2)}H${X(SECONDS)}`, class: "arrow dashed" });
            lab.el(svg, "path", { d: "M" + frames.map(function (f) { return `${X(f.t).toFixed(1)},${Y(Math.log2(f.exposure)).toFixed(1)}`; }).join("L"), class: "arrow hot thick" });
            lab.el(svg, "text", { x: 64, y: 36, class: "small" }).textContent = "exposure, in stops";
            lab.el(svg, "text", { x: 560, y: 36, class: "small" }).textContent = "dashed: what the meter asks for";
            // The wall, one strip for each 1/12 s.
            for (let k = 0; k < SECONDS * 12; k++) {
                const f = frames[Math.min(frames.length - 1, Math.round((k + 0.5) / 12 * rate.value))];
                const c = Math.round(toScreen(f.light * f.exposure));
                lab.el(svg, "rect", { x: X(k / 12), y: 252, width: 56 / 12 + 0.6, height: 40, fill: `rgb(${c},${c},${c})` });
            }
            [0, 2, 4, 6, 8, 10, 12].forEach(function (t) { lab.el(svg, "text", { x: X(t), y: 308, class: "mid small" }).textContent = `${t} s`; });
            lab.el(svg, "text", { x: 60, y: 325, class: "small" }).textContent = "how a gray wall looks at each moment";

            const into = wait(frames, IN);
            const back = wait(frames, OUT);
            const format = function (s) { return s === Infinity || s > 6 ? "never" : `${s.toFixed(1)} s`; };
            inOut.set(format(into));
            outOut.set(format(back));
            if (wrong.value) {
                seen[rate.value] = true;
                note.set(rate.value === 60 ? "At 60 frames per second this rule is right, so nobody notices the mistake on their own machine." : "More frames, faster eyes: the game looks different on each computer.", "bad");
            } else note.set("The share depends on the time of a frame, so every frame rate gives the same curve.", "ok");
            taskEye.reach(!wrong.value && into >= 3 && into < 6 && back < 0.5);
            taskRate.reach(seen[30] && seen[144]);
        });
    });
})();
