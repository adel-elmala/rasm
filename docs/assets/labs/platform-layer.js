// Labs of docs/guides/platform-layer.html.

// A window of 400 x 250 points with one button, on a display you choose. Pixels are points times the pixels per point;
// the button is its design size times the scale setting. The program reports the pointer in points (right) or in
// pixels (the common mistake), and the UI tests that number against the button, which it laid out in points.
RasmLab.register("window-sizes", function (lab) {
    const WIN = { w: 400, h: 250 };
    const BUTTON = { x: 60, y: 40, w: 80, h: 26 };
    const X0 = 30;
    const Y0 = 34;
    const S = 1.2;     // picture units per point

    const svg = lab.svg(760, 350, "A window of 400 by 250 points with an OK button and a mouse pointer you can move. A cross marks where the UI thinks the pointer is.");
    const density = lab.choice({ label: "pixels per point", options: ["1", "1.5", "2", "3"], value: "2" });
    const scale = lab.choice({ label: "scale setting", options: [{ value: "1", label: "100 %" }, { value: "1.5", label: "150 %" }], value: "1" });
    const unit = lab.choice({ label: "the program sends the pointer in", options: ["points", "pixels"], value: "pixels" });
    const imageOut = lab.readout("swapchain, in pixels");
    const sentOut = lab.readout("the UI thinks the pointer is at");
    const buttonOut = lab.readout("button, in pixels");
    const note = lab.note();
    const lightTask = lab.task("The pointer is on the button, and nothing happens. Light the button without moving the pointer.");
    const hiddenTask = lab.task("Send pixels, and find the display on which this mistake does not show.");
    const sizeTask = lab.task("Make the button 240 pixels wide.");

    lab.el(svg, "text", { x: X0, y: 22, class: "small", text: "the window: 400 × 250 points on every display" });
    lab.el(svg, "rect", { x: X0, y: Y0, width: WIN.w * S, height: WIN.h * S, rx: 4, class: "paper" });
    const button = lab.el(svg, "rect", { x: X0 + BUTTON.x * S, y: Y0 + BUTTON.y * S, rx: 5 });
    const label = lab.el(svg, "text", { class: "mid small", text: "OK" });
    const link = lab.el(svg, "line", { class: "arrow bad dashed" });
    const cross = lab.el(svg, "path", { class: "arrow bad thick" });
    const crossText = lab.el(svg, "text", { class: "mid small t-bad halo", text: "the UI's pointer" });

    const lens = { x: 550, y: 70, w: 160 };
    lab.el(svg, "text", { x: lens.x + lens.w / 2, y: 56, class: "mid small", text: "2 × 2 points, close up" });
    const grid = lab.el(svg, "g");
    const lensText = lab.el(svg, "text", { x: lens.x + lens.w / 2, y: 254, class: "mid small" });

    const pointer = lab.handle(svg, { x: X0 + 100 * S, y: Y0 + 60 * S, r: 7, label: "Move the mouse pointer", minX: X0, maxX: X0 + WIN.w * S, minY: Y0, maxY: Y0 + WIN.h * S });

    lab.draw(function () {
        const d = Number(density.value);
        const s = Number(scale.value);
        const px = Math.round((pointer.x - X0) / S);
        const py = Math.round((pointer.y - Y0) / S);
        const sent = unit.value === "pixels" ? [px * d, py * d] : [px, py];
        const w = BUTTON.w * s;
        const h = BUTTON.h * s;
        function onButton(x, y) {
            return x >= BUTTON.x && x < BUTTON.x + w && y >= BUTTON.y && y < BUTTON.y + h;
        }
        const over = onButton(px, py);
        const lit = onButton(sent[0], sent[1]);

        lab.set(button, { width: w * S, height: h * S, class: lit ? "shader" : "box" });
        lab.set(label, { x: X0 + (BUTTON.x + 14 * s) * S, y: Y0 + (BUTTON.y + h / 2) * S + 4 });
        const wrong = sent[0] !== px || sent[1] !== py;
        const cx = X0 + Math.min(sent[0], WIN.w + 8) * S;
        const cy = Y0 + Math.min(sent[1], WIN.h + 8) * S;
        lab.set(link, { x1: pointer.x, y1: pointer.y, x2: cx, y2: cy, class: wrong ? "arrow bad dashed" : "ghost" });
        lab.set(cross, { d: wrong ? `M${cx - 6},${cy - 6}L${cx + 6},${cy + 6}M${cx + 6},${cy - 6}L${cx - 6},${cy + 6}` : "" });
        lab.set(crossText, { x: lab.clamp(cx, X0 + 50, X0 + WIN.w * S - 50), y: Math.min(cy + 24, Y0 + WIN.h * S - 8), text: wrong ? "the UI's pointer" : "" });

        lab.clear(grid);
        const cells = 2 * d;
        const cell = lens.w / cells;
        let path = "";
        for (let i = 0; i <= cells; i++) path += `M${lens.x + i * cell},${lens.y}V${lens.y + lens.w}M${lens.x},${lens.y + i * cell}H${lens.x + lens.w}`;
        lab.el(grid, "rect", { x: lens.x, y: lens.y, width: lens.w, height: lens.w, class: "mem o-50" });
        lab.el(grid, "path", { d: path, class: "grid" });
        lab.el(grid, "path", { d: `M${lens.x + lens.w / 2},${lens.y}V${lens.y + lens.w}M${lens.x},${lens.y + lens.w / 2}H${lens.x + lens.w}`, class: "arrow" });
        lab.set(lensText, { text: `${cells} × ${cells} pixels` });

        imageOut.set(`${WIN.w * d} × ${WIN.h * d}`, "gpu");
        sentOut.set(`(${sent[0]}, ${sent[1]})`, wrong ? "bad" : "ok");
        buttonOut.set(`${w * d} × ${h * d}`);
        lightTask.reach(over && lit && px === 100 && py === 60);
        hiddenTask.reach(unit.value === "pixels" && d === 1);
        sizeTask.reach(w * d === 240);

        if (d === 1 && unit.value === "pixels") note.set("One pixel per point: points and pixels are the same number, so the mistake does not show on this display.", "ok");
        else if (over && !lit) note.set(`The pointer is on the button at (${px}, ${py}), but the UI tests (${sent[0]}, ${sent[1]}), ${d} times as far from the corner. A click does nothing.`, "bad");
        else if (!over && lit) note.set("The pointer is not on the button, but the UI thinks that it is. A click here presses it.", "bad");
        else if (wrong) note.set("The UI tests a point far from the pointer.", "bad");
        else note.set(over ? "Right: the UI laid the button out in points, and it tests the pointer in points." : "Right: the pointer is in points, like the button. It is not on the button now.", "ok");
    });
});

// A window with a UI panel. A press over the panel belongs to the UI until the release; a press outside starts the
// camera's drag, which keeps going over the panel. The drag is measured as the camera reads it: points divided by the
// smaller window side, y up.
RasmLab.register("route-input", function (lab) {
    const svg = lab.svg(760, 330, "A window with a UI panel in its top-left corner and a mouse pointer you can move. A press over the panel goes to the UI; a press outside starts a camera drag, drawn as an arrow from the press to the pointer.");
    const button = lab.choice({ label: "Mouse button", options: ["up", "down"], value: "up" });
    const ownerOut = lab.readout("who has the mouse");
    const captureOut = lab.readout("the UI wants the mouse");
    const dragOut = lab.readout("camera drag (smaller side = 2)");
    const note = lab.note();
    const overTask = lab.task("Start a camera drag, and take it over the panel.");
    const keepTask = lab.task("Make the UI keep the mouse while the pointer is outside its panel.");

    const WIN = { x: 20, y: 20, w: 720, h: 290 };
    const PANEL = { x: 40, y: 40, w: 220, h: 130 };

    lab.el(svg, "rect", { x: WIN.x, y: WIN.y, width: WIN.w, height: WIN.h, rx: 6, class: "paper" });
    lab.el(svg, "text", { x: WIN.x + WIN.w - 10, y: WIN.y + WIN.h - 12, class: "end small t-faint", text: "the scene: the camera's area" });
    const panel = lab.el(svg, "rect", { x: PANEL.x, y: PANEL.y, width: PANEL.w, height: PANEL.h, rx: 5, class: "box" });
    lab.el(svg, "text", { x: PANEL.x + 12, y: PANEL.y + 22, class: "small title", text: "UI window" });
    lab.el(svg, "rect", { x: PANEL.x + 12, y: PANEL.y + 40, width: 150, height: 16, rx: 3, class: "zone" });
    lab.el(svg, "text", { x: PANEL.x + 170, y: PANEL.y + 53, class: "small", text: "slider" });
    lab.el(svg, "rect", { x: PANEL.x + 12, y: PANEL.y + 70, width: 16, height: 16, rx: 3, class: "zone" });
    lab.el(svg, "text", { x: PANEL.x + 36, y: PANEL.y + 83, class: "small", text: "checkbox" });
    const drag = lab.el(svg, "g");
    const pointer = lab.handle(svg, { x: 520, y: 200, label: "Move the mouse pointer", minX: WIN.x + 4, maxX: WIN.x + WIN.w - 4, minY: WIN.y + 4, maxY: WIN.y + WIN.h - 4 });

    let owner = null;
    let press = null;

    function overPanel(x, y) {
        return x >= PANEL.x && x <= PANEL.x + PANEL.w && y >= PANEL.y && y <= PANEL.y + PANEL.h;
    }
    // Window points to the camera's NDC: divided by the smaller side, y up.
    function toNdc(x, y) {
        const px = x - WIN.x;
        const py = y - WIN.y;
        const side = Math.min(WIN.w, WIN.h);
        return [(2 * px - WIN.w) / side, (WIN.h - 2 * py) / side];
    }

    lab.draw(function () {
        const down = button.value === "down";
        if (!down) {
            owner = null;
            press = null;
        } else if (owner === null) {
            // The press is decided where it happens, with the last frame's capture.
            owner = overPanel(pointer.x, pointer.y) ? "ui" : "camera";
            press = { x: pointer.x, y: pointer.y };
        }
        const hovered = overPanel(pointer.x, pointer.y);
        const wants = owner === "ui" || (owner === null && hovered);

        lab.set(panel, { class: wants ? "shader" : "box" });
        lab.clear(drag);
        if (owner === "camera") {
            lab.el(drag, "line", { x1: press.x, y1: press.y, x2: pointer.x, y2: pointer.y, class: "arrow gpu thick", "marker-end": "url(#ah-gpu)" });
            lab.el(drag, "circle", { cx: press.x, cy: press.y, r: 5, class: "gpu" });
            lab.el(drag, "text", { x: press.x, y: press.y + 20, class: "mid small t-gpu halo", text: "press" });
        }

        overTask.reach(owner === "camera" && hovered);
        keepTask.reach(owner === "ui" && !hovered);
        captureOut.set(wants ? "yes" : "no", wants ? "shader" : "");
        if (owner === "camera") {
            const a = toNdc(press.x, press.y);
            const b = toNdc(pointer.x, pointer.y);
            ownerOut.set("the camera", "gpu");
            dragOut.set(`(${(b[0] - a[0]).toFixed(2)}, ${(b[1] - a[1]).toFixed(2)})`, "gpu");
            if (hovered) note.set("The drag started outside the UI, so it stays the camera's over the panel: the UI does not want the mouse.", "ok");
            else note.set("A press outside the UI: the camera drags. The arrow is this drag in the camera's units.", "ok");
        } else if (owner === "ui") {
            ownerOut.set("the UI", "shader");
            dragOut.set("none");
            if (hovered) note.set("The press began over the panel: the UI has it until the release, and the camera gets nothing.", "ok");
            else note.set("The pointer left the panel, but the press began on it: the UI keeps it (a slider drag), and the camera still gets nothing.", "ok");
        } else {
            ownerOut.set("nobody");
            dragOut.set("none");
            if (hovered) note.set("Over the panel with no button: the UI wants the mouse, so a press here or the wheel will not reach the camera.", "ok");
            else note.set("Over the scene: a press here starts a camera drag. Set the button to down.", "ok");
        }
    });
});
