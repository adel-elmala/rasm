#include "scanReader.h"

#include <exception>
#include <utility>

namespace viewer
{
    ScanReader::ScanReader(rasm::Engine &engine) : engine(engine)
    {
    }

    ScanReader::~ScanReader()
    {
        cancelled = true;
        if (thread.joinable())
            thread.join();
    }

    void ScanReader::open(const std::string &file)
    {
        // The one that is being read already goes on, unless it is about to stop.
        if (file.empty() || (file == getPath() && !(nextPath.empty() && cancelled)))
            return;
        if (path.empty())
            start(file);
        else
        {
            nextPath = file;
            cancelled = true;
        }
    }

    void ScanReader::cancel()
    {
        nextPath.clear();
        cancelled = true;
    }

    const std::string &ScanReader::getPath() const
    {
        return nextPath.empty() ? path : nextPath;
    }

    bool ScanReader::isSorting(float &now) const
    {
        now = progress;
        return now >= 0.0f;
    }

    bool ScanReader::isCancellable() const
    {
        return progress >= 0.0f || isWebAddress(getPath());
    }

    bool ScanReader::update(std::unique_ptr<Scan> &scan, std::string &error)
    {
        if (path.empty() || !done)
            return false;
        thread.join();
        path.clear();
        if (!nextPath.empty())
        {
            start(std::exchange(nextPath, {}));
            return false;
        }
        if (cancelled && !result)
            return false;
        scan = std::move(result);
        error = std::move(resultError);
        return true;
    }

    void ScanReader::start(const std::string &file)
    {
        path = file;
        done = false;
        progress = -1.0f;
        cancelled = false;
        result.reset();
        resultError.clear();
        thread = std::thread([this]()
                             {
                                 rasm::lowerThreadPriority();
                                 // A scan can ask for more memory than there is.
                                 try
                                 {
                                     std::unique_ptr<Scan> scan = std::make_unique<Scan>();
                                     const std::string source = isWebAddress(path) ? path : engine.resolveAssetPath(path);
                                     const auto sorting = [this](float now)
                                     {
                                         progress = now;
                                     };
                                     if (readScan(source, *scan, cancelled, sorting, resultError))
                                         result = std::move(scan);
                                 }
                                 catch (const std::exception &)
                                 {
                                     resultError = "This scan does not fit in this computer's memory.";
                                 }
                                 done = true; });
    }
}
