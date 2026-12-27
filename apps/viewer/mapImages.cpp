#include "mapImages.h"
#include "cacheFolder.h"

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
#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace viewer
{
    namespace
    {
        namespace fs = std::filesystem;

        constexpr size_t MAX_TRANSFERS = 6; // at once, as many as a browser makes to a server
        constexpr size_t MAX_IMAGE_BYTES = 8u << 20;
        constexpr uint64_t MAX_CACHE_BYTES = 512ull << 20;
        constexpr long CONNECT_SECONDS = 10;
        constexpr long TRANSFER_SECONDS = 30;
        constexpr long MAX_REDIRECTS = 5;
        const char *const FOLDER = "map";
        // Whatever the image is: loadTexture looks at its bytes.
        const char *const ENDING = ".png";
        const char *const PART_ENDING = ".part";
        // An image is written in no time: an older part is of a program that was stopped.
        constexpr std::chrono::hours ABANDONED(1);

        struct Transfer
        {
            MapTile tile;
            CURL *handle = nullptr;
            fs::path path; // where its image goes
            std::string bytes;
        };

        struct CachedImage
        {
            fs::path path;
            fs::file_time_type freshUntil;
            uint64_t bytes = 0;
        };
    }

    struct MapImages::Impl
    {
        std::string address;
        fs::path folder;
        CURLM *transfers = nullptr;
        std::vector<std::unique_ptr<Transfer>> running;
        ServicePause *pause = nullptr; // the thread's while it runs
        std::mutex mutex;              // of the next three
        std::deque<MapTile> queue;
        std::vector<MapImage> done;
        bool stopping = false;
        std::thread thread;

        void run();
        void start(const MapTile &tile);
        void finish(CURL *handle, CURLcode code);
        void give(MapImage image);
    };

    namespace
    {
        size_t receive(char *bytes, size_t one, size_t count, void *user)
        {
            std::string &target = static_cast<Transfer *>(user)->bytes;
            if (target.size() + one * count > MAX_IMAGE_BYTES)
                return 0;
            target.append(bytes, one * count);
            return one * count;
        }

        bool isStaleBefore(const CachedImage &a, const CachedImage &b)
        {
            return a.freshUntil < b.freshUntil;
        }

        // Deletes the oldest images until the others take less than the limit.
        void trimImages(const fs::path &folder)
        {
            std::vector<CachedImage> images;
            uint64_t bytes = 0;
            std::error_code error;
            for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
            {
                std::error_code gone;
                const CachedImage image = {.path = it->path(), .freshUntil = it->last_write_time(gone), .bytes = gone ? 0 : it->file_size(gone)};
                if (gone)
                    continue;
                if (image.path.extension() == ENDING)
                {
                    images.push_back(image);
                    bytes += image.bytes;
                }
                else if (image.path.extension() == PART_ENDING && fs::file_time_type::clock::now() - image.freshUntil > ABANDONED)
                    fs::remove(image.path, gone);
            }
            std::sort(images.begin(), images.end(), isStaleBefore);
            for (size_t i = 0; i < images.size() && bytes > MAX_CACHE_BYTES; ++i)
            {
                std::error_code ignored;
                if (fs::remove(images[i].path, ignored))
                    bytes -= images[i].bytes;
            }
        }

        // The file's time is the moment it stops being fresh. Written aside first: another viewer may read the same one.
        bool writeImage(const fs::path &path, const std::string &bytes, int64_t freshSeconds)
        {
            fs::path part = path;
            part += "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + PART_ENDING;
            std::ofstream file(part, std::ios::binary);
            file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            file.close();
            std::error_code error;
            if (file)
            {
                fs::last_write_time(part, fs::file_time_type::clock::now() + std::chrono::seconds(freshSeconds), error);
                fs::rename(part, path, error);
            }
            if (!file || error)
                fs::remove(part, error);
            return fs::exists(path, error);
        }

        // The same answer would fail in the same way.
        bool isLasting(CURLcode code, long status)
        {
            if (code == CURLE_OK)
                return status < 500 && status != 408 && status != 429;
            return code == CURLE_WRITE_ERROR || code == CURLE_TOO_MANY_REDIRECTS || code == CURLE_UNSUPPORTED_PROTOCOL;
        }

        std::string getHeader(CURL *handle, const char *name)
        {
            curl_header *header = nullptr;
            return curl_easy_header(handle, name, 0, CURLH_HEADER, -1, &header) == CURLHE_OK ? header->value : "";
        }

        // False when it is not there, or was damaged since.
        bool readImage(const fs::path &path, MapImage &image)
        {
            std::ifstream file(path, std::ios::binary);
            const std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            if (!findImageFault(bytes.data(), bytes.size(), image.side).empty())
                return false;
            image.path = toUtf8(path);
            return true;
        }

        std::string describeFailure(CURLcode code, long status)
        {
            if (code == CURLE_WRITE_ERROR) // receive's
                return "the server's image is too large";
            if (code == CURLE_COULDNT_RESOLVE_HOST)
                return "the server was not found";
            if (code != CURLE_OK)
                return std::string("the connection failed (") + curl_easy_strerror(code) + ")";
            if (status == 404 || status == 410 || status == 204)
                return "the server has no such image";
            if (status == 401 || status == 403)
                return "the server does not give its images to this program (error " + std::to_string(status) + ")";
            return "the server answered with error " + std::to_string(status);
        }
    }

    void MapImages::Impl::give(MapImage image)
    {
        const std::lock_guard<std::mutex> lock(mutex);
        done.push_back(std::move(image));
    }

    void MapImages::Impl::start(const MapTile &tile)
    {
        if (folder.empty())
        {
            give({.tile = tile, .error = "there is no folder on this computer for its images", .lasting = true});
            return;
        }
        const std::string url = getTileAddress(address, tile);
        const fs::path path = folder / (hashText(url) + ENDING);
        std::error_code error;
        const fs::file_time_type freshUntil = fs::last_write_time(path, error);
        const bool isFresh = !error && freshUntil > fs::file_time_type::clock::now();
        const double pauseLeft = pause->getSecondsLeft(std::chrono::steady_clock::now(), tile);
        if (isFresh || pauseLeft > 0.0)
        {
            // An old image is better than none.
            MapImage image = {.tile = tile};
            const bool isRead = !error && readImage(path, image);
            if (!isRead && pauseLeft > 0.0)
                image = {.tile = tile, .error = pause->getError(), .retryAfter = pauseLeft};
            if (isRead || pauseLeft > 0.0)
            {
                give(std::move(image));
                return;
            }
        }
        auto transfer = std::make_unique<Transfer>(Transfer{.tile = tile, .handle = curl_easy_init(), .path = path});
        CURL *handle = transfer->handle;
        if (handle == nullptr)
        {
            give({.tile = tile, .error = "there is no memory for a connection", .lasting = true});
            return;
        }
        curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
        curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(handle, CURLOPT_MAXREDIRS, MAX_REDIRECTS);
        // OpenStreetMap asks for a name of the program's own.
        curl_easy_setopt(handle, CURLOPT_USERAGENT, "RASM-Viewer");
        curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
        curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(handle, CURLOPT_QUICK_EXIT, 1L); // the end does not wait for the search of the server's name
        curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, CONNECT_SECONDS);
        curl_easy_setopt(handle, CURLOPT_TIMEOUT, TRANSFER_SECONDS);
        curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, receive);
        curl_easy_setopt(handle, CURLOPT_WRITEDATA, transfer.get());
        curl_multi_add_handle(transfers, handle);
        running.push_back(std::move(transfer));
    }

    void MapImages::Impl::finish(CURL *handle, CURLcode code)
    {
        const auto it = std::find_if(running.begin(), running.end(), [handle](const std::unique_ptr<Transfer> &transfer)
                                     { return transfer->handle == handle; });
        const std::unique_ptr<Transfer> transfer = std::move(*it);
        running.erase(it);
        long status = 0;
        curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);
        curl_off_t retryAfter = 0;
        curl_easy_getinfo(handle, CURLINFO_RETRY_AFTER, &retryAfter);
        const int64_t freshSeconds = getFreshSeconds(getHeader(handle, "Cache-Control"), getHeader(handle, "Age"));

        const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        MapImage image = {.tile = transfer->tile, .path = toUtf8(transfer->path)};
        std::string failure = describeFailure(code, status);
        if (code == CURLE_OK && status == 200)
            failure = findImageFault(transfer->bytes.data(), transfer->bytes.size(), image.side);
        if (failure.empty() && !writeImage(transfer->path, transfer->bytes, freshSeconds))
            failure = "the image could not be written to the disk";
        const bool lasting = isLasting(code, status);
        if (code == CURLE_OK && lasting)
            pause->succeed(now, transfer->tile);
        else if (!lasting)
            pause->fail(now, transfer->tile, status == 429 ? MapFailure::BUSY : MapFailure::AWAY, retryAfter, failure);
        // An old image is better than none, unless the server said that it has this one no more.
        const bool keepsOld = code != CURLE_OK || !lasting;
        if (!failure.empty() && !(keepsOld && readImage(transfer->path, image)))
            image = {.tile = transfer->tile, .error = failure, .lasting = lasting, .retryAfter = pause->getSecondsLeft(now, transfer->tile)};
        curl_multi_remove_handle(transfers, handle);
        curl_easy_cleanup(handle);
        give(std::move(image));
    }

    void MapImages::Impl::run()
    {
        trimImages(folder);
        while (true)
        {
            std::vector<MapTile> next;
            {
                const std::lock_guard<std::mutex> lock(mutex);
                if (stopping)
                    break;
                while (!queue.empty() && running.size() + next.size() < MAX_TRANSFERS)
                {
                    next.push_back(queue.front());
                    queue.pop_front();
                }
            }
            for (const MapTile &tile : next)
                start(tile);
            int active = 0;
            curl_multi_perform(transfers, &active);
            int left = 0;
            bool finished = false;
            while (const CURLMsg *message = curl_multi_info_read(transfers, &left))
            {
                finished = true;
                finish(message->easy_handle, message->data.result);
            }
            // An image from the disk leaves room for the next one at once.
            if (next.empty() && !finished)
                curl_multi_poll(transfers, nullptr, 0, 1000, nullptr);
        }
        for (const std::unique_ptr<Transfer> &transfer : running)
        {
            curl_multi_remove_handle(transfers, transfer->handle);
            curl_easy_cleanup(transfer->handle);
        }
    }

    MapImages::MapImages(const std::string &address, ServicePause &pause) : impl(std::make_unique<Impl>())
    {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        impl->address = address;
        impl->pause = &pause;
        impl->folder = getCacheFolder(FOLDER);
        impl->transfers = curl_multi_init();
        impl->thread = std::thread(&Impl::run, impl.get());
    }

    MapImages::~MapImages()
    {
        {
            const std::lock_guard<std::mutex> lock(impl->mutex);
            impl->stopping = true;
        }
        curl_multi_wakeup(impl->transfers);
        impl->thread.join();
        curl_multi_cleanup(impl->transfers);
        curl_global_cleanup();
    }

    void MapImages::request(const MapTile &tile)
    {
        {
            const std::lock_guard<std::mutex> lock(impl->mutex);
            impl->queue.push_back(tile);
        }
        curl_multi_wakeup(impl->transfers);
    }

    void MapImages::take(std::vector<MapImage> &images)
    {
        images.clear();
        const std::lock_guard<std::mutex> lock(impl->mutex);
        images.swap(impl->done);
    }
}
