/* Actual POSIX/FatFs file operations against a temporary host directory;
 * only the media lease and ESP allocator/event observations are substituted. */
#include "mp_sd.h"
#include "mp_card.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int leases; static esp_err_t begin, end;
esp_err_t mp_card_fs_begin(void) { assert(!leases); leases = begin==ESP_OK; return begin; }
esp_err_t mp_card_fs_end(void) { assert(leases--==1); return end; }
int main(void)
{
    const char *path="sdcard/test", *prev="sdcard/test.prev";
    char *data; size_t len;
    assert(mp_sd_read("/elsewhere", &data,&len,8)==ESP_ERR_INVALID_ARG);
    assert(mp_sd_replace("sdcard/../other","x",1)==ESP_ERR_INVALID_ARG);
    assert(mp_sd_replace("sdcard/dir\\foo","x",1)==ESP_ERR_INVALID_ARG);
    assert(mp_sd_replace(path,"v1",2)==ESP_OK && !leases);
    assert(mp_sd_replace(path,"v\0two",5)==ESP_OK && !leases);
    assert(mp_sd_read(path,&data,&len,2)==ESP_ERR_INVALID_SIZE && !data && !len && !leases);
    assert(mp_sd_read(path,&data,&len,5)==ESP_OK && len==5 && !memcmp(data,"v\0two\0",6)); free(data);
    assert(rename(path,prev)==0 && mp_card_fs_begin()==ESP_OK);
    assert(mp_sd_read_mounted(path,prev,&data,&len,6)==ESP_OK && len==5 && !leases); free(data);
    assert(mp_sd_replace(path,"v3",2)==ESP_OK);
    end=ESP_FAIL; assert(mp_sd_read(path,&data,&len,8)==ESP_FAIL && !data && !len && !leases); end=ESP_OK;
    begin=ESP_ERR_INVALID_STATE; assert(mp_sd_replace(path,"bad",3)==begin && !leases); begin=ESP_OK;
    assert(mp_sd_verify(1)==ESP_OK && !leases);
    assert(mp_sd_replace("sdcard/mp-00000001.tmp","keep",4)==ESP_OK);
    assert(mp_sd_verify(1)!=ESP_OK && !leases);
    assert(mp_sd_read("sdcard/mp-00000001.tmp",&data,&len,8)==ESP_OK && len==4 && !memcmp(data,"keep",4)); free(data);
    puts("SD bounded binary read, recovery, lease failures, exclusive HIL temp file OK");
}
