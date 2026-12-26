#include "httpFile.h"

#include "doctest/doctest.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace
{
    constexpr uint64_t SIZE = 300000;
    constexpr uint64_t START = 64 << 10;
    std::atomic<bool> never = false;
}

namespace
{
    // The server is tests/viewer/http_test.py, which runs this program.
    std::string getUrl(const char *path)
    {
        const char *server = std::getenv("RASM_TEST_SERVER");
        REQUIRE(server != nullptr);
        return std::string(server) + path;
    }

    char makeByte(uint64_t i)
    {
        return static_cast<char>((i ^ i >> 8 ^ i >> 16) & 255);
    }

    bool isRead(const viewer::HttpFile &file, uint64_t offset, uint64_t size, std::string &error)
    {
        std::vector<char> bytes(size);
        if (!file.read(offset, size, bytes.data(), error))
            return false;
        for (uint64_t i = 0; i < size; ++i)
        {
            if (bytes[i] != makeByte(offset + i))
                return false;
        }
        return true;
    }

    std::string getOpenError(const std::string &url)
    {
        viewer::HttpFile file;
        std::string error;
        CHECK_FALSE(file.open(url, never, error));
        return error;
    }

    std::string getReadError(const char *path)
    {
        viewer::HttpFile file;
        std::string error;
        REQUIRE(file.open(getUrl(path), never, error));
        CHECK_FALSE(isRead(file, START, 1000, error));
        return error;
    }
}

TEST_CASE("HttpFile reads any part of a file, on several threads")
{
    for (const char *path : {"/file", "/redirect", "/busy", "/short"})
    {
        CAPTURE(path);
        viewer::HttpFile file;
        std::string error;
        const bool opened = file.open(getUrl(path), never, error);
        CAPTURE(error);
        REQUIRE(opened);
        CHECK(file.getSize() == SIZE);
        CHECK(isRead(file, 0, 375, error));
        CHECK(isRead(file, START - 10, 20, error)); // half of it in the start that is kept
        CHECK(isRead(file, SIZE - 1, 1, error));
        std::atomic<uint32_t> right = 0;
        std::vector<std::thread> threads;
        for (uint64_t t = 0; t < 8; ++t)
            threads.emplace_back([&file, &right, t]()
                                 {
                                     std::string threadError;
                                     for (uint64_t i = 0; i < 20; ++i)
                                         right += isRead(file, START + t * 1000 + i * 9000, 5000, threadError) ? 1 : 0; });
        for (std::thread &thread : threads)
            thread.join();
        CHECK(right == 160);
        CHECK_FALSE(file.isWaiting());
    }
}

TEST_CASE("HttpFile says why an address does not open")
{
    CHECK(getOpenError(getUrl("/404")) == "there is no file at this address");
    CHECK(getOpenError(getUrl("/403")) == "the server does not give this file to everyone (error 403)");
    CHECK(getOpenError(getUrl("/whole")) == "the server does not give parts of a file, which streaming needs");
    CHECK(getOpenError(getUrl("/to-disk")) == "it is not a valid web address");
    CHECK(getOpenError("https://") == "it is not a valid web address");
    CHECK(getOpenError("http://127.0.0.1:1/file").rfind("the connection failed", 0) == 0);
}

TEST_CASE("A read that worked at the second try is no failure")
{
    viewer::HttpFile file;
    std::string error;
    REQUIRE(file.open(getUrl("/drops-once"), never, error));
    CHECK(isRead(file, START, 1000, error));
    CHECK(error.empty());
    CHECK(file.getFailure().empty());
}

TEST_CASE("HttpFile refuses an answer that is not the part it asked for")
{
    CHECK(getReadError("/changed") == "the file on the server has changed");
    CHECK(getReadError("/other-part") == "the server's answer is not the part that was asked for");
}

TEST_CASE("HttpFile tries again when the connection is lost, and stops when asked")
{
    viewer::HttpFile file;
    std::string error;
    REQUIRE(file.open(getUrl("/drops"), never, error));
    file.setPatient(never);
    CHECK(isRead(file, START, 100000, error));
    CHECK_FALSE(file.isWaiting());

    std::atomic<bool> cancel = false;
    REQUIRE(file.open(getUrl("/down"), never, error));
    file.setPatient(cancel);
    bool read = true;
    std::thread reader([&file, &read, &error]()
                       { read = isRead(file, START, 1000, error); });
    for (int i = 0; i < 1000 && !file.isWaiting(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(file.isWaiting());
    std::this_thread::sleep_for(std::chrono::milliseconds(1500)); // longer than the tries of an opening take
    CHECK(file.isWaiting());
    const auto start = std::chrono::steady_clock::now();
    cancel = true;
    reader.join();
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(3));
    CHECK_FALSE(read);
    CHECK_FALSE(file.isWaiting());
    CHECK(file.getFailure() == "it was stopped");
}

TEST_CASE("A web address has a scheme, and its name leaves the query out")
{
    CHECK(viewer::isWebAddress("https://a.org/b.laz"));
    CHECK(viewer::isWebAddress("HTTP://a.org/b.laz"));
    CHECK_FALSE(viewer::isWebAddress("ftp://a.org/b.laz"));
    CHECK_FALSE(viewer::isWebAddress("/scans/http.laz"));
    CHECK_FALSE(viewer::isWebAddress(""));
    CHECK(viewer::getAddressName("https://a.org/c/b.copc.laz?key=a/b#x") == "b.copc.laz");
    CHECK(viewer::getAddressName("https://a.org/") == "https://a.org/");
}
