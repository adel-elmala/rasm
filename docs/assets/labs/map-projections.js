// Labs of docs/guides/map-projections.html. The formulas are those of apps/viewer/coordinateSystem.cpp.

const MapMath = (function () {
    const DEGREE = Math.PI / 180;
    const WGS84 = { radius: 6378137, flattening: 1 / 298.257223563 };
    const GRS80 = { radius: 6378137, flattening: 1 / 298.257222101 };
    // The scan of the page's worked example: its numbers, in feet, and its place in degrees.
    const SCAN = { x: 637000, y: 851000, longitude: -123.0698310726, latitude: 44.0556491241 };
    // The coasts, a corner every few hundred kilometres: longitude, latitude, longitude, ... From Natural Earth's
    // 1:110m land (public domain).
    const COASTS = [
        [-59,-64,-66,-68,-61,-74,-77,-77,-74,-78,-78,-79,-58,-83,-29,-80,-35,-78,-7,-71,39,-70,55,-66,69,-68,68,-72,70,-72,88,-66,117,-67,
         135,-65,171,-71,164,-76,167,-79,160,-81,180,-85,180,-90,-180,-90,-179,-84,-143,-85,-154,-84,-153,-82,-157,-81,-146,-80,-158,-77,
         -114,-74,-101,-75,-104,-73,-75,-74,-67,-72,-68,-67],
        [50,-14,47,-25,44,-25,43,-21,44,-16,49,-12],
        [144,-14,153,-26,149,-38,141,-38,137,-35,138,-33,136,-35,131,-31,117,-35,115,-29,114,-22,121,-20,126,-14,136,-12,136,-15,140,-18,
         142,-11],
        [134,-1,135,-3,138,-2,145,-4,151,-10,145,-8,138,-8,138,-5,131,-1],
        [106,-6,95,5,97,5,104,0],
        [118,2,115,-4,110,-3,110,2,117,7,119,5],
        [141,37,136,33,131,34,131,31,129,33,139,38,140,41],
        [-3,59,1,51,-6,50,-3,54,-6,57],
        [-91,69,-87,67,-83,70,-81,68,-93,62,-95,59,-92,57,-82,55,-80,51,-80,55,-77,57,-78,62,-74,62,-68,58,-65,60,-56,52,-66,50,-71,47,
         -65,49,-64,46,-60,46,-65,44,-64,45,-67,45,-76,37,-76,39,-76,36,-81,31,-80,25,-84,30,-97,28,-96,19,-87,22,-89,16,-83,15,-81,9,-77,
         9,-72,12,-72,9,-70,12,-62,11,-51,4,-50,0,-40,-3,-35,-7,-41,-22,-48,-25,-54,-34,-58,-34,-57,-37,-65,-41,-63,-43,-67,-46,-66,-47,
         -68,-52,-71,-54,-75,-52,-70,-20,-81,-6,-81,-1,-77,4,-78,8,-81,7,-87,13,-104,18,-114,32,-109,23,-112,25,-124,40,-125,48,-123,47,
         -123,49,-134,58,-147,61,-152,59,-151,61,-165,54,-157,59,-166,62,-161,65,-168,66,-162,66,-167,68,-157,71,-109,67,-96,67,-95,72],
        [-114,73,-105,73,-101,70,-107,69,-116,69,-112,70,-119,72],
        [-87,73,-72,72,-62,67,-64,65,-68,66,-65,63,-69,64,-66,62,-79,65,-73,68,-89,70,-90,72],
        [58,71,51,72,61,76,69,77,58,74,55,72],
        [107,77,114,76,109,74,127,74,131,71,140,73,179,69,180,65,177,65,179,63,164,60,162,55,157,51,156,57,164,63,155,59,142,59,135,55,
         141,52,138,46,128,40,129,35,126,34,125,40,121,39,122,41,118,39,122,37,119,35,122,28,116,23,106,20,109,13,105,9,100,13,99,9,104,1,
         98,8,97,17,94,16,91,23,80,16,78,8,73,21,66,25,57,26,48,30,52,24,56,26,60,22,55,17,43,13,35,30,34,28,32,30,43,12,51,12,51,9,40,-3,
         39,-6,41,-15,35,-20,35,-24,28,-33,18,-34,14,-22,12,-17,14,-11,9,-1,9,4,4,6,-9,5,-17,12,-17,22,-6,36,10,37,10,34,19,30,22,33,34,31,
         36,37,28,37,26,39,42,42,37,45,39,47,34,44,31,47,29,41,23,40,22,36,20,42,13,46,18,40,16,38,9,44,3,43,-2,37,-9,37,-9,43,-1,44,-5,49,
         8,54,9,57,11,58,11,54,20,54,22,57,24,57,23,59,29,60,21,61,25,65,22,66,18,63,19,60,16,56,13,55,10,59,6,59,5,62,25,71,40,68,33,67,
         37,64,44,66,43,69,46,67,61,70,69,68,67,71,73,73,72,66,75,68,73,71,75,73,82,72,81,74,87,75],
        [-68,83,-62,82,-77,79,-80,77,-78,77,-88,78,-85,78,-88,78,-85,79,-87,80,-82,80,-92,82],
        [-27,84,-21,83,-31,82,-12,81,-20,80,-18,80,-20,79,-18,77,-22,77,-19,74,-25,72,-22,71,-26,70,-22,70,-40,65,-43,60,-46,61,-54,66,
         -51,70,-55,70,-51,71,-56,72,-57,75,-73,78,-60,82],
    ];

    function eccentricity(ellipsoid) {
        return Math.sqrt(ellipsoid.flattening * (2 - ellipsoid.flattening));
    }

    // Mercator's northing of a latitude for a globe of radius 1, and back.
    function mercator(latitude, e) {
        return Math.asinh(Math.tan(latitude)) - e * Math.atanh(e * Math.sin(latitude));
    }
    function latitudeOf(northing, e) {
        let latitude = Math.atan(Math.sinh(northing));
        for (let i = 0; i < 8; i++) latitude = Math.atan(Math.sinh(northing + e * Math.atanh(e * Math.sin(latitude))));
        return latitude;
    }

    // UTM, by Krueger's series.
    function utmScale(n) {
        return 0.9996 * WGS84.radius / (1 + n) * (1 + n * n / 4 + n * n * n * n / 64);
    }
    function toUtm(longitude, latitude, zone) {
        const n = WGS84.flattening / (2 - WGS84.flattening);
        const waves = [
            n / 2 - 2 * n ** 2 / 3 + 5 * n ** 3 / 16 + 41 * n ** 4 / 180,
            13 * n ** 2 / 48 - 3 * n ** 3 / 5 + 557 * n ** 4 / 1440,
            61 * n ** 3 / 240 - 103 * n ** 4 / 140,
            49561 * n ** 4 / 161280,
        ];
        const east = (longitude - (6 * zone - 183)) * DEGREE;
        const slope = Math.sinh(mercator(latitude * DEGREE, eccentricity(WGS84)));
        const x = Math.atan2(slope, Math.cos(east));
        const y = Math.asinh(Math.sin(east) / Math.hypot(slope, Math.cos(east)));
        let north = x;
        let side = y;
        for (let i = 0; i < 4; i++) {
            const turns = 2 * (i + 1);
            north += waves[i] * Math.sin(turns * x) * Math.cosh(turns * y);
            side += waves[i] * Math.cos(turns * x) * Math.sinh(turns * y);
        }
        return { x: 500000 + utmScale(n) * side, y: utmScale(n) * north };
    }
    function fromUtm(x, y, zone) {
        const n = WGS84.flattening / (2 - WGS84.flattening);
        const waves = [
            n / 2 - 2 * n ** 2 / 3 + 37 * n ** 3 / 96 - n ** 4 / 360,
            n ** 2 / 48 + n ** 3 / 15 - 437 * n ** 4 / 1440,
            17 * n ** 3 / 480 - 37 * n ** 4 / 840,
            4397 * n ** 4 / 161280,
        ];
        const north = y / utmScale(n);
        const side = (x - 500000) / utmScale(n);
        let a = north;
        let b = side;
        for (let i = 0; i < 4; i++) {
            const turns = 2 * (i + 1);
            a -= waves[i] * Math.sin(turns * north) * Math.cosh(turns * side);
            b -= waves[i] * Math.cos(turns * north) * Math.sinh(turns * side);
        }
        const slope = Math.sin(a) / Math.hypot(Math.sinh(b), Math.cos(a));
        return {
            longitude: 6 * zone - 183 + Math.atan2(Math.sinh(b), Math.cos(a)) / DEGREE,
            latitude: latitudeOf(Math.asinh(slope), eccentricity(WGS84)) / DEGREE,
        };
    }

    // The map's length of a short step to the north, over its true length on the ellipsoid. The projection keeps the
    // shapes, so every other direction has the same scale.
    function utmScaleAt(longitude, latitude, zone) {
        const step = 1e-3;
        const from = toUtm(longitude, latitude - step, zone);
        const to = toUtm(longitude, latitude + step, zone);
        const e = eccentricity(WGS84);
        const curve = WGS84.radius * (1 - e * e) / (1 - (e * Math.sin(latitude * DEGREE)) ** 2) ** 1.5;
        return Math.hypot(to.x - from.x, to.y - from.y) / (curve * 2 * step * DEGREE);
    }

    // The scan's own system: a cone, with its constants in metres and degrees.
    function fromOregonLambert(x, y) {
        const e = eccentricity(GRS80);
        function width(latitude) { return Math.cos(latitude) / Math.sqrt(1 - (e * Math.sin(latitude)) ** 2); }
        const south = 43 * DEGREE;
        const north = 45.5 * DEGREE;
        const cone = (Math.log(width(south)) - Math.log(width(north))) / (mercator(north, e) - mercator(south, e));
        const scale = GRS80.radius * width(south) * Math.exp(cone * mercator(south, e)) / cone;
        const tip = scale * Math.exp(-cone * mercator(41.75 * DEGREE, e));
        const east = x - 400000;
        const down = tip - y;
        return {
            longitude: -120.5 + Math.atan2(east, down) / cone / DEGREE,
            latitude: latitudeOf(-Math.log(Math.hypot(east, down) / scale) / cone, e) / DEGREE,
        };
    }

    function fromWebMercator(x, y) {
        return { longitude: x / WGS84.radius / DEGREE, latitude: Math.atan(Math.sinh(y / WGS84.radius)) / DEGREE };
    }

    // The shortest way over the ellipsoid in metres (Vincenty's formula; not for two ends of the Earth).
    function distance(from, to) {
        const f = WGS84.flattening;
        const b = WGS84.radius * (1 - f);
        const u1 = Math.atan((1 - f) * Math.tan(from.latitude * DEGREE));
        const u2 = Math.atan((1 - f) * Math.tan(to.latitude * DEGREE));
        const turn = (to.longitude - from.longitude) * DEGREE;
        if (Math.abs(turn) + Math.abs(u1 - u2) < 1e-13) return 0;
        let lambda = turn;
        let sine, cosine, sigma, squared, middle;
        for (let i = 0; i < 50; i++) {
            sine = Math.hypot(Math.cos(u2) * Math.sin(lambda), Math.cos(u1) * Math.sin(u2) - Math.sin(u1) * Math.cos(u2) * Math.cos(lambda));
            cosine = Math.sin(u1) * Math.sin(u2) + Math.cos(u1) * Math.cos(u2) * Math.cos(lambda);
            sigma = Math.atan2(sine, cosine);
            const alpha = Math.cos(u1) * Math.cos(u2) * Math.sin(lambda) / sine;
            squared = 1 - alpha * alpha;
            middle = squared > 1e-12 ? cosine - 2 * Math.sin(u1) * Math.sin(u2) / squared : 0;
            const c = f / 16 * squared * (4 + f * (4 - 3 * squared));
            lambda = turn + (1 - c) * f * alpha * (sigma + c * sine * (middle + c * cosine * (2 * middle * middle - 1)));
        }
        const u = squared * (WGS84.radius ** 2 - b * b) / (b * b);
        const p = 1 + u / 16384 * (4096 + u * (-768 + u * (320 - 175 * u)));
        const q = u / 1024 * (256 + u * (-128 + u * (74 - 47 * u)));
        const change = q * sine * (middle + q / 4 * (cosine * (2 * middle * middle - 1) - q / 6 * middle * (4 * sine * sine - 3) * (4 * middle * middle - 3)));
        return b * p * (sigma - change);
    }

    // The coasts as one SVG path. place(longitude, latitude) gives a corner's [x, y].
    function coastPath(place) {
        let path = "";
        COASTS.forEach(function (coast) {
            for (let i = 0; i < coast.length; i += 2) {
                const p = place(coast[i], coast[i + 1]);
                path += `${i === 0 ? "M" : "L"}${p[0].toFixed(1)},${p[1].toFixed(1)}`;
            }
            path += "Z";
        });
        return path;
    }

    // 4878056 as "4 878 056".
    function group(value) {
        return String(Math.round(value)).replace(/\B(?=(\d{3})+(?!\d))/g, "\u00a0").replace("-", "−");
    }
    function placeText(place) {
        const north = place.latitude < 0 ? "S" : "N";
        const east = place.longitude < 0 ? "W" : "E";
        return `${Math.abs(place.latitude).toFixed(3)}° ${north}, ${Math.abs(place.longitude).toFixed(3)}° ${east}`;
    }

    return {
        DEGREE: DEGREE,
        RADIUS: WGS84.radius,
        SCAN: SCAN,
        toUtm: toUtm,
        fromUtm: fromUtm,
        utmScaleAt: utmScaleAt,
        fromOregonLambert: fromOregonLambert,
        fromWebMercator: fromWebMercator,
        distance: distance,
        coastPath: coastPath,
        group: group,
        placeText: placeText,
    };
})();

// The world on Web Mercator with a disc 1000 km wide that the reader moves: its outline is projected point by point.
RasmLab.register("mercator-disc", function (lab) {
    const svg = lab.svg(760, 420, "Left: the world on a Web Mercator map with a disc 1000 kilometres wide. Right: the disc at its true size, inside the disc as the map draws it at that latitude.");
    const scaleOut = lab.readout("1 km on the ground measures, on the map");
    const areaOut = lab.readout("areas are too large");
    const latitudeOut = lab.readout("latitude of the disc");
    const note = lab.note();
    const taskTwice = lab.task("Find a latitude where every distance on the map is twice too long.");
    const taskArea = lab.task("Make the disc's area ten times too large.");

    const SIZE = 400;
    const LEFT = 10;
    const TOP = 10;
    const PIXEL = 2 * Math.PI / SIZE;       // in radians of longitude
    function sx(longitude) { return LEFT + SIZE / 2 + longitude * MapMath.DEGREE / PIXEL; }
    function sy(latitude) { return TOP + SIZE / 2 - Math.asinh(Math.tan(latitude * MapMath.DEGREE)) / PIXEL; }

    // The map ends where it is a square, at 85.05 degrees; Antarctica's south end is cut there.
    lab.el(svg, "rect", { x: LEFT, y: TOP, width: SIZE, height: SIZE, class: "zone" });
    lab.el(svg, "path", { class: "box", d: MapMath.coastPath(function (longitude, latitude) { return [sx(longitude), sy(Math.max(latitude, -85.05))]; }) });
    [-60, -30, 0, 30, 60, 80].forEach(function (latitude) {
        lab.el(svg, "path", { class: "arrow thin dashed", d: `M${LEFT},${sy(latitude)}H${LEFT + SIZE}` });
        lab.el(svg, "text", { x: LEFT + SIZE + 6, y: sy(latitude) + 4, class: "small", text: latitude === 0 ? "0°" : `${Math.abs(latitude)}° ${latitude < 0 ? "S" : "N"}` });
    });
    const disc = lab.el(svg, "polygon", { class: "accent o-75" });

    const LENS = { x: 606, y: 210, r: 22 };
    lab.el(svg, "text", { x: LENS.x, y: 24, class: "mid title", text: "The same disc, larger" });
    const mapDisc = lab.el(svg, "circle", { cx: LENS.x, cy: LENS.y, class: "accent" });
    lab.el(svg, "circle", { cx: LENS.x, cy: LENS.y, r: LENS.r, class: "ok" });
    lab.el(svg, "text", { x: LENS.x, y: 372, class: "mid small t-ok", text: "green: 1000 km wide on the ground" });
    const mapText = lab.el(svg, "text", { x: LENS.x, y: 390, class: "mid small t-hot" });

    const handle = lab.handle(svg, {
        x: sx(MapMath.SCAN.longitude), y: sy(MapMath.SCAN.latitude), label: "The disc's place on the map", r: 5,
        minX: sx(-170), maxX: sx(170), minY: sy(80), maxY: sy(-80),
    });

    lab.draw(function () {
        const longitude = (handle.x - LEFT - SIZE / 2) * PIXEL;
        const latitude = Math.atan(Math.sinh((TOP + SIZE / 2 - handle.y) * PIXEL));
        const reach = 500000 / MapMath.RADIUS;
        const points = [];
        for (let i = 0; i < 72; i++) {
            const way = i * 5 * MapMath.DEGREE;
            const at = Math.asin(Math.sin(latitude) * Math.cos(reach) + Math.cos(latitude) * Math.sin(reach) * Math.cos(way));
            const side = longitude + Math.atan2(Math.sin(way) * Math.sin(reach) * Math.cos(latitude), Math.cos(reach) - Math.sin(latitude) * Math.sin(at));
            points.push(`${lab.clamp(sx(side / MapMath.DEGREE), LEFT, LEFT + SIZE).toFixed(1)},${Math.max(TOP, sy(at / MapMath.DEGREE)).toFixed(1)}`);
        }
        lab.set(disc, { points: points.join(" ") });
        const scale = 1 / Math.cos(latitude);
        lab.set(mapDisc, { r: (LENS.r * scale).toFixed(1) });
        lab.set(mapText, { text: `orange: ${MapMath.group(1000 * scale)} km wide on the map` });
        scaleOut.set(`${scale.toFixed(2)} km`, scale > 1.1 ? "bad" : "ok");
        areaOut.set(`${(scale * scale).toFixed(1)} times`, scale > 1.1 ? "bad" : "ok");
        latitudeOut.set(`${Math.abs(latitude / MapMath.DEGREE).toFixed(1)}° ${latitude < 0 ? "S" : "N"}`);
        if (scale < 1.1) note.set("Near the equator the cylinder touches the globe, and the map is almost right.", "ok");
        else note.set(`A small shape is still right, a circle stays a circle. But a length read from the map must be divided by ${scale.toFixed(2)} here.`, "bad");
        taskTwice.reach(Math.abs(scale - 2) < 0.06);
        taskArea.reach(Math.abs(scale * scale - 10) < 0.6);
    });
});

// Three UTM zones side by side, a place that the reader moves, and the zone whose cylinder is used: the curve is how
// much longer a kilometre is on the map along the place's latitude.
RasmLab.register("utm-zone", function (lab) {
    const svg = lab.svg(760, 400, "Top: the UTM zones 9, 10 and 11 as columns of 6 degrees, from the equator to 84 degrees north, with a place in them. Bottom: a curve of the map's error in metres per kilometre along the place's latitude, for the zone in use.");
    const zone = lab.choice({ label: "Zone in use", options: [{ value: 9, label: "9" }, { value: 10, label: "10" }, { value: 11, label: "11" }], value: 10 });
    const eastOut = lab.readout("easting, x");
    const northOut = lab.readout("northing, y");
    const scaleOut = lab.readout("scale factor");
    const note = lab.note();
    const taskTrue = lab.task("Find a place where a kilometre on the map is right to 5 cm.");
    const taskEdge = lab.task("Stay in the place's own zone, and make a kilometre on the map 80 cm too long or more.");
    const taskWrong = lab.task("Use the neighbour's zone for a place, and make the error larger than 2 m in a kilometre.");

    const WEST = -132;
    const LEFT = 64;
    const DEGREE_WIDTH = 37;
    const MAP_TOP = 34;
    const MAP_HEIGHT = 168;
    const ZERO = 352;
    const METER = 30;           // pixels for a metre of error in a kilometre
    function sx(longitude) { return LEFT + (longitude - WEST) * DEGREE_WIDTH; }
    function sy(latitude) { return MAP_TOP + MAP_HEIGHT - latitude * 2; }

    const columns = {};
    [9, 10, 11].forEach(function (number) {
        const x = sx(6 * number - 186);
        columns[number] = lab.el(svg, "rect", { x: x, y: MAP_TOP, width: 6 * DEGREE_WIDTH, height: MAP_HEIGHT, class: "zone" });
        lab.el(svg, "path", { class: "arrow thin dashed", d: `M${x + 3 * DEGREE_WIDTH},${MAP_TOP}V${MAP_TOP + MAP_HEIGHT}` });
        lab.el(svg, "text", { x: x + 3 * DEGREE_WIDTH, y: 22, class: "mid title", text: `zone ${number}` });
    });
    [0, 20, 40, 60, 80].forEach(function (latitude) {
        lab.el(svg, "path", { class: "grid", d: `M${LEFT},${sy(latitude)}H${sx(-114)}` });
        lab.el(svg, "text", { x: LEFT - 8, y: sy(latitude) + 4, class: "end small", text: latitude === 0 ? "0°" : `${latitude}° N` });
    });
    const labels = [{ x: LEFT, y: 240, class: "small halo", text: "how much longer a kilometre is on the map, at the place's latitude" }];
    for (let longitude = -132; longitude <= -114; longitude += 3) {
        labels.push({ x: sx(longitude), y: MAP_TOP + MAP_HEIGHT + 16, class: "mid small halo", text: `${-longitude}° W` });
    }
    [0, 1, 2, 3].forEach(function (meters) {
        lab.el(svg, "path", { class: "grid", d: `M${LEFT},${ZERO - meters * METER}H${sx(-114)}` });
        lab.el(svg, "text", { x: LEFT - 8, y: ZERO - meters * METER + 4, class: "end small", text: meters === 0 ? "0" : `+${meters} m` });
    });
    lab.el(svg, "path", { class: "arrow ok", d: `M${LEFT},${ZERO}H${sx(-114)}` });
    lab.el(svg, "text", { x: sx(-114), y: ZERO + 36, class: "end small t-ok", text: "green line: exactly right" });
    const curve = lab.el(svg, "path", { class: "arrow hot thick" });
    const drop = lab.el(svg, "path", { class: "arrow thin dashed" });
    labels.forEach(function (label) { lab.el(svg, "text", label); });    // over the dashed line
    const dot = lab.el(svg, "circle", { r: 6, class: "accent" });
    const handle = lab.handle(svg, {
        x: sx(MapMath.SCAN.longitude), y: sy(MapMath.SCAN.latitude), label: "The place",
        minX: sx(-131.99), maxX: sx(-114.01), minY: sy(84), maxY: sy(0),
    });

    lab.draw(function () {
        const longitude = WEST + (handle.x - LEFT) / DEGREE_WIDTH;
        const latitude = (MAP_TOP + MAP_HEIGHT - handle.y) / 2;
        const own = Math.floor((longitude + 180) / 6) + 1;
        const place = MapMath.toUtm(longitude, latitude, zone.value);
        const scale = MapMath.utmScaleAt(longitude, latitude, zone.value);
        const error = (scale - 1) * 1000;

        let path = "";
        for (let at = WEST; at <= -114; at += 0.25) {
            const height = (MapMath.utmScaleAt(at, latitude, zone.value) - 1) * 1000;
            if (height > 3.4) continue;     // out of the picture, always at the far ends
            path += `${path === "" ? "M" : "L"}${sx(at).toFixed(1)},${(ZERO - height * METER).toFixed(1)}`;
        }
        lab.set(curve, { d: path });
        const top = ZERO - Math.min(error, 3.4) * METER;
        lab.set(dot, { cx: handle.x, cy: top, class: error > 3.4 ? "hide" : "accent" });
        lab.set(drop, { d: `M${handle.x},${handle.y}V${top}` });
        for (const number in columns) lab.set(columns[number], { class: Number(number) === zone.value ? "accent" : "zone" });

        eastOut.set(`${MapMath.group(place.x)} m`);
        northOut.set(`${MapMath.group(place.y)} m`);
        scaleOut.set(scale.toFixed(5), Math.abs(error) <= 1 ? "ok" : "bad");
        const size = Math.abs(error) >= 1 ? `${Math.abs(error).toFixed(1)} m` : `${Math.round(Math.abs(error) * 100)} cm`;
        const says = Math.abs(error) < 0.005 ? "A kilometre is exactly right on the map here." : `A kilometre is ${size} too ${error < 0 ? "short" : "long"} on the map here.`;
        if (own !== zone.value) note.set(`The place is in zone ${own}, but the numbers are zone ${zone.value}'s. ${says} Read them as zone ${own}'s, and they are a place ${6 * Math.abs(own - zone.value)}° away.`, "bad");
        else note.set(`${says} The place is ${MapMath.group(Math.abs(place.x - 500000) / 1000)} km from the zone's middle line.`, "ok");

        taskTrue.reach(Math.abs(error) <= 0.05);
        taskEdge.reach(own === zone.value && error >= 0.8);
        taskWrong.reach(own !== zone.value && error > 2);
    });
});

// The scan's two numbers, read in the system and the unit that the reader chooses, on a map of the world. The start is
// the page's worked example.
RasmLab.register("same-numbers", function (lab) {
    const svg = lab.svg(760, 320, "A map of the world with two marks: the scan's true place in Oregon, and the place that the chosen system and unit give.");
    const system = lab.choice({ label: "System", options: [{ value: "lambert", label: "Oregon Lambert" }, { value: "utm", label: "UTM zone 10 N" }, { value: "web", label: "Web Mercator" }], value: "lambert" });
    const unit = lab.choice({ label: "Unit", options: [{ value: 0.3048, label: "foot" }, { value: 1200 / 3937, label: "US survey foot" }, { value: 1, label: "metre" }], value: 0.3048 });
    const placeOut = lab.readout("the place");
    const awayOut = lab.readout("away from the scan's true place");
    const note = lab.note();
    const taskUnit = lab.task("Keep the right system, and still put the scan more than 500 km away.");
    const taskAfrica = lab.task("Put the scan on land in Africa.");
    const taskSmall = lab.task("Make a mistake smaller than 1 m, that nobody will see on a map.");

    function sx(longitude) { return 20 + (longitude + 180) * 2; }
    function sy(latitude) { return 14 + (80 - latitude) * 2; }
    lab.el(svg, "rect", { x: sx(-180), y: sy(80), width: 720, height: 280, class: "zone" });
    lab.el(svg, "path", { class: "box", d: MapMath.coastPath(function (longitude, latitude) { return [sx(longitude), lab.clamp(sy(latitude), sy(80), sy(-60))]; }) });
    for (let latitude = -30; latitude <= 60; latitude += 30) lab.el(svg, "path", { class: "grid", d: `M${sx(-180)},${sy(latitude)}H${sx(180)}` });
    for (let longitude = -120; longitude <= 120; longitude += 60) lab.el(svg, "path", { class: "grid", d: `M${sx(longitude)},${sy(80)}V${sy(-60)}` });
    lab.el(svg, "text", { x: sx(0) + 5, y: sy(-60) - 6, class: "small", text: "Greenwich" });
    lab.el(svg, "text", { x: sx(180) - 6, y: sy(0) - 5, class: "end small", text: "equator" });
    const way = lab.el(svg, "path", { class: "arrow bad dashed" });
    const home = { x: sx(MapMath.SCAN.longitude), y: sy(MapMath.SCAN.latitude) };
    lab.el(svg, "circle", { cx: home.x, cy: home.y, r: 9, class: "ok" });
    lab.el(svg, "text", { x: home.x - 14, y: home.y + 4, class: "end small halo", text: "the scan" });
    const mark = lab.el(svg, "circle", { r: 5, class: "bad" });

    lab.draw(function () {
        const x = MapMath.SCAN.x * unit.value;
        const y = MapMath.SCAN.y * unit.value;
        let place = null;
        if (system.value === "lambert") place = MapMath.fromOregonLambert(x, y);
        else if (system.value === "utm") place = MapMath.fromUtm(x, y, 10);
        else place = MapMath.fromWebMercator(x, y);
        const away = MapMath.distance(MapMath.SCAN, place);
        const right = away < 0.01;
        lab.set(mark, { cx: sx(place.longitude), cy: sy(place.latitude), class: right ? "ok" : "bad" });
        lab.set(way, { d: `M${home.x},${home.y}L${sx(place.longitude)},${sy(place.latitude)}` });
        placeOut.set(MapMath.placeText(place), right ? "ok" : "bad");
        awayOut.set(away >= 1000 ? `${MapMath.group(away / 1000)} km` : `${away.toFixed(2)} m`, right ? "ok" : "bad");
        const meters = `x = ${MapMath.group(x)} m, y = ${MapMath.group(y)} m. `;
        if (right) note.set(meters + "The right system and the right unit: Oregon, in the west of the USA.", "ok");
        else if (away < 1) note.set(meters + "The two feet differ by 2 parts in a million. It is less than a metre here, but two scans no longer fit together.", "bad");
        else if (system.value === "lambert") note.set(meters + "The right system, but the numbers are not metres: the scan moves to Canada.", "bad");
        else note.set(meters + "Another system gives another place. Nothing in the two numbers says that it is wrong.", "bad");
        taskUnit.reach(system.value === "lambert" && away > 500000);
        taskAfrica.reach(system.value === "web" && unit.value === 1);
        taskSmall.reach(!right && away < 1);
    });
});
