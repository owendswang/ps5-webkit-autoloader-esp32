#pragma once

#include "driver/sdmmc_host.h"
#include "sdmmc_cmd.h"
#include <S3FatFs.h>
#include "freertos/semphr.h"

#if SD_USB_MSC
#if ARDUINO_USB_MODE || ARDUINO_USB_CDC_ON_BOOT
#error SD_USB_MSC requires USB-OTG with USB_DEBUG=0
#endif
#include "USB.h"
#include "USBMSC.h"
#include "esp_attr.h"
#endif

namespace s3Sd {

static constexpr uint16_t sectorSize = 512;
static sdmmc_card_t card;
static SemaphoreHandle_t cardMutex;
static FATFS filesystem;
static char drive[] = "0:";
static bool ready;
static bool dirty = true;
static uint64_t revision;

struct File {
    String path;
    FSIZE_t size = 0;
    FSIZE_t position = 0;
    uint64_t revision = 0;
};

// Only hold this lock during a filesystem operation or USB block transfer.
// No FAT file remains open between operations, including network sends.
class CardLock {
public:
    CardLock() { xSemaphoreTake(cardMutex, portMAX_DELAY); }
    ~CardLock() { xSemaphoreGive(cardMutex); }
};

static FRESULT refresh()
{
    if (dirty) {
        f_mount(nullptr, drive, 0);
        FRESULT result = f_mount(&filesystem, drive, 1);
        if (result != FR_OK)
            return result;
        dirty = false;
    }
    return FR_OK;
}

// Return an HTTP status. Both public URL prefixes map to the card root.
static int open(const String &path, File &file)
{
    if (!ready)
        return 503;
    CardLock lock;
    if (refresh() != FR_OK)
        return 503;
    file.path = String(drive) + path;
    FIL handle;
    FRESULT result = f_open(&handle, file.path.c_str(), FA_READ);
    if (result != FR_OK)
        return result == FR_NO_FILE || result == FR_NO_PATH ? 404 : 503;
    file.size = f_size(&handle);
    file.position = 0;
    file.revision = revision;
    f_close(&handle);
    return 200;
}

static int read(File &file, void *buffer, size_t size)
{
    CardLock lock;
    // Abort an in-progress response after any host write. Reopening on the
    // next request discards stale FAT metadata and cluster chains.
    if (file.revision != revision || refresh() != FR_OK)
        return -1;
    FIL handle;
    if (f_open(&handle, file.path.c_str(), FA_READ) != FR_OK)
        return -1;
    UINT received = 0;
    FRESULT result = f_lseek(&handle, file.position);
    if (result == FR_OK && f_size(&handle) == file.size)
        result = f_read(&handle, buffer, size_t(min(uint64_t(size), uint64_t(file.size - file.position))), &received);
    f_close(&handle);
    if (result != FR_OK || (received == 0 && file.position < file.size))
        return -1;
    file.position += received;
    return received;
}

#if SD_USB_MSC
static USBMSC storage;
// TinyUSB serializes the MSC callbacks. SDMMC requires DMA-capable storage.
static DMA_ATTR uint8_t sectorBuffer[sectorSize];

static int32_t transfer(uint32_t lba, uint32_t offset, void *buffer, uint32_t size, bool write)
{
    CardLock lock;
    uint64_t position = uint64_t(lba) * sectorSize + offset;
    if (position + size > uint64_t(card.csd.capacity) * sectorSize)
        return -1;

    if (write && size) {
        dirty = true;
        ++revision;
    }

    auto *data = static_cast<uint8_t *>(buffer);
    const uint32_t total = size;
    while (size > 0) {
        const uint32_t sector = position / sectorSize;
        const uint32_t inSector = position % sectorSize;
        const uint32_t length = min(size, uint32_t(sectorSize) - inSector);

        // A partial write needs the existing bytes outside the requested range.
        if ((!write || length != sectorSize) &&
            sdmmc_read_sectors(&card, sectorBuffer, sector, 1) != ESP_OK)
            return -1;

        if (write) {
            memcpy(sectorBuffer + inSector, data, length);
            if (sdmmc_write_sectors(&card, sectorBuffer, sector, 1) != ESP_OK)
                return -1;
        } else {
            memcpy(data, sectorBuffer + inSector, length);
        }

        position += length;
        data += length;
        size -= length;
    }
    return total;
}
#endif

static void begin()
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.flags = SDMMC_HOST_FLAG_1BIT;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    // Pocket Dongle S3 0.96 SD pinout, in the vendor's 1-bit SD mode.
    slot.clk = GPIO_NUM_17;
    slot.cmd = GPIO_NUM_18;
    slot.d0 = GPIO_NUM_16;
    slot.d1 = GPIO_NUM_NC;
    slot.d2 = GPIO_NUM_NC;
    slot.d3 = GPIO_NUM_NC;
    slot.width = 1;

    cardMutex = xSemaphoreCreateMutex();
    if (!cardMutex) {
        Serial.println("SD: mutex allocation failed");
        return;
    }
    esp_err_t result = sdmmc_host_init();
    const bool hostReady = result == ESP_OK;
    if (result == ESP_OK)
        result = sdmmc_host_init_slot(host.slot, &slot);
    if (result == ESP_OK)
        result = sdmmc_card_init(&host, &card);
    if (result == ESP_OK && (card.csd.sector_size != sectorSize || card.csd.capacity <= 0))
        result = ESP_ERR_NOT_SUPPORTED;
    if (result != ESP_OK) {
        Serial.printf("SD: card initialization failed (%s)\n", esp_err_to_name(result));
        if (hostReady)
            sdmmc_host_deinit();
        return;
    }

    ready = true;
    // A failed mount leaves raw USB access available for formatting on the host.
    if (refresh() == FR_OK)
        Serial.println("SD: read-only filesystem ready");
    else
        Serial.println("SD: FAT mount failed");

#if SD_USB_MSC
    storage.vendorID("ESP32");
    storage.productID("TF Card Reader");
    storage.productRevision("1.0");
    storage.onRead([](uint32_t lba, uint32_t offset, void *buffer, uint32_t size) {
        return transfer(lba, offset, buffer, size, false);
    });
    storage.onWrite([](uint32_t lba, uint32_t offset, uint8_t *buffer, uint32_t size) {
        return transfer(lba, offset, buffer, size, true);
    });
    storage.onStartStop([](uint8_t, bool start, bool eject) {
        if (eject)
            storage.mediaPresent(start);
        return true;
    });
    USB.onEvent(ARDUINO_USB_STARTED_EVENT, [](void *, esp_event_base_t, int32_t, void *) {
        storage.mediaPresent(true);
    });
    if (storage.begin(card.csd.capacity, sectorSize)) {
        storage.mediaPresent(true);
        if (USB.begin()) {
            Serial.println("SD: USB card reader ready");
            return;
        }
    }
    storage.end();
    Serial.println("SD: USB card reader startup failed");
#endif
}

} // namespace s3Sd

// FatFs disk callbacks run under CardLock, using the same card as USB MSC.
extern "C" DSTATUS s3_disk_initialize(BYTE drive)
{
    return drive == 0 && s3Sd::ready ? 0 : STA_NOINIT;
}

extern "C" DSTATUS s3_disk_status(BYTE drive)
{
    return s3_disk_initialize(drive);
}

extern "C" DRESULT s3_disk_read(BYTE drive, BYTE *buffer, LBA_t sector, UINT count)
{
    if (drive != 0 || !s3Sd::ready)
        return RES_NOTRDY;
    if (!count || uint64_t(sector) + count > uint64_t(s3Sd::card.csd.capacity))
        return RES_PARERR;
    return sdmmc_read_sectors(&s3Sd::card, buffer, sector, count) == ESP_OK ? RES_OK : RES_ERROR;
}
