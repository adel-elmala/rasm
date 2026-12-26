// Labs of docs/guides/scene-files.html.

// Exact values as fractions of BigInts: a double is m * 2^e exactly, a decimal text is digits * 10^e.
function sceneExactDouble(x) {
    const view = new DataView(new ArrayBuffer(8));
    view.setFloat64(0, x);
    const hi = view.getUint32(0);
    const lo = view.getUint32(4);
    const biased = (hi >>> 20) & 0x7ff;
    let mantissa = (BigInt(hi & 0xfffff) << 32n) | BigInt(lo);
    let exponent = -1074;
    if (biased !== 0) {
        mantissa |= 1n << 52n;
        exponent = biased - 1075;
    }
    if (x < 0) mantissa = -mantissa;
    return exponent >= 0 ? { n: mantissa << BigInt(exponent), d: 1n } : { n: mantissa, d: 1n << BigInt(-exponent) };
}
function sceneExactText(text) {
    const match = /^(-?)(\d+)(?:\.(\d*))?(?:e([+-]?\d+))?$/i.exec(text);
    const fraction = match[3] || "";
    let n = BigInt(match[2] + fraction);
    if (match[1] === "-") n = -n;
    const exponent = Number(match[4] || 0) - fraction.length;
    return exponent >= 0 ? { n: n * 10n ** BigInt(exponent), d: 1n } : { n: n, d: 10n ** BigInt(-exponent) };
}
function sceneCompare(a, b) {
    const left = a.n * b.d;
    const right = b.n * a.d;
    return left < right ? -1 : left > right ? 1 : 0;
}
function sceneMiddle(a, b) { return { n: a.n * b.d + b.n * a.d, d: 2n * a.d * b.d }; }
function sceneRatio(a, b) {
    // a / b as a number, for drawing.
    const scale = 10n ** 18n;
    return Number((a.n * b.d * scale) / (a.d * b.n)) / 1e18;
}
function sceneMinus(a, b) { return { n: a.n * b.d - b.n * a.d, d: a.d * b.d }; }

// Section 5: a position in doubles is written with N significant digits and read back, next to the shortest text
// that reads back exactly. JavaScript's String(number) is that shortest round-trip form, like the writer's.
RasmLab.register("scene-digits", function (lab) {
    const PLACES = [
        { value: "room", label: "a room", x: 1.2345678901234567, what: "1.2 m from the origin" },
        { value: "town", label: "a town", x: 1234.5678901234567, what: "1.2 km from the origin" },
        { value: "earth", label: "Earth's radius", x: 6378137.123456789, what: "6,378 km from the center" },
        { value: "moon", label: "the Moon", x: 384400000.12345678, what: "384,400 km away" },
    ];
    const place = lab.choice({ label: "Where", options: PLACES.map(function (p) { return { value: p.value, label: p.label }; }), value: "earth" });
    const digits = lab.slider({ label: "Digits written", min: 1, max: 17, step: 1, value: 6 });
    const writtenOut = lab.readout("text in the file");
    const errorOut = lab.readout("read back off by");
    const needOut = lab.readout("digits for exact");
    const note = lab.note();
    const taskMillimeter = lab.task("At Earth's radius, find the fewest digits that keep the object within 1 mm.");
    const taskExact = lab.task("At Earth's radius, read the same double back.");
    const taskSixteen = lab.task("Find a place where 16 digits are not enough.");

    const svg = lab.svg(760, 250, "The position in memory, the text written with the chosen number of digits, the value read back and the shortest exact text. Below, a log scale of distances from a nanometer to a thousand kilometers, with the read-back error, a float's step and a double's step at this distance.");
    const ROWS = [["in memory (a double)", 30], ["written", 58], ["read back", 86], ["shortest exact text", 114]];
    const texts = ROWS.map(function (row) {
        lab.el(svg, "text", { x: 20, y: row[1], class: "small t-faint", text: row[0] });
        return lab.el(svg, "text", { x: 200, y: row[1], class: "mono" });
    });

    const AXIS_Y = 186;
    const LEFT = 90;
    const RIGHT = 730;
    const MIN_LOG = -10;
    const MAX_LOG = 7;
    function axisX(meters) {
        if (meters <= 0) return LEFT - 40;
        const t = (Math.log10(meters) - MIN_LOG) / (MAX_LOG - MIN_LOG);
        return LEFT + Math.max(0, Math.min(1, t)) * (RIGHT - LEFT);
    }
    lab.el(svg, "line", { x1: LEFT, y1: AXIS_Y, x2: RIGHT, y2: AXIS_Y, class: "surface" });
    lab.el(svg, "text", { x: LEFT - 40, y: AXIS_Y + 4, class: "mid small t-ok", text: "exact" });
    [[-9, "1 nm"], [-6, "1 µm"], [-3, "1 mm"], [0, "1 m"], [3, "1 km"], [6, "1000 km"]].forEach(function (tick) {
        const x = axisX(Math.pow(10, tick[0]));
        lab.el(svg, "line", { x1: x, y1: AXIS_Y - 5, x2: x, y2: AXIS_Y + 5, class: "grid" });
        lab.el(svg, "text", { x: x, y: AXIS_Y + 20, class: "mid small t-faint", text: tick[1] });
    });
    const floatMark = lab.el(svg, "line", { class: "mem thick" });
    const floatText = lab.el(svg, "text", { class: "mid small t-mem" });
    const doubleMark = lab.el(svg, "line", { class: "gpu thick" });
    const doubleText = lab.el(svg, "text", { class: "mid small t-gpu" });
    const errorDot = lab.el(svg, "circle", { r: 7 });
    const errorText = lab.el(svg, "text", { class: "mid small" });

    function length(meters) {
        if (meters === 0) return "0 m";
        if (meters >= 1000) return `${(meters / 1000).toPrecision(3)} km`;
        if (meters >= 1) return `${meters.toPrecision(3)} m`;
        if (meters >= 1e-3) return `${(meters * 1e3).toPrecision(3)} mm`;
        if (meters >= 1e-6) return `${(meters * 1e6).toPrecision(3)} µm`;
        if (meters >= 1e-9) return `${(meters * 1e9).toPrecision(3)} nm`;
        return `${meters.toExponential(2)} m`;
    }
    function significant(text) {
        const mantissa = text.replace(/^-/, "").split(/e/i)[0].replace(".", "").replace(/^0+/, "");
        return mantissa.length;
    }

    lab.draw(function () {
        const p = PLACES.find(function (item) { return item.value === place.value; });
        const written = p.x.toPrecision(digits.value);
        const back = parseFloat(written);
        const error = Math.abs(back - p.x);
        const shortest = String(p.x);
        const power = Math.floor(Math.log2(p.x));
        const floatStep = Math.pow(2, power - 23);
        const doubleStep = Math.pow(2, power - 52);

        lab.set(texts[0], { text: `${shortest}   (${p.what})` });
        lab.set(texts[1], { text: `${written}   (${digits.value} digit${digits.value === 1 ? "" : "s"})`, class: error === 0 ? "mono t-ok" : "mono t-bad" });
        lab.set(texts[2], { text: String(back), class: error === 0 ? "mono t-ok" : "mono t-bad" });
        lab.set(texts[3], { text: `${shortest}   (${significant(shortest)} digits)`, class: "mono t-ok" });

        const fx = axisX(floatStep);
        const dx = axisX(doubleStep);
        lab.set(floatMark, { x1: fx, y1: AXIS_Y - 8, x2: fx, y2: AXIS_Y + 8 });
        lab.set(floatText, { x: fx, y: AXIS_Y + 42, text: `a float's step: ${length(floatStep)}` });
        lab.set(doubleMark, { x1: dx, y1: AXIS_Y - 8, x2: dx, y2: AXIS_Y + 8 });
        lab.set(doubleText, { x: dx, y: AXIS_Y + 42, text: `a double's step: ${length(doubleStep)}` });
        const ex = axisX(error);
        lab.set(errorDot, { cx: ex, cy: AXIS_Y, class: error === 0 ? "ok" : "bad" });
        lab.set(errorText, { x: Math.max(70, Math.min(690, ex)), y: AXIS_Y - 16, text: error === 0 ? "read back: exact" : `read back off by ${length(error)}`, class: error === 0 ? "mid small t-ok" : "mid small t-bad" });

        taskMillimeter.reach(place.value === "earth" && digits.value === 10);
        taskExact.reach(place.value === "earth" && error === 0);
        taskSixteen.reach(digits.value === 16 && error > 0);

        writtenOut.set(written, error === 0 ? "ok" : "bad");
        errorOut.set(length(error), error === 0 ? "ok" : "bad");
        needOut.set(String(significant(shortest)), "gpu");
        if (error === 0)
            note.set(`Exact: ${digits.value} digits read back the same double. The shortest form needs ${significant(shortest)} here, and never more than 17.`, "ok");
        else if (error >= floatStep)
            note.set(`Off by ${length(error)}: more than a float's step here. The saved object comes back somewhere else.`, "bad");
        else
            note.set(`Off by ${length(error)}: small, but not the same double. The saved level is not the one in memory.`, "bad");
    });
});

// Section 5: a float is written in its shortest float text, then read the way a JSON reader reads it: as the nearest
// double, then rounded to the nearest float (ties to even). For two floats out of 2^32 that lands on a neighbor.
RasmLab.register("scene-floats", function (lab) {
    function floatBits(x) {
        const view = new DataView(new ArrayBuffer(4));
        view.setFloat32(0, x);
        return view.getUint32(0);
    }
    function fromBits(bits) {
        const view = new DataView(new ArrayBuffer(4));
        view.setUint32(0, bits >>> 0);
        return view.getFloat32(0);
    }
    const PRESETS = [
        { value: "0.1", bits: floatBits(0.1) },
        { value: "0.85", bits: floatBits(0.85) },
        { value: "16 / 9", bits: floatBits(16 / 9) },
        { value: "7.038531e-26", bits: 0x15ae43fd },
    ];
    const preset = lab.choice({ label: "Float", options: PRESETS.map(function (p) { return p.value; }), value: "7.038531e-26" });
    const step = lab.slider({ label: "Neighbor", min: -3, max: 3, step: 1, value: 0, format: function (v) { return v > 0 ? `+${v}` : String(v); } });
    const textOut = lab.readout("shortest float text");
    const backOut = lab.readout("double, then float");
    const writtenOut = lab.readout("written to the file");
    const note = lab.note();
    const taskNext = lab.task("Stay at 7.038531e-26, and find a neighbor that reads back right.");
    const taskSafe = lab.task("Pick a float whose double is not exactly the float, but still rounds to it.");

    // Does the decimal text round straight to the float with these bits (nearest, ties to even)?
    function roundsTo(exact, below, here, above, bits) {
        const low = sceneCompare(exact, sceneMiddle(below, here));
        const high = sceneCompare(exact, sceneMiddle(here, above));
        if (low > 0 && high < 0) return true;
        return (low === 0 || high === 0) && bits % 2 === 0;
    }
    function shortestText(value, bits) {
        const below = sceneExactDouble(fromBits(bits - 1));
        const here = sceneExactDouble(value);
        const above = sceneExactDouble(fromBits(bits + 1));
        for (let p = 1; p <= 9; p++) {
            const base = value.toPrecision(p);
            const match = /^(\d+)(?:\.(\d+))?(?:e([+-]\d+))?$/.exec(base);
            const mantissa = BigInt(match[1] + (match[2] || ""));
            const exponent = Number(match[3] || 0) - (match[2] || "").length;
            let best = null;
            [-1n, 0n, 1n].forEach(function (delta) {
                const digitsText = String(mantissa + delta);
                const text = `${digitsText}e${exponent}`;
                const exact = sceneExactText(text);
                if (!roundsTo(exact, below, here, above, bits)) return;
                const distance = sceneMinus(exact, here);
                distance.n = distance.n < 0n ? -distance.n : distance.n;
                if (best === null || sceneCompare(distance, best.distance) < 0) best = { text: text, distance: distance };
            });
            if (best !== null) return Number(best.text) === 0 ? "0" : pretty(best.text);
        }
        return String(value);
    }
    // "7038531e-32" as JavaScript prints numbers: "7.038531e-26", "0.1", "1.7777778".
    function pretty(text) {
        const match = /^(\d+)e(-?\d+)$/.exec(text);
        const digitsText = match[1].replace(/0+$/, "") || "0";
        const exponent = Number(match[2]) + (match[1].length - digitsText.length);
        const point = digitsText.length + exponent;
        if (point > 21 || point < -5) {
            const rest = digitsText.slice(1);
            const e = point - 1;
            return `${digitsText[0]}${rest ? "." + rest : ""}e${e < 0 ? "-" : "+"}${Math.abs(e)}`;
        }
        if (point <= 0) return `0.${"0".repeat(-point)}${digitsText}`;
        if (point >= digitsText.length) return digitsText + "0".repeat(point - digitsText.length);
        return `${digitsText.slice(0, point)}.${digitsText.slice(point)}`;
    }

    const svg = lab.svg(760, 272, "A number line with three neighboring floats: the one below, this float and the one above. The band between the two midpoints rounds to this float. A marker shows where the decimal text is, and a dot where the double read from it is. The float it then rounds to is marked, and the text the writer puts in the file.");
    const AXIS_Y = 130;
    const XS = [110, 380, 650];
    const MIDS = [245, 515];
    lab.el(svg, "rect", { x: MIDS[0], y: AXIS_Y - 34, width: MIDS[1] - MIDS[0], height: 68, class: "zone" });
    lab.el(svg, "text", { x: 380, y: AXIS_Y - 40, class: "mid small t-faint", text: "rounds to this float" });
    lab.el(svg, "line", { x1: 40, y1: AXIS_Y, x2: 720, y2: AXIS_Y, class: "surface" });
    MIDS.forEach(function (x) { lab.el(svg, "line", { x1: x, y1: AXIS_Y - 34, x2: x, y2: AXIS_Y + 34, class: "arrow thin dashed" }); });
    lab.el(svg, "text", { x: MIDS[1], y: AXIS_Y + 48, class: "mid small t-faint", text: "midpoint" });
    lab.el(svg, "text", { x: MIDS[0], y: AXIS_Y + 48, class: "mid small t-faint", text: "midpoint" });
    const NAMES = ["the float below", "this float", "the float above"];
    const ticks = XS.map(function (x, i) {
        const line = lab.el(svg, "line", { x1: x, y1: AXIS_Y - 12, x2: x, y2: AXIS_Y + 12, class: "arrow thick" });
        lab.el(svg, "text", { x: x, y: AXIS_Y + 72, class: "mid small", text: NAMES[i] });
        const bits = lab.el(svg, "text", { x: x, y: AXIS_Y + 88, class: "mid small mono" });
        const land = lab.el(svg, "text", { x: x, y: AXIS_Y + 106, class: "mid small" });
        return { line: line, bits: bits, land: land };
    });
    const textMark = lab.el(svg, "path", { class: "hot" });
    const textLabel = lab.el(svg, "text", { class: "mid small t-hot" });
    const doubleDot = lab.el(svg, "circle", { r: 6, class: "cpu" });
    const doubleLabel = lab.el(svg, "text", { class: "mid small t-cpu halo" });
    const writtenText = lab.el(svg, "text", { x: 20, y: 264, class: "small mono" });
    const valueText = lab.el(svg, "text", { x: 20, y: 24, class: "small mono" });

    // Where an exact value sits on the line: this float at 380, a neighbor at 110 or 650.
    function lineX(exact, below, here, above) {
        const side = sceneCompare(exact, here);
        if (side === 0) return XS[1];
        const span = side < 0 ? sceneMinus(here, below) : sceneMinus(above, here);
        const offset = sceneRatio(sceneMinus(exact, here), span);
        return XS[1] + Math.max(-1.1, Math.min(1.1, offset)) * 270;
    }

    lab.draw(function () {
        const p = PRESETS.find(function (item) { return item.value === preset.value; });
        const bits = (p.bits + step.value) >>> 0;
        const value = fromBits(bits);
        const below = sceneExactDouble(fromBits(bits - 1));
        const here = sceneExactDouble(value);
        const above = sceneExactDouble(fromBits(bits + 1));

        const text = shortestText(value, bits);
        const asDouble = parseFloat(text);
        const back = Math.fround(asDouble);
        const same = back === value;
        const written = same ? text : String(value);

        const hex = function (b) { return "0x" + ("00000000" + (b >>> 0).toString(16)).slice(-8); };
        lab.set(valueText, { text: `bits ${hex(bits)} = ${String(value)} exactly` });
        [bits - 1, bits, bits + 1].forEach(function (b, i) {
            lab.set(ticks[i].bits, { text: hex(b) });
            const lands = floatBits(back) === (b >>> 0);
            lab.set(ticks[i].land, { text: lands ? (i === 1 ? "read back: here" : "read back: here!") : "", class: i === 1 ? "mid small t-ok" : "mid small t-bad" });
            lab.set(ticks[i].line, { class: lands ? (i === 1 ? "arrow thick ok" : "arrow thick bad") : "arrow thick" });
        });

        const tx = lineX(sceneExactText(text), below, here, above);
        lab.set(textMark, { d: `M${tx - 7},${AXIS_Y - 58} h14 l-7,12 z` });
        lab.set(textLabel, { x: Math.max(110, Math.min(650, tx)), y: AXIS_Y - 64, text: `the text "${text}"` });
        const dx = lineX(sceneExactDouble(asDouble), below, here, above);
        lab.set(doubleDot, { cx: dx, cy: AXIS_Y });
        lab.set(doubleLabel, { x: Math.max(80, Math.min(680, dx)), y: AXIS_Y - 18, text: "as a double" });

        taskNext.reach(preset.value === "7.038531e-26" && same);
        taskSafe.reach(same && asDouble !== value && preset.value !== "7.038531e-26");
        textOut.set(text, "gpu");
        backOut.set(same ? "the same float" : "the float above", same ? "ok" : "bad");
        writtenOut.set(same ? "the float text" : "the double's text", same ? "ok" : "hot");
        lab.set(writtenText, { text: `written to the file: ${written}`, class: same ? "small mono t-ok" : "small mono t-hot" });
        if (same)
            note.set(`"${text}" reads back as this float, through the double too: the writer writes it.`, "ok");
        else
            note.set(`"${text}" is closer to this float, but the nearest double is the midpoint, and a tie rounds to the even float above. The writer writes the double's form "${written}", which is exact.`, "bad");
    });
});
