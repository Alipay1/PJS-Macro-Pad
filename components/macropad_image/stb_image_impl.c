#include "mp_mem.h"

#define STBI_MALLOC(size) mp_malloc(size)
#define STBI_REALLOC(pointer, size) mp_realloc(pointer, size)
#define STBI_FREE(pointer) free(pointer)
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_MAX_DIMENSIONS 2048
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
