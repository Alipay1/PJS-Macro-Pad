/* Files are real POSIX/FAT-compatible host files. Only the lease and two flash slots are fakes. */
#include "mp_config_store.h"
#include "mp_card.h"
#include "esp_partition.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
static uint8_t flash[2][65536];
static esp_partition_t slots[]={{65536,flash[0]},{65536,flash[1]}};
static int leases; static esp_err_t mount, unmount;
esp_err_t mp_card_fs_begin(void){assert(!leases);leases=mount==ESP_OK;return mount;}
esp_err_t mp_card_fs_end(void){assert(leases--==1);return unmount;}
const char *esp_err_to_name(esp_err_t e){return e?"failure":"OK";}
const esp_partition_t *esp_partition_find_first(int t,esp_partition_subtype_t s,const char *n){assert(t==1 && !n);return s==0x40?slots:s==0x41?slots+1:NULL;}
esp_err_t esp_partition_read(const esp_partition_t *p,size_t o,void *d,size_t n){assert(o+n<=p->size);memcpy(d,p->bytes+o,n);return ESP_OK;}
esp_err_t esp_partition_write(const esp_partition_t *p,size_t o,const void *d,size_t n){assert(o+n<=p->size);memcpy(p->bytes+o,d,n);return ESP_OK;}
esp_err_t esp_partition_erase_range(const esp_partition_t *p,size_t o,size_t n){assert(o+n<=p->size);memset(p->bytes+o,255,n);return ESP_OK;}
static uint32_t crc32_slot(const void *data,size_t n){uint32_t c=~0u;const uint8_t *p=data;
    while(n--){c^=*p++;for(int b=0;b<8;b++)c=(c>>1)^(0xedb88320u & (uint32_t)-(int32_t)(c&1));}return ~c;}
static const char doc[]="version: 1\nstart_page: test\nnavigation: {grid: {rows: 1, cols: 2}, pages: [test]}\npages:\n  - {id: test, grid: {rows: 1, cols: 1}, keys: []}\n";
static void write_file(const char *p,const char *s){FILE *f=fopen(p,"wb");assert(f);assert(fwrite(s,1,strlen(s),f)==strlen(s));assert(!fclose(f));}
static void subdir(const char *p){
#ifdef _WIN32
    assert(!mkdir(p));
#else
    assert(!mkdir(p,0777));
#endif
}
int main(void){
    mp_profile_list_t files; mp_config_diag_t diag; mp_config_load_result_t r;
    /* Read a pre-upgrade CFG1 header without converting/erasing it. */
    uint32_t h[]={0x31474643u,12,sizeof(doc)-1,crc32_slot(doc,sizeof(doc)-1),0};h[4]=crc32_slot(h,16);
    memcpy(flash[0],h,sizeof(h));memcpy(flash[0]+sizeof(h),doc,sizeof(doc)-1);
    assert(mp_config_load_backup(NULL,&r,&diag)==ESP_OK && r.generation==12 && !strcmp(r.key,MP_PROFILE_LEGACY));mp_config_free(r.config);
    assert(!mp_profile_valid("configs/../x.yaml") && !mp_profile_valid("configs/x\\evil.yml") && !mp_profile_valid("outside/a.yaml"));
    assert(mp_profile_valid("configs/three words.YML") && !mp_profile_valid("configs/a.yaml.prev"));
    assert(mp_profile_list(&files)==ESP_OK && !files.count && !leases);mp_profile_list_free(&files);
    subdir("sdcard/configs");subdir("sdcard/configs/not-a-file.yaml");
    write_file("sdcard/configs/z.YML",doc);write_file("sdcard/configs/aaa.yaml",doc);
    write_file("sdcard/configs/aaa.yaml.new","unrelated");write_file("sdcard/macropad.yaml",doc);
    assert(mp_profile_list(&files)==ESP_OK && files.count==3 && !leases);
    assert(!strcmp(files.keys[0],MP_PROFILE_LEGACY) && !strcmp(files.keys[1],"configs/aaa.yaml") && !strcmp(files.keys[2],"configs/z.YML"));mp_profile_list_free(&files);
    unmount=ESP_FAIL; assert(mp_profile_list(&files)==ESP_FAIL && !files.count && !files.keys && !leases); unmount=ESP_OK;
    assert(mp_config_reload("configs/aaa.yaml",NULL,&r,&diag)==ESP_OK);mp_config_free(r.config);
    assert(mp_config_reload("configs/z.YML",NULL,&r,&diag)==ESP_OK);mp_config_free(r.config);
    /* Identical bytes under a different name still commit the selection. */
    assert(mp_config_load_backup(NULL,&r,&diag)==ESP_OK && !strcmp(r.key,"configs/z.YML"));
    assert(mp_config_save_sdcard(r.key,r.config,39)==ESP_OK);mp_config_free(r.config);
    assert(mp_config_reload("configs/z.YML",NULL,&r,&diag)==ESP_OK && mp_config_brightness(r.config)==39 && mp_config_navigation(r.config)->targets);mp_config_free(r.config);
    write_file("sdcard/configs/broken.yaml","version: 99");
    assert(mp_config_reload("configs/broken.yaml",NULL,&r,&diag)!=ESP_OK && !r.config && !leases);
    mount=ESP_ERR_INVALID_STATE;assert(mp_profile_list(&files)==mount);assert(mp_config_load_backup(NULL,&r,&diag)==ESP_OK && !strcmp(r.key,"configs/z.YML"));mp_config_free(r.config);mount=ESP_OK;
    FILE *f=fopen("sdcard/macropad.yaml","rb");char original[sizeof(doc)]={0};assert(f && fread(original,1,sizeof(original),f)==sizeof(doc)-1 && !fclose(f));assert(!strcmp(original,doc));
    /* Exactly 64 KiB plus a filename exceeds one raw slot. */
    char *large=malloc(MP_CONFIG_MAX_BYTES+1);assert(large);memcpy(large,doc,sizeof(doc)-1);
    for(size_t i=sizeof(doc)-1;i<MP_CONFIG_MAX_BYTES;i++)large[i]=(i-(sizeof(doc)-1))%50==49?'\n':'#';
    large[MP_CONFIG_MAX_BYTES]=0;assert(mp_config_store_backup("configs/full.yaml",large,MP_CONFIG_MAX_BYTES)==ESP_OK);
    assert(mp_config_load_backup(NULL,&r,&diag)==ESP_OK && !strcmp(r.key,"configs/full.yaml"));mp_config_free(r.config);free(large);
    puts("selector, sorted directory, save isolation, identical-content rename, rejection and flash fallback OK");
}
