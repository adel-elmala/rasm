// Labs of docs/guides/metal.html.

// Section 6: the same struct in C++'s scalar layout and in MSL's own layout. Scalar: a vector is aligned to its
// component (4 bytes for floats, 8 for a 64-bit integer) and a float3 is 12 bytes. MSL: a float2 is aligned to 8, a
// float3 is 16 bytes aligned to 16, a float4 16; packed_float3 is 12 bytes aligned to 4. A struct's size is rounded up
// to its largest alignment in both. Fields whose offsets differ are drawn red: a shader that reads the CPU's bytes with
// MSL's struct reads the wrong ones.
RasmLab.register("metal-struct-layout", function (lab) {
    const TYPES = {
        float: { scalar: [4, 4], msl: [4, 4], packed: [4, 4] },
        uint: { scalar: [4, 4], msl: [4, 4], packed: [4, 4] },
        float2: { scalar: [8, 4], msl: [8, 8], packed: [8, 8] },
        float3: { scalar: [12, 4], msl: [16, 16], packed: [12, 4] },
        float4: { scalar: [16, 4], msl: [16, 16], packed: [16, 16] },
        uint64: { scalar: [8, 8], msl: [8, 8], packed: [8, 8] }
    };
    const STRUCTS = {
        sphere: [["float3", "center"], ["float", "rad"]],
        vertex: [["float3", "normal"], ["float2", "uv"], ["uint", "rgba"]],
        bounds: [["float3", "min"], ["uint", "flag"], ["float3", "max"], ["uint", "idx"], ["uint64", "address"]]
    };
    const LEFT = 120;
    const BYTE = 9.5;
    const svg = lab.svg(760, 250, "Two rows of bytes, 4-byte ticks: the struct as C++ lays it out, and as MSL lays it out. Each field is a box at its offset, padding is shaded, and dashed lines join each field's two places; a field at another offset in MSL is red.");

    function row(y, title, sub) {
        lab.el(svg, "text", { x: 20, y: y + 18, class: "small title", text: title });
        lab.el(svg, "text", { x: 20, y: y + 33, class: "small t-faint", text: sub });
        let d = "";
        for (let b = 0; b <= 64; b += 4)
            d += `M${LEFT + b * BYTE},${y - 4}V${y + 48}`;
        lab.el(svg, "path", { d: d, class: "grid" });
        return lab.el(svg, "g", {});
    }
    const scalarRow = row(40, "C++ (scalar)", "CPU writes");
    const mslRow = row(150, "MSL", "shader reads");
    const links = lab.el(svg, "g", {});
    for (let b = 0; b <= 64; b += 16)
        lab.el(svg, "text", { x: LEFT + b * BYTE, y: 24, class: "mid small t-faint", text: String(b) });
    lab.el(svg, "text", { x: LEFT + 32 * BYTE, y: 238, class: "mid small t-faint", text: "byte offset; ticks every 4 bytes" });

    const which = lab.choice({
        label: "Struct",
        options: [{ value: "sphere", label: "float3 + float" }, { value: "vertex", label: "float3, float2, uint" }, { value: "bounds", label: "two float3, uints, a uint64" }],
        value: "sphere"
    });
    const packed = lab.toggle({ label: "MSL uses packed_float3", value: false });
    const scalarOut = lab.readout("C++ size (bytes)");
    const mslOut = lab.readout("MSL size (bytes)");
    const movedOut = lab.readout("fields moved");
    const note = lab.note();
    const sameTask = lab.task("Make both rows the same: no field moved, and equal sizes.");
    const notEnoughTask = lab.task("Find the struct that packed_float3 does not repair.");
    const farTask = lab.task("Make MSL look for the 64-bit address 24 bytes too far.");

    function layout(fields, rule) {
        let offset = 0;
        let align = 1;
        const placed = fields.map(function (field) {
            const sa = TYPES[field[0]][rule];
            offset = Math.ceil(offset / sa[1]) * sa[1];
            const at = offset;
            offset += sa[0];
            align = Math.max(align, sa[1]);
            return { type: field[0], name: field[1], offset: at, size: sa[0] };
        });
        return { fields: placed, size: Math.ceil(offset / align) * align };
    }

    function drawRow(group, y, result, other) {
        lab.clear(group);
        lab.el(group, "rect", { x: LEFT, y: y, width: result.size * BYTE, height: 44, rx: 3, class: "shade" });
        result.fields.forEach(function (field, i) {
            const moved = other && other.fields[i].offset !== field.offset;
            lab.el(group, "rect", { x: LEFT + field.offset * BYTE + 1, y: y, width: field.size * BYTE - 2, height: 44, rx: 3, class: moved ? "bad" : "mem" });
            lab.el(group, "text", { x: LEFT + (field.offset + field.size / 2) * BYTE, y: y + 19, class: "mid small mono", text: field.name });
            lab.el(group, "text", { x: LEFT + (field.offset + field.size / 2) * BYTE, y: y + 35, class: "mid small t-faint", text: "@" + field.offset });
        });
    }

    lab.draw(function () {
        const fields = STRUCTS[which.value];
        const scalar = layout(fields, "scalar");
        const msl = layout(fields, packed.value ? "packed" : "msl");
        drawRow(scalarRow, 40, scalar, null);
        drawRow(mslRow, 150, msl, scalar);
        lab.clear(links);
        let moved = 0;
        msl.fields.forEach(function (field, i) {
            const from = scalar.fields[i];
            if (from.offset !== field.offset)
                ++moved;
            lab.el(links, "line", { x1: LEFT + from.offset * BYTE + 3, y1: 86, x2: LEFT + field.offset * BYTE + 3, y2: 148, class: "arrow dashed" + (from.offset !== field.offset ? " bad" : "") });
        });
        sameTask.reach(moved === 0 && msl.size === scalar.size);
        notEnoughTask.reach(packed.value && moved > 0);
        farTask.reach(msl.fields.some(function (field, i) { return field.type === "uint64" && field.offset - scalar.fields[i].offset === 24; }));
        scalarOut.set(String(scalar.size));
        mslOut.set(String(msl.size), msl.size === scalar.size ? "ok" : "bad");
        movedOut.set(String(moved), moved === 0 ? "ok" : "bad");
        if (moved === 0 && msl.size === scalar.size)
            note.set("Same bytes: the shader's struct reads what the CPU wrote.", "ok");
        else if (moved === 0)
            note.set(`Same offsets, but MSL's struct is ${msl.size} bytes and the CPU's ${scalar.size}: the second element of an array starts in the wrong place.`, "bad");
        else {
            const first = msl.fields.find(function (field, i) { return field.offset !== scalar.fields[i].offset; });
            const before = msl.fields[msl.fields.indexOf(first) - 1];
            const why = first.type === "float2" || first.type === "float4" ? `MSL aligns a ${first.type} to ${TYPES[first.type].msl[1]} bytes` : before && before.type === "float3" && !packed.value ? "the float3 before it takes 16 bytes in MSL" : "a field before it moved";
            note.set(`${moved} field${moved > 1 ? "s" : ""} moved: ${first.name} is at byte ${first.offset} in MSL and ${scalar.fields[msl.fields.indexOf(first)].offset} in C++, because ${why}.`, "bad");
        }
    });
});
