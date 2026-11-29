#pragma once
#include <stdlib.h>
#define heap_caps_malloc_prefer(size, ...) malloc(size)
#ifdef _WIN32
#include <io.h>
#define fsync _commit
#endif
