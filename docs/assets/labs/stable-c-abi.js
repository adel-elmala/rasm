// Labs of docs/guides/stable-c-abi.html.

// A config struct over three minor versions: 1.0 has a and b, 1.1 adds c, 1.2 adds d. The program passes the struct
// of its header with size = sizeof; the library copies the bytes both know and treats the rest as the call kind says.
RasmLab.register("struct-versions", function (lab) {
    const svg = lab.svg(760, 236, "A struct over three versions: the fields the program sends, and what the library does with each field of its own struct.");
    const FIELDS = [
        { name: "size", since: 0, bytes: 4 },
        { name: "a", since: 0, bytes: 4 },
        { name: "b", since: 0, bytes: 4 },
        { name: "c", since: 1, bytes: 4 },
        { name: "d", since: 2, bytes: 4 },
    ];
    const VERSIONS = ["1.0", "1.1", "1.2"];
    // What each side holds before the call. The object was made with create, then a newer tool set c and d.
    const SENT = { create: { a: 5, b: 7, c: 9, d: 2 }, update: { a: 6, b: 7, c: 9, d: 2 } };
    const DEFAULTS = { a: 0, b: 0, c: 3, d: 4 };
    const OBJECT = { create: DEFAULTS, update: { a: 5, b: 7, c: 8, d: 6 }, get: { a: 6, b: 7, c: 8, d: 6 } };
    const X = 150;
    const W = 110;

    const program = lab.choice({ label: "Program built with", options: VERSIONS, value: "1.0" });
    const library = lab.choice({ label: "Library", options: VERSIONS, value: "1.2" });
    const kind = lab.choice({ label: "Call", options: ["create", "update", "get"], value: "create" });
    const sizeOut = lab.readout("size the program sets");
    const bytesOut = lab.readout("field bytes copied");
    const resultOut = lab.readout("result");
    const note = lab.note();
    const refuseTask = lab.task("Find a pair that the library must refuse.");
    const keepTask = lab.task("Let an old program change a, and keep both of the newer tool's values, c = 8 and d = 6.");
    const getTask = lab.task("Make the library write exactly 12 bytes of fields into the program's struct.");

    lab.el(svg, "text", { x: 20, y: 46, class: "title", text: "program" });
    lab.el(svg, "text", { x: 20, y: 62, class: "small", text: "its struct" });
    lab.el(svg, "text", { x: 20, y: 146, class: "title", text: "library" });
    lab.el(svg, "text", { x: 20, y: 162, class: "small", text: "after the call" });

    const top = [];
    const bottom = [];
    FIELDS.forEach(function (field, i) {
        const x = X + i * W;
        top.push({
            rect: lab.el(svg, "rect", { x: x, y: 30, width: W - 6, height: 36 }),
            text: lab.el(svg, "text", { x: x + (W - 6) / 2, y: 53, class: "mid mono" }),
        });
        bottom.push({
            rect: lab.el(svg, "rect", { x: x, y: 130, width: W - 6, height: 36 }),
            text: lab.el(svg, "text", { x: x + (W - 6) / 2, y: 153, class: "mid mono" }),
            arrow: lab.el(svg, "line", { x1: x + (W - 6) / 2, y1: 68, x2: x + (W - 6) / 2, y2: 126 }),
            what: lab.el(svg, "text", { x: x + (W - 6) / 2, y: 186, class: "mid small" }),
        });
    });
    const footer = lab.el(svg, "text", { x: 380, y: 222, class: "mid small" });

    lab.draw(function () {
        const p = VERSIONS.indexOf(program.value);
        const l = VERSIONS.indexOf(library.value);
        const size = FIELDS.filter(function (f) { return f.since <= p; }).reduce(function (s, f) { return s + f.bytes; }, 0);
        // Only a creation call checks the version; the others run on an object that was created, so they see a
        // program the library accepted.
        const refused = p > l;
        const isGet = kind.value === "get";
        const librarySize = FIELDS.filter(function (f) { return f.since <= l; }).reduce(function (s, f) { return s + f.bytes; }, 0);
        const copied = refused ? 0 : Math.min(size, librarySize) - FIELDS[0].bytes;
        sizeOut.set(`${size} bytes`);
        bytesOut.set(`${copied} bytes`);
        refuseTask.reach(refused);
        keepTask.reach(!refused && kind.value === "update" && p === 0 && l === 2);
        getTask.reach(isGet && copied === 12);

        FIELDS.forEach(function (field, i) {
            const sent = field.since <= p;
            const known = field.since <= l;
            lab.set(top[i].rect, { class: sent ? "mem" : "hide" });
            lab.set(top[i].text, { text: !sent ? "" : i === 0 ? `size=${size}` : isGet ? (refused ? field.name : `${field.name} = ${OBJECT.get[field.name]}`) : `${field.name} = ${SENT[kind.value][field.name]}` });
            lab.set(bottom[i].rect, { class: known ? (refused ? "ghost" : "cpu") : "hide" });
            const value = sent && !isGet ? SENT[kind.value][field.name] : OBJECT[kind.value][field.name];
            lab.set(bottom[i].text, { text: !known ? "" : i === 0 || refused ? field.name : `${field.name} = ${value}` });
            let arrow = "hide";
            let what = "";
            let whatClass = "mid small";
            if (refused) {
                if (sent && !known) {
                    what = "unknown here";
                    whatClass = "mid small t-bad";
                }
            } else if (i === 0) {
                what = "the program's";
            } else if (known && sent) {
                arrow = "arrow ok";
                what = isGet ? "copied out" : "copied in";
                whatClass = "mid small t-ok";
            } else if (known) {
                what = kind.value === "create" ? "its default" : kind.value === "update" ? "kept as it is" : "not written";
                whatClass = "mid small t-gpu";
            }
            lab.set(bottom[i].arrow, { y1: isGet ? 126 : 68, y2: isGet ? 70 : 126, class: arrow, "marker-end": arrow === "hide" ? "" : "url(#ah-ok)" });
            lab.set(bottom[i].what, { class: whatClass, text: what });
        });

        if (refused) {
            resultOut.set("version error", "bad");
            lab.set(footer, { class: "mid small t-bad", text: `creation refuses: the program's minor version ${p} is newer than the library's ${l}` });
            note.set("The program may set fields or call functions this library does not have, so creation stops it with a clear error instead of ignoring them.", "bad");
        } else {
            resultOut.set("ok", "ok");
            const missing = FIELDS.filter(function (f) { return f.since > p && f.since <= l; }).map(function (f) { return f.name; });
            lab.set(footer, { class: "mid small", text: `the library ${isGet ? "writes" : "reads"} ${size} bytes and never touches what is past them` });
            if (missing.length === 0)
                note.set("Program and library know the same fields: every field comes from the program.", "ok");
            else if (kind.value === "create")
                note.set(`An older program: ${missing.join(" and ")} get their defaults.`, "ok");
            else if (kind.value === "update")
                note.set(`An update keeps ${missing.join(" and ")}: an old program does not reset a setting it never knew.`, "ok");
            else
                note.set(`A get writes only ${size} bytes, so the program's smaller struct is never overrun.`, "ok");
        }
    });
});
