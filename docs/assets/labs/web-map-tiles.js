// Labs of docs/guides/web-map-tiles.html. The rules are those of apps/viewer/mapTiles.cpp, mapView.cpp and
// mapImages.cpp. The coasts are MapMath's, of labs/map-projections.js, which the page loads first.

const WebMap = (function () {
    const EQUATOR = 2 * Math.PI * MapMath.RADIUS;
    const TILE_PIXELS = 256;
    // The place of the page's worked example.
    const TOWER = { longitude: 2.2945, latitude: 48.8584 };

    // A place on the whole map, both from 0 to 1, x from the west and y from the north, and back.
    function toMap(longitude, latitude) {
        return { x: 0.5 + longitude / 360, y: 0.5 - Math.asinh(Math.tan(latitude * MapMath.DEGREE)) / (2 * Math.PI) };
    }
    function fromMap(x, y) {
        return { longitude: 360 * (x - 0.5), latitude: Math.atan(Math.sinh(2 * Math.PI * (0.5 - y))) / MapMath.DEGREE };
    }
    // The metres on the ground that a tile is wide.
    function tileSize(level, latitude) {
        return EQUATOR * Math.cos(latitude * MapMath.DEGREE) / 2 ** level;
    }
    // The days an image may be used for, by the server's Cache-Control: a week when it does not say.
    function freshDays(cacheControl) {
        if (/no-cache|no-store/.test(cacheControl)) return 0;
        const age = cacheControl.match(/(?:^|[ ,])max-age=(\d+)/);
        return age ? Math.min(Number(age[1]) / 86400, 30) : 7;
    }

    return { TILE_PIXELS: TILE_PIXELS, TOWER: TOWER, toMap: toMap, fromMap: fromMap, tileSize: tileSize, freshDays: freshDays };
})();

// The world with a place that the reader moves, and the tile that holds it at the chosen level.
RasmLab.register("tile-name", function (lab) {
    const svg = lab.svg(760, 392, "Left: the world as the square map of the web, with a place and the tile around it. Right: that tile, larger, with the place's pixel in it and the longitude and latitude of two corners.");
    const level = lab.slider({ label: "Level z", min: 0, max: 19, value: 17 });
    const nameOut = lab.readout("the tile, z/x/y");
    const pixelOut = lab.readout("the pixel in its image");
    const meterOut = lab.readout("one pixel on the ground");
    const note = lab.note();
    const taskName = lab.task("Find the tile 4/13/9. Which country is it in?");
    const taskSmall = lab.task("Stay on level 17, and make a pixel smaller than 0.3 m.");

    const LEFT = 10;
    const TOP = 22;
    const SIZE = 360;           // a pixel is a degree of longitude
    const TILE = { x: 480, y: 66, size: 240 };

    lab.el(svg, "rect", { x: LEFT, y: TOP, width: SIZE, height: SIZE, class: "zone" });
    lab.el(svg, "path", {
        class: "box",
        d: MapMath.coastPath(function (longitude, latitude) {
            const at = WebMap.toMap(longitude, lab.clamp(latitude, -85.05, 85.05));
            return [LEFT + SIZE * at.x, TOP + SIZE * at.y];
        }),
    });
    const grid = lab.el(svg, "path", { class: "arrow thin o-50" });
    const lines = lab.el(svg, "path", { class: "arrow hot thin dashed" });
    const mark = lab.el(svg, "rect", { class: "accent o-75" });
    lab.el(svg, "text", { x: LEFT, y: 14, class: "small", text: "x counts from the west, y from the north" });

    const tileTitle = lab.el(svg, "text", { x: TILE.x, y: 24, class: "title" });
    const corner = lab.el(svg, "text", { x: TILE.x, y: 56, class: "small" });
    lab.el(svg, "rect", { x: TILE.x, y: TILE.y, width: TILE.size, height: TILE.size, class: "mem" });
    const quarter = lab.el(svg, "rect", { width: TILE.size / 2, height: TILE.size / 2, class: "accent" });
    lab.el(svg, "path", { class: "arrow mem thin dashed", d: `M${TILE.x + TILE.size / 2},${TILE.y}v${TILE.size}M${TILE.x},${TILE.y + TILE.size / 2}h${TILE.size}` });
    const cross = lab.el(svg, "path", { class: "arrow hot thin" });
    const pixel = lab.el(svg, "circle", { r: 5, class: "badge" });
    const opposite = lab.el(svg, "text", { x: TILE.x + TILE.size, y: TILE.y + TILE.size + 18, class: "end small" });
    const width = lab.el(svg, "text", { x: TILE.x, y: TILE.y + TILE.size + 40, class: "small" });
    const child = lab.el(svg, "text", { x: TILE.x, y: TILE.y + TILE.size + 58, class: "small t-hot" });

    const start = WebMap.toMap(WebMap.TOWER.longitude, WebMap.TOWER.latitude);
    const handle = lab.handle(svg, {
        x: LEFT + SIZE * start.x, y: TOP + SIZE * start.y, label: "The place on the map", r: 6,
        minX: LEFT + 0.5, maxX: LEFT + SIZE - 0.5, minY: TOP + 0.5, maxY: TOP + SIZE - 0.5,
    });

    function corners(place) {
        const north = place.latitude < 0 ? "S" : "N";
        const east = place.longitude < 0 ? "W" : "E";
        return `${Math.abs(place.longitude).toFixed(5)}° ${east}, ${Math.abs(place.latitude).toFixed(5)}° ${north}`;
    }

    lab.draw(function () {
        const z = level.value;
        const count = 2 ** z;
        const at = { x: (handle.x - LEFT) / SIZE, y: (handle.y - TOP) / SIZE };
        const place = WebMap.fromMap(at.x, at.y);
        const x = Math.floor(at.x * count);
        const y = Math.floor(at.y * count);
        const inside = { x: at.x * count - x, y: at.y * count - y };

        let path = "";
        for (let i = 1; i < count && z <= 5; i++) path += `M${LEFT + SIZE * i / count},${TOP}v${SIZE}M${LEFT},${TOP + SIZE * i / count}h${SIZE}`;
        lab.set(grid, { d: path });
        const side = SIZE / count;
        const box = { x: LEFT + side * x, y: TOP + side * y };
        lab.set(mark, { x: box.x, y: box.y, width: side, height: side });
        lab.set(lines, { d: `M${box.x + side},${box.y}L${TILE.x},${TILE.y}M${box.x + side},${box.y + side}L${TILE.x},${TILE.y + TILE.size}` });

        lab.set(tileTitle, { text: `Tile ${z}/${x}/${y}` });
        lab.set(corner, { text: corners(WebMap.fromMap(x / count, y / count)) });
        lab.set(opposite, { text: corners(WebMap.fromMap((x + 1) / count, (y + 1) / count)) });
        const point = { x: TILE.x + TILE.size * inside.x, y: TILE.y + TILE.size * inside.y };
        lab.set(pixel, { cx: point.x, cy: point.y });
        lab.set(cross, { d: `M${TILE.x},${point.y}h${TILE.size}M${point.x},${TILE.y}v${TILE.size}` });
        const right = inside.x >= 0.5 ? 1 : 0;
        const below = inside.y >= 0.5 ? 1 : 0;
        lab.set(quarter, { x: TILE.x + right * TILE.size / 2, y: TILE.y + below * TILE.size / 2, class: z < 19 ? "accent" : "hide" });
        lab.set(child, { text: z < 19 ? `orange: the next level's ${z + 1}/${2 * x + right}/${2 * y + below}` : "the finest level of most services" });
        const size = WebMap.tileSize(z, place.latitude);
        lab.set(width, { text: `${size >= 10000 ? `${MapMath.group(size / 1000)} km` : `${MapMath.group(size)} m`} wide at the place's latitude` });

        const meter = size / WebMap.TILE_PIXELS;
        nameOut.set(`${z}/${x}/${y}`);
        pixelOut.set(`${Math.floor(inside.x * 256)}, ${Math.floor(inside.y * 256)}`);
        meterOut.set(meter >= 1000 ? `${MapMath.group(meter / 1000)} km` : meter >= 10 ? `${MapMath.group(meter)} m` : `${meter.toFixed(2)} m`);
        note.set(`${MapMath.placeText(place)}. The whole map has ${MapMath.group(count * count)} ${z === 0 ? "tile" : "tiles"} at level ${z}.`);
        taskName.reach(z === 4 && x === 13 && y === 9);
        taskSmall.reach(z === 17 && meter < 0.3);
    });
});

// A camera over a flat map: the side view and the plan of the tiles it needs. MapView::visit without the hysteresis.
RasmLab.register("tile-levels", function (lab) {
    const svg = lab.svg(760, 472, "Top: a camera over a flat map, from the side, with what it sees. Bottom: the map from above, with the tiles that the camera needs: small ones near it, large ones far away.");
    const height = lab.slider({ label: "Height", min: 100, max: 1400, step: 50, value: 600, format: function (v) { return `${v} m`; } });
    const tilt = lab.slider({ label: "Looks down", min: 20, max: 90, step: 5, value: 35, format: function (v) { return `${v}°`; } });
    const rule = lab.choice({ label: "Distance to", options: [{ value: "sphere", label: "the sphere" }, { value: "flat", label: "the flat tile" }, { value: "slant", label: "flat tile, and its slant" }], value: "sphere" });
    const countOut = lab.readout("images, with the coarser ones above");
    const sphereOut = lab.readout("the same view with spheres");
    const levelOut = lab.readout("levels in view");
    const note = lab.note();
    const taskHalf = lab.task("Keep the camera, and show the view with less than half of the images.");
    const taskLevels = lab.task("With the slant, see six levels or more at once.");
    const taskSame = lab.task("With the flat tile and its slant, look straight down from two heights, one twice the other. Compare the numbers of images.");

    const ROOT_LEVEL = 12;
    const MAX_LEVEL = 19;
    const REFINE_PIXELS = 1.5;
    const MIN_SLOPE = 0.1;
    const HALF_HEIGHT = Math.tan(25 * MapMath.DEGREE);      // the view is 50 degrees high, 1280 x 800
    const HALF_WIDTH = HALF_HEIGHT * 1.6;
    const PIXELS = 400 / HALF_HEIGHT;                       // of a metre at a distance of a metre
    const ROOT = WebMap.tileSize(ROOT_LEVEL, WebMap.TOWER.latitude);
    const EYE = { x: 300, y: 170 };                         // from the corner where the four roots meet
    const METER = 0.1;          // pixels for a metre
    const GROUND = 166;
    const PLAN = { top: 206, middle: 334, bottom: 462 };
    function sx(x) { return 147 + (x - EYE.x) * METER; }
    function sy(y) { return PLAN.middle - (y - EYE.y) * METER; }

    lab.el(svg, "text", { x: 10, y: 16, class: "title", text: "From the side" });
    const spheres = lab.el(svg, "g");
    const cone = lab.el(svg, "path", { class: "accent o-50" });
    lab.el(svg, "path", { class: "surface", d: `M0,${GROUND}H760` });
    const ticks = lab.el(svg, "path", { class: "arrow mem thick" });
    const drop = lab.el(svg, "path", { class: "arrow thin dashed" });
    const eye = lab.el(svg, "circle", { r: 7, class: "badge" });
    lab.el(svg, "text", { x: 10, y: 198, class: "title", text: "From above" });
    const clip = lab.el(svg, "clipPath", { id: "tile-levels-plan" });
    lab.el(clip, "rect", { x: 0, y: PLAN.top, width: 760, height: PLAN.bottom - PLAN.top });
    const plan = lab.el(svg, "g", { "clip-path": "url(#tile-levels-plan)" });
    const foot = lab.el(svg, "circle", { cx: sx(EYE.x), cy: PLAN.middle, r: 6, class: "badge" });
    lab.set(foot, { "aria-hidden": "true" });

    // The size of an image's pixel on the screen, for a point at this offset from the camera with a sphere around it. 0
    // when the sphere is outside the view.
    function getScreenError(offset, radius, texel, view) {
        const ahead = offset.x * view.cos + offset.z * -view.sin;
        const over = offset.x * view.sin + offset.z * view.cos;
        const side = (HALF_WIDTH * ahead - Math.abs(offset.y)) / Math.hypot(1, HALF_WIDTH);
        const high = (HALF_HEIGHT * ahead - Math.abs(over)) / Math.hypot(1, HALF_HEIGHT);
        if (side < -radius || high < -radius || ahead < -radius) return 0;
        return texel * PIXELS / Math.max(ahead - radius, 1e-3);
    }
    function getPixels(tile, view, way) {
        const texel = tile.size / WebMap.TILE_PIXELS;
        const radius = tile.size * Math.SQRT1_2;
        const center = { x: tile.x + tile.size / 2 - EYE.x, y: tile.y + tile.size / 2 - EYE.y, z: -view.height };
        const pixels = getScreenError(center, radius, texel, view);
        if (pixels === 0) return 0;
        let visible = false;
        for (let i = 0; i < 16 && !visible; i++) {
            const part = { x: center.x + (0.25 * (i % 4) - 0.375) * tile.size, y: center.y + (0.25 * Math.floor(i / 4) - 0.375) * tile.size, z: center.z };
            visible = getScreenError(part, 0.27 * radius, texel, view) > 0;
        }
        if (!visible) return 0;
        if (way === "sphere") return pixels;
        const far = Math.hypot(Math.max(Math.abs(center.x) - tile.size / 2, 0), Math.max(Math.abs(center.y) - tile.size / 2, 0));
        const distance = Math.hypot(far, view.height);
        const slope = way === "slant" ? Math.sqrt(Math.max(view.height / distance, MIN_SLOPE)) : 1;
        return texel * PIXELS / distance * slope;
    }
    function visit(tile, view, way, cut) {
        const pixels = getPixels(tile, view, way);
        if (tile.level === MAX_LEVEL || pixels <= REFINE_PIXELS) {
            cut.push({ tile: tile, seen: pixels > 0 });
            return;
        }
        const size = tile.size / 2;
        for (let i = 0; i < 4; i++) visit({ level: tile.level + 1, x: tile.x + (i % 2) * size, y: tile.y + (i >> 1) * size, size: size }, view, way, cut);
    }
    function findCut(view, way) {
        const cut = [];
        for (let i = 0; i < 4; i++) visit({ level: ROOT_LEVEL, x: (i % 2 - 1) * ROOT, y: ((i >> 1) - 1) * ROOT, size: ROOT }, view, way, cut);
        return cut;
    }
    // Each refined tile replaces one tile by four.
    function countImages(cut) { return cut.length + (cut.length - 4) / 3; }

    const straightDown = {};    // images by height, looking straight down
    lab.draw(function () {
        const angle = tilt.value * MapMath.DEGREE;
        const view = { height: height.value, cos: Math.cos(angle), sin: Math.sin(angle) };
        const cut = findCut(view, rule.value);
        const images = countImages(cut);
        const withSpheres = rule.value === "sphere" ? images : countImages(findCut(view, "sphere"));

        lab.clear(plan);
        lab.clear(spheres);
        let edges = "";
        const levels = {};
        cut.forEach(function (entry) {
            const tile = entry.tile;
            const left = sx(tile.x);
            const side = tile.size * METER;
            if (entry.seen) levels[tile.level] = true;
            if (left > 760 || left + side < 0) return;
            if (tile.y <= EYE.y && tile.y + tile.size > EYE.y) {
                edges += `M${left.toFixed(1)},${GROUND - 5}v10`;
                if (rule.value === "sphere" && entry.seen) {
                    const r = side * Math.SQRT1_2;
                    lab.el(spheres, "path", { class: "ghost", d: `M${left + side / 2 - r},${GROUND}a${r},${r} 0 0 1 ${2 * r},0` });
                }
            }
            const top = sy(tile.y + tile.size);
            if (top > PLAN.bottom || top + side < PLAN.top) return;
            lab.el(plan, "rect", { x: left.toFixed(1), y: top.toFixed(1), width: side.toFixed(1), height: side.toFixed(1), class: entry.seen ? "mem thin" : "zone" });
            const labelX = left + side / 2;
            const labelY = (Math.max(top, PLAN.top) + Math.min(top + side, PLAN.bottom)) / 2;
            const underEye = Math.abs(labelX - sx(EYE.x)) < 18 && Math.abs(labelY - PLAN.middle) < 14;
            if (side >= 24 && !underEye && Math.min(top + side, PLAN.bottom) - Math.max(top, PLAN.top) > 14 && labelX > 8 && labelX < 752) lab.el(plan, "text", { x: labelX, y: labelY + 4, class: "mid small", text: tile.level });
        });
        lab.set(ticks, { d: edges });

        const eyeY = GROUND - view.height * METER;
        lab.set(eye, { cx: sx(EYE.x), cy: eyeY });
        lab.set(drop, { d: `M${sx(EYE.x)},${eyeY}V${GROUND}` });
        // The view's lower and upper edge, to the ground or out of the picture.
        const ends = [angle + 25 * MapMath.DEGREE, angle - 25 * MapMath.DEGREE].map(function (down) {
            const reach = down > 0 ? Math.min(view.height / Math.sin(down), 9000) : 9000;
            return { x: sx(EYE.x + reach * Math.cos(down)), y: eyeY + reach * Math.sin(down) * METER };
        });
        lab.set(cone, { d: `M${sx(EYE.x)},${eyeY}L${ends[0].x},${ends[0].y}L${ends[1].x},${GROUND}L${ends[1].x},${ends[1].y}Z` });

        const seen = Object.keys(levels).map(Number).sort(function (a, b) { return a - b; });
        const good = images <= withSpheres / 2;
        countOut.set(String(images), rule.value === "sphere" ? "bad" : "ok");
        sphereOut.set(String(withSpheres));
        levelOut.set(seen.length > 1 ? `${seen[0]} to ${seen[seen.length - 1]}` : String(seen[0]));
        if (rule.value === "sphere") note.set("The dashed spheres stand high over the flat tiles, so the camera seems nearer than it is. Too many images are loaded.", "bad");
        else if (rule.value === "flat") note.set("The distance is right now. But far tiles are still as fine as if they were seen from straight above.");
        else note.set(good ? "Far tiles cover few pixels, so coarser images do. Less than half of the images are left." : "Seen from this steep no tile is very slanted, so this rule changes little.", good ? "ok" : "");
        taskHalf.reach(height.value === 600 && tilt.value === 35 && good);
        taskLevels.reach(rule.value === "slant" && seen.length >= 6);
        if (rule.value === "slant" && tilt.value === 90) straightDown[height.value] = images;
        taskSame.reach(Object.keys(straightDown).some(function (h) { return straightDown[2 * h] !== undefined; }));
    });
});

// Four places on the map, the viewer's disk and the server over two weeks: MapImages::start and finish.
RasmLab.register("tile-cache", function (lab) {
    const svg = lab.svg(760, 372, "Four images of a map, one in each row, over 14 days. Bars show how long an image on the disk is fresh. Dots show each look at it: from the disk, from the server, or a coarser tile in its place.");
    const header = lab.choice({ label: "The server says", options: [{ value: "max-age=86400", label: "1 day" }, { value: "max-age=259200", label: "3 days" }, { value: "", label: "nothing" }], value: "max-age=259200" });
    const LANE = 208;
    const DAY = 38;
    const DAYS = 14;
    const ROW = 62;
    const TOP = 62;
    const SERVER = [
        { text: "The server answers", class: "ok" },
        { text: "The server has an error (503)", class: "bad" },
        { text: "The images are gone (404)", class: "bad" },
    ];
    let day = 0;
    let requests = 0;
    let fromDisk = 0;
    let server = 0;
    let said = "Look at the map: nothing is on the disk yet.";
    let saidClass = "";
    let places = [];
    const reached = { twice: false, old: false, parent: false };

    function reset() {
        day = 0;
        requests = 0;
        fromDisk = 0;
        places = [0, 1, 2, 3].map(function () { return { stored: false, freshUntil: 0, shows: "", bars: [], dots: [] }; });
    }
    reset();

    // One look at a place, as after a new start of the program.
    function look(place) {
        if (place.stored && place.freshUntil > day) {
            fromDisk++;
            place.shows = "disk";
        } else {
            requests++;
            if (server === 0) {
                place.stored = true;
                place.freshUntil = day + WebMap.freshDays(header.value);
                place.bars.push({ from: day, to: place.freshUntil });
                place.shows = "server";
            } else {
                place.shows = server === 1 && place.stored ? "old" : "parent";
            }
        }
        place.dots.push({ day: day, shows: place.shows });
        reached.twice = reached.twice || place.shows === "disk";
        reached.old = reached.old || place.shows === "old";
        reached.parent = reached.parent || place.shows === "parent";
        const texts = {
            disk: ["Still fresh: the image comes from the disk, and the server is not asked.", "ok"],
            server: [`The server sent it. It is good for ${WebMap.freshDays(header.value)} ${WebMap.freshDays(header.value) === 1 ? "day" : "days"}${header.value === "" ? ", a week, because the server did not say" : ""}.`, "ok"],
            old: ["Too old, and the server is away. The old image is better than none.", "ok"],
            parent: [server === 2 ? "The server has no such image. The coarser tile above it is drawn." : "No image on the disk, and the server is away. The coarser tile above it is drawn, and the server is asked again later.", "bad"],
        };
        said = texts[place.shows][0];
        saidClass = texts[place.shows][1];
    }

    const requestOut = lab.readout("requests to the server");
    const diskOut = lab.readout("images from the disk");
    const dayOut = lab.readout("today");
    const note = lab.note();
    const taskTwice = lab.task("See an image a second time without a request.");
    const taskOld = lab.task("Show an old image while the server has an error.");
    const taskParent = lab.task("Show a coarser tile in an image's place.");

    lab.button("Look at the map", function () { places.forEach(look); });
    const wait = lab.button("Wait a day", function () {
        if (day === DAYS) {
            reset();
            said = "A new start with an empty disk.";
        } else {
            day++;
            said = "A day later. Look at the map, or click one image.";
        }
        saidClass = "";
    });

    const box = lab.el(svg, "g");
    const boxRect = lab.el(box, "rect", { x: 500, y: 8, width: 250, height: 34, rx: 8 });
    const boxText = lab.el(box, "text", { x: 625, y: 30, class: "mid" });
    lab.clickable(box, "Change the server: it answers, has an error, or has no such images", function () {
        server = (server + 1) % 3;
        said = "The server changed. Look at the map again.";
        saidClass = "";
    });
    lab.el(svg, "text", { x: 490, y: 30, class: "end small", text: "click to change the server:" });

    const days = lab.el(svg, "g");
    for (let i = 0; i <= DAYS; i++) {
        lab.el(days, "path", { class: "grid", d: `M${LANE + i * DAY},${TOP - 6}V${TOP + 4 * ROW - 6}` });
        lab.el(days, "text", { x: LANE + i * DAY, y: TOP + 4 * ROW + 12, class: "mid small", text: i });
    }
    lab.el(svg, "text", { x: LANE - 14, y: TOP + 4 * ROW + 12, class: "end small", text: "day" });
    const now = lab.el(svg, "path", { class: "arrow hot" });
    const nowText = lab.el(svg, "text", { y: TOP + 4 * ROW + 32, class: "mid small t-hot", text: "today" });

    const NAMES = { "": "not seen yet", disk: "from the disk", server: "from the server", old: "old, from the disk", parent: "the coarser tile" };
    const rows = places.map(function (place, i) {
        const y = TOP + i * ROW;
        const group = lab.el(svg, "g");
        const frame = lab.el(group, "rect", { x: 12, y: y, width: 48, height: 48 });
        const fine = lab.el(group, "path", { class: "arrow mem", d: `M12,${y + 14 + 6 * (i % 2)}l48,${8 - 5 * i}M${28 + 5 * i},${y}l${6 - 4 * i},48M${46 - 3 * i},${y}l-4,48` });
        const coarse = lab.el(group, "path", { class: "arrow thick o-50", d: `M12,${y + 20}h48M36,${y}v48` });
        lab.clickable(group, `Look at image ${i + 1}`, function () { look(places[i]); });
        const text = lab.el(svg, "text", { x: 70, y: y + 28, class: "small" });
        const lane = lab.el(svg, "g");
        return { y: y, frame: frame, fine: fine, coarse: coarse, text: text, lane: lane };
    });

    lab.draw(function () {
        lab.set(boxRect, { class: SERVER[server].class });
        lab.set(boxText, { text: SERVER[server].text });
        lab.set(now, { d: `M${LANE + day * DAY},${TOP - 8}V${TOP + 4 * ROW - 4}` });
        lab.set(nowText, { x: LANE + day * DAY });
        rows.forEach(function (row, i) {
            const place = places[i];
            const image = place.shows === "disk" || place.shows === "server" || place.shows === "old";
            lab.set(row.frame, { class: place.shows === "" ? "ghost" : image ? "mem" : "bad" });
            lab.set(row.fine, { class: image ? "arrow mem" : "hide" });
            lab.set(row.coarse, { class: place.shows === "parent" ? "arrow thick o-50" : "hide" });
            lab.set(row.text, { text: NAMES[place.shows], class: `small ${place.shows === "parent" ? "t-bad" : place.shows === "old" ? "t-mem" : ""}` });
            lab.clear(row.lane);
            place.bars.forEach(function (bar) {
                const end = Math.min(bar.to, DAYS);
                if (end > bar.from) lab.el(row.lane, "rect", { x: LANE + bar.from * DAY, y: row.y + 14, width: (end - bar.from) * DAY, height: 20, rx: 3, class: "mem o-75" });
            });
            const sameDay = {};
            place.dots.forEach(function (dot) {
                const before = sameDay[dot.day] || 0;
                sameDay[dot.day] = before + 1;
                if (before > 2) return;     // no room for more in a day
                lab.el(row.lane, "circle", { cx: LANE + dot.day * DAY + 11 * before, cy: row.y + 24, r: 5, class: { disk: "ok", server: "cpu", old: "light", parent: "bad" }[dot.shows] });
            });
        });
        wait.textContent = day === DAYS ? "Start again" : "Wait a day";
        requestOut.set(String(requests));
        diskOut.set(String(fromDisk), fromDisk > 0 ? "ok" : "");
        dayOut.set(`day ${day}`);
        note.set(said, saidClass);
        taskTwice.reach(reached.twice);
        taskOld.reach(reached.old);
        taskParent.reach(reached.parent);
    });
});
