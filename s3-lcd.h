#pragma once

#include <Arduino.h>
#include "driver/spi_master.h"
#include "esp_wifi.h"
#include "s3-lcd-ui.h"

namespace s3Lcd
{
static constexpr int SCLK_PIN = 10;
static constexpr int MOSI_PIN = 11;
static constexpr int CS_PIN = 12;
static constexpr int DC_PIN = 13;
static constexpr int RESET_PIN = 14;
static constexpr int BACKLIGHT_PIN = 38;
static constexpr uint32_t SPI_CLOCK_HZ = 10000000;

namespace ui = s3LcdUi;

static constexpr uint8_t COLUMN_OFFSET = 1;
static constexpr uint8_t ROW_OFFSET = 26;
static constexpr uint8_t LANDSCAPE_BGR = 0xA8; // MY, MV and BGR, as in the Arduino demo's rotation 1.
static constexpr uint8_t DISPLAY_OFF = 0x28;
static constexpr uint8_t DISPLAY_ON = 0x29;

static spi_device_handle_t panel;
static ui::Band band;

static void write(bool dataMode, const void *data, size_t size)
{
    digitalWrite(DC_PIN, dataMode ? HIGH : LOW);
    spi_transaction_t transaction = {};
    transaction.length = size * 8;
    transaction.tx_buffer = data;
    esp_err_t error = spi_device_polling_transmit(panel, &transaction);
    if (error != ESP_OK) {
        Serial.printf("[LCD] SPI write failed: %s\n", esp_err_to_name(error));
    }
}

static void writeCommand(uint8_t command, const uint8_t *data = nullptr, size_t size = 0)
{
    write(false, &command, sizeof(command));
    if (size > 0) {
        write(true, data, size);
    }
}

static bool initializePanel()
{
    pinMode(DC_PIN, OUTPUT);
    pinMode(RESET_PIN, OUTPUT);

    // Arduino SPI on this core uses GPIO13 as the default MISO, which is LCD DC.
    spi_bus_config_t bus = {};
    bus.mosi_io_num = MOSI_PIN;
    bus.miso_io_num = -1;
    bus.sclk_io_num = SCLK_PIN;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.data4_io_num = -1;
    bus.data5_io_num = -1;
    bus.data6_io_num = -1;
    bus.data7_io_num = -1;
    bus.max_transfer_sz = sizeof(band.bytes);
    esp_err_t error = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
    if (error != ESP_OK) {
        Serial.printf("[LCD] SPI bus init failed: %s\n", esp_err_to_name(error));
        return false;
    }

    spi_device_interface_config_t device = {};
    device.clock_speed_hz = SPI_CLOCK_HZ;
    device.spics_io_num = CS_PIN;
    device.flags = SPI_DEVICE_HALFDUPLEX;
    device.queue_size = 1;
    error = spi_bus_add_device(SPI2_HOST, &device, &panel);
    if (error != ESP_OK) {
        spi_bus_free(SPI2_HOST);
        Serial.printf("[LCD] SPI device init failed: %s\n", esp_err_to_name(error));
        return false;
    }

    digitalWrite(RESET_PIN, LOW);
    delay(20);
    digitalWrite(RESET_PIN, HIGH);
    delay(120);
    writeCommand(0x01); // Software reset.
    delay(150);
    writeCommand(0x11); // Sleep out.
    delay(120);

    // ST7735S frame rate, power and gamma settings from the board demo.
    static const struct {
        uint8_t command;
        uint8_t size;
        uint8_t data[16];
    } settings[] = {
        {0xB1, 3, {0x01, 0x2C, 0x2D}},
        {0xB2, 3, {0x01, 0x2C, 0x2D}},
        {0xB3, 6, {0x01, 0x2C, 0x2D, 0x01, 0x2C, 0x2D}},
        {0xB4, 1, {0x07}},
        {0xC0, 3, {0xA2, 0x02, 0x84}},
        {0xC1, 1, {0xC5}},
        {0xC2, 2, {0x0A, 0x00}},
        {0xC3, 2, {0x8A, 0x2A}},
        {0xC4, 2, {0x8A, 0xEE}},
        {0xC5, 1, {0x0E}},
        {0xE0, 16, {0x0F, 0x1A, 0x0F, 0x18, 0x2F, 0x28, 0x20, 0x22,
                    0x1F, 0x1B, 0x23, 0x37, 0x00, 0x07, 0x02, 0x10}},
        {0xE1, 16, {0x0F, 0x1B, 0x0F, 0x17, 0x33, 0x2C, 0x29, 0x2E,
                    0x30, 0x30, 0x39, 0x3F, 0x00, 0x07, 0x03, 0x10}},
        {0x36, 1, {LANDSCAPE_BGR}},
        {0x3A, 1, {0x05}}, // RGB565 pixels.
        {0x21, 0, {}},     // Display inversion on.
        {0x13, 0, {}},     // Normal display mode.
    };
    for (const auto &setting : settings) {
        writeCommand(setting.command, setting.data, setting.size);
    }
    delay(10);
    writeCommand(DISPLAY_ON);
    delay(100);
    return true;
}

static void sendRow(int row)
{
    const uint8_t columns[] = {0, COLUMN_OFFSET, 0, COLUMN_OFFSET + ui::WIDTH - 1};
    const int start = ROW_OFFSET + row * ui::ROW_HEIGHT;
    const uint8_t rows[] = {0, uint8_t(start), 0, uint8_t(start + ui::ROW_HEIGHT - 1)};
    writeCommand(0x2A, columns, sizeof(columns));
    writeCommand(0x2B, rows, sizeof(rows));
    writeCommand(0x2C); // Write display RAM.
    write(true, band.bytes, sizeof(band.bytes));
}

static const char *ssidText;
static const char *passwordText;
static const char *titleText;
static const char *versionText;
static const char *statusWarning;
static const char *statusHint = "Starting...";
static uint8_t stationCount;
static bool paginate;
static uint32_t lastStationCheck;
static uint32_t connectedAt;
static uint32_t lastPageChange;
static uint32_t fieldPage;
static int titleOverflow;

static bool refreshStationCount()
{
    wifi_sta_list_t stations;
    if (esp_wifi_ap_get_sta_list(&stations) != ESP_OK || stationCount == stations.num) {
        return false;
    }
    if (stations.num == 0) {
        fieldPage = 0;
        lastPageChange = lastStationCheck;
    } else if (stationCount == 0) {
        connectedAt = lastStationCheck;
    }
    stationCount = stations.num;
    statusHint = ui::stationHint(stationCount);
    return true;
}

static int titleOffsetAt(uint32_t now)
{
    if (titleOverflow == 0) {
        return 0;
    }

    static constexpr uint32_t END_PAUSE_MS = 900;
    static constexpr uint32_t SCROLL_MS_PER_PIXEL = 40;
    const uint32_t halfCycle = END_PAUSE_MS + titleOverflow * SCROLL_MS_PER_PIXEL;
    const uint32_t timeInCycle = (now - connectedAt) % (2 * halfCycle);
    const uint32_t timeInHalf = timeInCycle % halfCycle;
    const int distance = timeInHalf < END_PAUSE_MS ? 0 : (timeInHalf - END_PAUSE_MS) / SCROLL_MS_PER_PIXEL;
    return timeInCycle < halfCycle ? distance : titleOverflow - distance;
}

static void drawRow(int row, ui::Glow glow = {}, int titleOffset = 0)
{
    const bool connected = stationCount > 0;
    ui::drawBackground(band, glow);
    switch (row) {
        case 0:
            ui::drawField(band, connected ? "Connected" : "Hotspot",
                          connected ? ui::WIFI_ICON : ui::HOST_ICON, 0);
            break;
        case 1:
            if (connected) {
                ui::drawTitle(band, titleText, titleOffset);
            } else {
                ui::drawField(band, ssidText, ui::WIFI_ICON, fieldPage);
            }
            break;
        case 2:
            ui::drawField(band, connected ? versionText : passwordText,
                          connected ? ui::VERSION_ICON : ui::LOCK_ICON, connected ? 0 : fieldPage);
            break;
        case 3:
            ui::drawFooter(band, statusWarning ? statusWarning : statusHint,
                           statusWarning != nullptr, stationCount);
            break;
    }
    sendRow(row);
}

static void drawScreen()
{
    for (int row = 0; row < ui::ROW_COUNT; ++row) {
        drawRow(row);
    }
}

static void begin(const char *ssid, const char *password, const char *title, const char *version)
{
    pinMode(BACKLIGHT_PIN, OUTPUT);
    digitalWrite(BACKLIGHT_PIN, LOW);
    if (!initializePanel()) {
        return;
    }

    ssidText = ssid;
    passwordText = (password && *password) ? password : "Open network";
    titleText = title;
    versionText = version;
    const int titleWidth = int(strlen(title)) * ui::GLYPH_WIDTH * ui::TITLE_SCALE;
    titleOverflow = titleWidth > ui::TEXT_WIDTH ? titleWidth - ui::TEXT_WIDTH : 0;
    paginate = ui::fieldPages(ssidText) > 1 || ui::fieldPages(passwordText) > 1;
    lastPageChange = millis();
    drawScreen();
    digitalWrite(BACKLIGHT_PIN, HIGH);
}

static void showNetwork(const char *warning)
{
    if (!panel) {
        return;
    }
    statusWarning = warning;
    lastStationCheck = millis();
    refreshStationCount();
    statusHint = ui::stationHint(stationCount);
    drawScreen();
}

static void update(bool wifiActivity)
{
    if (!panel) {
        return;
    }

    static constexpr uint32_t DISPLAY_TIMEOUT_MS = 5 * 60 * 1000;
    static constexpr uint32_t FRAME_MS = 100;
    static constexpr uint32_t MS_PER_PIXEL = 8;
    static constexpr uint32_t WAVE_PERIOD_MS = MS_PER_PIXEL * ui::WAVE_SPACING;
    static constexpr uint32_t EMIT_IDLE_MS = 750;
    static constexpr uint8_t WAVE_SLOT_MASK = (1 << ui::WAVE_SLOTS) - 1;
    static uint32_t slotStartedAt;
    static uint8_t waveSlots;
    static uint32_t lastActivityAt;
    static uint32_t lastFrameAt;
    static bool redraw;
    static bool screenOff;
    static int nextRow = ui::ROW_COUNT;
    static ui::Glow frameGlow;
    static int frameTitleOffset;

    const uint32_t now = millis();
    if (now - lastStationCheck >= 500) {
        lastStationCheck = now;
        if (refreshStationCount()) {
            redraw = true;
        }
    }

    if (stationCount != 0 && (screenOff || now - connectedAt >= DISPLAY_TIMEOUT_MS)) {
        if (!screenOff) {
            digitalWrite(BACKLIGHT_PIN, LOW);
            writeCommand(DISPLAY_OFF);
            screenOff = true;
            waveSlots = 0;
            frameGlow = {};
            frameTitleOffset = 0;
            nextRow = ui::ROW_COUNT;
        }
        return;
    }
    if (screenOff) {
        drawScreen();
        writeCommand(DISPLAY_ON);
        digitalWrite(BACKLIGHT_PIN, HIGH);
        screenOff = false;
        redraw = false;
        return;
    }

    if (wifiActivity) {
        lastActivityAt = now;
    }
    if (waveSlots != 0) {
        const uint32_t slotsElapsed = (now - slotStartedAt) / WAVE_PERIOD_MS;
        if (slotsElapsed != 0) {
            slotStartedAt += slotsElapsed * WAVE_PERIOD_MS;
            waveSlots = slotsElapsed >= ui::WAVE_SLOTS ? 0 : (waveSlots << slotsElapsed) & WAVE_SLOT_MASK;
            if (now - lastActivityAt <= EMIT_IDLE_MS) {
                waveSlots |= 1;
            }
        }
    }
    if (waveSlots == 0 && wifiActivity) {
        slotStartedAt = now;
        waveSlots = 1;
    }
    if (stationCount == 0 && paginate && now - lastPageChange >= 3000) {
        lastPageChange = now;
        ++fieldPage;
        redraw = true;
    }

    const bool moving = waveSlots != 0 || frameGlow.slots != 0;
    const bool frameDue = now - lastFrameAt >= FRAME_MS;
    if (nextRow == ui::ROW_COUNT && (redraw || frameDue)) {
        const int titleOffset = stationCount == 0 ? 0 : titleOffsetAt(now);
        if (moving || redraw) {
            lastFrameAt = now;
            nextRow = 0;
            redraw = false;
            frameGlow = {waveSlots == 0 ? 0 : int((now - slotStartedAt) / MS_PER_PIXEL), waveSlots};
            frameTitleOffset = titleOffset;
        } else if (titleOffset != frameTitleOffset) {
            lastFrameAt = now;
            frameTitleOffset = titleOffset;
            drawRow(1, frameGlow, frameTitleOffset);
        }
    }
    // Let the main loop service DNS and HTTP between the scan bands of each frame.
    if (nextRow < ui::ROW_COUNT) {
        drawRow(nextRow++, frameGlow, frameTitleOffset);
    }
}
} // namespace s3Lcd
