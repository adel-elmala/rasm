// Labs of docs/guides/library-copies.html.

// Two copies of Dear ImGui 1.92.6 (64-bit) and one context, made by copy A. Each copy places the context's members by
// its own headers: ImGuiIO is 3000 bytes, or 3032 with the old fields (IMGUI_DISABLE_OBSOLETE_FUNCTIONS off), and
// every member after it moves with it. IMGUI_USE_WCHAR32 makes ImWchar 4 bytes and changes none of the sizes the
// check compares. Offsets and sizes were read with offsetof and sizeof from the library's headers.
// The check is RASM's findUiLayoutMismatch: the version, then six sizes, in this order.
RasmLab.register("copy-layout", function (lab) {
    const taskPass = lab.task("Make the check pass. Do not change copy B.");
    const taskLucky = lab.task("Give copy A its old fields again, and find a field that B still reads right.");
    const taskFooled = lab.task("Make the check pass while B still reads something wrong.");

    const svg = lab.svg(760, 250, "Two bars: bytes 3000 to 3560 of the context as copy A lays it out, and as copy B does. An arrow goes from the field copy B reads to what copy A keeps at that byte.");
    const oldA = lab.toggle({ label: "copy A has the old fields", value: true });
    const buildB = lab.choice({
        label: "copy B",
        options: [{ value: "old", label: "old fields" }, { value: "new", label: "no old fields" }, { value: "wide", label: "no old fields, 4-byte characters" }],
        value: "new",
    });
    const field = lab.choice({ label: "B reads", options: ["typed characters", "texture list", "font size", "window color"], value: "window color" });
    const readOut = lab.readout("B reads at byte");
    const keptOut = lab.readout("A keeps there");
    const checkOut = lab.readout("the check");
    const note = lab.note();

    const X0 = 90;
    const FIRST = 3000;
    const LAST = 3560;
    const SCALE = 650 / (LAST - FIRST);
    const IO_START = 40;
    const PLATFORM_IO = 96;
    const COLORS = 308; // in ImGuiStyle
    const COLOR_NAMES = ["text color", "disabled text color", "window color", "child color", "popup color"];

    // Members of ImGuiPlatformIO and the first ones of ImGuiStyle: [offset, name].
    const PLATFORM_FIELDS = [[0, "clipboard callbacks"], [24, "open-link callback"], [40, "input method callback"], [48, "input method pointer"], [56, "decimal point"], [60, "largest texture width"], [64, "largest texture height"], [72, "render state pointer"], [80, "texture list"]];
    const STYLE_FIELDS = [[0, "font size"], [4, "font scales"], [12, "alpha"], [16, "alpha of disabled items"], [20, "window padding"], [28, "window rounding"], [32, "window border size"], [36, "more sizes"]];

    // One copy's idea of the context, from what it was compiled with.
    function build(oldFields, wide) {
        const io = 3000 + (oldFields ? 32 : 0);
        const platform = IO_START + io;
        const style = platform + PLATFORM_IO;
        return {
            old: oldFields,
            wchar: wide ? 4 : 2,
            platform: platform,
            style: style,
            at: { "typed characters": IO_START + 2984, "texture list": platform + 80, "font size": style, "window color": style + COLORS + 2 * 16 },
            sizes: [["ImGuiIO", io], ["ImGuiStyle", 1296], ["ImVec2", 8], ["ImVec4", 16], ["ImDrawVert", 20], ["ImDrawIdx", 2]],
        };
    }

    function lastBefore(fields, offset) {
        let name = "";
        for (const f of fields) {
            if (offset >= f[0]) name = f[1];
        }
        return name;
    }

    // What copy keeps at a byte of the context.
    function keptAt(copy, offset) {
        if (offset >= copy.style + COLORS) return COLOR_NAMES[Math.floor((offset - copy.style - COLORS) / 16)];
        if (offset >= copy.style) return lastBefore(STYLE_FIELDS, offset - copy.style);
        if (offset >= copy.platform) return lastBefore(PLATFORM_FIELDS, offset - copy.platform);
        return offset >= 3040 ? "old fields" : "typed characters";
    }

    lab.el(svg, "text", { x: 10, y: 18, class: "small t-faint", text: "bytes 3000 to 3560 of the context, to scale →" });
    lab.el(svg, "text", { x: 10, y: 60, class: "title", text: "copy A" });
    lab.el(svg, "text", { x: 10, y: 194, class: "title", text: "copy B" });
    const barA = lab.el(svg, "g");
    const barB = lab.el(svg, "g");
    const arrow = lab.el(svg, "path", { d: "", class: "arrow", "marker-end": "url(#ah)" });
    const label = lab.el(svg, "text", { x: 0, y: 130, class: "small", text: "" });
    const label2 = lab.el(svg, "text", { x: 0, y: 146, class: "small", text: "" });

    function x(offset) {
        return X0 + (offset - FIRST) * SCALE;
    }

    function drawBar(group, copy, y, namesY) {
        lab.clear(group);
        const colors = copy.style + COLORS;
        const parts = [[FIRST, 3040, "cpu", "IO"], [copy.platform, copy.style, "mem", "PlatformIO"], [copy.style, colors, "gpu", "Style: sizes"]];
        if (copy.old) parts.push([3040, copy.platform, "accent", ""]);
        for (let c = 0; colors + c * 16 < LAST; ++c)
            parts.push([colors + c * 16, Math.min(LAST, colors + (c + 1) * 16), c === 2 ? "shader" : "gpu", ""]);
        for (const p of parts) {
            lab.el(group, "rect", { x: x(p[0]), y: y, width: (p[1] - p[0]) * SCALE, height: 34, class: p[2] });
            if (p[3] !== "") lab.el(group, "text", { x: (x(p[0]) + x(p[1])) / 2, y: y + 21, class: "mid small", text: p[3] });
        }
        if (copy.old) lab.el(group, "text", { x: (x(3040) + x(copy.platform)) / 2, y: namesY, class: "mid small", text: "old fields" });
        lab.el(group, "text", { x: x(copy.style), y: namesY, class: "mid small t-faint", text: `Style at ${copy.style}` });
        lab.el(group, "text", { x: x(colors) - 6, y: namesY, class: "end small t-faint", text: "colors" });
        lab.el(group, "text", { x: x(colors + 40), y: namesY, class: "mid small", text: "window" });
    }

    lab.draw(function () {
        const a = build(oldA.value, false);
        const b = build(buildB.value === "old", buildB.value === "wide");
        drawBar(barA, a, 40, 34);
        drawBar(barB, b, 174, 224);

        const offset = b.at[field.value];
        const samePlace = offset === a.at[field.value];
        const narrow = field.value === "typed characters" && a.wchar !== b.wchar;
        const right = samePlace && !narrow;
        const kept = keptAt(a, offset);
        const px = x(offset) + 3;
        const left = px > 420;
        const cls = (left ? "end small" : "small") + (right ? " t-ok" : " t-bad");
        lab.set(arrow, { d: `M${px},174 V74`, class: right ? "arrow ok" : "arrow bad", "marker-end": right ? "url(#ah-ok)" : "url(#ah-bad)" });
        lab.set(label, { x: left ? px - 8 : px + 8, class: cls, text: `B reads its ${field.value} at byte ${offset}` });
        lab.set(label2, { x: left ? px - 8 : px + 8, class: cls, text: narrow ? `A wrote ${a.wchar} bytes per character, B reads ${b.wchar}` : right ? "A keeps it there" : `A keeps its ${kept} there` });

        const mismatch = a.sizes.findIndex(function (s, i) { return s[1] !== b.sizes[i][1]; });
        const passes = mismatch < 0;
        readOut.set(String(offset));
        keptOut.set(narrow ? `${kept}, ${a.wchar} B each` : kept, right ? "ok" : "bad");
        checkOut.set(passes ? "passes" : `${b.sizes[mismatch][0]}: ${b.sizes[mismatch][1]} ≠ ${a.sizes[mismatch][1]}`, passes ? "ok" : "bad");
        taskPass.reach(passes && buildB.value === "new");
        taskLucky.reach(oldA.value && buildB.value === "new" && right);
        taskFooled.reach(passes && !right);

        if (passes && !right)
            note.set(`The version and all six sizes are equal, so the check passes. But a character is ${b.wchar} bytes in B and ${a.wchar} in A: two typed letters become one wrong one. No size in the list shows it.`, "bad");
        else if (passes && b.wchar !== a.wchar)
            note.set("This read is right, and the check passes. But the copies were not built the same way: look at the typed characters.", "bad");
        else if (passes)
            note.set("Both copies place every field at the same byte: copy B may use copy A's context.", "ok");
        else if (right)
            note.set("This field sits before the old fields, so it is at the same byte in both copies. Everything after ImGuiIO is 32 bytes off. The check refuses the pair, and it is right to do so.", "bad");
        else
            note.set(`B takes A's ${kept} for its own ${field.value}. The check stops the pair before the first call: ImGuiIO is ${b.sizes[0][1]} bytes in B and ${a.sizes[0][1]} in A.`, "bad");
    });
});
