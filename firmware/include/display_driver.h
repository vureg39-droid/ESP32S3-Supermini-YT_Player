#pragma once
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "config.h"

// Global recursive mutex protecting all SPI TFT transactions across AV_Video & DisplayUI
inline SemaphoreHandle_t& tftSpiMutex() {
    static SemaphoreHandle_t s_mtx = nullptr;
    if (!s_mtx) {
        s_mtx = xSemaphoreCreateRecursiveMutex();
    }
    return s_mtx;
}

struct TftLockGuard {
    bool locked = false;
    TftLockGuard() {
        SemaphoreHandle_t m = tftSpiMutex();
        if (m) {
            locked = (xSemaphoreTakeRecursive(m, pdMS_TO_TICKS(500)) == pdTRUE);
        }
    }
    ~TftLockGuard() {
        if (locked) {
            xSemaphoreGiveRecursive(tftSpiMutex());
        }
    }
};

// Hardware-calibrated 2.0" ST7789V IPS (GMT020-02 / 240x320) panel driver:
// - VCOM=0x24 (36 = 1.000V): exact zero-DC crossing bracketed between 0x19 (negative ghost) & 0x28 (positive ghost)
// - LCMCTRL=0x0C: preserves true RGB color order with LovyanGFX MAD_BGR (no Red/Blue swap)
// - VRHS=0x0F (4.30V) + 100% symmetric PVGAMCTRL/NVGAMCTRL (V61/V62=0x14/0x17): pitch-black 0x0000 & zero +/- gray DC offset
// - FRCTR2=0x05 (90Hz 2D Dot Inversion) + balanced PORCTRL: 1.5x faster AC polarity reversal to prevent ion drift
struct Panel_ST7789_IPS20 : public lgfx::Panel_ST7789 {
protected:
    const uint8_t* getInitCommands(uint8_t listno) const override {
        static constexpr uint8_t list0[] = {
            CMD_PORCTRL,   5, 0x0C, 0x0C, 0x00, 0x33, 0x33, // Symmetric blanking porches
            CMD_GCTRL,     1, 0x35,                          // VGH=+13.26V, VGL=-10.43V
            CMD_VCOMS,     1, 0x24,                          // 1.000V calibrated zero-DC VCOM (36)
            CMD_LCMCTRL,   1, 0x0C,                          // True RGB color mapping (XBGR=0)
            CMD_VDVVRHEN,  2, 0x01, 0xFF,                    // Enable VRHS & VDV write
            CMD_VRHS,      1, 0x0F,                          // VAP/VAN=4.30V (tight pitch-black cutoff, low LC stress)
            CMD_VDVSET,    1, 0x20,                          // VDV=0.0V
            CMD_FRCTR2,    1, 0x05,                          // 90Hz 2D Dot Inversion (NLA=000, RTNA=0x05)
            CMD_PWCTRL1,   2, 0xA4, 0xA1,                    // AVDD=6.8V, AVCL=-4.8V, VDS=2.3V
            CMD_RAMCTRL,   2, 0x00, 0xC0,
            // 100% Identical Positive & Negative Gamma (clamps 0x0000 shut & cancels +/- AC bias at every gray level)
            CMD_PVGAMCTRL, 14, 0xD0, 0x00, 0x02, 0x07,
                               0x0A, 0x28, 0x32, 0x44,
                               0x42, 0x06, 0x0E, 0x12,
                               0x14, 0x17,
            CMD_NVGAMCTRL, 14, 0xD0, 0x00, 0x02, 0x07,
                               0x0A, 0x28, 0x32, 0x44,
                               0x42, 0x06, 0x0E, 0x12,
                               0x14, 0x17,
            CMD_SLPOUT, 0 + CMD_INIT_DELAY, 130,
            CMD_IDMOFF, 0,
            CMD_DISPON, 0,
            0xFF, 0xFF,
        };
        return (listno == 0) ? list0 : nullptr;
    }
};

class LGFX_ST7789 : public lgfx::LGFX_Device {
    Panel_ST7789_IPS20 _panel_instance;
    lgfx::Bus_SPI      _bus_instance;
    lgfx::Light_PWM    _light_instance;

public:
    static constexpr uint8_t DEFAULT_VCOM = 0x24; // 36 (1.000V calibrated zero-crossing)

    void setVcom(uint8_t vcom) {
        if (vcom > 0x3F) vcom = 0x3F;
        TftLockGuard lock;
        startWrite();
        writeCommand(0xBB);
        writeData(vcom);
        endWrite();
    }

    void setVerticalScrollArea(uint16_t tfa = 0, uint16_t vsa = 320, uint16_t bfa = 0) {
        startWrite();
        writeCommand(0x33); // VSCRDEF
        writeData((uint8_t)(tfa >> 8)); writeData((uint8_t)(tfa & 0xFF));
        writeData((uint8_t)(vsa >> 8)); writeData((uint8_t)(vsa & 0xFF));
        writeData((uint8_t)(bfa >> 8)); writeData((uint8_t)(bfa & 0xFF));
        endWrite();
    }

    void setVerticalScrollStart(uint16_t vsp) {
        if (vsp >= 320) vsp %= 320;
        startWrite();
        writeCommand(0x37); // VSCSAD
        writeData((uint8_t)(vsp >> 8)); writeData((uint8_t)(vsp & 0xFF));
        endWrite();
    }
    LGFX_ST7789() {
        {
            auto cfg = _bus_instance.config();
            cfg.spi_host    = SPI2_HOST;
            cfg.spi_mode    = 0;
            cfg.freq_write  = TFT_SPI_FREQ;
            cfg.freq_read   = 16000000;
            cfg.spi_3wire   = false;
            cfg.use_lock    = true;
            cfg.dma_channel = SPI_DMA_CH_AUTO;
            cfg.pin_sclk    = TFT_SCLK_PIN;
            cfg.pin_mosi    = TFT_MOSI_PIN;
            cfg.pin_miso    = -1;
            cfg.pin_dc      = TFT_DC_PIN;
            _bus_instance.config(cfg);
            _panel_instance.setBus(&_bus_instance);
        }

        {
            auto cfg = _panel_instance.config();
            cfg.pin_cs           = TFT_CS_PIN;
            cfg.pin_rst          = TFT_RST_PIN;
            cfg.pin_busy         = -1;
            cfg.panel_width      = 240;
            cfg.panel_height     = 320;
            cfg.offset_x         = 0;
            cfg.offset_y         = 0;
            cfg.offset_rotation  = 0;
            cfg.dummy_read_pixel = 8;
            cfg.dummy_read_bits  = 1;
            cfg.readable         = false;
            cfg.invert           = TFT_INVERT;
            cfg.rgb_order        = false;
            cfg.dlen_16bit       = false;
            cfg.bus_shared       = false;
            _panel_instance.config(cfg);
        }

#if TFT_BL_PIN >= 0
        {
            auto cfg = _light_instance.config();
            cfg.pin_bl      = TFT_BL_PIN;
            cfg.invert      = false;
            cfg.freq        = 12000;
            cfg.pwm_channel = 7;
            _light_instance.config(cfg);
            _panel_instance.setLight(&_light_instance);
        }
#endif

        setPanel(&_panel_instance);
    }
};
