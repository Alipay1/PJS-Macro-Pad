/* The ESP-P4 ROM implements this zlib-stream subset; use host zlib for slot tests. */
#pragma once
#include <zlib.h>
#include <stddef.h>
typedef struct { int unused; } tdefl_compressor;
typedef enum { TDEFL_STATUS_BAD_PARAM=-1, TDEFL_STATUS_OKAY, TDEFL_STATUS_DONE } tdefl_status;
enum { TDEFL_WRITE_ZLIB_HEADER=0x1000,TINFL_FLAG_PARSE_ZLIB_HEADER=1,TDEFL_FINISH=4 };
static inline tdefl_status tdefl_init(tdefl_compressor *w,void *cb,void *user,int flags){return TDEFL_STATUS_OKAY;}
static inline tdefl_status tdefl_compress(tdefl_compressor *w,const void *in,size_t *size,void *out,size_t *cap,int flush){
    uLongf n=(uLongf)*cap;int err=compress2(out,&n,in,(uLong)*size,5);*cap=n;return err==Z_OK?TDEFL_STATUS_DONE:TDEFL_STATUS_BAD_PARAM;
}
static inline size_t tinfl_decompress_mem_to_mem(void *out,size_t cap,const void *in,size_t size,int flags){
    uLongf n=(uLongf)cap;return uncompress(out,&n,in,(uLong)size)==Z_OK?n:(size_t)-1;
}
