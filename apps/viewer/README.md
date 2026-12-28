# RASM Viewer

Open a LiDAR scan, see where it is on the map, measure it, and send what you see.

**[Open it in your browser](https://adel-elmala.github.io/rasm/live/rasm_viewer.html)**, or [with a scan of Autzen Stadium](https://adel-elmala.github.io/rasm/live/rasm_viewer.html?scan=https://s3.amazonaws.com/hobu-lidar/autzen-classified.copc.laz).

The web page and the desktop app open a LAS or LAZ file and color it by height, intensity or class, with a legend, and cut it with a box or a plane. A COPC file streams as it is, from the disk or from a web address, and any other file is sorted into a COPC copy first. The scan lies on a map. You can measure in it, save an image, and copy a link to what you see.

**The desktop app** for macOS and Windows is `rasm-viewer-<version>-<system>.zip` on the [release page](https://github.com/adel-elmala/rasm/releases), from version 0.3.0 on. Its README says what it needs. Or build it:

```sh
cmake --build --preset macOS-release --target rasm_viewer      # or x64-release, linux-release
./build/macOS-release/apps/viewer/rasm_viewer scan.laz          # or start it alone and drop a file on it
./build/macOS-release/apps/viewer/rasm_viewer https://s3.amazonaws.com/hobu-lidar/autzen-classified.copc.laz
```

The file or the address comes first, before any option (`scan.laz --backend vulkan`). From the web only the parts in view are downloaded, so the file must be COPC and its server must answer range requests, as cloud storage does. Any other LAS or LAZ file has to be downloaded first. On Linux the build needs `libcurl4-openssl-dev`.

In the web page, drop a file on the picture, choose one, or paste an address. A link can name the scan: `rasm_viewer.html?scan=<address of a COPC file>`. The scan's server must then let other sites read it (CORS). To build the page, see the [build guide](../../docs/build_guide.md).

The map under the scan is OpenStreetMap's. *Map* in the panel turns it off, and *Map service* takes the address of another one, such as `https://.../{z}/{x}/{y}.png`, with the credit it asks for. `--map <address>` does the same from the command line. A service needs PNG or JPEG images of 256 pixels in the usual Web Mercator tiles.

The map follows the hills. Their heights come from [Terrain Tiles on AWS](https://registry.opendata.aws/terrain-tiles/), which many agencies' [measurements](https://github.com/tilezen/joerd/blob/master/docs/attribution.md) went into. *Terrain* in the panel makes the map flat, and *Terrain service* or `--terrain <address>` takes another service. It needs PNG images in the Terrarium format, where a color is a height.

The desktop app's sorted copies are in the user's cache folder (`~/Library/Caches/RASM Viewer` on a Mac, `%LOCALAPPDATA%\RASM Viewer` on Windows, `~/.cache/rasm-viewer` on Linux). The viewer keeps 20 GiB of them and deletes the ones used longest ago. The map's images are there too, 512 MB at most. You can delete the folder at any time. While it sorts, it needs free disk space of 40 to 50 bytes a point for an aerial scan, and the copy itself.

The panel colors the scan by its own colors, by height, by intensity (how much of the laser's light came back) or by class (ground, building, water, ...), whichever the file has. The legend shows what the colors mean, with the class names of the LAS specification. `--color height|intensity|class` starts with one of them.

*Cut* in the panel takes away what is in the way. *Keep only a box* shows what is inside a box, and *Cut with a plane* removes one side of a plane. Drag the dots in the picture to move their sides, or use the sliders, which also turn them. *Start over* puts them back. The map stays whole. `--cut box|plane` starts with one of them.

*Count the points* under *Cut* gives the number of points the cut keeps, or of the whole scan without a cut, and how many of them are of each class. It reads every one of these points from the file, not only those in the picture, so it can take a while for a large scan, and from a web address it downloads them. Another cut needs another count. `--count` counts at the start and prints the numbers.

*Measure* in the panel has two tools. *Distance* takes two clicks on the scan, and gives the straight distance, the horizontal one and the difference in height. *Area* takes three clicks or more around an area. Click the last corner again to finish. It gives the area as on a map, the area along its slope (what a roof or a wall has) and the length of the outline. Only points of the scan can be clicked, not the map, and not what is cut away. The results are in the file's units, and stay in the picture until you remove them. `--measure x,y,z/x,y,z` starts with one between these points, in the file's coordinates.

*Copy a link* makes a link that opens the same view: the camera, the coloring, the cut, the measurements, and whether the map is on. A scan from a web address opens with it. A file on your computer does not travel with the link: whoever opens the link is asked for their own copy of the file, by its name. Paste a link into *Open from the web*, or give it to the desktop app instead of a file, and it opens there too.

- Everything a link says is behind its `#`, which a browser does not send to the page's server. Anyone who has the link can read it: the scan's address as you gave it (with the key of a signed address), or the file's name.
- A link can turn the map off for the other person, never on. When it brings the UTM zone for a file of their own that names no coordinate system, the map stays off until they turn it on, because its server would learn where their file is. The address of your own map service is not in it.
- A link longer than 8000 characters is not read, and *Copy a link* makes none: that is about 100 measurements.
- `--link <link>` shows a link's view on the file given before it, and `--print-link` prints a link to the first view.

*Save an image* saves the picture as a PNG with its legend, its measurements and the map's credit, without the panel and the cut's handles. It goes into your Pictures folder, or into the browser's downloads. `--image <file.png>` does it for the first view.

Drag to move, drag with the right button (or hold Shift) to turn, and turn the wheel to zoom at what is under the pointer. *Show all* brings the whole scan back. F1 shows the frame times (fn and F1 on a Mac).

## Who it is for

Someone who was given a LAS or LAZ file and needs an answer from it today: an engineer, a surveyor's client, a GIS analyst, a student. They know their site. They don't need to know point cloud software.

## The one job

> "How high is this, how far is that, and can you see it too?"

1. **Open.** Drop a file on the window, or paste a web address. The points appear at once and get sharper.
2. **Look.** The scan lies on a map, in its real place. Color it by height, class, intensity or its own colors, with a legend. Cut away what is in front with a box or a plane.
3. **Measure.** Click points to get a distance, a height difference or an area. Select the points in a box and count them by class.
4. **Send.** Save an image, or copy a link that opens the same view with the same cuts and measurements.

The file stays on the user's computer. Nothing is uploaded and there is no account. The map's images and the ground's heights come from two services on the web, which therefore learn the area you look at. Turn the map off if they must not, or *Terrain* alone.

## Two builds of one program

| | Web page | Desktop app |
|---|---|---|
| For | A first look, and opening a link | Big files |
| Runs on | Chrome first, then Safari | macOS and Windows; Linux from source |
| COPC file (a LAZ file sorted for streaming) | Any size, from disk or a web address: only the parts in view are read | The same |
| Other LAS or LAZ file, from disk | Up to 30 million points, because the sorted copy is kept in memory. It is sorted each time the page opens it: 30 million points took 16 seconds and 3.5 GB in Chrome on an M4 Pro | Any size: it is sorted once into a file on disk, with a progress bar, and opens fast after that |

A link holds the scan's web address and the view. For a scan that is only on the sender's computer, the link holds the file's name and the view, and the other person opens their own copy of the file.

## Where the scan is on Earth

The viewer reads the coordinate system written in the file. It converts the common kinds itself: UTM and the other systems based on a Transverse Mercator or a Lambert Conformal Conic projection, Web Mercator, and Earth-centered coordinates. The panel shows where the middle of the scan is, as latitude and longitude. If the file names no system, or one we don't support, the scan still opens and can be measured, without a map, and the user can choose a UTM zone.

- The map is for finding your way, not for surveying: it can be a few metres off, and more for a system on an old datum: the viewer says when it can be some hundred metres. Measurements use the file's own coordinates, never the map's.
- Lengths and areas are those of the file's own projection, as surveyors work: a length in UTM is within about 0.1 % of the ground's. Web Mercator is the exception: its metres are much too long away from the equator, so the viewer corrects them.
- In a file whose system we don't support, the numbers are measured as they are, without a unit. Its heights must have the unit of its x and y.
- Heights are shown as the file has them, in the file's unit.
- The map is OpenStreetMap's, or that of another service whose address the user gives, with the credit always visible.
- The ground's heights are moved to fit the scan's lowest points, because the two often count from another zero. Under the scan the map is kept a little below the points. Far from the scan it can be some metres off. Without the heights the map is a flat sheet just below the scan.
- Its images are kept for as long as the service says, a week if it does not, as [OpenStreetMap asks](https://operations.osmfoundation.org/policies/tiles/). Only the images in view and the ones right beside them are loaded, so there is no map for later use without a connection.

## What it leaves out

- Changing the scan: cleaning, classifying, aligning several scans, saving an edited file.
- Making new data: surfaces, contour lines, volumes, reports.
- Other formats: E57, PLY, photos, building models.
- Accounts, uploads, hosting and comments.
- Phones and tablets.

A request for one of these is written down, not built, until the viewer is done.

## How it is built

It uses only RASM's public API. Where the API is not enough, the gap goes into the [review](../../docs/code_review.md) and is fixed in the engine, not worked around here. The order of the work is in the [development plan](../../docs/development_plan.md), phase 9.

## It is done when

- Anyone can open the web page or download the app.
- It opens a cloud larger than the memory of the Mac it is tested on (24 GiB). It does: a generated LAS file of 26.3 GB (732 million points) takes about 2 minutes the first time, because the viewer sorts it, and 2 seconds after that, with at most 3.5 GB of memory.
- Later: five people from outside the project have opened a file of their own and said what was missing.
