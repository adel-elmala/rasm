// The labs of docs/guides/sky-atmosphere.html. They compute the rules of shaders/lib/atmosphere.slang and
// shaders/passes/skyAtmosphere.slang, with smaller tables: what the air takes from the sun's light on its way, and the
// sky as the sum of what it scatters. Lengths are in km.
(function () {
    const GROUND = 6360;
    const AIR = 100;
    const RAYLEIGH = [5.802e-3, 13.558e-3, 33.1e-3];
    const MIE = 3.996e-3;
    const MIE_ALL = 4.44e-3;
    const OZONE = [0.650e-3, 1.881e-3, 0.085e-3];
    const SUN_RADIUS = 0.004675;
    const G = 0.8;

    function getMedium(height, haze) {
        const molecules = Math.exp(-height / 8);
        const dust = haze * Math.exp(-height / 1.2);
        const ozone = Math.max(1 - Math.abs(height - 25) / 15, 0);
        return {
            rayleigh: RAYLEIGH.map(function (v) { return v * molecules; }),
            mie: MIE * dust,
            extinction: RAYLEIGH.map(function (v, i) { return v * molecules + MIE_ALL * dust + OZONE[i] * ozone; }),
        };
    }
    function getHeightAlong(height, up, t) {
        const r = GROUND + height;
        return Math.sqrt(r * r + t * t + 2 * r * t * up) - GROUND;
    }
    function getHorizonCosine(height) {
        return -Math.sqrt(height * (2 * GROUND + height)) / (GROUND + height);
    }
    // The way along a ray to the ground, or else to the top of the air.
    function getEnd(height, up) {
        const r = GROUND + height;
        const b = r * up;
        if (up < getHorizonCosine(height)) return { t: -b - Math.sqrt(b * b - height * (2 * GROUND + height)), ground: true };
        return { t: -b + Math.sqrt(b * b - (height - AIR) * (2 * GROUND + height + AIR)), ground: false };
    }
    // How much of each color is left after the way from height to the top of the air.
    function getTransmittance(height, up, haze, steps) {
        const end = getEnd(height, Math.max(up, getHorizonCosine(height)));
        const depth = [0, 0, 0];
        for (let i = 0; i < steps; i++) {
            const from = i / steps;
            const to = (i + 1) / steps;
            const t = end.t * 0.5 * (from * from + to * to);
            const medium = getMedium(getHeightAlong(height, up, t), haze);
            for (let c = 0; c < 3; c++) depth[c] += medium.extinction[c] * end.t * (to * to - from * from);
        }
        return depth.map(function (v) { return Math.exp(-v); });
    }
    function smoothstep(a, b, x) {
        const t = Math.min(Math.max((x - a) / (b - a), 0), 1);
        return t * t * (3 - 2 * t);
    }
    // The sun's light at a height, looked up in a table of 24 heights and 96 angles.
    function makeSunTable(haze) {
        const ROWS = 24;
        const COLUMNS = 96;
        const table = [];
        for (let row = 0; row < ROWS; row++) {
            const height = Math.max(AIR * Math.pow(row / (ROWS - 1), 2), 0.001);
            const low = getHorizonCosine(height);
            for (let column = 0; column < COLUMNS; column++) table.push(getTransmittance(height, low + (1 - low) * Math.pow(column / (COLUMNS - 1), 3), haze, 24));
        }
        return function (height, sunUp) {
            const low = getHorizonCosine(Math.max(height, 0.001));
            const seen = smoothstep(-SUN_RADIUS, SUN_RADIUS, sunUp - low);
            if (seen === 0) return [0, 0, 0];
            const x = Math.cbrt(Math.min(Math.max((sunUp - low) / (1 - low), 0), 1)) * (COLUMNS - 1);
            const y = Math.sqrt(Math.min(Math.max(height / AIR, 0), 1)) * (ROWS - 1);
            const x0 = Math.min(Math.floor(x), COLUMNS - 2);
            const y0 = Math.min(Math.floor(y), ROWS - 2);
            return [0, 1, 2].map(function (c) {
                const at = function (j, i) { return table[(y0 + j) * COLUMNS + x0 + i][c]; };
                const top = at(0, 0) + (at(0, 1) - at(0, 0)) * (x - x0);
                const bottom = at(1, 0) + (at(1, 1) - at(1, 0)) * (x - x0);
                return seen * (top + (bottom - top) * (y - y0));
            });
        };
    }
    function getRayleighPhase(cosine) { return 3 / (16 * Math.PI) * (1 + cosine * cosine); }
    function getMiePhase(cosine) {
        return 3 / (8 * Math.PI) * (1 - G * G) * (1 + cosine * cosine) / ((2 + G * G) * Math.pow(1 + G * G - 2 * G * cosine, 1.5));
    }
    // What the air along a ray sends to its start. sun and ray are [x, y up, z]; scattering is null for the first
    // scattering alone; isotropic: the same to every side, for the table of the later ones.
    function march(sky, height, ray, sun, steps, scattering, isotropic) {
        const end = getEnd(height, ray[1]);
        const cosine = ray[0] * sun[0] + ray[1] * sun[1] + ray[2] * sun[2];
        const pr = isotropic ? 1 / (4 * Math.PI) : getRayleighPhase(cosine);
        const pm = isotropic ? 1 / (4 * Math.PI) : getMiePhase(cosine);
        const light = [0, 0, 0];
        const share = [0, 0, 0];
        const through = [1, 1, 1];
        for (let i = 0; i < steps; i++) {
            const from = i / steps;
            const to = (i + 1) / steps;
            const t = end.t * 0.5 * (from * from + to * to);
            const size = end.t * (to * to - from * from);
            const there = Math.max(getHeightAlong(height, ray[1], t), 0);
            const sunUp = (sun[1] * (GROUND + height) + t * cosine) / (GROUND + there);
            const medium = getMedium(there, sky.haze);
            const sunLight = sky.getSun(there, sunUp);
            const later = scattering ? scattering(there, sunUp) : [0, 0, 0];
            for (let c = 0; c < 3; c++) {
                const both = medium.rayleigh[c] + medium.mie;
                const source = sunLight[c] * (medium.rayleigh[c] * pr + medium.mie * pm) + both * later[c];
                const passed = Math.exp(-medium.extinction[c] * size);
                const reached = through[c] * (1 - passed) / Math.max(medium.extinction[c], 1e-9);
                light[c] += reached * source;
                share[c] += reached * both;
                through[c] *= passed;
            }
        }
        if (end.ground) {
            const sunUp = (sun[1] * (GROUND + height) + end.t * cosine) / GROUND;
            const sunLight = sky.getSun(0, sunUp);
            for (let c = 0; c < 3; c++) light[c] += through[c] * sunLight[c] * Math.max(sunUp, 0) * sky.ground / Math.PI;
        }
        return { light: light, share: share };
    }
    // The light scattered twice or more: the second time found with rays to all sides, the rest as a geometric series.
    function makeScatteringTable(sky) {
        const ROWS = 9;
        const COLUMNS = 24;
        const SIDE = 6;
        const table = [];
        for (let row = 0; row < ROWS; row++) {
            for (let column = 0; column < COLUMNS; column++) {
                const sunUp = column / (COLUMNS - 1) * 2 - 1;
                const height = Math.min(Math.max(AIR * Math.pow(row / (ROWS - 1), 2), 0.001), AIR - 0.001);
                const sun = [Math.sqrt(1 - sunUp * sunUp), sunUp, 0];
                const light = [0, 0, 0];
                const share = [0, 0, 0];
                for (let i = 0; i < SIDE * SIDE; i++) {
                    const up = 1 - 2 * (Math.floor(i / SIDE) + 0.5) / SIDE;
                    const turn = 2 * Math.PI * (i % SIDE + 0.5) / SIDE;
                    const flat = Math.sqrt(1 - up * up);
                    const found = march(sky, height, [flat * Math.cos(turn), up, flat * Math.sin(turn)], sun, 12, null, true);
                    for (let c = 0; c < 3; c++) {
                        light[c] += found.light[c] / (SIDE * SIDE);
                        share[c] += found.share[c] / (SIDE * SIDE);
                    }
                }
                table.push(light.map(function (v, c) { return v / (1 - share[c]); }));
            }
        }
        return function (height, sunUp) {
            const x = (Math.min(Math.max(sunUp, -1), 1) * 0.5 + 0.5) * (COLUMNS - 1);
            const y = Math.sqrt(Math.min(Math.max(height / AIR, 0), 1)) * (ROWS - 1);
            const x0 = Math.min(Math.floor(x), COLUMNS - 2);
            const y0 = Math.min(Math.floor(y), ROWS - 2);
            return [0, 1, 2].map(function (c) {
                const at = function (j, i) { return table[(y0 + j) * COLUMNS + x0 + i][c]; };
                const top = at(0, 0) + (at(0, 1) - at(0, 0)) * (x - x0);
                const bottom = at(1, 0) + (at(1, 1) - at(1, 0)) * (x - x0);
                return top + (bottom - top) * (y - y0);
            });
        };
    }
    function makeSky(haze) {
        const sky = { haze: haze, ground: 0.3, getSun: makeSunTable(haze) };
        sky.scattering = makeScatteringTable(sky);
        return sky;
    }

    function toByte(v) {
        const s = v <= 0.0031308 ? 12.92 * v : 1.055 * Math.pow(v, 1 / 2.4) - 0.055;
        return Math.round(255 * Math.min(Math.max(s, 0), 1));
    }
    function toCss(color) { return `rgb(${color.map(toByte).join(",")})`; }

    if (typeof window === "undefined") {
        globalThis.skyAtmosphere = { getMedium, getEnd, getTransmittance, march, makeSky, getHorizonCosine };
        return;
    }

    // The way of the sunlight through the air, and what is left of it.
    RasmLab.register("sun-path", function (lab) {
        const svg = lab.svg(760, 300, "The ground and the air over it, seen from the side. A line from the sun to a person on the ground goes straight down at noon, and through far more air at sunset. Bars show how much red, green and blue arrives.");
        const height = lab.slider({ label: "Sun above the horizon", min: 0, max: 90, step: 1, value: 90, format: function (v) { return `${v}°`; } });
        const haze = lab.slider({ label: "Haze", min: 0, max: 10, step: 0.5, value: 1, format: function (v) { return v.toFixed(1); } });
        const pathOut = lab.readout("of air as thick as at the ground");
        const leftOut = lab.readout("red, green, blue that arrive");
        const note = lab.note();
        const taskTen = lab.task("Find the sun's height at which its light crosses ten times as much air as from straight above.");
        const taskRed = lab.task("Make the sun red: at least 5 times as much red as green arrives.");

        // The picture's air is far thicker than the real one, which would be a line: 100 km of 6360.
        const X = 250;
        const Y = 236;
        const R = 520;
        const T = 120;
        lab.el(svg, "circle", { cx: X, cy: Y + R, r: R + T, class: "gpu o-25" });
        lab.el(svg, "circle", { cx: X, cy: Y + R, r: R + 34, class: "gpu o-25" });
        lab.el(svg, "circle", { cx: X, cy: Y + R, r: R, class: "box" });
        lab.el(svg, "text", { x: 20, y: 286, class: "small" }).textContent = "the ground";
        lab.el(svg, "text", { x: 20, y: 158, class: "small" }).textContent = "the air (drawn 15 times too thick)";
        const ray = lab.el(svg, "path", { class: "arrow hot thick" });
        const sun = lab.el(svg, "circle", { r: 13 });
        lab.el(svg, "path", { d: `M${X},${Y}v-16m0,5l-6,6m6,-6l6,6`, class: "arrow" });
        lab.el(svg, "circle", { cx: X, cy: Y - 20, r: 4, class: "box" });
        lab.el(svg, "rect", { x: 540, y: 16, width: 204, height: 276, rx: 8, class: "box" });
        lab.el(svg, "text", { x: 560, y: 40, class: "small" }).textContent = "what arrives";
        const names = ["red", "green", "blue"];
        const fills = ["rgb(214,72,60)", "rgb(70,160,90)", "rgb(70,120,220)"];
        const bars = names.map(function (name, i) {
            lab.el(svg, "rect", { x: 560 + i * 56, y: 60, width: 40, height: 130, class: "paper" });
            lab.el(svg, "text", { x: 580 + i * 56, y: 208, class: "mid small" }).textContent = name;
            return lab.el(svg, "rect", { x: 560 + i * 56, width: 40, fill: fills[i] });
        });
        const swatch = lab.el(svg, "rect", { x: 560, y: 226, width: 152, height: 40, rx: 6 });
        lab.el(svg, "text", { x: 636, y: 284, class: "mid small" }).textContent = "its color";

        lab.draw(function () {
            const angle = height.value * Math.PI / 180;
            const up = Math.sin(angle);
            const left = getTransmittance(0.001, up, haze.value, 200);
            // The same way through molecules alone, in km of air as at the ground.
            const end = getEnd(0.001, up).t;
            let air = 0;
            for (let i = 0; i < 400; i++) {
                const from = i / 400;
                const to = (i + 1) / 400;
                air += Math.exp(-getHeightAlong(0.001, up, end * 0.5 * (from * from + to * to)) / 8) * end * (to * to - from * from);
            }
            const b = R * up;
            const length = -b + Math.sqrt(b * b + T * (2 * R + T));
            const dx = Math.cos(angle);
            const from = Math.min(length + 30, dx > 0 ? (520 - X) / dx : 1e9, up > 0 ? (Y - 18) / up : 1e9);
            lab.set(ray, { d: `M${(X + dx * from).toFixed(1)},${(Y - up * from).toFixed(1)}L${X},${Y}` });
            lab.set(sun, { cx: X + dx * from, cy: Y - up * from, fill: toCss(left.map(function (v) { return v / Math.max.apply(null, left); })) });
            bars.forEach(function (bar, i) { lab.set(bar, { y: 190 - 130 * left[i], height: 130 * left[i] + 0.01 }); });
            lab.set(swatch, { fill: toCss(left) });
            pathOut.set(`${air.toFixed(air < 20 ? 1 : 0)} km`);
            leftOut.set(left.map(function (v) { return `${Math.round(v * 100)} %`; }).join(", "));
            if (left[0] > 5 * left[1]) note.set("Nearly all the blue and green was scattered away on the long way. Red is left.", "ok");
            else if (height.value < 15) note.set("The ray goes almost along the ground, so it stays in the thick air for a long way, and blue goes first.", "ok");
            else note.set("The way through the thick air is short. Most of every color arrives: the sun is white, a little yellow.", "ok");
            taskTen.reach(air >= 75 && air <= 85);
            taskRed.reach(left[0] > 5 * left[1] && left[0] > 1e-6);
        });
    });

    // The whole sky, from the sun's side to the far side.
    RasmLab.register("sky-dome", function (lab) {
        const WIDTH = 152;
        const HEIGHT = 56;
        const context = lab.canvas(760, 280, "The sky as a picture: to the left and right the turn from the sun's side to the far side, from the horizon at the bottom to straight up at the top.");
        const height = lab.slider({ label: "Sun above the horizon", min: -12, max: 90, step: 1, value: 30, format: function (v) { return `${v}°`; } });
        const haze = lab.slider({ label: "Haze", min: 0, max: 10, step: 0.5, value: 1, format: function (v) { return v.toFixed(1); } });
        const later = lab.toggle({ label: "Light scattered more than once", value: true });
        const zenithOut = lab.readout("blue for each red, straight up");
        const horizonOut = lab.readout("the horizon is brighter than straight up by");
        const exposureOut = lab.readout("the picture is brightened by");
        const note = lab.note();
        const taskRed = lab.task("Make a sunset: more red than blue at the horizon below the sun, and still more blue than red straight up.");
        const taskMilk = lab.task("Make the sky milky: with the sun at 30° or more, a horizon at the far side with less than 1.5 times as much blue as red.");
        const taskDusk = lab.task("Put the sun under the horizon. Why is the sky not black?");
        let sky = null;
        const small = document.createElement("canvas");
        small.width = WIDTH;
        small.height = HEIGHT;

        lab.draw(function () {
            if (!sky || sky.haze !== haze.value) sky = makeSky(haze.value);
            const angle = height.value * Math.PI / 180;
            const sun = [Math.cos(angle), Math.sin(angle), 0];
            const scattering = later.value ? sky.scattering : null;
            const look = function (turn, up) {
                const ray = [Math.cos(up) * Math.cos(turn), Math.sin(up), Math.cos(up) * Math.sin(turn)];
                return march(sky, 0.001, ray, sun, 20, scattering, false).light;
            };
            const zenith = look(0, Math.PI / 2);
            const far = look(Math.PI, 0.03);
            const near = look(0, 0.03);
            // As a camera would: the mean of the sky straight up and at the horizon becomes a middle gray, up to a limit.
            const luma = function (c) { return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]; };
            const exposure = Math.min(0.35 / Math.max((2 * luma(zenith) + luma(far) + 0.3 * luma(near)) / 3.3, 1e-9), 4000);
            const ink = small.getContext("2d");
            const image = ink.createImageData(WIDTH, HEIGHT);
            for (let y = 0; y < HEIGHT; y++) {
                for (let x = 0; x < WIDTH; x++) {
                    const color = look(Math.abs((x + 0.5) / WIDTH * 2 - 0.6) * Math.PI, (1 - (y + 0.5) / HEIGHT) * Math.PI / 2);
                    for (let c = 0; c < 3; c++) image.data[(y * WIDTH + x) * 4 + c] = toByte(1 - Math.exp(-color[c] * exposure * 1.4));
                    image.data[(y * WIDTH + x) * 4 + 3] = 255;
                }
            }
            ink.putImageData(image, 0, 0);
            context.imageSmoothingEnabled = true;
            context.drawImage(small, 0, 0, 760, 280);
            // Where the sun is, and the directions.
            context.fillStyle = "rgba(255,255,255,0.95)";
            if (height.value >= 0) {
                context.beginPath();
                context.arc(760 * 0.3, 280 * (1 - height.value / 90), 5, 0, 2 * Math.PI);
                context.fill();
            }
            context.font = "12px sans-serif";
            context.textAlign = "center";
            context.strokeStyle = "rgba(0,0,0,0.5)";
            context.lineWidth = 3;
            for (const [x, text] of [[228, "the sun's side"], [608, "the far side"]]) {
                context.strokeText(text, x, 272);
                context.fillText(text, x, 272);
            }

            zenithOut.set(`${(zenith[2] / Math.max(zenith[0], 1e-12)).toFixed(1)}`);
            horizonOut.set(`${(luma(far) / Math.max(luma(zenith), 1e-12)).toFixed(1)}×`);
            exposureOut.set(`${exposure < 10 ? exposure.toFixed(1) : Math.round(exposure)}×`);
            if (height.value < 0) note.set("No sunlight reaches the ground, but it still reaches the air high above, which scatters it down. That is dusk.", "ok");
            else if (!later.value) note.set("Only light that was scattered once. What was scattered again is missing, so the sky is too dark, most of all at the horizon.", "bad");
            else if (haze.value >= 5) note.set("Dust scatters all colors alike and mostly forward: a white glow around the sun, and a pale horizon.", "ok");
            else if (height.value < 8) note.set("The sunlight crosses so much air that it is red before it is scattered towards you.", "ok");
            else note.set("Blue is scattered most, so it comes from everywhere. Near the horizon you look through more air, and the other colors catch up.", "ok");
            taskRed.reach(height.value >= 0 && near[0] > near[2] && zenith[2] > zenith[0]);
            taskMilk.reach(height.value >= 30 && far[2] < 1.5 * far[0]);
            taskDusk.reach(height.value < 0);
        });
    });
})();
