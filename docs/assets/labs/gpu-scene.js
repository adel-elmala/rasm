// Labs of docs/guides/gpu-scene.html.

// A small instance table: the CPU copy and the two frame-slot buffers. It follows GpuTable (setRow marks a row
// dirty in both slots, upload sends one slot's dirty rows as merged ranges), the row allocation of syncGpuScene
// (nothing is freed here, so first fit takes the next free row) and its motion rule: the sync after a move writes the
// rows again, with previousWorld = world.
RasmLab.register("table-sync", function (lab) {
    const CAPACITY = 8;
    const ROW_BYTES = 164;          // sizeof(gfx::InstanceData)
    const SLOTS = 2;
    const CELL_X = 170;
    const CELL_STEP = 72;
    const CELL_W = 66;
    const CELL_H = 54;
    const ROW_Y = [36, 106, 176];

    const svg = lab.svg(760, 262, "An instance table of 8 rows of 164 bytes, three times: the CPU copy, the buffer of frame slot 0 and the buffer of frame slot 1. Each row shows its entity, its position x and the x part of its motion. Rows that a buffer has not received yet are marked dirty.");

    // ---- the state, with the names of the code
    const entities = [];            // { name, subMeshes, x, syncedX, movedSync, firstInstance, instanceCount }
    const waitingForMesh = [];      // indices into entities
    let movedEntities = [];
    let settlingEntities = [];
    const shadow = [];              // the CPU copy: { entity, x, previous } per row; previous: previousWorld[0].w
    const buffers = [[], []];       // what each slot's buffer holds
    const dirtySlots = [];
    const dirtyRows = [[], []];
    let used = 0;
    let syncCount = 0;
    let frameCount = 0;
    let frame = 1;
    let movedE2 = false;
    let last = null;                // the last frame: { frame, slot, rows, ranges, settled }
    let error = "";
    let hint = "";
    for (let row = 0; row < CAPACITY; row++) {
        shadow.push(null);
        buffers[0].push(null);
        buffers[1].push(null);
        dirtySlots.push(0);
    }

    function setRow(row, data) {
        shadow[row] = data;
        for (let i = 0; i < SLOTS; i++) {
            const bit = 1 << i;
            if ((dirtySlots[row] & bit) === 0) dirtyRows[i].push(row);
            dirtySlots[row] |= bit;
        }
    }

    // Sends the slot's dirty rows, neighbours merged into one range. Returns the rows and the ranges.
    function upload(slot) {
        const rows = dirtyRows[slot].slice().sort(function (a, b) { return a - b; });
        const ranges = [];
        rows.forEach(function (row, k) {
            if (k === 0 || row !== rows[k - 1] + 1) ranges.push({ first: row, count: 0 });
            ranges[ranges.length - 1].count += 1;
            buffers[slot][row] = shadow[row];
            dirtySlots[row] &= ~(1 << slot);
        });
        dirtyRows[slot] = [];
        return { rows: rows, ranges: ranges };
    }

    function writeInstanceRows(entity, moved) {
        if (entity.instanceCount === 0) return;
        if (moved && entity.movedSync !== syncCount) {
            entity.movedSync = syncCount;
            movedEntities.push(entity);
        }
        for (let i = 0; i < entity.instanceCount; i++) {
            setRow(entity.firstInstance + i, { entity: entity.name, x: entity.x, previous: entity.syncedX - entity.x });
        }
    }

    function createEntity() {
        const index = entities.length;
        entities.push({ name: `e${index + 1}`, subMeshes: index % 2 === 0 ? 2 : 1, x: 0, syncedX: 0, movedSync: -1, firstInstance: 0, instanceCount: 0 });
        waitingForMesh.push(index);
        error = "";
        hint = "";
    }

    function updateTransform(row) {
        error = "";
        hint = "";
        if (!shadow[row]) {
            hint = `Row ${row} is empty: no entity owns it yet.`;
            return;
        }
        const entity = entities.filter(function (e) { return e.name === shadow[row].entity; })[0];
        entity.x += 1;
        if (entity.name === "e2") movedE2 = true;
        writeInstanceRows(entity, true);
    }

    function syncGpuScene() {
        const sync = syncCount++;
        const settled = [];
        settlingEntities.forEach(function (entity) {
            if (entity.movedSync === sync) return;
            writeInstanceRows(entity, false);
            settled.push(entity.name);
        });
        movedEntities.forEach(function (entity) { entity.syncedX = entity.x; });
        settlingEntities = movedEntities;
        movedEntities = [];

        // Every mesh is ready here, so each entity leaves the list; the last one takes its place, as in the code.
        while (waitingForMesh.length) {
            const entity = entities[waitingForMesh[0]];
            if (entity.subMeshes > CAPACITY - used) {
                error = `The table is full: ${entity.name} needs ${entity.subMeshes} ${entity.subMeshes === 1 ? "row" : "rows"}, and ${used} of ${CAPACITY} are in use. The sync logs an error, and ${entity.name} is never drawn.`;
            } else {
                entity.firstInstance = used;
                entity.instanceCount = entity.subMeshes;
                used += entity.subMeshes;
                writeInstanceRows(entity, false);
            }
            const back = waitingForMesh.pop();
            if (waitingForMesh.length) waitingForMesh[0] = back;
        }
        const sent = upload(frameCount);
        return { rows: sent.rows, ranges: sent.ranges, settled: settled };
    }

    function nextFrame() {
        error = "";
        hint = "";
        const sent = syncGpuScene();
        last = { frame: frame, slot: frameCount, rows: sent.rows, ranges: sent.ranges, settled: sent.settled };
        frameCount = (frameCount + 1) % SLOTS;
        frame += 1;
    }

    // two entities that both slots already hold
    createEntity();
    createEntity();
    nextFrame();
    nextFrame();

    // ---- the picture
    lab.el(svg, "text", { x: 10, y: ROW_Y[0] + 22, class: "title", text: "CPU copy" });
    lab.el(svg, "text", { x: 10, y: ROW_Y[0] + 38, class: "small", text: "click a row to move it" });
    const status = [];
    for (let i = 0; i < SLOTS; i++) {
        lab.el(svg, "text", { x: 10, y: ROW_Y[i + 1] + 22, class: "title", text: `Instance Table ${i}` });
        status.push(lab.el(svg, "text", { x: 10, y: ROW_Y[i + 1] + 38, class: "small" }));
    }
    const cells = [];               // cells[line][row] = { box, name, value, previous }
    for (let line = 0; line < 3; line++) {
        cells.push([]);
        for (let row = 0; row < CAPACITY; row++) {
            const x = CELL_X + row * CELL_STEP;
            const mid = x + CELL_W / 2;
            if (line === 0) {
                lab.el(svg, "text", { x: mid, y: 14, class: "mid small", text: `row ${row}` });
                lab.el(svg, "text", { x: mid, y: 28, class: "mid small t-faint", text: `byte ${row * ROW_BYTES}` });
            }
            const box = lab.el(svg, "rect", { x: x, y: ROW_Y[line], width: CELL_W, height: CELL_H, rx: 4 });
            const name = lab.el(svg, "text", { x: mid, y: ROW_Y[line] + 16, class: "mid mono" });
            const value = lab.el(svg, "text", { x: mid, y: ROW_Y[line] + 32, class: "mid small" });
            const previous = lab.el(svg, "text", { x: mid, y: ROW_Y[line] + 47, class: "mid small" });
            cells[line].push({ box: box, name: name, value: value, previous: previous });
        }
    }
    cells[0].forEach(function (cell, row) {
        lab.clickable(cell.box, `Move the entity of row ${row} (updateTransform)`, function () { updateTransform(row); });
    });
    const waitingText = lab.el(svg, "text", { x: 10, y: 252, class: "mono" });
    const countText = lab.el(svg, "text", { x: 740, y: 252, class: "end mono" });

    lab.button("createEntity", createEntity);
    lab.button("Next frame", nextFrame);
    const frameOut = lab.readout("the next frame, and its slot (frameCount)");
    const sentOut = lab.readout("uploaded by the last frame");
    const dirtyOut = lab.readout("dirty rows: slot 0 / slot 1");
    const note = lab.note();
    const taskClean = lab.task("Move e2 once, then press \"Next frame\" until the note says clean. Count the frames.");
    const taskRanges = lab.task("Make one frame send two separate ranges, with clean rows between them.");
    const taskFull = lab.task("Fill the table until an entity finds no room.");

    function rowList(rows) {
        const parts = [];
        rows.forEach(function (row, k) {
            if (k > 0 && row === rows[k - 1] + 1) parts[parts.length - 1].to = row;
            else parts.push({ from: row, to: row });
        });
        const text = parts.map(function (p) { return p.from === p.to ? String(p.from) : `${p.from}–${p.to}`; }).join(", ");
        return `${rows.length === 1 ? "Row" : "Rows"} ${text}`;
    }

    function setCell(cell, data, dirty) {
        lab.set(cell.name, { text: data ? data.entity : (dirty ? "–" : "") });
        lab.set(cell.value, { text: data ? `x = ${data.x}` : (dirty ? "no data" : "") });
        lab.set(cell.previous, { text: data ? `prev ${String(data.previous).replace("-", "−")}` : "" });
    }

    lab.draw(function () {
        for (let row = 0; row < CAPACITY; row++) {
            lab.set(cells[0][row].box, { class: shadow[row] ? "cpu pick" : "zone pick" });
            setCell(cells[0][row], shadow[row], false);
            for (let i = 0; i < SLOTS; i++) {
                const cell = cells[i + 1][row];
                const held = buffers[i][row];
                const dirty = (dirtySlots[row] & (1 << i)) !== 0;
                const fresh = last.slot === i && last.rows.indexOf(row) >= 0;
                lab.set(cell.box, { class: dirty ? "accent" : (fresh ? "ok" : (held ? "mem" : "zone")) });
                setCell(cell, held, dirty);
            }
        }
        for (let i = 0; i < SLOTS; i++) {
            const next = i === frameCount;
            lab.set(status[i], { class: next ? "small t-hot" : "small t-gpu", text: next ? `frame ${frame} writes it next` : `frame ${last.frame} draws from it` });
        }
        const waiting = waitingForMesh.map(function (index) { return entities[index].name; });
        lab.set(waitingText, { text: `entitiesWaitingForMesh: ${waiting.length ? waiting.join(", ") : "empty"}` });
        lab.set(countText, { text: `rows in use: ${used} of ${CAPACITY}` });

        const both = [];
        const one = [];
        for (let row = 0; row < CAPACITY; row++) {
            if (dirtySlots[row] === 3) both.push(row);
            else if (dirtySlots[row] !== 0) one.push(row);
        }
        const clean = both.length + one.length === 0;
        const bytes = last.rows.length * ROW_BYTES;
        frameOut.set(`${frame} · slot ${frameCount}`);
        if (last.ranges.length === 0) sentOut.set("nothing");
        else if (last.ranges.length === 1) sentOut.set(`${bytes} B at byte ${last.ranges[0].first * ROW_BYTES}`, "ok");
        else sentOut.set(`${bytes} B in ${last.ranges.length} ranges`, "ok");
        dirtyOut.set(`${dirtyRows[0].length} / ${dirtyRows[1].length}`, clean ? "ok" : "");

        taskClean.reach(movedE2 && clean && !waiting.length);
        taskRanges.reach(last.ranges.length > 1);
        taskFull.reach(error !== "");

        if (error) note.set(error, "bad");
        else if (hint) note.set(hint);
        else if (waiting.length) note.set(`${waiting.join(", ")} ${waiting.length === 1 ? "waits" : "wait"} for rows. The next syncGpuScene gives rows to an entity whose mesh is ready, and writes them with setRow.`);
        else if (both.length) note.set(`${rowList(both)} changed on the CPU, and both buffers still hold the old data. Frame ${frame} brings slot ${frameCount} up to date.`);
        else if (one.length && last.settled.length) note.set(`${last.settled.join(", ")} stopped, so the sync wrote the rows again with prev 0. Slot ${frameCount} still holds the motion of the move, and frame ${frame} replaces it.`);
        else if (one.length) note.set(`${rowList(one)}: slot ${frameCount} still holds the old data. That is safe, because frame ${frame} uploads it before it draws from slot ${frameCount}.`);
        else note.set("Clean: both buffers equal the CPU copy. A frame uploads nothing now.", "ok");
    });
});
