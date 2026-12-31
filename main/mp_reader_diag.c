/* Diagnostic build only. Never mount, repair, or write the medium here. */
#include "mp_reader_diag.h"

#include <inttypes.h>
#include "class/msc/msc_device.h"
#include "esp_log.h"
#include "esp_rom_crc.h"

static const char *TAG = "reader_diag";
static const char *const tags[] = {
    "sdspi_host", "sdspi_transaction", "sdmmc_init", "sdmmc_cmd",
    "vfs_fat_sdmmc", "diskio_sdmmc", "tinyusb_msc_storage", "storage_sdmmc",
};
#define TAG_COUNT (sizeof(tags) / sizeof(tags[0]))
static esp_log_level_t saved[TAG_COUNT];
static unsigned reads_to_trace;

void mp_reader_diag_begin(void)
{
    for (size_t i = 0; i < TAG_COUNT; ++i) {
        saved[i] = esp_log_level_get(tags[i]);
        esp_log_level_set(tags[i], ESP_LOG_DEBUG);
    }
    /* Trace init, the metadata probe, and the first two host reads. At
     * 115200 baud, tracing every SD command can itself delay Windows. */
    reads_to_trace = 2;
    esp_log_level_set("sdmmc_cmd", ESP_LOG_VERBOSE);
    ESP_LOGI(TAG, "begin SD/MSC trace; MBR/FAT samples are read-only");
}

/* Notification on the USB task; neither intercept nor change any I/O. */
void tud_msc_read10_complete_cb(uint8_t lun)
{
    (void)lun;
    if (reads_to_trace && --reads_to_trace == 0) {
        esp_log_level_set("sdmmc_cmd", ESP_LOG_DEBUG);
        ESP_LOGI(TAG, "first two READ(10) commands traced; SD command trace now DEBUG");
    }
}

void mp_reader_diag_end(void)
{
    for (size_t i = 0; i < TAG_COUNT; ++i) esp_log_level_set(tags[i], saved[i]);
    ESP_LOGI(TAG, "end SD/MSC trace");
}

static uint16_t le16(const uint8_t *p) { return p[0] | ((uint16_t)p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return le16(p) | ((uint32_t)le16(p + 2) << 16); }

static bool read_sector(sdmmc_card_t *card, uint32_t lba, uint8_t *sector)
{
    esp_err_t err = sdmmc_read_sectors(card, sector, lba, 1);
    if (err != ESP_OK) ESP_LOGW(TAG, "read LBA=%" PRIu32 ": %s", lba, esp_err_to_name(err));
    return err == ESP_OK;
}

static bool is_fat32_boot(const uint8_t *s)
{
    return le16(s + 510) == 0xaa55 && le16(s + 11) == 512 && s[13] && !(s[13] & (s[13] - 1)) &&
           le16(s + 14) && (s[16] == 1 || s[16] == 2) && !le16(s + 17) && !le16(s + 22) && le32(s + 36);
}

void mp_reader_diag_probe(sdmmc_card_t *card)
{
    uint8_t sector[512];
    uint32_t base = 0, limit = (uint32_t)card->csd.capacity;
    ESP_LOGI(TAG, "%s: %" PRIu32 " sectors x %d bytes, %d kHz",
             (card->host.flags & SDMMC_HOST_FLAG_SPI) ? "SDSPI" : "SDMMC",
             limit, card->csd.sector_size, card->real_freq_khz);
    if (card->csd.sector_size != sizeof(sector) || !limit) {
        ESP_LOGI(TAG, "FAT32 sample skipped: unsupported geometry");
        return;
    }
    if (!read_sector(card, 0, sector)) return;
    if (!is_fat32_boot(sector)) {
        if (le16(sector + 510) != 0xaa55) {
            ESP_LOGI(TAG, "FAT32 sample skipped: no boot signature");
            return;
        }
        /* Only sample a primary FAT32 MBR partition or a FAT32 superfloppy.
         * Unrecognized layouts are still exported by the normal reader. */
        for (unsigned i = 0; i < 4; ++i) {
            const uint8_t *p = sector + 446 + 16 * i;
            if (p[4] != 0x0b && p[4] != 0x0c) continue;
            uint32_t start = le32(p + 8), size = le32(p + 12);
            if (!start || start >= limit || !size || size > limit - start) continue;
            base = start;
            limit = size;
            break;
        }
        if (!base || !read_sector(card, base, sector) || !is_fat32_boot(sector)) {
            ESP_LOGI(TAG, "no supported FAT32 partition to sample");
            return;
        }
    }
    uint32_t reserved = le16(sector + 14), copies = sector[16], span = le32(sector + 36);
    uint32_t total = le32(sector + 32), root = le32(sector + 44);
    if (total > limit || reserved >= total || span > (total - reserved) / copies ||
        root < 2 || root / 128 >= span) {
        ESP_LOGW(TAG, "FAT32 metadata outside volume bounds; skipping sample");
        return;
    }
    ESP_LOGI(TAG, "FAT32: boot=%" PRIu32 " FATs=%" PRIu32 " sectors/FAT=%" PRIu32 " root cluster=%" PRIu32,
             base, copies, span, root);
    for (uint32_t i = 0; i < copies; ++i) {
        uint32_t first = base + reserved + i * span;
        if (!read_sector(card, first, sector)) return;
        ESP_LOGI(TAG, "FAT%" PRIu32 " LBA=%" PRIu32 " CRC32=%08" PRIx32 " entry[0]=%08" PRIx32 " entry[1]=%08" PRIx32,
                 i + 1, first, esp_rom_crc32_le(0, sector, sizeof(sector)), le32(sector), le32(sector + 4));
        if (root / 128 && !read_sector(card, first + root / 128, sector)) return;
        ESP_LOGI(TAG, "FAT%" PRIu32 " root link=%08" PRIx32, i + 1, le32(sector + (root % 128) * 4) & 0x0fffffff);
    }
}
