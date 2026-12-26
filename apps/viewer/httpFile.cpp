#include "httpFile.h"

#if defined(_WIN32)
// curl.h includes the Windows headers, with min and max as macros unless told otherwise.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#endif
#include <curl/curl.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace viewer
{
    namespace
    {
        // The start of the file, fetched to learn its size: a COPC file's header and records are in it.
        constexpr uint64_t START_BYTES = 64 << 10;
        constexpr uint32_t OPEN_TRIES = 3;
        constexpr auto FIRST_WAIT = std::chrono::milliseconds(250);
        constexpr auto LONGEST_WAIT = std::chrono::milliseconds(4000);
        constexpr auto CANCEL_CHECK = std::chrono::milliseconds(50);
        constexpr long CONNECT_SECONDS = 10;
        // A transfer that brings nothing for this long has lost its connection.
        constexpr long SILENT_SECONDS = 15;
        constexpr long MAX_REDIRECTS = 5;

        // One request, and what its answer said.
        struct Transfer
        {
            CURL *handle = nullptr;
            uint64_t offset = 0;
            uint64_t capacity = 0; // of bytes
            uint64_t received = 0;
            uint64_t fileSize = 0; // the answer's
            char *bytes = nullptr;
            bool isRange = false; // the answer is the asked range
        };

        enum class Outcome
        {
            DONE,
            RETRY, // the connection failed, or the server is busy
            FAILED,
        };
    }

    struct HttpFile::Impl
    {
        std::string url;
        std::vector<char> start;
        uint64_t size = 0;
        const std::atomic<bool> *cancel = nullptr;
        bool patient = false;
        mutable std::atomic<uint32_t> waiting = 0;
        mutable std::mutex mutex; // idle and failure
        mutable std::vector<CURL *> idle; // each keeps its connection

        mutable std::string failure;

        CURL *takeHandle() const;
        Outcome request(Transfer &transfer, std::string &error) const;
        bool transfer(uint64_t offset, uint64_t bytes, char *target, uint64_t &received, uint64_t &fileSize, std::string &error) const;
        ~Impl();
    };

    namespace
    {
        // "bytes 0-65535/81123042" of the answer.
        bool isAskedRange(const Transfer &transfer, uint64_t &fileSize)
        {
            long status = 0;
            curl_easy_getinfo(transfer.handle, CURLINFO_RESPONSE_CODE, &status);
            curl_header *range = nullptr;
            if (status != 206 || curl_easy_header(transfer.handle, "Content-Range", 0, CURLH_HEADER, -1, &range) != CURLHE_OK || std::strncmp(range->value, "bytes ", 6) != 0)
                return false;
            char *text = range->value + 6;
            const uint64_t first = std::strtoull(text, &text, 10);
            if (*text != '-')
                return false;
            const uint64_t last = std::strtoull(text + 1, &text, 10);
            if (*text != '/')
                return false;
            fileSize = std::strtoull(text + 1, &text, 10); // 0 for "*", a size the server does not know
            return first == transfer.offset && last < fileSize;
        }

        size_t receive(char *data, size_t unit, size_t count, void *user)
        {
            auto &transfer = *static_cast<Transfer *>(user);
            const size_t size = unit * count;
            if (transfer.received == 0)
                transfer.isRange = isAskedRange(transfer, transfer.fileSize);
            // A server without ranges sends the whole file, which can be hundreds of gigabytes: another count ends the transfer.
            if (!transfer.isRange || size > transfer.capacity - transfer.received)
                return CURL_WRITEFUNC_ERROR;
            std::memcpy(transfer.bytes + transfer.received, data, size);
            transfer.received += size;
            return size;
        }

        int checkCancel(void *user, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
        {
            return *static_cast<const std::atomic<bool> *>(user) ? 1 : 0;
        }

        Outcome readStatus(long status, std::string &error)
        {
            if (status == 404 || status == 410)
                error = "there is no file at this address";
            else if (status == 401 || status == 403)
                error = "the server does not give this file to everyone (error " + std::to_string(status) + ")";
            else
                error = "the server answered with error " + std::to_string(status);
            return status == 408 || status == 429 || status >= 500 ? Outcome::RETRY : Outcome::FAILED;
        }

        Outcome readFailure(CURLcode code, std::string &error)
        {
            switch (code)
            {
            case CURLE_URL_MALFORMAT:
            case CURLE_UNSUPPORTED_PROTOCOL:
                error = "it is not a valid web address";
                return Outcome::FAILED;
            case CURLE_PEER_FAILED_VERIFICATION:
            case CURLE_TOO_MANY_REDIRECTS:
            case CURLE_OUT_OF_MEMORY:
                error = std::string("the connection failed (") + curl_easy_strerror(code) + ")";
                return Outcome::FAILED;
            case CURLE_COULDNT_RESOLVE_HOST:
                error = "the server was not found";
                return Outcome::RETRY;
            default:
                error = std::string("the connection failed (") + curl_easy_strerror(code) + ")";
                return Outcome::RETRY;
            }
        }
    }

    HttpFile::Impl::~Impl()
    {
        for (CURL *handle : idle)
            curl_easy_cleanup(handle);
    }

    CURL *HttpFile::Impl::takeHandle() const
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (idle.empty())
            return curl_easy_init();
        CURL *handle = idle.back();
        idle.pop_back();
        return handle;
    }

    Outcome HttpFile::Impl::request(Transfer &transfer, std::string &error) const
    {
        const std::string range = std::to_string(transfer.offset) + "-" + std::to_string(transfer.offset + transfer.capacity - 1);
        CURL *handle = transfer.handle;
        curl_easy_reset(handle); // keeps the connection
        curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
        curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(handle, CURLOPT_MAXREDIRS, MAX_REDIRECTS);
        curl_easy_setopt(handle, CURLOPT_USERAGENT, "RASM-Viewer");
        curl_easy_setopt(handle, CURLOPT_RANGE, range.c_str());
        curl_easy_setopt(handle, CURLOPT_FAILONERROR, 1L);
        curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(handle, CURLOPT_QUICK_EXIT, 1L); // a cancel does not wait for the search of the server's name
        curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, CONNECT_SECONDS);
        curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, SILENT_SECONDS);
        curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, receive);
        curl_easy_setopt(handle, CURLOPT_WRITEDATA, &transfer);
        curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, checkCancel);
        curl_easy_setopt(handle, CURLOPT_XFERINFODATA, cancel);
        const CURLcode code = curl_easy_perform(handle);
        long status = 0;
        curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);
        if (code == CURLE_HTTP_RETURNED_ERROR)
            return readStatus(status, error);
        // The server answered, but not with the range: another kind of answer, or a file that is no longer this long.
        if (code == CURLE_WRITE_ERROR || (code == CURLE_OK && !transfer.isRange))
        {
            error = status == 206 ? "the server's answer is not the part that was asked for" : "the server does not give parts of a file, which streaming needs";
            return Outcome::FAILED;
        }
        return code == CURLE_OK ? Outcome::DONE : readFailure(code, error);
    }

    // Up to bytes from offset: fewer when the file ends before.
    bool HttpFile::Impl::transfer(uint64_t offset, uint64_t bytes, char *target, uint64_t &received, uint64_t &fileSize, std::string &error) const
    {
        Transfer transfer = {.handle = takeHandle(), .offset = offset, .capacity = bytes, .bytes = target};
        if (transfer.handle == nullptr)
        {
            error = "there is no memory for a connection";
            const std::lock_guard<std::mutex> lock(mutex);
            failure = error;
            return false;
        }
        Outcome outcome = Outcome::RETRY;
        std::chrono::milliseconds wait = FIRST_WAIT;
        bool waited = false;
        for (uint32_t tries = 1; !*cancel; ++tries)
        {
            transfer.received = 0;
            transfer.isRange = false;
            outcome = request(transfer, error);
            if (outcome != Outcome::RETRY || (!patient && tries == OPEN_TRIES))
                break;
            if (!waited)
                ++waiting;
            waited = true;
            for (std::chrono::milliseconds slept = {}; slept < wait && !*cancel; slept += CANCEL_CHECK)
                std::this_thread::sleep_for(CANCEL_CHECK);
            wait = std::min(2 * wait, LONGEST_WAIT);
        }
        if (waited)
            --waiting;
        received = transfer.received;
        fileSize = transfer.fileSize;
        if (outcome == Outcome::DONE)
            error.clear(); // an earlier try's
        else if (*cancel)
            error = "it was stopped";
        const std::lock_guard<std::mutex> lock(mutex);
        idle.push_back(transfer.handle);
        if (outcome != Outcome::DONE)
            failure = error;
        return outcome == Outcome::DONE;
    }

    bool isWebAddress(const std::string &text)
    {
        std::string start = text.substr(0, 8);
        for (char &c : start)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return start.rfind("http://", 0) == 0 || start == "https://";
    }

    std::string getAddressName(const std::string &url)
    {
        const std::string path = url.substr(0, url.find_first_of("?#"));
        const std::string name = path.substr(path.find_last_of('/') + 1);
        return name.empty() ? path : name;
    }

    HttpFile::HttpFile() : impl(std::make_unique<Impl>())
    {
    }

    HttpFile::~HttpFile() = default;

    bool HttpFile::open(const std::string &url, const std::atomic<bool> &cancel, std::string &error)
    {
        static std::once_flag once;
        std::call_once(once, []()
                       { curl_global_init(CURL_GLOBAL_DEFAULT); });
        impl = std::make_unique<Impl>();
        impl->url = url;
        impl->cancel = &cancel;
        impl->start.resize(START_BYTES);
        uint64_t received = 0;
        if (!impl->transfer(0, START_BYTES, impl->start.data(), received, impl->size, error))
            return false;
        impl->start.resize(received);
        return true;
    }

    void HttpFile::setPatient(const std::atomic<bool> &cancel)
    {
        impl->cancel = &cancel;
        impl->patient = true;
    }

    uint64_t HttpFile::getSize() const
    {
        return impl->size;
    }

    bool HttpFile::read(uint64_t offset, uint64_t size, char *bytes, std::string &error) const
    {
        if (offset + size <= impl->start.size())
        {
            std::memcpy(bytes, impl->start.data() + offset, size);
            return true;
        }
        // A server may answer with less than it was asked for.
        for (uint64_t done = 0; done < size;)
        {
            uint64_t received = 0;
            uint64_t fileSize = 0;
            if (!impl->transfer(offset + done, size - done, bytes + done, received, fileSize, error))
                return false;
            done += received;
            if (fileSize != impl->size)
            {
                error = "the file on the server has changed";
                const std::lock_guard<std::mutex> lock(impl->mutex);
                impl->failure = error;
                return false;
            }
        }
        return true;
    }

    std::string HttpFile::getFailure() const
    {
        const std::lock_guard<std::mutex> lock(impl->mutex);
        return impl->failure;
    }

    bool HttpFile::isWaiting() const
    {
        return impl->waiting > 0;
    }
}
