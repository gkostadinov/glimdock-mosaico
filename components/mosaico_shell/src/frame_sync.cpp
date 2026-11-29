// SPDX-License-Identifier: Apache-2.0
// Tear-free display updates. Drawing the screen in strips straight to the
// panel while it refreshes showed half of the old frame and half of the new
// one while scrolling: an edge seemed to stick at the seam. Now LVGL renders
// whole frames into two PSRAM frame buffers (DIRECT mode: only what changed),
// and a sender task streams each finished frame's changed rows to the panel
// through two small internal DMA buffers, starting just behind the panel's
// scan (its TE pin marks each refresh).
//
// The panel always scans its own memory top to bottom, but the UI turns with
// the board through MADCTL, so in UI terms the scan runs down the rows only at
// rotation 0: up the rows at 180, and along the columns at 90 and 270. MADCTL
// swaps rows and columns first and its mirror bits then reverse the panel's own
// addresses, so the scan runs left to right at 90 (MV MX) and right to left at
// 270 (MV MY). The sender follows the scan along that axis and direction, as
// rows or as column strips: rows against a column-wise scan put the old/new
// frame seam on a diagonal, and strips against the scan's direction on a
// vertical line.
//
// Why that is tear-free at 40 MHz: a full frame takes ~23 ms to send against
// a ~16.7 ms refresh. Started right behind the scan, the write is overtaken
// by the scan (which then shows the old frame, whole) and finishes before the
// next scan reaches each row (which then shows the new frame, whole).
//
// That needs the write to stay behind the scan. Rows always are: each is the
// full width, ~21 rows a millisecond against the scan's ~29. A column strip is
// only as tall as the change, so a short change crosses the panel's rows
// faster than the scan (scrolling Swifty's chat at 90 or 270: ~31 against
// ~29), overtook it part way, and that refresh showed the old frame on one
// side of the meeting point and the new on the other, a seam in a different
// place every frame (pieces of text scrolling at different speeds). Strips are
// now at least MIN_ROWS tall, so each of their columns takes longer to send
// (~40 us at 40 MHz) than the scan takes to pass it (~35 us): the write trails
// the scan by its own pace. Holding pieces back instead cost either a spinning
// core (it starved Swifty's bird) or, sleeping, a third of the scroll rate.
#include "frame_sync.h"

#include <string.h>

#include <algorithm>
#include <atomic>

#include "bsp/esp_mosaico.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace {
const char *TAG = "frame_sync";
// Lines per DMA transfer (15 KB): two chunks live in internal DMA memory,
// which TLS (the speech socket) and the camera driver also need.
constexpr int W = 480, H = 480, CHUNK = 16;
// The least height of a column strip (see the top): a column of it takes
// longer to send than the scan takes to pass it.
constexpr int MIN_ROWS = 400;
constexpr size_t FRAME_BYTES = size_t(W) * H * 2, CHUNK_BYTES = size_t(W) * CHUNK * 2;

struct {
    lv_display_t *disp = nullptr;
    esp_lcd_panel_handle_t panel = nullptr;
    uint8_t *dma[2] = {};
    SemaphoreHandle_t job = nullptr, frame_done = nullptr, chunk_done = nullptr, scan = nullptr;
    // The panel link: the sender holds it while a frame goes out, a panel
    // command (brightness) while it is sent (frame_sync_brightness).
    SemaphoreHandle_t link = nullptr;
    std::atomic<bool> busy{false};
    // the frame being sent
    const uint8_t *src = nullptr;
    int x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    // the area changed in the frame being rendered
    int dirty_x1 = W, dirty_x2 = -1, dirty_y1 = H, dirty_y2 = -1;
    // TE timing (ISR)
    volatile int64_t last_rise = 0, last_fall = 0, high_us = 0, low_us = 0, scan_start = 0, period_us = 16667;
    volatile uint32_t edges = 0;
    std::atomic<int64_t> handover_wait_us{0};  // the LVGL task waiting for the sender
    // Send times (frame_sync_stats): [0] rows, [1] column strips.
    struct Sends {
        uint32_t count = 0, over = 0, grown = 0;
        int64_t total_us = 0, worst_us = 0;
    } sends[2];
} F;

// TE marks vertical blanking. The shorter of its two phases is the blank; the
// edge that ends it is where the panel starts scanning from the top.
void IRAM_ATTR te_isr(void *)
{
    const int64_t now = esp_timer_get_time();
    const bool high = gpio_get_level(BSP_LCD_TE);
    F.edges = F.edges + 1;
    if (high) {
        if (F.last_fall) {
            F.low_us = now - F.last_fall;
        }
        if (F.last_rise) {
            F.period_us = now - F.last_rise;
        }
        F.last_rise = now;
    } else {
        if (F.last_rise) {
            F.high_us = now - F.last_rise;
        }
        F.last_fall = now;
    }
    // blank = high phase when it is the shorter one (the usual polarity)
    const bool blank_is_high = !F.low_us || !F.high_us || F.high_us <= F.low_us;
    if (high != blank_is_high) {  // this edge ends the blank: scanning starts
        F.scan_start = now;
        BaseType_t woken = pdFALSE;
        xSemaphoreGiveFromISR(F.scan, &woken);
        if (woken) {
            portYIELD_FROM_ISR();
        }
    }
}

bool IRAM_ATTR chunk_sent(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(F.chunk_done, &woken);
    return woken == pdTRUE;
}

// RGB565 to the panel's byte order, two pixels at a time.
void copy_swapped(uint8_t *dst, const uint8_t *src, size_t bytes)
{
    auto *d = reinterpret_cast<uint32_t *>(dst);
    auto *s = reinterpret_cast<const uint32_t *>(src);
    for (size_t i = 0; i < bytes / 4; ++i) {
        const uint32_t v = s[i];
        d[i] = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
    }
}

// Waits until the time t (esp_timer us): a short wait spins, a longer sleeps.
void wait_until(int64_t target)
{
    int64_t left = target - esp_timer_get_time();
    if (left > 2000) {
        vTaskDelay(pdMS_TO_TICKS(left / 1000 - 1));
        left = target - esp_timer_get_time();
    }
    if (left > 0) {
        esp_rom_delay_us(uint32_t(left));
    }
}

// When the scan, from the refresh that started at scan0, passes the panel's
// own row p (plus a margin).
int64_t scan_passes(int64_t scan0, int p)
{
    const int64_t period = std::clamp<int64_t>(int64_t(F.period_us), 8000, 40000);
    return scan0 + int64_t(p) * period / H + 400;
}

// Waits for the next refresh and until its scan has passed the panel's own row
// p, so the write follows it. Returns that refresh's start (0: no TE).
int64_t follow_scan(int p)
{
    xSemaphoreTake(F.scan, 0);  // drop a stale edge
    if (xSemaphoreTake(F.scan, pdMS_TO_TICKS(40)) != pdTRUE) {
        return 0;    // no TE: send now
    }
    const int64_t scan0 = F.scan_start;
    wait_until(scan_passes(scan0, p));
    return scan0;
}

// One piece of the frame: rows [y, y + n) across the width, or the strip of
// columns [x, x + n) over rows [y1, y2].
struct Piece {
    int at, n;
};

void sender(void *)
{
    Piece pieces[W / 4 + 1];
    for (;;) {
        xSemaphoreTake(F.job, portMAX_DELAY);
        xSemaphoreTake(F.link, portMAX_DELAY);  // a panel command being sent finishes first
        // Which way the panel's scan runs through the UI's frame (see the top).
        const bsp_display_rotation_t rotation = bsp_display_get_rotation();
        const bool columns = rotation == BSP_DISPLAY_ROTATE_90 || rotation == BSP_DISPLAY_ROTATE_270;
        const bool reverse = rotation == BSP_DISPLAY_ROTATE_270 || rotation == BSP_DISPLAY_ROTATE_180;
        int count = 0, y1, y2, x1 = 0, x2 = W - 1;
        bool grown = false;
        if (!columns) {
            y1 = std::max(0, F.y1 & ~1), y2 = std::min(H - 1, F.y2 | 1);
            for (int y = y1; y <= y2; y += CHUNK) {
                pieces[count++] = {y, std::min(CHUNK, y2 - y + 1)};
            }
        } else {
            // Strips as tall as the change, at least MIN_ROWS (the write must
            // not outrun the scan), as wide as a DMA buffer holds, on 4-pixel
            // bounds both ways (the panel's QSPI window rule).
            y1 = std::max(0, F.y1 & ~3), y2 = std::min(H - 1, F.y2 | 3);
            if (y2 - y1 + 1 < MIN_ROWS) {
                grown = true;
                y1 = std::max(0, std::min(y1, H - MIN_ROWS) & ~3);
                y2 = std::min(H - 1, (y1 + MIN_ROWS - 1) | 3);
            }
            x1 = std::max(0, F.x1 & ~3), x2 = std::min(W - 1, F.x2 | 3);
            const int width = std::max(4, int(CHUNK_BYTES / (size_t(y2 - y1 + 1) * 2)) & ~3);
            for (int x = x1; x <= x2; x += width) {
                pieces[count++] = {x, std::min(width, x2 - x + 1)};
            }
        }
        if (count == 0) {
            xSemaphoreGive(F.link);
            F.busy = false;
            xSemaphoreGive(F.frame_done);
            continue;
        }
        // Start right behind the scan at the first panel row this frame writes.
        const int first = reverse ? (columns ? W - 1 - x2 : H - 1 - y2) : (columns ? x1 : y1);
        follow_scan(first);
        const int64_t began = esp_timer_get_time();
        int inflight = 0, b = 0;
        for (int i = 0; i < count; ++i) {
            const Piece &p = pieces[reverse ? count - 1 - i : i];
            if (inflight == 2) {
                xSemaphoreTake(F.chunk_done, portMAX_DELAY);  // the older transfer used this buffer
                --inflight;
            }
            esp_err_t sent;
            if (!columns) {
                copy_swapped(F.dma[b], F.src + size_t(p.at) * W * 2, size_t(p.n) * W * 2);
                sent = esp_lcd_panel_draw_bitmap(F.panel, 0, p.at, W, p.at + p.n, F.dma[b]);
            } else {
                for (int y = y1; y <= y2; ++y) {
                    copy_swapped(F.dma[b] + size_t(y - y1) * p.n * 2, F.src + (size_t(y) * W + p.at) * 2, size_t(p.n) * 2);
                }
                sent = esp_lcd_panel_draw_bitmap(F.panel, p.at, y1, p.at + p.n, y2 + 1, F.dma[b]);
            }
            if (sent == ESP_OK) {
                ++inflight;
            }
            b ^= 1;
        }
        while (inflight--) {
            xSemaphoreTake(F.chunk_done, pdMS_TO_TICKS(200));
        }
        {
            const int64_t took = esp_timer_get_time() - began;
            const int64_t period = std::clamp<int64_t>(int64_t(F.period_us), 8000, 40000);
            auto &s = F.sends[columns ? 1 : 0];
            ++s.count;
            s.total_us += took;
            s.worst_us = std::max(s.worst_us, took);
            s.over += took > 2 * period;
            s.grown += grown;
        }
        xSemaphoreGive(F.link);
        F.busy = false;
        xSemaphoreGive(F.frame_done);
    }
}

// DIRECT mode: called per changed area; only the last one of a frame sends.
// The next frame renders while this one is sent: LVGL only reads the buffer
// on the glass (to sync the other one) and writes the other, which was sent
// already, so the flush is ready at once. Handing over the next frame waits
// for the sender instead. (LVGL itself waited for the send before rendering
// anything: render and send took turns, ~13 fps while scrolling.)
void flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px)
{
    F.dirty_x1 = std::min<int>(F.dirty_x1, area->x1);
    F.dirty_x2 = std::max<int>(F.dirty_x2, area->x2);
    F.dirty_y1 = std::min<int>(F.dirty_y1, area->y1);
    F.dirty_y2 = std::max<int>(F.dirty_y2, area->y2);
    if (!lv_display_flush_is_last(disp)) {
        lv_display_flush_ready(disp);
        return;
    }
    const int64_t t0 = esp_timer_get_time();
    while (F.busy) {
        xSemaphoreTake(F.frame_done, pdMS_TO_TICKS(50));    // the other buffer is still going out
    }
    F.handover_wait_us += esp_timer_get_time() - t0;
    F.src = px;
    F.x1 = F.dirty_x1, F.x2 = F.dirty_x2;
    F.y1 = F.dirty_y1, F.y2 = F.dirty_y2;
    F.dirty_x1 = W, F.dirty_x2 = -1;
    F.dirty_y1 = H, F.dirty_y2 = -1;
    F.busy = true;
    xSemaphoreGive(F.job);
    lv_display_flush_ready(disp);
}

// LVGL waits here (instead of spinning) before reusing a buffer being sent.
void flush_wait(lv_display_t *)
{
    while (F.busy) {
        xSemaphoreTake(F.frame_done, pdMS_TO_TICKS(50));
    }
}
}  // namespace

bool frame_sync_start(lv_display_t *display)
{
    F.disp = display;
    F.panel = bsp_display_get_panel();
    esp_lcd_panel_io_handle_t io = bsp_display_get_panel_io();
    uint8_t *fb0 = static_cast<uint8_t *>(heap_caps_aligned_alloc(64, FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    uint8_t *fb1 = static_cast<uint8_t *>(heap_caps_aligned_alloc(64, FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    for (auto &d : F.dma) {
        d = static_cast<uint8_t *>(heap_caps_aligned_alloc(64, CHUNK_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    }
    F.job = xSemaphoreCreateBinary();
    F.frame_done = xSemaphoreCreateBinary();
    F.chunk_done = xSemaphoreCreateCounting(4, 0);
    F.scan = xSemaphoreCreateBinary();
    F.link = xSemaphoreCreateMutex();
    if (!F.panel || !io || !fb0 || !fb1 || !F.dma[0] || !F.dma[1] || !F.job || !F.frame_done || !F.chunk_done || !F.scan || !F.link) {
        ESP_LOGW(TAG, "not available; strips instead");
        if (F.link) {
            vSemaphoreDelete(F.link);
            F.link = nullptr;
        }
        heap_caps_free(fb0);
        heap_caps_free(fb1);
        for (auto &d : F.dma) {
            heap_caps_free(d), d = nullptr;
        }
        return false;
    }
    memset(fb0, 0, FRAME_BYTES);
    memset(fb1, 0, FRAME_BYTES);
    // Transfers now report to the sender (replacing the adapter's callback).
    const esp_lcd_panel_io_callbacks_t cbs = {.on_color_trans_done = chunk_sent};
    esp_lcd_panel_io_register_event_callbacks(io, &cbs, nullptr);
    // The panel's TE pin: an edge at each refresh.
    gpio_config_t te = {};
    te.pin_bit_mask = BIT64(BSP_LCD_TE);
    te.mode = GPIO_MODE_INPUT;
    te.intr_type = GPIO_INTR_ANYEDGE;
    gpio_config(&te);
    const esp_err_t isr = gpio_install_isr_service(0);
    if (isr == ESP_OK || isr == ESP_ERR_INVALID_STATE) {
        gpio_isr_handler_add(BSP_LCD_TE, te_isr, nullptr);
    }
    lv_display_set_buffers(display, fb0, fb1, FRAME_BYTES, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display, flush);
    lv_display_set_flush_wait_cb(display, flush_wait);
    xTaskCreatePinnedToCore(sender, "frame_sync", 4096, nullptr, 8, nullptr, 0);
    lv_obj_invalidate(lv_screen_active());
    ESP_LOGI(TAG, "tear-free: full frames in PSRAM, sent behind the TE scan");
    return true;
}

bool frame_sync_wait_idle(int timeout_ms)
{
    const int64_t until = esp_timer_get_time() + int64_t(timeout_ms) * 1000;
    while (F.busy && esp_timer_get_time() < until) {
        vTaskDelay(1);
    }
    return !F.busy;
}

void frame_sync_brightness(int percent)
{
    if (!F.link) {  // not started: no sender streams frames behind LVGL's back
        bsp_display_brightness_set(percent);
        return;
    }
    if (xSemaphoreTake(F.link, pdMS_TO_TICKS(250)) != pdTRUE) {
        ESP_LOGW(TAG, "brightness %d%% skipped: a frame is still going out", percent);
        return;
    }
    bsp_display_brightness_set(percent);
    xSemaphoreGive(F.link);
}

int frame_sync_te_period_us()
{
    return F.edges > 2 ? int(F.period_us) : 0;
}

int64_t frame_sync_take_wait_us()
{
    return F.handover_wait_us.exchange(0);
}

int frame_sync_stats(char *out, size_t capacity, bool reset)
{
    const auto &r = F.sends[0], &c = F.sends[1];
    const int n = snprintf(out, capacity,
                           " | send rows %u, %.1f ms avg, %.1f worst, %u over 2 refreshes"
                           " | columns %u, %.1f ms avg, %.1f worst, %u over, %u made taller | refresh %.1f ms",
                           unsigned(r.count), r.count ? r.total_us / 1000.0 / r.count : 0, r.worst_us / 1000.0, unsigned(r.over),
                           unsigned(c.count), c.count ? c.total_us / 1000.0 / c.count : 0, c.worst_us / 1000.0,
                           unsigned(c.over), unsigned(c.grown), F.period_us / 1000.0);
    if (reset) {
        F.sends[0] = {}, F.sends[1] = {};
    }
    return n;
}
