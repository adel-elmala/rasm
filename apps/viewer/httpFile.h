// clang-format off
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

namespace viewer
{

    // webAddress.cpp has the two functions, httpFile.cpp the class (libcurl), and web/httpFile.cpp the class in a web page.

    // Whether it starts with http:// or https://.
    bool                                    isWebAddress(const std::string& text);
    // The last part of its path, without the query, which can hold a key.
    std::string                             getAddressName(const std::string& url);

    // A file on a web server, read a range of bytes at a time. The server must answer range requests, as every one that
    // hosts COPC files does. An error is a part of a sentence, "the server was not found".
    class HttpFile
    {
    public:
                                            HttpFile();
                                            ~HttpFile();
                                            HttpFile(const HttpFile&) = delete;
        HttpFile&                           operator=(const HttpFile&) = delete;
        // Asks for the file's start, which it keeps, and its size. cancel ends this and every read after it, within about a
        // second, and must live until setPatient names another.
        bool                                open(const std::string& url, const std::atomic<bool>& cancel, std::string& error);
        // From now on a read does not fail because the connection does: it tries again until cancel is set.
        void                                setPatient(const std::atomic<bool>& cancel);
        uint64_t                            getSize() const;
        // Safe on any thread, several at once, each on a connection of its own. The range lies inside the file.
        bool                                read(uint64_t offset, uint64_t size, char* bytes, std::string& error) const;
        // Why the last read that failed did, empty when none has.
        std::string                         getFailure() const;
        // A read failed because of the connection, and is trying again.
        bool                                isWaiting() const;

        struct Impl;

    private:
        std::unique_ptr<Impl>               impl;
    };

}
// clang-format on
