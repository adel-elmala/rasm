// The one file that compiles miniaudio, which is a single header. Its switches (MA_NO_...) are in examples/CMakeLists.txt:
// they change its structs, so every file that includes it must see the same ones.
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
