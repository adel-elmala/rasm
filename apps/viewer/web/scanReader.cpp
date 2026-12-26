#include "scanReader.h"
#include "pageWorkers.h"
#include "httpFile.h"
#include "readerMessages.h"

#include <utility>

// ScanReader in the web page: a worker opens the file, and then reads its nodes with the ones that join it.
namespace viewer
{
    ScanReader::ScanReader(rasm::Engine &)
    {
    }

    ScanReader::~ScanReader() = default;

    void ScanReader::open(const std::string &file)
    {
        // Another file can have the same name, and a page knows no more of a file.
        if (!file.empty() && (file != path || !isWebAddress(file)))
            start(file);
    }

    void ScanReader::cancel()
    {
        workers.reset();
        path.clear();
    }

    const std::string &ScanReader::getPath() const
    {
        return path;
    }

    bool ScanReader::isSorting(float &now) const
    {
        now = progress;
        return now >= 0.0f;
    }

    bool ScanReader::isCancellable() const
    {
        return true;
    }

    bool ScanReader::update(std::unique_ptr<Scan> &scan, std::string &error)
    {
        PageWorkers::Message message;
        while (workers && workers->take(message))
        {
            if (message.kind == PageWorkers::Kind::SORTING)
            {
                progress = message.progress;
                continue;
            }
            scan.reset();
            if (message.kind == PageWorkers::Kind::OPENED)
            {
                scan = std::make_unique<Scan>();
                unpackScan(message.bytes, *scan);
                scan->workers = std::move(workers);
            }
            else
                error.assign(message.bytes.begin(), message.bytes.end());
            cancel();
            return true;
        }
        return false;
    }

    void ScanReader::start(const std::string &file)
    {
        path = file;
        progress = -1.0f;
        workers = std::make_shared<PageWorkers>(file);
    }
}
