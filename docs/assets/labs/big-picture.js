// Labs of docs/guides/big-picture.html.

// Follow one call of the application down the layers, one step per layer, as the code does it. The crate, its bytes and
// its handles are the page's worked example.
RasmLab.register("layer-calls", function (lab) {
    const VERTICES = 6 * 4;                 // a cube: 6 sides, 4 corners each
    const INDICES = 6 * 2 * 3;              // 6 sides, 2 triangles, 3 corners
    const VERTEX_BYTES = 64;                // sizeof(Vertex)
    const POSITION_BYTES = 12;              // the position alone, a copy that shadow maps read
    const INDEX_BYTES = 4;
    const MESH_ROW_BYTES = 40 + 20 * 8;     // sizeof(GeometryData): 8 levels of detail at most
    // GeometryPool::write fills these four ranges.
    const FILLS = [VERTICES * VERTEX_BYTES, VERTICES * POSITION_BYTES, INDICES * INDEX_BYTES, MESH_ROW_BYTES];
    const MESH_BYTES = FILLS.reduce(function (sum, bytes) { return sum + bytes; }, 0);

    // What each backend calls for the same work. drawCount: the API has a draw that reads its count from the GPU
    // (DeviceFacts::indirectDrawCount); without it Renderer calls drawIndexedIndirect.
    const BACKENDS = {
        vulkan: { device: "VulkanDevice", drawCount: true, write: "std::memcpy(mappedData + offset, data, size)", draw: "vkCmdDrawIndexedIndirectCount(commandBuffer, ...)", submit: "vkQueueSubmit2(queue, ...)" },
        d3d12: { device: "D3D12Device", drawCount: true, write: "std::memcpy(mappedData + offset, data, size)", draw: "list->ExecuteIndirect(signature, ...)", submit: "queue->ExecuteCommandLists(...)" },
        metal: { device: "MetalDevice", drawCount: false, write: "std::memcpy(buffer->contents() + offset, data, size)", draw: "renderEncoder->drawIndexedPrimitives(...)", submit: "queue->commit(commandBuffers, ...)" },
        webgpu: { device: "WebGPUDevice", drawCount: false, write: "wgpuQueueWriteBuffer(queue, buffer, ...)", draw: "wgpuRenderPassEncoderDrawIndexedIndirect(pass, ...)", submit: "wgpuQueueSubmit(queue, ...)" },
    };
    const CLASSES = ["box", "cpu", "cpu", "cpu", "cpu", "gpu"];
    const LAYER_COUNT = CLASSES.length;
    const BACKEND_LAYER = 4;
    const BOX_X = 60;
    const BOX_W = 170;
    const BOX_H = 38;
    const PITCH = 58;
    const TEXT_X = 250;
    function top(layer) { return 8 + layer * PITCH; }
    function group(number) { return String(number).replace(/\B(?=(\d{3})+$)/g, " "); }

    // HandlePool::allocate in an empty table: indices start at 1, and a slot's first generation is 1.
    const FIRST_HANDLE = "{1, 1}";

    // The steps of a call: one per layer it enters. via = what crosses the boundary into it.
    function getCall(name, api) {
        if (name === "createMesh")
            return {
                steps: [
                    { code: "renderer.createMesh(vertices, indices)", text: `The application gives a crate: ${VERTICES} vertices and ${INDICES} indices.` },
                    { via: "vertices, indices", code: "geometryPool->write(ctx, raw, geometry)", text: "Finds a free place in the geometry pool, the buffers that hold every mesh." },
                    { via: "a handle and bytes", code: "ctx.fillBuffer(buffer, data, size, offset)", text: `Finds the buffer behind the handle. Called ${FILLS.length} times: ${FILLS.map(group).join(", ")} B.` },
                    { via: "rhi:: pointer and bytes", code: "virtual bool fillBuffer(Buffer* buffer, ...) = 0", text: "Only the interface. It names no graphics API." },
                    { via: "virtual call", code: api.write, text: `The bytes are now in memory for the GPU: ${group(MESH_BYTES)} B in all.` },
                ],
                back: `MeshHandle ${FIRST_HANDLE}`,
                bytes: MESH_BYTES,
                end: "The GPU has done nothing yet. The program holds the handle, and Renderer knows where the bytes are.",
            };
        if (name === "createEntity")
            return {
                steps: [
                    { code: "renderer.createEntity(\"crate\", mesh)", text: `The application names the mesh by its handle, ${FIRST_HANDLE}. It sends no vertices.` },
                    { via: "a handle", code: "registry.entities[id.index] = entity", text: "Stores the entity in slot 1. It waits there for its row in the GPU's table." },
                ],
                back: `EntityHandle ${FIRST_HANDLE}`,
                bytes: 0,
                end: "The call stops at Renderer. The GPU gets the entity's row when the next frame starts.",
            };
        const draw = api.drawCount ? "drawIndexedIndirectCount" : "drawIndexedIndirect";
        return {
            steps: [
                { code: "renderer.render(scene, camera)", text: "Once per frame. The crate must be in the scene." },
                { via: "handles", code: "viewGraph->render(views, viewCount)", text: "Writes the crate's row (164 B), then runs the passes. Follow one draw." },
                { via: "handles", code: `ctx.${draw}(commandBuffer, ...)`, text: api.drawCount ? "Finds the buffers behind the handles." : "Finds the buffers. This API has no draw with a count, so the call is another." },
                { via: "rhi:: pointers", code: `virtual void ${draw}(...) = 0`, text: "Only the interface: rhi::CommandBuffer, beside rhi::Device." },
                { via: "virtual call", code: api.draw, text: "Records the draw in a command buffer. Nothing is drawn yet." },
                { via: "commands", code: api.submit, text: `endFrame hands over the commands. The GPU draws ${INDICES} indices: ${INDICES / 3} triangles.` },
            ],
            back: "nothing",
            bytes: 0,
            end: "The call went through every layer. It adds no geometry: createMesh gave it already.",
        };
    }

    const svg = lab.svg(760, 346, "The six layers as a column of boxes. The chosen call moves down one layer per step, with the line of code that runs in each layer.");
    const call = lab.choice({ label: "Call", options: ["createMesh", "createEntity", "render"], value: "createMesh" });
    const backend = lab.choice({
        label: "Backend",
        options: [{ value: "vulkan", label: "Vulkan" }, { value: "d3d12", label: "Direct3D 12" }, { value: "metal", label: "Metal" }, { value: "webgpu", label: "WebGPU" }],
        value: "vulkan",
    });
    let step = 0;
    let shown = call.value;
    lab.button("Next step ›", function () {
        const count = getCall(call.value, BACKENDS[backend.value]).steps.length;
        step = step >= count ? 0 : step + 1;
    });
    const stepOut = lab.readout("layers the call has entered");
    const bytesOut = lab.readout("bytes of geometry written");
    const backOut = lab.readout("what the program gets back");
    const note = lab.note();
    const taskShort = lab.task("Find the call that never leaves Renderer, and follow it until it returns.");
    const taskPage = lab.task("Draw the crate as a web page does: bring render to the GPU on the backend of a browser.");

    const boxes = CLASSES.map(function (name, layer) {
        const box = lab.el(svg, "rect", { x: BOX_X, y: top(layer), width: BOX_W, height: BOX_H, rx: 6 });
        const label = lab.el(svg, "text", { x: BOX_X + BOX_W / 2, y: top(layer) + 24, class: "mid title" });
        return { box: box, label: label };
    });
    const moving = lab.el(svg, "g");

    lab.draw(function () {
        if (call.value !== shown) {
            shown = call.value;
            step = 0;
        }
        const api = BACKENDS[backend.value];
        const layers = ["Application", "Renderer", "RenderContext", "rhi::Device", api.device, "GPU"];
        const path = getCall(call.value, api);
        const count = path.steps.length;
        const done = step >= count;                    // the call has returned
        const reached = Math.min(step, count - 1);     // the deepest layer entered so far

        boxes.forEach(function (b, layer) {
            lab.set(b.box, { class: CLASSES[layer] + (layer > reached ? " off" : "") });
            lab.set(b.label, { class: "mid title" + (layer > reached ? " t-faint" : ""), text: layers[layer] });
        });

        lab.clear(moving);
        for (let layer = 0; layer <= reached; layer++) {
            const s = path.steps[layer];
            const y = top(layer);
            if (layer > 0) {
                const gpu = layer === LAYER_COUNT - 1;
                lab.el(moving, "line", { x1: BOX_X + 40, y1: y - PITCH + BOX_H, x2: BOX_X + 40, y2: y - 2, class: gpu ? "arrow gpu" : "arrow cpu", "marker-end": gpu ? "url(#ah-gpu)" : "url(#ah-cpu)" });
                lab.el(moving, "text", { x: BOX_X + 50, y: y - 6, class: "small", text: s.via });
            }
            lab.el(moving, "text", { x: TEXT_X, y: y + 15, class: "mono", text: s.code });
            lab.el(moving, "text", { x: TEXT_X, y: y + 32, class: "small", text: s.text });
        }
        if (done) {
            lab.el(moving, "path", { d: `M${BOX_X},${top(reached) + BOX_H / 2} H24 V${top(0) + BOX_H / 2} H${BOX_X - 2}`, class: "arrow ok thick", "marker-end": "url(#ah-ok)" });
        } else {
            lab.el(moving, "rect", { x: BOX_X - 3, y: top(reached) - 3, width: BOX_W + 6, height: BOX_H + 6, rx: 8, class: "hot" });
        }

        stepOut.set(`${reached + 1} of ${LAYER_COUNT}`, reached === LAYER_COUNT - 1 ? "gpu" : "cpu");
        bytesOut.set(`${group(reached >= BACKEND_LAYER ? path.bytes : 0)} B`);
        backOut.set(done ? path.back : "…", done ? "ok" : "");
        if (done) note.set(`${call.value} returns: ${path.back}. ${path.end}`, "ok");
        else if (step === 0) note.set(`The program calls ${call.value}. Press "Next step" to follow the call down.`);
        else if (reached === BACKEND_LAYER && backend.value === "webgpu") note.set("Now in WebGPUDevice. In a web page the browser takes this call; on a desktop the library Dawn does.");
        else note.set(`Now in ${layers[reached]}. What came in: ${path.steps[reached].via}.`);

        taskShort.reach(done && reached === 1);
        taskPage.reach(call.value === "render" && backend.value === "webgpu" && reached === LAYER_COUNT - 1);
    });
});
