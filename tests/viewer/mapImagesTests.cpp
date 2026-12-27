#include "mapImages.h"

#include "doctest/doctest.h"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

// The server is tests/viewer/http_test.py. Its images end with how often it was asked for them, and it gives this program
// a cache folder of its own.

namespace
{
    std::string getAddress(const char *kind)
    {
        const char *server = std::getenv("RASM_TEST_SERVER");
        REQUIRE(server != nullptr);
        return std::string(server) + "/map-" + kind + "/{z}/{x}/{y}.png";
    }

    // As many images as were asked for, in any order.
    std::vector<viewer::MapImage> wait(viewer::MapImages &images, size_t count)
    {
        std::vector<viewer::MapImage> all;
        const auto start = std::chrono::steady_clock::now();
        while (all.size() < count && std::chrono::steady_clock::now() - start < std::chrono::seconds(20))
        {
            std::vector<viewer::MapImage> some;
            images.take(some);
            all.insert(all.end(), some.begin(), some.end());
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        REQUIRE(all.size() == count);
        return all;
    }

    viewer::MapImage get(const std::string &address, const viewer::MapTile &tile)
    {
        viewer::ServicePause pause;
        viewer::MapImages images(address, pause);
        images.request(tile);
        return wait(images, 1)[0];
    }

    constexpr size_t PNG_BYTES = 45; // of the server's empty image

    // The file's text after the PNG's end: "z/x/y #1".
    std::string readImage(const viewer::MapImage &image)
    {
        std::ifstream file(image.path, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        return bytes.size() > PNG_BYTES ? bytes.substr(PNG_BYTES) : bytes;
    }
}

TEST_CASE("Every image that is asked for comes, more than are loaded at once")
{
    viewer::ServicePause pause;
    viewer::MapImages images(getAddress("many"), pause);
    for (uint32_t i = 0; i < 40; ++i)
        images.request({.level = 9, .x = i, .y = 2 * i});
    for (const viewer::MapImage &image : wait(images, 40))
    {
        CHECK(image.error.empty());
        CHECK(readImage(image) == "9/" + std::to_string(image.tile.x) + "/" + std::to_string(2 * image.tile.x) + " #1");
    }
}

TEST_CASE("An image comes from the disk while it is fresh, and from the server after that")
{
    CHECK(readImage(get(getAddress("day"), {.level = 1})) == "1/0/0 #1");
    CHECK(readImage(get(getAddress("day"), {.level = 1})) == "1/0/0 #1");
    CHECK(readImage(get(getAddress("old"), {.level = 1})) == "1/0/0 #1");
    CHECK(readImage(get(getAddress("old"), {.level = 1})) == "1/0/0 #2");
}

TEST_CASE("An old image stays while the server has an error, and goes when the server has it no more")
{
    CHECK(readImage(get(getAddress("busy-later"), {.level = 2})) == "2/0/0 #1");
    const viewer::MapImage kept = get(getAddress("busy-later"), {.level = 2});
    CHECK(kept.error.empty());
    CHECK(readImage(kept) == "2/0/0 #1");
    CHECK(readImage(get(getAddress("gone-later"), {.level = 2})) == "2/0/0 #1");
    CHECK(get(getAddress("gone-later"), {.level = 2}).lasting);
}

TEST_CASE("An image that does not come says why, and whether asking again is of use")
{
    const viewer::MapImage missing = get(getAddress("404"), {});
    CHECK(missing.path.empty());
    CHECK(missing.error == "the server has no such image");
    CHECK(missing.lasting);
    const viewer::MapImage denied = get(getAddress("403"), {});
    CHECK(denied.error == "the server does not give its images to this program (error 403)");
    CHECK(denied.lasting);
    const viewer::MapImage busy = get(getAddress("503"), {});
    CHECK(busy.error == "the server answered with error 503");
    CHECK_FALSE(busy.lasting);
    const viewer::MapImage many = get(getAddress("429"), {});
    CHECK_FALSE(many.lasting);
    const viewer::MapImage page = get(getAddress("page"), {});
    CHECK(page.error == "the server's answer is not a PNG or JPEG image");
    CHECK(page.lasting);
    const viewer::MapImage away = get("http://127.0.0.1:9/{z}/{x}/{y}.png", {});
    CHECK(away.error.rfind("the connection failed", 0) == 0);
    CHECK_FALSE(away.lasting);
}

TEST_CASE("A damaged image and one that is too large are not kept")
{
    for (const char *kind : {"cut", "wide", "heavy"})
    {
        CAPTURE(kind);
        for (int i = 0; i < 2; ++i)
        {
            const viewer::MapImage image = get(getAddress(kind), {});
            CHECK(image.path.empty());
            CHECK(image.lasting);
            CHECK(image.error == (std::string(kind) == "cut" ? "the server's image is damaged" : "the server's image is too large"));
        }
    }
}

TEST_CASE("A service that asks for a pause gets it, also from the next map")
{
    // Only the first request fails: the others would get their images.
    viewer::ServicePause pause;
    {
        viewer::MapImages images(getAddress("pause"), pause);
        images.request({.level = 3});
        const viewer::MapImage first = wait(images, 1)[0];
        CHECK(first.error == "the server answered with error 429");
        CHECK(first.retryAfter == doctest::Approx(40.0).epsilon(0.05));
    }
    for (uint32_t x = 1; x < 3; ++x)
    {
        viewer::MapImages images(getAddress("pause"), pause);
        images.request({.level = 3, .x = x});
        const viewer::MapImage next = wait(images, 1)[0];
        CHECK(next.path.empty());
        CHECK(next.error == "the server answered with error 429");
        CHECK_FALSE(next.lasting);
        CHECK(next.retryAfter > 30.0);
    }
    CHECK(readImage(get(getAddress("pause"), {.level = 3, .x = 1})) == "3/1/0 #1");
}

TEST_CASE("An old image stays while the server sends the viewer in circles")
{
    CHECK(readImage(get(getAddress("circle-later"), {.level = 4})) == "4/0/0 #1");
    const viewer::MapImage kept = get(getAddress("circle-later"), {.level = 4});
    CHECK(kept.side == 256);
    CHECK(readImage(kept) == "4/0/0 #1");
}

TEST_CASE("A map that is closed does not wait for its images")
{
    const auto start = std::chrono::steady_clock::now();
    {
        viewer::ServicePause pause;
        viewer::MapImages images(getAddress("slow"), pause);
        for (uint32_t i = 0; i < 10; ++i)
            images.request({.level = 5, .x = i});
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
}
