// Labs of docs/guides/game-sound.html.

// A game whose frames take 16.7 ms, and one that takes 60. Either the game's loop fills the sound buffer at the end of each
// frame, or a thread of its own does whenever half of it is empty.
RasmLab.register("deadline", function (lab) {
    const FRAMES = [16.7, 16.7, 16.7, 60, 16.7, 16.7, 16.7];    // ms
    const LENGTH = FRAMES.reduce(function (a, b) { return a + b; }, 0);
    const LEFT = 90;
    const SCALE = 640 / LENGTH;
    const TOP = 90;
    const BOTTOM = 190;
    const STEP = 0.1;
    const svg = lab.svg(760, 230, "The game's frames in a row, one of them long. Below, how full the sound buffer is over the same time. Where it is empty there is a gap in the sound.");
    const who = lab.choice({ label: "Filled by", options: [{ value: "game", label: "the game's loop" }, { value: "thread", label: "its own thread" }], value: "game" });
    const size = lab.slider({ label: "Buffer", min: 5, max: 100, step: 5, value: 20, format: function (v) { return `${v} ms`; } });
    const late = lab.readout("how late a new sound is heard, at most");
    const silent = lab.readout("of silence");
    const note = lab.note();
    const taskGame = lab.task("Let the game's loop fill it, without a gap.");
    const taskBoth = lab.task("No gap, and a new sound is at most 20 ms late.");

    lab.el(svg, "text", { x: 20, y: 42, class: "small", text: "frames" });
    let start = 0;
    FRAMES.forEach(function (length) {
        lab.el(svg, "rect", { x: LEFT + start * SCALE, y: 22, width: length * SCALE - 3, height: 30, rx: 4, class: length > 20 ? "bad" : "cpu" });
        lab.el(svg, "text", { x: LEFT + (start + length / 2) * SCALE, y: 41, class: "mid small", text: length > 20 ? "60 ms: it loads something" : "17" });
        start += length;
    });
    lab.el(svg, "text", { x: 20, y: 136, class: "small", text: "buffer" });
    lab.el(svg, "text", { x: LEFT - 8, y: TOP + 4, class: "end small", text: "full" });
    lab.el(svg, "text", { x: LEFT - 8, y: BOTTOM + 4, class: "end small", text: "empty" });
    lab.el(svg, "path", { d: `M${LEFT},${TOP}H730M${LEFT},${BOTTOM}H730`, class: "grid" });
    const gaps = lab.el(svg, "g", {});
    const level = lab.el(svg, "path", { class: "arrow gpu thick" });
    lab.el(svg, "text", { x: 410, y: 218, class: "mid small t-faint", text: `time, ${Math.round(LENGTH)} ms` });

    lab.draw(function () {
        lab.clear(gaps);
        const buffer = size.value;
        let filled = buffer;
        let empty = 0;
        let gapStart = -1;
        let end = FRAMES[0];
        let frame = 0;
        let path = "";
        const closeGap = function (time) {
            if (gapStart >= 0) lab.el(gaps, "rect", { x: LEFT + gapStart * SCALE, y: TOP, width: Math.max((time - gapStart) * SCALE, 2), height: BOTTOM - TOP, class: "bad" });
            gapStart = -1;
        };
        for (let time = 0; time < LENGTH; time += STEP) {
            path += `${path ? "L" : "M"}${(LEFT + time * SCALE).toFixed(1)},${(BOTTOM - (BOTTOM - TOP) * filled / buffer).toFixed(1)}`;
            filled -= STEP;
            if (filled < -1e-6) {
                filled = 0;
                empty += STEP;
                if (gapStart < 0) gapStart = time;
            }
            if (who.value === "thread" && filled <= buffer / 2) filled = buffer;
            if (time + STEP >= end) {
                if (who.value === "game") filled = buffer;
                closeGap(time);
                frame += 1;
                end += FRAMES[frame] || LENGTH;
            }
        }
        closeGap(LENGTH);
        lab.set(level, { d: path });
        const clean = empty < 0.5;
        late.set(`${buffer} ms`, buffer <= 20 ? "ok" : buffer < 60 ? undefined : "bad");
        silent.set(clean ? "none" : `${Math.round(empty)} ms`, clean ? "ok" : "bad");
        if (!clean && buffer < 16.7) note.set("The buffer is shorter than a normal frame. There is a hole in every one.", "bad");
        else if (!clean) note.set("It is enough for the normal frames. The long one empties it, and you hear a hole.", "bad");
        else if (who.value === "game") note.set("No hole, but each sound is heard late, always, because of one frame that is rare.", "bad");
        else note.set("The thread does not care about the game's frames. It only has to wake up in time.", "ok");
        taskGame.reach(who.value === "game" && clean);
        taskBoth.reach(clean && buffer <= 20);
    });
});

// The volume of each speaker, as miniaudio computes it: the inverse distance, and the angle to each speaker.
RasmLab.register("ears", function (lab) {
    const METER = 34;
    const NEAR = 1.5;
    const FLOOR = 0.2;
    const CAMERA = 5.2;
    const FOX = { x: 300, y: 215 };
    const svg = lab.svg(760, 430, "From above: the fox in the middle, the camera below it, looking up, and a shade that can be dragged. Two bars at the right show how loud each ear hears it.");
    const place = lab.choice({ label: "The ears are at", options: [{ value: "fox", label: "the fox" }, { value: "camera", label: "the camera" }], value: "fox" });
    const leftOut = lab.readout("left");
    const rightOut = lab.readout("right");
    const farOut = lab.readout("from the ears");
    const note = lab.note();
    const taskSide = lab.task("The right ear hears it four times as loud as the left one.");
    const taskCamera = lab.task("The shade is less than 1 m from the fox, and still neither ear gets 0.4.");

    [3, 6].forEach(function (meters) {
        lab.el(svg, "circle", { cx: FOX.x, cy: FOX.y, r: meters * METER, class: "grid" });
        lab.el(svg, "text", { x: FOX.x - meters * METER + 6, y: FOX.y - 4, class: "small t-faint", text: `${meters} m` });
    });
    lab.el(svg, "circle", { cx: FOX.x, cy: FOX.y, r: 9, class: "gpu" });
    lab.el(svg, "text", { x: FOX.x + 14, y: FOX.y + 18, class: "small", text: "the fox" });
    const cameraY = FOX.y + CAMERA * METER;
    lab.el(svg, "path", { d: `M${FOX.x - 11},${cameraY - 8}h22v18h-22zM${FOX.x - 6},${cameraY - 8}l-5,-9h22l-5,9`, class: "cpu" });
    lab.el(svg, "text", { x: FOX.x + 20, y: cameraY + 6, class: "small", text: "the camera looks up" });
    const line = lab.el(svg, "line", { class: "arrow dashed" });
    const ears = lab.el(svg, "g", {});
    const bars = ["left", "right"].map(function (name, i) {
        const x = 590 + i * 80;
        lab.el(svg, "rect", { x: x, y: 60, width: 46, height: 300, rx: 5, class: "box" });
        lab.el(svg, "text", { x: x + 23, y: 380, class: "mid small", text: name });
        return lab.el(svg, "rect", { x: x, width: 46, rx: 5, class: "gpu" });
    });
    lab.el(svg, "text", { x: 653, y: 46, class: "mid small", text: "volume, up to 1" });
    const shade = lab.handle(svg, { x: FOX.x + 6 * METER * Math.sin(Math.PI / 6), y: FOX.y - 6 * METER * Math.cos(Math.PI / 6), minX: 20, maxX: 560, minY: 15, maxY: 415, label: "The shade" });

    // The two gains of the sound you hear; null until Listen is pressed.
    let sound = null;
    const listen = lab.button("Listen", function () {
        if (sound) {
            sound.context.close();
            sound = null;
            return;
        }
        const Context = window.AudioContext || window.webkitAudioContext;
        if (!Context) return;
        const context = new Context();
        const merger = context.createChannelMerger(2);
        const gains = [0, 1].map(function (channel) {
            const gain = context.createGain();
            gain.gain.value = 0;
            gain.connect(merger, 0, channel);
            return gain;
        });
        // The hum of a shade, and a little breath, so that the ears have something high to find the side with.
        [[110, 0.16], [110.75, 0.13], [164.5, 0.1], [220.25, 0.07]].forEach(function (tone) {
            const wave = context.createOscillator();
            const volume = context.createGain();
            wave.frequency.value = tone[0];
            volume.gain.value = tone[1];
            wave.connect(volume);
            gains.forEach(function (gain) { volume.connect(gain); });
            wave.start();
        });
        const noise = context.createBuffer(1, context.sampleRate * 2, context.sampleRate);
        const samples = noise.getChannelData(0);
        let state = 7;
        for (let i = 0; i < samples.length; i++) {
            state = (Math.imul(state, 1664525) + 1013904223) >>> 0;
            samples[i] = state / 2147483648 - 1;
        }
        const breath = context.createBufferSource();
        const band = context.createBiquadFilter();
        const volume = context.createGain();
        breath.buffer = noise;
        breath.loop = true;
        band.type = "bandpass";
        band.frequency.value = 1500;
        volume.gain.value = 0.25;
        breath.connect(band);
        band.connect(volume);
        gains.forEach(function (gain) { volume.connect(gain); });
        breath.start();
        merger.connect(context.destination);
        sound = { context: context, gains: gains };
        lab.redraw();
    });
    if (listen && listen.setAttribute) listen.setAttribute("title", "Press it again to stop");

    lab.draw(function () {
        const at = place.value === "fox" ? FOX : { x: FOX.x, y: cameraY };
        lab.clear(ears);
        [-1, 1].forEach(function (side) { lab.el(ears, "path", { d: `M${at.x + side * 15},${at.y - 7}a7,7 0 0 ${side > 0 ? 1 : 0} 0,14`, class: "arrow hot thick" }); });
        const x = (shade.x - at.x) / METER;
        const ahead = (at.y - shade.y) / METER;
        const distance = Math.hypot(x, ahead);
        const volume = NEAR / Math.max(distance, NEAR);
        const speakers = [-Math.SQRT1_2, Math.SQRT1_2].map(function (side) {
            const dot = distance > 0.001 ? (x * side + ahead * Math.SQRT1_2) / distance : 1;
            return volume * Math.max((1 + dot) / 2, FLOOR);
        });
        speakers.forEach(function (value, i) {
            lab.set(bars[i], { y: 360 - 300 * value, height: 300 * value });
            if (sound) sound.gains[i].gain.setTargetAtTime(value, sound.context.currentTime, 0.02);
        });
        lab.set(line, { x1: at.x, y1: at.y, x2: shade.x, y2: shade.y });
        leftOut.set(speakers[0].toFixed(2));
        rightOut.set(speakers[1].toFixed(2));
        farOut.set(`${distance.toFixed(1)} m`);
        const fromFox = Math.hypot(shade.x - FOX.x, shade.y - FOX.y) / METER;
        const ratio = speakers[1] / speakers[0];
        if (place.value === "camera" && fromFox < 1) note.set("It touches the fox, and it sounds as if it were far away: the camera is.", "bad");
        else if (Math.max(speakers[0], speakers[1]) < 0.26 * volume && distance > 0.1) note.set("It is behind you. Both ears get the least they can, and nothing says left or right.", "bad");
        else if (ratio > 2.5 || ratio < 0.4) note.set(`It is clearly on the ${ratio > 1 ? "right" : "left"}.`, "ok");
        else if (ratio > 1.15 || ratio < 0.87) note.set(`A little to the ${ratio > 1 ? "right" : "left"}.`, "ok");
        else note.set("Both ears hear the same. It is on the line you look along.", "ok");
        taskSide.reach(ratio >= 4);
        taskCamera.reach(fromFox < 1 && Math.max(speakers[0], speakers[1]) < 0.4);
    });
});

// The seam of a noise loop: its last samples, then its first ones, with what was left over faded over them.
RasmLab.register("seam", function (lab) {
    const BEFORE = 130;                                         // samples drawn on each side
    const LENGTH = 600;
    const WIDTH = 2.6;
    const MIDDLE = 95;
    const noise = [];
    let state = 5;
    let value = 0;
    for (let i = 0; i < LENGTH + BEFORE; i++) {
        state = (Math.imul(state, 1664525) + 1013904223) >>> 0;
        value += ((state / 2147483648 - 1) - value) * 0.16;
        noise.push(value * 3.2);
    }
    const svg = lab.svg(760, 300, "Samples around the seam of a loop: its end at the left, its start at the right. Below, how loud the sound is over the same time.");
    const fade = lab.slider({ label: "Fade", min: 0, max: 120, step: 10, value: 0, format: function (v) { return v === 0 ? "none" : `${v} samples`; } });
    const shape = lab.choice({ label: "Its volumes", options: [{ value: "straight", label: "t and 1 − t" }, { value: "round", label: "sin and cos" }], value: "straight" });
    const jumpOut = lab.readout("jump at the seam");
    const dipOut = lab.readout("loudness in the middle of the fade");
    const note = lab.note();
    const taskDip = lab.task("No click, but the noise gets quieter for a moment.");
    const taskGood = lab.task("No click, and equally loud all the time.");

    lab.el(svg, "path", { d: `M40,${MIDDLE}H720`, class: "grid" });
    const zone = lab.el(svg, "rect", { x: 380, y: 20, height: 250, class: "mem o-25" });
    lab.el(svg, "path", { d: "M380,14V274", class: "arrow dashed" });
    lab.el(svg, "text", { x: 372, y: 24, class: "end small", text: "the loop's end" });
    lab.el(svg, "text", { x: 388, y: 24, class: "small", text: "its start" });
    const wave = lab.el(svg, "path", { class: "arrow cpu" });
    const jump = lab.el(svg, "path", { class: "arrow bad thick" });
    lab.el(svg, "text", { x: 36, y: 214, class: "end small", text: "1" });
    lab.el(svg, "path", { d: "M40,210H720M40,266H720", class: "grid" });
    lab.el(svg, "text", { x: 36, y: 270, class: "end small", text: "0" });
    const loud = lab.el(svg, "path", { class: "arrow hot thick" });
    lab.el(svg, "text", { x: 60, y: 290, class: "small t-faint", text: "loudness" });

    lab.draw(function () {
        const length = fade.value;
        const volumes = function (i) {
            const t = i / length;
            return shape.value === "round" ? [Math.sin(t * Math.PI / 2), Math.cos(t * Math.PI / 2)] : [t, 1 - t];
        };
        const at = function (i) {                               // i < 0: before the seam
            if (i < 0) return noise[LENGTH + i];
            if (i >= length) return noise[i];
            const v = volumes(i);
            return noise[i] * v[0] + noise[LENGTH + i] * v[1];
        };
        const y = function (v) { return (MIDDLE - v * 62).toFixed(1); };
        let d = "";
        let l = "";
        for (let i = -BEFORE; i < BEFORE; i++) {
            d += `${i === -BEFORE ? "M" : "L"}${(380 + i * WIDTH).toFixed(1)},${y(at(i))}`;
            const v = i >= 0 && i < length ? volumes(i) : [1, 0];
            l += `${i === -BEFORE ? "M" : "L"}${(380 + i * WIDTH).toFixed(1)},${(266 - 56 * Math.hypot(v[0], v[1])).toFixed(1)}`;
        }
        lab.set(wave, { d: d });
        lab.set(loud, { d: l });
        lab.set(zone, { width: Math.max(length * WIDTH, 0.01) });
        const size = Math.abs(at(0) - at(-1));
        const clicks = length === 0;
        lab.set(jump, { d: clicks ? `M380,${y(at(-1))}V${y(at(0))}` : "" });
        const middle = length === 0 ? 1 : Math.hypot.apply(null, volumes(length / 2));
        jumpOut.set(size.toFixed(2), clicks ? "bad" : "ok");
        dipOut.set(middle.toFixed(2), middle > 0.95 ? "ok" : "bad");
        if (clicks) note.set("The last sample and the first have nothing to do with each other. Each time around, it clicks.", "bad");
        else if (middle < 0.95) note.set("The click is gone. But in the middle both are at one half, and two noises at one half are only 0.71 as loud as one.", "bad");
        else note.set("The squares of the two volumes sum to 1 everywhere. Nobody can hear where the loop ends.", "ok");
        taskDip.reach(!clicks && middle < 0.95);
        taskGood.reach(!clicks && middle > 0.95);
    });
});
