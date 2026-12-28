#include "page.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <emscripten/em_js.h>
#include <string>

// clang-format off
EM_JS(void, listenToPage, (), { Module.viewer.listen(); });
EM_JS(void, choosePageFile, (), { Module.viewer.choose(); });
EM_JS(void, openPageLink, (const char* url), { window.open(UTF8ToString(url), "_blank", "noopener"); });
EM_JS(void, setPageTyping, (int typing), { Module.viewer.typing = typing !== 0; });
EM_JS(char*, getAddressText, (int whole), { return stringToNewUTF8(whole ? location.href : location.origin + location.pathname); });
EM_JS(void, copyPageText, (const char* text), { Module.viewer.copy(UTF8ToString(text)); });
EM_JS(void, downloadPageFile, (const char* path, const char* name), { Module.viewer.download(FS.readFile(UTF8ToString(path)), UTF8ToString(name)); });
// The next event: its text is a key's name or a file's, out has down, KEY_MOD_* and the character. 0 without one, else 1 for
// a key, 2 for a character and 3 for a file.
EM_JS(int, takePageEvent, (int* out, char* text, int size), {
    const event = Module.viewer.events.shift();
    if (!event) return 0;
    HEAP32.set([event.down ? 1 : 0, (event.shift ? 1 : 0) | (event.control ? 2 : 0) | (event.alt ? 4 : 0), event.text ?? 0], out >> 2);
    stringToUTF8(event.key ?? event.file ?? "", text, size);
    return event.key !== undefined ? 1 : event.text !== undefined ? 2 : 3;
});
// clang-format on

namespace viewer
{
    namespace
    {
        // F1, which shows RASM's own window, and the keys of a text field, by KeyboardEvent.code; the letters are "KeyA" to "KeyZ".
        struct NamedKey
        {
            const char *name;
            rasm::Key key;
        };
        constexpr NamedKey KEYS[] = {
            {"Escape", rasm::Key::ESCAPE},
            {"Enter", rasm::Key::ENTER},
            {"NumpadEnter", rasm::Key::ENTER},
            {"Tab", rasm::Key::TAB},
            {"Backspace", rasm::Key::BACKSPACE},
            {"Delete", rasm::Key::DEL},
            {"Home", rasm::Key::HOME},
            {"End", rasm::Key::END},
            {"ArrowLeft", rasm::Key::LEFT},
            {"ArrowRight", rasm::Key::RIGHT},
            {"ArrowUp", rasm::Key::UP},
            {"ArrowDown", rasm::Key::DOWN},
            {"F1", rasm::Key::F1},
        };
    }

    namespace
    {
        rasm::Key findKey(const char *name)
        {
            if (std::strncmp(name, "Key", 3) == 0 && name[3] >= 'A' && name[3] <= 'Z')
                return static_cast<rasm::Key>(static_cast<int>(rasm::Key::A) + name[3] - 'A');
            for (const NamedKey &named : KEYS)
            {
                if (std::strcmp(name, named.name) == 0)
                    return named.key;
            }
            return rasm::Key::NONE;
        }

        std::string takeText(char *text)
        {
            std::string taken = text;
            std::free(text);
            return taken;
        }
    }

    std::string startPage()
    {
        listenToPage();
        return takeText(getAddressText(1));
    }

    std::string getPageAddress()
    {
        return takeText(getAddressText(0));
    }

    void addPageEvents(rasm::Engine &engine)
    {
        setPageTyping(engine.getUiInputCapture().text ? 1 : 0);
        int values[3];
        char text[1024];
        for (int type = 0; (type = takePageEvent(values, text, sizeof(text))) != 0;)
        {
            // Also a key without a name here: Shift and Command change the modifiers.
            if (type == 1)
                engine.addInputEvent({.type = rasm::InputEventType::KEY, .key = findKey(text), .down = values[0] != 0, .modifiers = static_cast<uint8_t>(values[1])});
            else if (type == 2)
                engine.addInputEvent({.type = rasm::InputEventType::TEXT, .codepoint = static_cast<uint32_t>(values[2])});
            else if (type == 3)
                engine.addInputEvent({.type = rasm::InputEventType::FILE_DROP, .path = text});
        }
    }

    void chooseFile()
    {
        choosePageFile();
    }

    void openLink(const char *url)
    {
        openPageLink(url);
    }

    void copyText(const char *text)
    {
        copyPageText(text);
    }

    void downloadFile(const char *path, const char *name)
    {
        downloadPageFile(path, name);
    }
}
