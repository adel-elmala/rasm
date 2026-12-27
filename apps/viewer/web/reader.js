// The start of the worker that reads a scan (--pre-js of rasm_viewer_reader, reader.cpp): the page's messages (page.js) are
// {source, scan} once, and then {node} for each node.
// pageWorkers.h's Kind.
const NODE_FAILED = 5, NODE_AGAIN = 6;
// A connection that brings nothing for this long is lost.
const SILENCE = 15000;
// A blocking request only has a limit for all of it: here for 5 KB/s.
const getTimeout = (size) => SILENCE + size / 5;

// The bytes of a range, or the answer's status: 0 when the connection failed. A 206 can bring fewer bytes than asked for.
const fetchRange = async (url, offset, size) => {
    const stop = new AbortController();
    let timer = setTimeout(() => stop.abort(), SILENCE);
    try {
        const answer = await fetch(url, {headers: {Range: `bytes=${offset}-${offset + size - 1}`}, cache: "no-store", signal: stop.signal});
        if (answer.status !== 206) {
            answer.body?.cancel();
            return answer.status;
        }
        const parts = [];
        const reader = answer.body.getReader();
        for (let part = await reader.read(); !part.done; part = await reader.read()) {
            clearTimeout(timer);
            timer = setTimeout(() => stop.abort(), SILENCE);
            parts.push(part.value);
        }
        return new Uint8Array(await new Blob(parts).arrayBuffer());
    } catch {
        return 0;
    } finally {
        clearTimeout(timer);
    }
};

Module.onRuntimeInitialized = () => {
    // A node of a file on the web is fetched before the program asks for it. The program can only ask with a blocking
    // request, which goes through the browser's cache, and there the requests for one file wait for each other.
    const readNode = async (node) => {
        const {source} = Module;
        source.fetched = null;
        const size = source.url ? _getNodeSize(node) : 0;
        const offset = source.url ? _getNodeOffset(node) : 0;
        const isKept = source.kept?.some(([start, data]) => offset >= start && offset + size <= start + data.length);
        if (size > 0 && !isKept) {
            const found = await fetchRange(source.url, offset, size);
            // A shorter answer is asked for again by the program itself, from where it stopped.
            if (found.length === size) source.fetched = [offset, found];
            else if (found.length === undefined) {
                postMessage({kind: found === 0 || found === 408 || found === 429 || found >= 500 ? NODE_AGAIN : NODE_FAILED});
                return;
            }
        }
        _readNode(node);
    };
    const handle = ({data}) => {
        if (data.source === undefined) {
            readNode(data.node);
            return;
        }
        const {name, file, url} = Module.source = data.source;
        let path = url;
        if (file) {
            // The file stays where it is: WORKERFS reads the parts that are asked for.
            FS.mkdir("/scan");
            FS.mount(WORKERFS, {blobs: [{name, data: file}]}, "/scan");
            path = "/scan/" + name;
        }
        const text = stringToNewUTF8(path);
        const scan = new Uint8Array(data.scan ?? 0);
        const bytes = _malloc(scan.length);
        HEAPU8.set(scan, bytes);
        _openScan(text, bytes, scan.length);
        _free(bytes);
        _free(text);
    };
    Module.early.forEach(handle);
    self.onmessage = handle;
};
Module.early = [];
// The program ended inside a promise, which the page does not hear of as an error.
self.onunhandledrejection = (event) => {
    event.preventDefault();
    postMessage({ended: String(event.reason?.message ?? event.reason)});
};
self.onmessage = (event) => Module.early.push(event);
