// Labs of docs/guides/gpu-sorting.html.

// The bitonic network on 8 keys, one step at a time. Each step compares place i with i + j where bit j of i is
// 0, sorting up where bit k of i is 0 and down where it is 1, as the sort shader does. The page's worked example uses
// the start keys, so its numbers change with them.
RasmLab.register("bitonic-steps", function (lab) {
    const N = 8;
    const svg = lab.svg(760, 300, "Eight keys as bars. The pairs compared in the current step of the bitonic network are joined by brackets, and the bars show the keys after the steps so far.");
    const STEPS = [];
    for (let k = 2; k <= N; k *= 2)
        for (let j = k / 2; j >= 1; j /= 2)
            STEPS.push({ k: k, j: j });
    const step = lab.slider({ label: "Steps done", min: 0, max: STEPS.length, step: 1, value: 0 });
    const rule = lab.choice({ label: "Directions", options: [{ value: "rule", label: "up and down" }, { value: "up", label: "all up" }], value: "rule" });
    const stepOut = lab.readout("the next step");
    const swapsOut = lab.readout("pairs it will swap");
    const sortedOut = lab.readout("sorted");
    const note = lab.note();
    const taskHalves = lab.task("Stop where the left half rises and the right half falls. The last merge starts there.");
    const taskBreak = lab.task("Break the network: run all 6 steps and end with a list that is not sorted.");

    let start = [6, 3, 8, 1, 7, 2, 5, 4];
    let seed = 7;
    function random() {
        seed = (seed * 1664525 + 1013904223) % 4294967296;
        return seed / 4294967296;
    }
    lab.button("New keys", function () {
        start = start.slice();
        for (let i = N - 1; i > 0; i--) {
            const other = Math.floor(random() * (i + 1));
            const t = start[i];
            start[i] = start[other];
            start[other] = t;
        }
        step.set(0);
    });

    const X0 = 60;
    const PITCH = 80;
    const BASE = 250;
    const bars = [];
    const labels = [];
    for (let i = 0; i < N; i++) {
        bars.push(lab.el(svg, "rect", { x: X0 + i * PITCH + 14, width: PITCH - 28, rx: 3 }));
        labels.push(lab.el(svg, "text", { x: X0 + i * PITCH + PITCH / 2, class: "mid mono" }));
        lab.el(svg, "text", { x: X0 + i * PITCH + PITCH / 2, y: BASE + 18, class: "mid small t-faint", text: `place ${i}` });
    }
    lab.el(svg, "line", { x1: X0, y1: BASE, x2: X0 + N * PITCH, y2: BASE, class: "arrow" });
    lab.el(svg, "line", { x1: X0 + 4 * PITCH, y1: 40, x2: X0 + 4 * PITCH, y2: BASE + 22, class: "dashed" });
    const pairs = lab.el(svg, "g");
    const title = lab.el(svg, "text", { x: 20, y: 22, class: "title" });
    lab.el(svg, "text", { x: 20, y: 292, class: "small", text: "A bracket joins a pair of the next step. Green: the larger key goes right (up). Amber: it goes left (down). Thick: it will swap." });

    function goesUp(i, k) {
        return rule.value === "up" || (i & k) === 0;
    }
    function run(count) {
        const keys = start.slice();
        for (let s = 0; s < count; s++) {
            const k = STEPS[s].k;
            const j = STEPS[s].j;
            for (let i = 0; i < N; i++) {
                if ((i & j) !== 0) continue;
                if ((keys[i] > keys[i + j]) === goesUp(i, k)) {
                    const t = keys[i];
                    keys[i] = keys[i + j];
                    keys[i + j] = t;
                }
            }
        }
        return keys;
    }

    lab.draw(function () {
        const done = step.value;
        const keys = run(done);
        for (let i = 0; i < N; i++) {
            const h = keys[i] * 16;
            lab.set(bars[i], { y: BASE - h, height: h, class: "gpu" });
            lab.set(labels[i], { y: BASE - h - 5, text: String(keys[i]) });
        }
        lab.clear(pairs);
        let sorted = true;
        for (let i = 1; i < N; i++) sorted = sorted && keys[i - 1] <= keys[i];
        let swaps = 0;
        if (done < STEPS.length) {
            const k = STEPS[done].k;
            const j = STEPS[done].j;
            for (let i = 0; i < N; i++) {
                if ((i & j) !== 0) continue;
                const up = goesUp(i, k);
                const swap = (keys[i] > keys[i + j]) === up;
                if (swap) swaps += 1;
                const x1 = X0 + i * PITCH + PITCH / 2;
                const x2 = X0 + (i + j) * PITCH + PITCH / 2;
                const y = 42 + (i % j) * 16;
                lab.el(pairs, "path", { d: `M${x1},${y + 10} V${y} H${x2} V${y + 10}`, class: `arrow ${up ? "gpu" : "mem"}${swap ? " thick" : ""}` });
            }
            lab.set(title, { text: `next: step ${done + 1} of ${STEPS.length}, merge size k = ${k}, distance j = ${j}` });
            stepOut.set(`k ${k}, j ${j}`);
            swapsOut.set(`${swaps} of ${N / 2}`);
        } else {
            lab.set(title, { text: `all ${STEPS.length} steps done` });
            stepOut.set("none");
            swapsOut.set("–");
        }
        let halves = true;
        for (let i = 1; i < N / 2; i++) halves = halves && keys[i - 1] < keys[i] && keys[N / 2 + i - 1] > keys[N / 2 + i];
        // the last merge whose steps are all done: pieces of that size are sorted, in turns up and down
        let piece = 1;
        for (let s = 0; s < done; s++)
            if (STEPS[s].j === 1) piece = STEPS[s].k;
        sortedOut.set(sorted ? "yes" : "not yet", sorted ? "ok" : "bad");
        if (done === STEPS.length && !sorted)
            note.set("All steps are done and the list is not sorted. Without halves that run in opposite directions, a merge does not work.", "bad");
        else if (done === STEPS.length)
            note.set("Sorted. 6 steps of 4 compares, 24 in all, whatever the keys were.", "ok");
        else if (sorted)
            note.set("Sorted already, but the network does not look: it still runs every step.", "ok");
        else if (rule.value === "up")
            note.set("Every compare puts the larger key right, so no piece ever falls. Run the steps and look at the end.");
        else if (done > 0 && STEPS[done - 1].j > 1)
            note.set(`In the middle of a merge to ${STEPS[done - 1].k} keys: blocks of ${STEPS[done - 1].j} are on the right side, the keys inside a block are not in order yet.`);
        else if (piece === 1)
            note.set("Nothing is sorted yet. The first step sorts pairs: up, down, up, down.");
        else if (piece * 2 === N)
            note.set("The left half rises and the right half falls: together a bitonic list. The last merge can start.");
        else
            note.set(`Pieces of ${piece} keys are sorted, in turns up and down. The steps of the next merge join two of them.`);

        taskHalves.reach(rule.value === "rule" && done === 3 && halves);
        taskBreak.reach(done === STEPS.length && !sorted);
    });
});

// The plan of a sort whose count only the GPU knows: a power of two of keys, at least a block; one dispatch that sorts
// every block in shared memory; for each larger merge a dispatch per step of a block's distance or more and one for its
// shorter steps; one that copies the items. The rule of getBlendSortDispatches in src/renderer/blendSort.cpp.
RasmLab.register("sort-plan", function (lab) {
    const svg = lab.svg(760, 330, "The steps of the sort as a triangle: a row for each merge size, a box for each step in it. Boxes of one dispatch are joined.");
    const items = lab.slider({ label: "Items", min: 1, max: 16129, step: 256, value: 1537 });
    const block = lab.choice({ label: "Keys in a block", options: [{ value: 1, label: "1: no shared memory" }, { value: 256, label: "256" }, { value: 1024, label: "1024" }], value: 1024 });
    const sizeOut = lab.readout("keys to sort, with the padding");
    const stepsOut = lab.readout("steps of the network");
    const dispatchesOut = lab.readout("dispatches");
    const note = lab.note();
    const taskMost = lab.task("With blocks of 1024, find the largest count on the slider that still takes 7 dispatches.");
    const taskNext = lab.task("Go one stop further. How many dispatches do 256 more items cost?");
    const taskBare = lab.task("Sort the 1537 items of the start without shared memory.");

    const X = 150;
    const Y = 46;
    const CELL = 34;
    const ROW = 18;
    lab.el(svg, "text", { x: 20, y: 20, class: "title", text: "merge size k" });
    lab.el(svg, "text", { x: X, y: 20, class: "title", text: "its steps, by distance j" });
    const picture = lab.el(svg, "g");

    function log2(v) {
        return Math.round(Math.log(v) / Math.LN2);
    }

    lab.draw(function () {
        const n = items.value;
        const b = block.value;
        let capacity = b;
        while (capacity < n) capacity *= 2;
        const m = log2(capacity);
        const steps = m * (m + 1) / 2;
        let longSteps = 0;
        let localMerges = 0;
        for (let k = 2 * b; k <= capacity; k *= 2) {
            for (let j = k / 2; j >= b; j /= 2) longSteps += 1;
            if (b > 1) localMerges += 1;
        }
        const dispatches = 1 + longSteps + localMerges + 1;

        lab.clear(picture);
        if (b > 1) {
            let stairs = `M${X},${Y}`;
            for (let row = 1; row <= log2(b); row++) stairs += `H${X + row * CELL}V${Y + row * ROW}`;
            lab.el(picture, "path", { d: `${stairs}H${X}Z`, class: "gpu" });
        }
        for (let row = 1; row <= m; row++) {
            const k = 1 << row;
            const y = Y + (row - 1) * ROW;
            lab.el(picture, "text", { x: 110, y: y + 12, class: "end mono small", text: String(k) });
            // the steps of one dispatch are one box
            if (k > b) {
                for (let s = 0; s < row; s++) {
                    const j = k >> (s + 1);
                    if (j >= b) lab.el(picture, "rect", { x: X + s * CELL + 1, y: y + 2, width: CELL - 3, height: ROW - 4, class: "hot" });
                }
                const local = b > 1 ? log2(b) : 0;
                if (local > 0) lab.el(picture, "rect", { x: X + (row - local) * CELL + 1, y: y + 2, width: local * CELL - 3, height: ROW - 4, class: "shader" });
            }
            for (let s = 0; s < row; s++) lab.el(picture, "text", { x: X + (s + 0.5) * CELL, y: y + 13, class: "mid small", text: String(k >> (s + 1)) });
        }
        if (b === 1) lab.el(picture, "text", { x: X + 260, y: 60, class: "small", text: "one dispatch makes the keys, one per box sorts," });
        else lab.el(picture, "text", { x: X + 260, y: 60, class: "small", text: `green: one dispatch sorts every block of ${b}` });
        if (b === 1) lab.el(picture, "text", { x: X + 260, y: 76, class: "small", text: "and one copies the items" });
        else lab.el(picture, "text", { x: X + 260, y: 76, class: "small", text: "each other box: a dispatch of its own" });

        sizeOut.set(`${capacity}`, "mem");
        stepsOut.set(String(steps));
        dispatchesOut.set(String(dispatches), dispatches > 20 ? "bad" : "gpu");
        const padding = capacity - n;
        if (b === 1) note.set(`Every step is a dispatch with a barrier: keys + ${longSteps} steps + copy = ${dispatches} dispatches.`, "bad");
        else note.set(`${padding} padding keys. Block sorts 1 + long steps ${longSteps} + short-step passes ${localMerges} + copy 1 = ${dispatches} dispatches.`);

        taskMost.reach(b === 1024 && dispatches === 7 && n + 256 > capacity);
        taskNext.reach(b === 1024 && n === 4097);
        taskBare.reach(b === 1 && n === 1537);
    });
});
