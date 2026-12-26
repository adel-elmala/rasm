#include "httpFile.h"

#include <cctype>

namespace viewer
{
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
}
