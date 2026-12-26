// Labs of docs/guides/resource-lifetime.html.

// Two frames in flight and four texture slots. The CPU records frame f; the GPU has finished frame f - 2 and runs
// f - 1. A frame's draws sample the slots it recorded, but a slot is read when the frame runs, so it reads whatever
// the slot holds then. A destroy releases the handle at once and puts "free the image and the slot" on the release
// queue, untagged; the frame end tags it with f; a frame start frees every entry whose frame the GPU has finished.
// With the queue off, the image is freed and the slot is free at the destroy.
RasmLab.register("release-queue", function (lab) {
    const svg = lab.svg(760, 276, "Three frames: done, running on the GPU, recorded by the CPU, each with the textures its draws sample in four slots. Below, what the four slots hold now, and the release queue.");
    lab.button("Create a texture", create);
    lab.button("Next frame", nextFrame);
    lab.button("Start over", function () {
        reset();
        useQueue.set(true);
    });
    const useQueue = lab.toggle({ label: "release queue", value: true });
    const slotOut = lab.readout("free slots");
    const waitOut = lab.readout("waiting in the queue");
    const note = lab.note();
    const taskReuse = lab.task("Destroy T and get a new texture into slot 0, with no red on the way.");
    const taskWrong = lab.task("Turn the queue off, and make a frame draw a texture that it never asked for.");

    const SLOTS = 4;
    const NAMES = "TUVWXYZABCDEFGHIJKLMNOPQRS";
    let frame, owners, held, freedImage, freeSlots, queue, recorded, nextName, lastAction;
    let clean;                                          // no frame has read a wrong or freed texture yet

    function reset() {
        frame = 12;
        owners = ["T", "U", "V", ""];                   // slot -> the live texture that holds it, "" for none
        held = owners.slice();                          // slot -> the texture its descriptor names, "" for never written
        freedImage = [false, false, false, false];      // slot -> its texture's image is already freed
        freeSlots = [3];
        queue = [];                                     // { slot, name, tag }, tag -1 while untagged
        recorded = {};                                  // frame -> the textures its draws sample, per slot
        for (let f = frame - 2; f <= frame; f++) recorded[f] = owners.slice();
        nextName = 3;
        lastAction = "start";
        clean = true;
    }
    reset();

    function free(slot) {
        freedImage[slot] = true;
        freeSlots.push(slot);
    }

    function destroy(slot) {
        const name = owners[slot];
        if (name === "") return;
        owners[slot] = "";
        if (useQueue.value) queue.push({ slot: slot, name: name, tag: -1 });
        else free(slot);
        lastAction = "destroy";
    }

    function create() {
        if (freeSlots.length === 0) { lastAction = "full"; return; }
        const slot = freeSlots.pop();
        const name = NAMES[nextName % NAMES.length];
        nextName += 1;
        owners[slot] = name;
        held[slot] = name;
        freedImage[slot] = false;
        recorded[frame][slot] = recorded[frame][slot] || name;
        lastAction = "create";
    }

    function nextFrame() {
        queue.forEach(function (entry) { if (entry.tag < 0) entry.tag = frame; });
        frame += 1;
        recorded[frame] = owners.slice();
        const done = frame - 2;
        while (queue.length && queue[0].tag <= done) free(queue.shift().slot);
        lastAction = "frame";
    }

    const pictures = lab.el(svg, "g");
    lab.el(svg, "text", { x: 20, y: 162, class: "small title", text: "slots now: click one to destroy its texture" });
    const slotParts = [];
    for (let s = 0; s < SLOTS; s++) {
        const x = 20 + s * 70;
        const rect = lab.el(svg, "rect", { x: x, y: 172, width: 60, height: 44, rx: 3 });
        lab.clickable(rect, `Destroy the texture in slot ${s}`, function () { destroy(s); });
        lab.el(svg, "text", { x: x + 30, y: 190, class: "mid small t-faint", text: `slot ${s}` });
        slotParts.push({ rect: rect, text: lab.el(svg, "text", { x: x + 30, y: 207, class: "mid small" }) });
    }

    lab.draw(function () {
        // Turning the queue off frees what waits in it at once.
        if (!useQueue.value) {
            while (queue.length) free(queue.shift().slot);
        }
        lab.clear(pictures);
        const done = frame - 2;
        const roles = ["done", "the GPU runs it", "the CPU records it"];
        const classes = ["ghost", "gpu", "cpu"];
        let hazard = "";
        let wrongTexture = false;
        for (let k = 0; k < 3; k++) {
            const f = done + k;
            const x = 20 + k * 250;
            const uses = recorded[f];
            lab.el(pictures, "rect", { x: x, y: 16, width: 230, height: 116, rx: 6, class: classes[k] });
            lab.el(pictures, "text", { x: x + 115, y: 38, class: "mid small title", text: `frame ${f}: ${roles[k]}` });
            for (let s = 0; s < SLOTS; s++) {
                const sx = x + 15 + s * 52;
                const name = uses[s];
                const wrong = f > done && name !== "" && (held[s] !== name || freedImage[s]);
                lab.el(pictures, "rect", { x: sx, y: 52, width: 44, height: 40, rx: 3, class: wrong ? "bad" : name ? "mem" : "ghost" });
                lab.el(pictures, "text", { x: sx + 22, y: 77, class: "mid small", text: name || "-" });
                if (wrong && held[s] !== name) wrongTexture = true;
                if (wrong && !hazard) {
                    hazard = held[s] !== name ? `Frame ${f} recorded ${name} in slot ${s}, but the slot now holds ${held[s]}: it draws the wrong texture.`
                                              : `Frame ${f} samples ${name} in slot ${s}, but its image is freed: garbage, or a lost device.`;
                }
            }
            lab.el(pictures, "text", { x: x + 115, y: 116, class: "mid small", text: k === 0 ? "nothing reads them any more" : "its draws read these slots" });
        }
        if (hazard) clean = false;

        slotParts.forEach(function (part, s) {
            const waiting = queue.some(function (entry) { return entry.slot === s; });
            lab.set(part.rect, { class: owners[s] ? "mem pick" : waiting ? "hot" : "ghost" });
            lab.set(part.text, { text: owners[s] || (waiting ? "waits" : "free") });
        });

        lab.el(pictures, "text", { x: 330, y: 162, class: "small title", text: useQueue.value ? "release queue" : "release queue: off" });
        if (!useQueue.value) lab.el(pictures, "text", { x: 330, y: 198, class: "small t-bad", text: "a destroy frees the image and the slot at once" });
        else if (queue.length === 0) lab.el(pictures, "text", { x: 330, y: 198, class: "small t-faint", text: "empty" });
        queue.slice(0, 4).forEach(function (entry, i) {
            const qx = 330 + i * 105;
            lab.el(pictures, "rect", { x: qx, y: 172, width: 96, height: 44, rx: 3, class: "mem" });
            lab.el(pictures, "text", { x: qx + 48, y: 190, class: "mid small", text: `free ${entry.name}, slot ${entry.slot}` });
            lab.el(pictures, "text", { x: qx + 48, y: 207, class: "mid small", text: entry.tag < 0 ? "no value yet" : `waits for ${entry.tag}` });
        });
        lab.el(pictures, "text", { x: 20, y: 252, class: "small", text: `The graphics counter is at ${done}. Each frame start frees the entries whose value is reached.` });

        slotOut.set(String(freeSlots.length));
        waitOut.set(String(queue.length), queue.length ? "mem" : "");
        if (hazard) note.set(hazard, "bad");
        else if (lastAction === "full" && queue.length) note.set("No free slot yet: the destroyed texture's slot waits for the frames that may read it. Press Next frame.", "ok");
        else if (lastAction === "full") note.set("All four slots hold a texture. Destroy one first.", "ok");
        else if (queue.length) note.set(`The handle is gone at once. The image and the slot wait until the GPU has finished frame ${queue[0].tag < 0 ? frame : queue[0].tag}.`, "ok");
        else note.set("Every frame in flight reads the textures it recorded.", "ok");

        taskReuse.reach(clean && owners[0] !== "" && owners[0] !== "T");
        taskWrong.reach(!useQueue.value && wrongTexture);
    });
});

// A pool of 40 units with the allocator of section 6: free ranges sorted by offset, first fit, and a freed range joins
// its free neighbours. It starts with the ranges of that section's picture, and the request is for its mesh E.
RasmLab.register("range-reuse", function (lab) {
    const svg = lab.svg(760, 190, "A pool drawn as a bar of 40 units: ranges in use, labelled with their names, and free holes. Below, the free list by offset.");
    const CAPACITY = 40;
    const X0 = 20;
    const UNIT = 18;            // pixels per unit
    const BIG = 14;
    const MAX_RANGES = 14;
    let free = [];              // { offset, size }, sorted by offset
    let live = [];              // { offset, size, name }
    let made = 0;
    let last = "start";

    lab.button(`Request ${BIG}`, function () { add(BIG); });
    lab.button("Add a small range", function () { add(3 + (made * 7 + 3) % 6); });
    lab.button("Start over", reset);
    const freeOut = lab.readout("units free in all");
    const largestOut = lab.readout("largest free range");
    const note = lab.note();
    const taskFail = lab.task(`Make the request for ${BIG} fail although ${BIG} or more units are free.`);
    const taskFit = lab.task("Then free one more range, so that the same request fits.");
    let failed = false;

    function allocate(size) {
        for (let i = 0; i < free.length; i++) {
            if (free[i].size < size) continue;
            const offset = free[i].offset;
            if (free[i].size === size) free.splice(i, 1);
            else free[i] = { offset: offset + size, size: free[i].size - size };
            return offset;
        }
        return -1;
    }

    function release(offset, size) {
        let i = 0;
        while (i < free.length && free[i].offset < offset) i++;
        let range = { offset: offset, size: size };
        if (i > 0 && free[i - 1].offset + free[i - 1].size === offset) {
            range = { offset: free[i - 1].offset, size: free[i - 1].size + size };
            free.splice(i - 1, 1);
            i -= 1;
        }
        if (i < free.length && range.offset + range.size === free[i].offset) {
            range.size += free[i].size;
            free.splice(i, 1);
        }
        free.splice(i, 0, range);
    }

    function add(size) {
        const offset = allocate(size);
        last = offset < 0 ? "refused" : "added";
        lastSize = size;
        if (offset < 0) return;
        live.push({ offset: offset, size: size, name: String.fromCharCode(65 + made % 26) });
        live.sort(function (a, b) { return a.offset - b.offset; });
        made += 1;
    }
    let lastSize = 0;

    function reset() {
        free = [{ offset: 0, size: CAPACITY }];
        live = [];
        made = 0;
        [8, 6, 5, 9].forEach(add);
        last = "start";
    }
    reset();

    lab.el(svg, "text", { x: X0, y: 22, class: "small title", text: "the pool, 40 units" });
    lab.el(svg, "rect", { x: X0, y: 34, width: CAPACITY * UNIT, height: 44, class: "ghost" });
    for (let u = 0; u <= CAPACITY; u += 10) {
        lab.el(svg, "text", { x: X0 + u * UNIT, y: 96, class: "mid small t-faint", text: String(u) });
    }
    lab.el(svg, "text", { x: X0, y: 128, class: "small title", text: "free list, by offset" });
    const parts = [];
    for (let i = 0; i < MAX_RANGES; i++) {
        const rect = lab.el(svg, "rect", { x: 0, y: 34, width: 0, height: 44 });
        lab.clickable(rect, `Free range ${i + 1}`, function () {
            const range = live[i];
            if (!range) return;
            live.splice(i, 1);
            release(range.offset, range.size);
            last = "freed";
        });
        parts.push({ rect: rect, text: lab.el(svg, "text", { x: 0, y: 61, class: "mid small" }) });
    }
    const list = lab.el(svg, "g");

    lab.draw(function () {
        parts.forEach(function (part, i) {
            const range = live[i];
            if (!range) {
                lab.set(part.rect, { class: "hide" });
                lab.set(part.text, { text: "" });
                return;
            }
            lab.set(part.rect, { x: X0 + range.offset * UNIT, width: range.size * UNIT, class: range.size === BIG ? "accent pick" : "mem pick" });
            lab.set(part.text, { x: X0 + (range.offset + range.size / 2) * UNIT, text: `${range.name} ${range.size}` });
        });
        lab.clear(list);
        free.slice(0, 8).forEach(function (range, i) {
            const x = X0 + i * 90;
            lab.el(list, "rect", { x: x, y: 138, width: 84, height: 36, rx: 3, class: "ghost" });
            lab.el(list, "text", { x: x + 42, y: 153, class: "mid small", text: `at ${range.offset}` });
            lab.el(list, "text", { x: x + 42, y: 167, class: "mid small", text: `size ${range.size}` });
        });
        if (!free.length) lab.el(list, "text", { x: X0, y: 158, class: "small t-faint", text: "empty: the pool is full" });

        let total = 0;
        let largest = 0;
        free.forEach(function (range) { total += range.size; largest = Math.max(largest, range.size); });
        const fragmented = largest < BIG && total >= BIG;
        freeOut.set(String(total));
        largestOut.set(String(largest), fragmented ? "bad" : "");
        if (last === "refused" && total >= lastSize) note.set(`No hole of ${lastSize}: ${total} units are free, but the largest hole has ${largest}. This is fragmentation.`, "bad");
        else if (last === "refused") note.set(`A request for ${lastSize} fails: only ${total} units are free. The pool is really full.`, "bad");
        else if (last === "added") note.set(`The first hole of ${lastSize} units or more took the request.`, "ok");
        else if (last === "freed") note.set(free.length === 1 ? "All free space is one range." : `The free space is in ${free.length} holes. A freed range joins its free neighbours.`, "ok");
        else note.set("Four meshes, and 12 free units at the end.", "ok");

        if (last === "refused" && lastSize === BIG && total >= BIG) failed = true;
        taskFail.reach(failed);
        taskFit.reach(failed && last === "added" && lastSize === BIG);
    });
});
