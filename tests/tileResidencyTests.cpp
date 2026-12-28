#include "rasm/renderer.h"
#include "scene/tileResidency.h"

#include "doctest/doctest.h"

#include <algorithm>
#include <vector>

using rasm::TileCost;
using rasm::TileDesc;
using rasm::TileHandle;
using rasm::TileRefine;
using rasm::TileResidency;
using rasm::TileState;
using rasm::TileStreamerConfig;
using rasm::TileUnit;
using rasm::TileView;

namespace
{
    constexpr uint64_t TILE_BYTES = 100;

    // A camera at the origin looking down -z, 500 pixels per unit at depth 1, with no side planes: every tile is seen.
    TileView makeView()
    {
        TileView view;
        view.pixelsPerUnit = 500.0;
        for (glm::dvec4 &plane : view.planes)
            plane = glm::dvec4(0.0, 0.0, 0.0, 1.0);
        return view;
    }

    TileCost bytes(uint64_t count)
    {
        TileCost cost;
        cost.units[static_cast<uint32_t>(TileUnit::BYTES)] = count;
        return cost;
    }

    // Plenty of every pool; budget bytes.
    TileCost limits(uint64_t budget)
    {
        TileCost cost;
        for (uint64_t &value : cost.units)
            value = 1u << 30;
        cost.units[static_cast<uint32_t>(TileUnit::BYTES)] = budget;
        return cost;
    }

    // A tile at depth z ahead of the camera: the nearer or the larger its error, the larger its screen error.
    TileDesc tileAt(double z, double error, TileHandle parent = {}, TileRefine refine = TileRefine::REPLACE)
    {
        return {.parent = parent, .center = glm::dvec3(0.0, 0.0, -z), .radius = 1.0, .geometricError = error, .refine = refine};
    }

    bool contains(const std::vector<uint32_t> &list, TileHandle tile)
    {
        return std::find(list.begin(), list.end(), static_cast<uint32_t>(tile.index)) != list.end();
    }

    // The application's side: every tile handed out gets its content at once, and is ready in the next update.
    void giveContent(TileResidency &residency, uint64_t size = TILE_BYTES)
    {
        for (uint32_t index : residency.getToLoad())
            residency.setLoading(residency.handleOf(index), {});
        std::vector<uint32_t> loading = residency.getLoading();
        for (uint32_t index : loading)
            residency.setReady(residency.handleOf(index), bytes(size));
    }

    void update(TileResidency &residency, const TileHandle *wanted, uint32_t count, const TileCost &limits)
    {
        const TileView view = makeView();
        const rasm::TileSceneCut cut{.wanted = wanted, .wantedCount = count};
        residency.update(&view, 1, &cut, 1, limits);
    }

    void step(TileResidency &residency, const TileHandle *wanted, uint32_t count, uint64_t budget)
    {
        update(residency, wanted, count, limits(budget));
    }
}

TEST_CASE("the screen error is the error over the depth of the sphere's near side, the most over the views")
{
    TileView views[2] = {makeView(), makeView()};
    // 10 units ahead, radius 2: depth 8, so 0.5 units of error are 0.5 * 500 / 8 pixels.
    CHECK(rasm::getTileScreenError(views, 1, glm::dvec3(0.0, 0.0, -10.0), 2.0, 0.5) == doctest::Approx(31.25));
    // The second view is nearer: it wins.
    views[1].origin = glm::dvec3(0.0, 0.0, -5.0);
    CHECK(rasm::getTileScreenError(views, 2, glm::dvec3(0.0, 0.0, -10.0), 2.0, 0.5) == doctest::Approx(250.0 / 3.0));
    // Outside a side plane (x >= 0 inside) by more than its radius, it counts for nothing.
    views[0].planes[0] = glm::dvec4(1.0, 0.0, 0.0, 0.0);
    CHECK(rasm::getTileScreenError(views, 1, glm::dvec3(-3.0, 0.0, -10.0), 2.0, 0.5) == 0.0);
    CHECK(rasm::getTileScreenError(views, 1, glm::dvec3(-1.0, 0.0, -10.0), 2.0, 0.5) > 0.0);
    // Orthographic: the same pixels per unit at every depth.
    views[0] = makeView();
    views[0].orthographic = true;
    views[0].pixelsPerUnit = 4.0;
    CHECK(rasm::getTileScreenError(views, 1, glm::dvec3(0.0, 0.0, -1000.0), 2.0, 0.5) == doctest::Approx(2.0));
    // A camera inside the sphere: huge, and still larger for a larger error.
    CHECK(rasm::getTileScreenError(views + 1, 1, glm::dvec3(0.0, 0.0, -5.0), 2.0, 1.0) > rasm::getTileScreenError(views + 1, 1, glm::dvec3(0.0, 0.0, -5.0), 2.0, 0.5));
}

TEST_CASE("parents load first, within the loads per frame and in flight")
{
    TileResidency residency({.maxLoadsPerFrame = 2, .maxLoadsInFlight = 3});
    const TileHandle root = residency.create(tileAt(10.0, 8.0));
    TileHandle children[4];
    for (uint32_t i = 0; i < 4; ++i)
        children[i] = residency.create(tileAt(10.0 + i, 4.0, root));

    step(residency, children, 4, 1u << 20);
    // The root has the largest error, then the nearest child.
    REQUIRE(residency.getToLoad().size() == 2);
    CHECK(residency.handleOf(residency.getToLoad()[0]) == root);
    CHECK(residency.handleOf(residency.getToLoad()[1]) == children[0]);
    CHECK(residency.find(root)->state == TileState::REQUESTED);

    // No content yet: one more fits in flight.
    step(residency, children, 4, 1u << 20);
    REQUIRE(residency.getToLoad().size() == 1);
    CHECK(residency.handleOf(residency.getToLoad()[0]) == children[1]);
    step(residency, children, 4, 1u << 20);
    CHECK(residency.getToLoad().empty());
    CHECK(residency.getStats().loading == 3);
}

TEST_CASE("a parent stands in until all its children are ready, and they swap in one update")
{
    TileResidency residency({.maxLoadsPerFrame = 1});
    const TileHandle root = residency.create(tileAt(10.0, 8.0));
    TileHandle children[4];
    for (uint32_t i = 0; i < 4; ++i)
        children[i] = residency.create(tileAt(10.0 + i, 4.0, root));

    // Nothing is ready: a hole for each wanted tile.
    step(residency, children, 4, 1u << 20);
    CHECK(residency.getStats().holes == 4);
    giveContent(residency);
    step(residency, children, 4, 1u << 20);
    CHECK(residency.find(root)->drawn);
    CHECK(contains(residency.getToShow(), root));
    CHECK(residency.getStats().fallbacks == 1);
    CHECK(residency.getStats().holes == 0);

    // Three children come in: still the root.
    for (uint32_t i = 0; i < 3; ++i)
    {
        giveContent(residency);
        step(residency, children, 4, 1u << 20);
        CHECK(residency.find(root)->drawn);
        CHECK_FALSE(residency.find(children[0])->drawn);
    }
    // The last one: the children show and the root hides in the same update.
    giveContent(residency);
    step(residency, children, 4, 1u << 20);
    CHECK_FALSE(residency.find(root)->drawn);
    CHECK(contains(residency.getToHide(), root));
    for (const TileHandle child : children)
    {
        CHECK(residency.find(child)->drawn);
        CHECK(contains(residency.getToShow(), child));
    }
    CHECK(residency.getStats().drawn == 4);

    // Zooming out: the root is wanted alone, and it is still in memory.
    step(residency, &root, 1, 1u << 20);
    CHECK(residency.find(root)->drawn);
    CHECK(residency.getToHide().size() == 4);
    CHECK(residency.getToLoad().empty());
}

TEST_CASE("an ADD parent stays drawn with its children, and a REPLACE child below it still has its stand-in")
{
    TileResidency residency({.maxLoadsPerFrame = 8});
    const TileHandle city = residency.create(tileAt(10.0, 8.0, {}, TileRefine::ADD));
    const TileHandle block = residency.create(tileAt(10.0, 4.0, city));
    const TileHandle detailA = residency.create(tileAt(10.0, 2.0, block));
    const TileHandle detailB = residency.create(tileAt(11.0, 2.0, block));
    const TileHandle wanted[2] = {detailA, detailB};

    step(residency, wanted, 2, 1u << 20);
    REQUIRE(residency.getToLoad().size() == 4);
    // Everything but detailB comes in.
    for (uint32_t index : residency.getToLoad())
        residency.setLoading(residency.handleOf(index), {});
    residency.setReady(city, bytes(TILE_BYTES));
    residency.setReady(block, bytes(TILE_BYTES));
    residency.setReady(detailA, bytes(TILE_BYTES));
    step(residency, wanted, 2, 1u << 20);
    // The city adds to its children, so it is drawn; the block stands in for its details.
    CHECK(residency.find(city)->drawn);
    CHECK(residency.find(block)->drawn);
    CHECK_FALSE(residency.find(detailA)->drawn);
    CHECK(residency.getStats().fallbacks == 1);

    residency.setReady(detailB, bytes(TILE_BYTES));
    step(residency, wanted, 2, 1u << 20);
    CHECK(residency.find(city)->drawn);
    CHECK_FALSE(residency.find(block)->drawn);
    CHECK(residency.find(detailA)->drawn);
    CHECK(residency.find(detailB)->drawn);

    // A missing ADD tile is not covered by its children: its REPLACE parent stands in for it.
    TileResidency other({.maxLoadsPerFrame = 8});
    const TileHandle ground = other.create(tileAt(10.0, 8.0));
    const TileHandle buildings = other.create(tileAt(10.0, 4.0, ground, TileRefine::ADD));
    const TileHandle detail = other.create(tileAt(10.0, 2.0, buildings));
    step(other, &detail, 1, 1u << 20);
    for (uint32_t index : other.getToLoad())
        other.setLoading(other.handleOf(index), {});
    other.setReady(ground, bytes(TILE_BYTES));
    other.setReady(detail, bytes(TILE_BYTES));
    step(other, &detail, 1, 1u << 20);
    CHECK(other.find(ground)->drawn);
    CHECK_FALSE(other.find(detail)->drawn);
}

TEST_CASE("each scene draws its own cut, with its own stand-ins, and a tile both want loads once")
{
    TileResidency residency({});
    const TileHandle root = residency.create(tileAt(10.0, 8.0));
    TileHandle children[4];
    for (uint32_t i = 0; i < 4; ++i)
        children[i] = residency.create(tileAt(10.0 + i, 4.0, root));
    // The main view wants the children, the map only the root.
    TileView views[2] = {makeView(), makeView()};
    views[1].scene = 1;
    views[1].pixelsPerUnit = 5.0;
    const rasm::TileSceneCut cuts[2] = {{.wanted = children, .wantedCount = 4, .scene = 0}, {.wanted = &root, .wantedCount = 1, .scene = 1}};
    const auto step2 = [&](uint32_t cutCount)
    {
        residency.update(views, 2, cuts, cutCount, limits(1u << 20));
    };

    step2(2);
    CHECK(residency.getStats().wanted == 5);
    CHECK(residency.getStats().totalLoads == 4); // maxLoadsPerFrame
    // The map's view is far: it does not raise the rank of the children, which it does not want.
    CHECK(residency.find(children[0])->priority == doctest::Approx(rasm::getTileScreenError(views, 1, glm::dvec3(0.0, 0.0, -10.0), 1.0, 8.0)));
    giveContent(residency);
    step2(2);
    // One child is not in yet: the root stands in for the main view, and is the map's own tile.
    CHECK(residency.find(root)->drawn == 3);
    CHECK(residency.getStats().fallbacks == 1);
    CHECK(residency.getStats().drawn == 1);
    CHECK(contains(residency.getToShow(), root));
    giveContent(residency);
    step2(2);
    CHECK(residency.getStats().totalLoads == 5);
    // The children take over in the main view only.
    CHECK(residency.find(root)->drawn == 2);
    CHECK(residency.find(root)->drawnBefore == 3);
    CHECK(contains(residency.getToHide(), root));
    CHECK_FALSE(contains(residency.getToShow(), root));
    for (const TileHandle &child : children)
        CHECK(residency.find(child)->drawn == 1);
    CHECK(residency.getStats().drawn == 5);

    // A steady update changes nothing.
    step2(2);
    CHECK(residency.getToShow().empty());
    CHECK(residency.getToHide().empty());
    // A scene without a cut draws nothing; with one again, its tiles show again.
    step2(1);
    CHECK(residency.find(root)->drawn == 0);
    CHECK(contains(residency.getToHide(), root));
    step2(2);
    CHECK(residency.find(root)->drawn == 2);
    CHECK(contains(residency.getToShow(), root));
    // Another scene in the map's place starts with nothing drawn.
    residency.forgetScene(1);
    CHECK(residency.find(root)->drawn == 0);
    step2(2);
    CHECK(contains(residency.getToShow(), root));
    CHECK(residency.getToHide().empty());
}

TEST_CASE("the budget holds: unwanted tiles go first, the oldest first, then wanted ones of a lower error")
{
    TileResidency residency({.maxLoadsPerFrame = 8, .maxLoadsInFlight = 8});
    // Three roots, nearest first; room for three tiles.
    TileHandle near = residency.create(tileAt(5.0, 1.0));
    TileHandle middle = residency.create(tileAt(10.0, 1.0));
    TileHandle far = residency.create(tileAt(20.0, 1.0));
    const TileHandle all[3] = {near, middle, far};
    step(residency, all, 3, 3 * TILE_BYTES);
    giveContent(residency);
    step(residency, all, 3, 3 * TILE_BYTES);
    CHECK(residency.getStats().ready == 3);

    // The camera moves: two new tiles are wanted, far and middle are not. Middle was wanted last, so far goes first.
    const TileHandle fresh[2] = {residency.create(tileAt(6.0, 1.0)), residency.create(tileAt(7.0, 1.0))};
    const TileHandle nowWanted[3] = {near, fresh[0], fresh[1]};
    step(residency, all, 2, 3 * TILE_BYTES); // near and middle once more
    step(residency, nowWanted, 3, 3 * TILE_BYTES);
    // The estimate (the mean, 100 bytes) fits only after dropping both unwanted tiles.
    CHECK(residency.getToDrop().size() == 2);
    CHECK(residency.getToDrop()[0] == far.index);
    CHECK(residency.getToDrop()[1] == middle.index);
    CHECK(residency.getToLoad().size() == 2);
    CHECK(residency.getStats().bytes <= 3 * TILE_BYTES);
    giveContent(residency);
    step(residency, nowWanted, 3, 3 * TILE_BYTES);
    CHECK(residency.getStats().bytes == 3 * TILE_BYTES);

    // A nearer tile is wanted too, with no room: the wanted tile of the lowest error goes for it.
    const TileHandle nearest = residency.create(tileAt(2.0, 1.0));
    const TileHandle four[4] = {near, fresh[0], fresh[1], nearest};
    step(residency, four, 4, 3 * TILE_BYTES);
    CHECK(residency.getToDrop().size() == 1);
    CHECK(residency.getToDrop()[0] == fresh[1].index);
    CHECK(residency.getToLoad().size() == 1);
    giveContent(residency);
    // The farthest tile does not push a nearer one out: it waits for the budget.
    step(residency, four, 4, 3 * TILE_BYTES);
    CHECK(residency.getToDrop().empty());
    CHECK(residency.getStats().waitingForBudget == 1);
    CHECK(residency.getStats().bytes <= 3 * TILE_BYTES);
}

TEST_CASE("a load larger than its estimate, or a lower budget, drops tiles at once, within the drops per frame")
{
    TileResidency residency({.maxLoadsPerFrame = 8, .maxLoadsInFlight = 8, .maxDropsPerFrame = 1});
    TileHandle tiles[4];
    for (uint32_t i = 0; i < 4; ++i)
        tiles[i] = residency.create(tileAt(5.0 + i, 1.0));
    step(residency, tiles, 4, 4 * TILE_BYTES);
    giveContent(residency);
    step(residency, tiles, 4, 4 * TILE_BYTES);
    CHECK(residency.getStats().bytes == 4 * TILE_BYTES);

    // The budget halves: one drop per update, the farthest first.
    step(residency, tiles, 4, 2 * TILE_BYTES);
    CHECK(residency.getToDrop().size() == 1);
    CHECK(residency.getToDrop()[0] == tiles[3].index);
    step(residency, tiles, 4, 2 * TILE_BYTES);
    CHECK(residency.getToDrop()[0] == tiles[2].index);
    step(residency, tiles, 4, 2 * TILE_BYTES);
    CHECK(residency.getToDrop().empty());
    CHECK(residency.getStats().bytes == 2 * TILE_BYTES);
}

TEST_CASE("an unwanted load gives its place in flight up; a failed tile waits, then loads again")
{
    TileResidency residency({.maxLoadsPerFrame = 4, .maxLoadsInFlight = 1, .retryFailedAfter = 3});
    const TileHandle first = residency.create(tileAt(5.0, 1.0));
    const TileHandle second = residency.create(tileAt(6.0, 1.0));
    step(residency, &first, 1, 1u << 20);
    CHECK(residency.getToLoad().size() == 1);
    residency.setLoading(first, {});
    // The camera turns away from first: its load is cancelled for second.
    step(residency, &second, 1, 1u << 20);
    REQUIRE(residency.getToDrop().size() == 1);
    CHECK(residency.getToDrop()[0] == first.index);
    CHECK(residency.find(first)->state == TileState::EMPTY);
    CHECK(residency.handleOf(residency.getToLoad()[0]) == second);
    // Its content comes in late: a cancelled tile takes none.
    CHECK_FALSE(residency.setLoading(first, bytes(TILE_BYTES)));
    CHECK(residency.getUsed().units[static_cast<uint32_t>(TileUnit::BYTES)] == 0);

    residency.setLoading(second, {});
    residency.setFailed(second);
    CHECK(residency.find(second)->state == TileState::FAILED);
    for (uint32_t i = 0; i < 2; ++i)
    {
        step(residency, &second, 1, 1u << 20);
        CHECK(residency.getToLoad().empty());
    }
    step(residency, &second, 1, 1u << 20);
    CHECK(residency.getToLoad().size() == 1);
}

TEST_CASE("pools are limits too, and destroying a tile leaves its children as roots")
{
    TileResidency residency({.maxLoadsPerFrame = 8, .maxLoadsInFlight = 8});
    const TileHandle root = residency.create(tileAt(10.0, 8.0));
    const TileHandle child = residency.create(tileAt(10.0, 4.0, root));
    TileCost poolLimits = limits(1u << 20);
    poolLimits.units[static_cast<uint32_t>(TileUnit::TEXTURES)] = 1;
    TileCost oneTexture = bytes(TILE_BYTES);
    oneTexture.units[static_cast<uint32_t>(TileUnit::TEXTURES)] = 1;

    update(residency, &child, 1, poolLimits);
    for (uint32_t index : residency.getToLoad())
        residency.setLoading(residency.handleOf(index), {});
    residency.setReady(root, oneTexture);
    update(residency, &child, 1, poolLimits);
    // The child comes in over the one slot: it goes again at once, and the root stands in for it.
    residency.setReady(child, oneTexture);
    update(residency, &child, 1, poolLimits);
    CHECK(residency.getToDrop().size() == 1);
    CHECK(residency.getUsed().units[static_cast<uint32_t>(TileUnit::TEXTURES)] <= 1);
    CHECK(residency.find(root)->drawn);

    CHECK(residency.destroy(root));
    CHECK_FALSE(residency.isLive(root));
    CHECK_FALSE(residency.destroy(root));
    update(residency, &child, 1, limits(1u << 20));
    CHECK(residency.getStats().wanted == 1);
    CHECK(residency.getStats().tiles == 1);
}

TEST_CASE("a tile larger than the budget goes first and waits, without pushing others out or holding them back")
{
    TileResidency residency({.maxLoadsPerFrame = 8, .maxLoadsInFlight = 8});
    TileHandle small[3];
    for (uint32_t i = 0; i < 3; ++i)
        small[i] = residency.create(tileAt(10.0 + i, 1.0));
    // The application thinks the big one costs 50 bytes; its textures turn out to be 1000.
    TileDesc bigDesc = tileAt(2.0, 1.0);
    bigDesc.estimatedBytes = 50;
    const TileHandle big = residency.create(bigDesc);
    const TileHandle all[4] = {big, small[0], small[1], small[2]};
    step(residency, all, 4, 4 * TILE_BYTES);
    CHECK(residency.getToLoad().size() == 4);
    CHECK(residency.find(big)->cost.units[static_cast<uint32_t>(TileUnit::BYTES)] == 50);
    for (uint32_t index : residency.getToLoad())
        residency.setLoading(residency.handleOf(index), {});
    for (const TileHandle tile : small)
        residency.setReady(tile, bytes(TILE_BYTES));
    // Its textures are made before its pixels come: it holds them while it loads.
    residency.updateLoading(big, bytes(1000));
    CHECK(residency.getUsed().units[static_cast<uint32_t>(TileUnit::BYTES)] == 1300);
    // What the content holds, without the reservations: the pools' own counts are compared with it.
    CHECK(residency.getReal().units[static_cast<uint32_t>(TileUnit::BYTES)] == 1300);
    TileResidency fresh({.maxLoadsPerFrame = 8});
    TileDesc oneDesc = tileAt(5.0, 1.0);
    oneDesc.estimatedBytes = 50;
    const TileHandle one = fresh.create(oneDesc);
    step(fresh, &one, 1, 1u << 20);
    CHECK(fresh.getUsed().units[static_cast<uint32_t>(TileUnit::BYTES)] == 50);
    CHECK(fresh.getReal().units[static_cast<uint32_t>(TileUnit::BYTES)] == 0);

    step(residency, all, 4, 4 * TILE_BYTES);
    REQUIRE(residency.getToDrop().size() == 1);
    CHECK(residency.getToDrop()[0] == big.index);
    CHECK(residency.getStats().bytes == 3 * TILE_BYTES);
    // Its estimate is 1000 bytes now, more than the budget: it waits, and drops nothing.
    step(residency, all, 4, 4 * TILE_BYTES);
    CHECK(residency.getToDrop().empty());
    CHECK(residency.getToLoad().empty());
    CHECK(residency.getStats().waitingForBudget == 1);

    // A smaller wanted tile behind it still loads.
    const TileHandle more = residency.create(tileAt(20.0, 1.0));
    const TileHandle five[5] = {big, small[0], small[1], small[2], more};
    step(residency, five, 5, 4 * TILE_BYTES);
    REQUIRE(residency.getToLoad().size() == 1);
    CHECK(residency.handleOf(residency.getToLoad()[0]) == more);
}

TEST_CASE("a tile that needs more room than one update's drops give gets it over several updates")
{
    TileResidency residency({.maxLoadsPerFrame = 16, .maxLoadsInFlight = 16, .maxDropsPerFrame = 3});
    constexpr uint64_t BUDGET = 10 * TILE_BYTES;
    TileHandle small[10];
    for (uint32_t i = 0; i < 10; ++i)
        small[i] = residency.create(tileAt(10.0 + i, 1.0));
    step(residency, small, 10, BUDGET);
    giveContent(residency);
    step(residency, small, 10, BUDGET);
    REQUIRE(residency.getStats().ready == 10);

    // The big tile needs eight small ones gone, three an update. The tile behind it, wanted too, must not take the room.
    TileDesc bigDesc = tileAt(2.0, 1.0);
    bigDesc.estimatedBytes = 8 * TILE_BYTES;
    const TileHandle big = residency.create(bigDesc);
    const TileHandle behind = residency.create(tileAt(30.0, 1.0));
    const TileHandle wanted[4] = {big, small[0], small[1], behind};
    for (uint32_t i = 0; i < 2; ++i)
    {
        step(residency, wanted, 4, BUDGET);
        CHECK(residency.getToDrop().size() == 3);
        CHECK(residency.getToLoad().empty());
        CHECK(residency.getStats().waitingForBudget == 2);
    }
    step(residency, wanted, 4, BUDGET);
    CHECK(residency.getToDrop().size() == 2);
    REQUIRE(residency.getToLoad().size() == 1);
    CHECK(residency.handleOf(residency.getToLoad()[0]) == big);
    CHECK(residency.find(small[0])->state == TileState::READY); // the wanted ones stay
    CHECK(residency.find(small[1])->state == TileState::READY);
    CHECK(residency.getStats().waitingForBudget == 1);

    // Without drops there is never room, so it holds nothing back.
    TileResidency still({.maxLoadsPerFrame = 16, .maxLoadsInFlight = 16, .maxDropsPerFrame = 0});
    TileDesc twoDesc = tileAt(5.0, 1.0);
    twoDesc.estimatedBytes = 9 * TILE_BYTES;
    const TileHandle first = still.create(twoDesc);
    step(still, &first, 1, BUDGET);
    TileDesc largeDesc = tileAt(2.0, 1.0);
    largeDesc.estimatedBytes = 5 * TILE_BYTES;
    TileDesc smallDesc = tileAt(30.0, 1.0);
    smallDesc.estimatedBytes = TILE_BYTES;
    const TileHandle two[2] = {still.create(largeDesc), still.create(smallDesc)};
    step(still, two, 2, BUDGET);
    REQUIRE(still.getToLoad().size() == 1);
    CHECK(still.handleOf(still.getToLoad()[0]) == two[1]);
}

TEST_CASE("a tile that needs more of a pool than one update's drops give waits, and drops nothing")
{
    TileResidency residency({.maxLoadsPerFrame = 16, .maxLoadsInFlight = 16, .maxDropsPerFrame = 3});
    constexpr auto SLOTS = static_cast<uint32_t>(TileUnit::TEXTURES);
    TileCost room = limits(1u << 30);
    room.units[SLOTS] = 10;
    TileCost slot = bytes(TILE_BYTES);
    slot.units[SLOTS] = 1;
    TileHandle small[10];
    for (uint32_t i = 0; i < 10; ++i)
        small[i] = residency.create(tileAt(10.0 + i, 1.0));
    // The big tile took eight slots when it loaded, and was dropped since.
    const TileHandle big = residency.create(tileAt(2.0, 1.0));
    update(residency, &big, 1, room);
    REQUIRE(residency.getToLoad().size() == 1);
    TileCost eight = bytes(TILE_BYTES);
    eight.units[SLOTS] = 8;
    residency.setLoading(big, eight);
    residency.setReady(big, eight);
    TileCost none = room;
    none.units[SLOTS] = 0;
    update(residency, nullptr, 0, none);
    REQUIRE(residency.getToDrop().size() == 1);
    update(residency, small, 10, limits(1u << 30)); // plenty of slots: their estimate is the big tile's cost
    for (uint32_t index : residency.getToLoad())
    {
        residency.setLoading(residency.handleOf(index), slot);
        residency.setReady(residency.handleOf(index), slot);
    }
    REQUIRE(residency.getUsed().units[SLOTS] == 10);

    // The slots of dropped tiles wait for the GPU, so drops over several updates would never add up.
    update(residency, &big, 1, room);
    CHECK(residency.getToDrop().empty());
    CHECK(residency.getToLoad().empty());
    CHECK(residency.getStats().waitingForBudget == 1);
}

// A streamer on a renderer that did not start (no window size, so no GPU is needed) is safe to call.
TEST_CASE("a TileStreamer on a renderer that did not start is safe")
{
    rasm::Renderer renderer(rasm::RendererConfig{.cacheDir = ""});
    const rasm::SceneHandle scene = renderer.createScene();
    rasm::TileStreamer streamer(renderer, scene);
    const TileHandle tile = streamer.createTile(tileAt(5.0, 1.0));
    CHECK(tile.isValid());
    streamer.setViews(nullptr, 0);
    streamer.update(&tile, 1);
    uint32_t count = 1;
    streamer.getTilesToLoad(count);
    CHECK(count == 0);
    CHECK(streamer.getTileState(tile) == TileState::EMPTY);
    // Another scene: once, and only a live one. Its cut may come with the first scene's; a scene has one cut at most.
    const rasm::SceneHandle map = renderer.createScene();
    CHECK_FALSE(streamer.addScene(scene));
    CHECK_FALSE(streamer.addScene({}));
    CHECK(streamer.addScene(map));
    CHECK_FALSE(streamer.addScene(map));
    const rasm::TileCut cuts[3] = {{.scene = scene, .tiles = &tile, .tileCount = 1}, {.scene = map}, {.scene = map}};
    streamer.updateCuts(cuts, 3);
    streamer.updateCuts(nullptr, 0);
    CHECK_FALSE(streamer.isTileDrawn(map, tile));
    CHECK(streamer.getScreenError(map, tile) == 0.0);
    // Content for a tile that was not handed out is refused.
    const rasm::EntityHandle stale{1, 7};
    CHECK_FALSE(streamer.setTileContent(tile, {.entities = &stale, .entityCount = 1}));
    CHECK(streamer.getTileState(tile) == TileState::EMPTY);
    streamer.destroyTile(tile);
    CHECK(streamer.getTileState(tile) == TileState::EMPTY);
    CHECK(streamer.getStats().tiles == 0);
    CHECK_FALSE(streamer.createTile({.radius = -1.0}).isValid());
}
