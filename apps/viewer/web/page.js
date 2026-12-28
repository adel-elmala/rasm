// The page's side of the viewer, part of its program (--pre-js): the files the user gave it, the keyboard, and the workers
// that read a scan (reader.js, reader.cpp). The program asks from here once a frame, because it must not be called while a
// frame waits for the GPU.
Module.viewer = (() => {
    // pageWorkers.h's Kind.
    const SORTING = 1, OPENED = 2, FAILED = 3, NODE = 4, NODE_FAILED = 5, NODE_AGAIN = 6;
    const START_BYTES = 65536; // a COPC file's header and records
    const TRIES = 3;
    const files = {}; // by name
    const events = [];
    const groups = [];
    const viewer = {files, events, typing: false};

    const wait = (milliseconds) => new Promise((resolve) => setTimeout(resolve, milliseconds));

    // The file's size and its start, before a worker asks for more: a worker cannot stop an answer that is too long, as
    // that of a server which sends the whole file.
    async function probe(url, signal) {
        if (location.protocol === "https:" && /^http:/i.test(url) && !/^http:\/\/(localhost|127\.0\.0\.1)[:/]/i.test(url))
            throw new Error("this page can only open addresses that start with https://");
        for (let tries = 1; ; ++tries) {
            let problem;
            try {
                const [head, start] = await Promise.all([
                    fetch(url, {method: "HEAD", signal}).catch(() => null),
                    fetch(url, {headers: {Range: `bytes=0-${START_BYTES - 1}`}, signal}),
                ]);
                if (start.status === 206) {
                    // A server tells a page of another site the length of an answer, seldom that of the file. Unknown (a
                    // signed address can refuse HEAD): a read past the end fails.
                    const size = Number(start.headers.get("Content-Range")?.split("/")[1]) || (head?.ok && Number(head.headers.get("Content-Length"))) || Number.MAX_SAFE_INTEGER;
                    return {size, kept: [[0, new Uint8Array(await start.arrayBuffer())]]};
                }
                start.body?.cancel();
                if (start.ok) throw new Error("the server does not give parts of a file, which streaming needs");
                if (start.status === 404 || start.status === 410) throw new Error("there is no file at this address");
                if (start.status === 401 || start.status === 403) throw new Error(`the server does not give this file to everyone (error ${start.status})`);
                problem = new Error(`the server answered with error ${start.status}`);
                if (start.status !== 408 && start.status !== 429 && start.status < 500) throw problem;
            } catch (error) {
                if (!(error instanceof TypeError)) throw error;
                problem = new Error("the connection failed, or the server does not let web pages read its files (CORS)");
            }
            if (tries === TRIES) throw problem;
            await wait(250 * 2 ** (tries - 1));
        }
    }

    // Gives the waiting nodes to the workers that have none.
    function dispatch(group) {
        for (const slot of group.slots) {
            const next = group.queue.length > 0 ? group.queue : group.later;
            if (!slot.ready || slot.job || next.length === 0) continue;
            slot.job = next.shift();
            slot.worker.postMessage({node: slot.job.node});
        }
        if (group.slots.length === 0) {
            for (const job of [...group.queue.splice(0), ...group.later.splice(0)]) group.messages.push({kind: NODE_FAILED, ...job});
        }
    }

    function addWorker(group, scan) {
        const slot = {worker: new Worker("rasm_viewer_reader.js"), ready: false, job: null};
        group.slots.push(slot);
        const drop = () => {
            slot.worker.terminate();
            group.slots.splice(group.slots.indexOf(slot), 1);
        };
        const fail = (text) => {
            drop();
            if (!scan) group.messages.push({kind: FAILED, bytes: new TextEncoder().encode(text)});
            dispatch(group);
        };
        // Its program ended: it had no memory, or the file is damaged in a way that LASzip does not survive.
        const end = (reason) => {
            console.warn("rasm_viewer_reader: " + reason);
            const {job, ready} = slot;
            if (job) group.messages.push({kind: NODE_FAILED, ...job});
            if (!ready) return fail("This scan could not be opened: it is damaged, or this page has too little memory for it. The desktop app may open it.");
            drop();
            addWorker(group, group.scan);
        };
        slot.worker.onmessage = ({data}) => {
            if (group.stop.signal.aborted) return;
            if (data.ended !== undefined) end(data.ended);
            else if (data.sorting !== undefined) group.messages.push({kind: SORTING, value: data.sorting});
            else if (data.failed !== undefined) fail(data.failed);
            else if (data.opened !== undefined) {
                slot.ready = true;
                if (!scan) {
                    // The first one opened the file: the others get what it found. One that sorted has the memory of
                    // the sort, which it cannot give back, so it goes.
                    group.source = {...group.source, ...data.source};
                    if (data.source.file) drop();
                    const count = Math.min(Math.max((navigator.hardwareConcurrency || 4) - 1, 2), 6);
                    while (group.slots.length < count) addWorker(group, data.opened);
                    group.messages.push({kind: OPENED, bytes: new Uint8Array(data.opened)});
                }
                dispatch(group);
            } else {
                group.messages.push({kind: data.kind, ...slot.job, bytes: data.bytes && new Uint8Array(data.bytes)});
                slot.job = null;
                dispatch(group);
            }
        };
        slot.worker.onerror = (event) => {
            event.preventDefault();
            if (!group.stop.signal.aborted) end(event.message);
        };
        if (scan) group.scan = scan;
        slot.worker.postMessage({source: group.source, scan});
    }

    // Starts to open a file the user gave, by its name, or an address. Returns the group's number.
    viewer.open = (path) => {
        const group = {slots: [], queue: [], later: [], messages: [], source: null, scan: null, stop: new AbortController()};
        groups.push(group);
        if (files[path]) {
            group.source = {name: path, file: files[path]};
            addWorker(group);
        } else {
            probe(path, group.stop.signal).then((found) => {
                if (group.stop.signal.aborted) return;
                group.source = {name: path, url: path, ...found};
                addWorker(group);
            }).catch((error) => group.messages.push({kind: FAILED, bytes: new TextEncoder().encode(`This address could not be opened: ${error.message}.`)}));
        }
        return groups.length - 1;
    };
    viewer.close = (id) => {
        groups[id].stop.abort();
        for (const slot of groups[id].slots) slot.worker.terminate();
        groups[id] = null;
    };
    // job: a node, the program's number for the request (0 for a node to draw) and whether it goes before the others. The
    // rest wait in later, until no other node does.
    viewer.read = (id, job) => {
        const {queue, later} = groups[id];
        if (job.first) queue.unshift(job);
        else (job.request === 0 ? queue : later).push(job);
        dispatch(groups[id]);
    };
    viewer.dropLater = (id) => { groups[id].later.length = 0; };
    viewer.messages = (id) => groups[id].messages;

    // The user's files and keys, for page.h's PageEvent.
    const addFiles = (list) => {
        for (const file of list) {
            files[file.name] = file;
            events.push({file: file.name});
        }
    };
    viewer.listen = () => {
        document.body.classList.add("full");
        document.addEventListener("dragover", (event) => event.preventDefault());
        document.addEventListener("drop", (event) => {
            event.preventDefault();
            addFiles(event.dataTransfer.files);
        });
        document.addEventListener("keydown", (event) => {
            const shortcut = event.ctrlKey || event.metaKey;
            const text = [...event.key].length === 1 && (!shortcut || event.getModifierState("AltGraph"));
            // The keys of a text field, not the browser's: all but its shortcuts, of which a text field has one.
            if (viewer.typing && (!shortcut || text || event.code === "KeyA") && !/^F\d/.test(event.key)) event.preventDefault();
            // RASM's window with the frame times, not the browser's help; a held key does not switch it on and off.
            if (event.code === "F1") {
                event.preventDefault();
                if (event.repeat) return;
            }
            // The browser's own, with the system's clipboard: the UI's copy of them has another.
            if (shortcut && /^[cvx]$/i.test(event.key)) return;
            addKey(event, true);
            // A Mac sends no keyup while Command is down.
            if (event.metaKey) addKey(event, false);
            if (text && viewer.typing) events.push({text: event.key.codePointAt(0)});
        });
        // Another link to this page, given to the tab that shows it: a browser loads nothing for a new #.
        window.addEventListener("hashchange", () => location.reload());
        document.addEventListener("keyup", (event) => addKey(event, false));
        document.addEventListener("paste", (event) => {
            if (!viewer.typing) return;
            event.preventDefault();
            // A text field takes no character while Control or Command is down, which it is here.
            events.push({key: "", down: false});
            for (const character of event.clipboardData.getData("text").trim().slice(0, 8000)) events.push({text: character.codePointAt(0)});
        });
    };
    const addKey = (event, down) => {
        const name = /^[a-z]$/i.test(event.key) ? "Key" + event.key.toUpperCase() : event.code;
        events.push({key: name, down, shift: event.shiftKey, control: event.ctrlKey || event.metaKey, alt: event.altKey});
    };
    // The browser's file dialog, which it only opens soon after a click.
    viewer.choose = () => {
        const input = document.createElement("input");
        input.type = "file";
        input.accept = ".las,.laz";
        input.onchange = () => addFiles(input.files);
        input.click();
    };
    // A browser may refuse the clipboard: then the text is there to copy by hand.
    viewer.copy = (text) => {
        const show = () => window.prompt("The browser did not copy the link. Copy it from here:", text);
        if (navigator.clipboard) navigator.clipboard.writeText(text).catch(show);
        else show();
    };
    viewer.download = (bytes, name) => {
        const link = document.createElement("a");
        link.href = URL.createObjectURL(new Blob([bytes]));
        link.download = name;
        link.click();
        setTimeout(() => URL.revokeObjectURL(link.href), 60000);
    };
    return viewer;
})();
