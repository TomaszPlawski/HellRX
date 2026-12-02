/*
 * Hell RX - a small on-radio Feld-Hell raster receiver for F4HWN v7.
 *
 * Hellschreiber carries a picture, not a byte-coded character stream. This
 * app therefore displays the received on/off pixel stream as a scrolling
 * raster. It follows the current VFO, can tune it by its stored step, and
 * samples demodulated AF.
 */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "../app_api.h"

#define HISTORY_COLS 512u
#define VIEW_COLS    128u
#define ROWS         14u
#define SAMPLE_CYC   5000u       /* 48 MHz / 9.6 kHz */
#define PIXEL_CYC    391837u     /* 48 MHz / 122.5 baud */
#define REFRESH_COLS 8u
#define IMAGE_Y      18u
#define REG_38       0x38u
#define REG_39       0x39u
#define APP_CFG_LEN  2u

enum { KEY_LEFT = APP_KEY_4, KEY_RIGHT = APP_KEY_0,
       KEY_LESS = APP_KEY_7, KEY_MORE = APP_KEY_9,
       KEY_AUDIO = APP_KEY_1 };

/* F4HWN step sizes in 10 Hz units, in the firmware's STEP_SETTING order. */
static const uint16_t STEP_10HZ[] = {
    250u, 500u, 625u, 1000u, 1250u, 2500u, 833u,
    1u, 5u, 10u, 25u, 50u, 100u, 125u, 900u, 1500u,
    2000u, 3000u, 5000u, 10000u, 12500u, 20000u, 25000u, 50000u
};
static const uint32_t BAND_LO[] = {
    1800000u, 10800000u, 13700000u, 17400000u,
    35000000u, 40000000u, 47000000u
};
static const uint32_t BAND_HI[] = {
    10800000u, 13700000u, 17400000u, 35000000u,
    40000000u, 47000000u, 130000000u
};

static struct {
    const app_api_t *A;
    uint16_t *history;
    app_beam_channel_t channel;
    uint32_t frequency;
    uint32_t total;
    uint32_t scroll;
    uint32_t envelope_sum;
    uint32_t noise_floor;
    uint32_t next_pixel;
    uint16_t threshold;
    uint16_t pixel_samples;
    uint16_t col_bits;
    uint8_t row;
    uint8_t prev_key;
    uint8_t since_draw;
    bool running, speaker, tuned;
    char status[20];
} g;

static void clear_fb(void)
{
    const app_api_t *A = g.A;
    for (unsigned p = 0; p < 7u; ++p)
        for (unsigned x = 0; x < 128u; ++x)
            A->fb[p][x] = 0;
}

static void pixel(unsigned x, unsigned y)
{
    if (x >= 128u || y >= 56u) return;
    g.A->fb[y >> 3][x] |= (uint8_t)(1u << (y & 7u));
}

static void draw(bool full)
{
    const app_api_t *A = g.A;
    uint32_t end, start, oldest;
    if (full) {
        clear_fb();
        A->draw_frequency(g.frequency, 0, 0);
    }

    /* scroll=0 shows the newest 128 columns. */
    end = g.total - g.scroll;
    start = end > VIEW_COLS ? end - VIEW_COLS : 0u;
    oldest = g.total > HISTORY_COLS ? g.total - HISTORY_COLS : 0u;
    if (start < oldest) start = oldest;

    /* Clear just the two raster pages; leave frequency and help text intact
       during ordinary receive refreshes. */
    for (unsigned r = 0; r < ROWS; ++r) {
        unsigned y = IMAGE_Y + r;
        uint8_t mask = (uint8_t)~(1u << (y & 7u));
        for (unsigned x = 0; x < VIEW_COLS; ++x)
            A->fb[y >> 3][x] &= mask;
    }
    for (unsigned x = 0; x < VIEW_COLS; ++x) {
        uint32_t seq = start + x;
        if (seq >= end || seq < oldest) continue;
        uint16_t col = g.history[seq % HISTORY_COLS];
        for (unsigned r = 0; r < ROWS; ++r)
            if (col & (1u << r)) pixel(x, IMAGE_Y + r);
    }

    if (full) {
        A->status_clear();
        A->print_tiny("HELL RX", 0, 0, true, false);
        /* The threshold is the receiver's practical contrast control. */
        char *p = g.status;
        *p++ = 'T'; *p++ = 'H'; *p++ = 'R'; *p++ = ' ';
        if (g.threshold >= 100u) *p++ = (char)('0' + g.threshold / 100u);
        if (g.threshold >= 10u) *p++ = (char)('0' + (g.threshold / 10u) % 10u);
        *p++ = (char)('0' + g.threshold % 10u);
        *p = 0;
        A->print_tiny(g.status, 56, 0, true, false);
        if (g.speaker) {
            /* 8x8 speaker and sound waves in the top-right status line. */
            static const uint8_t icon[8] = {
                0x18u, 0x3Cu, 0x7Eu, 0x3Cu, 0x18u, 0x24u, 0x18u, 0x3Cu
            };
            for (unsigned i = 0; i < 8u; ++i)
                A->status_line[120u + i] = icon[i];
        }
        A->print_tiny("1 SPKR  <> FREQ  4/0 SCROLL", 0, 36, false, true);
        A->print_tiny("7/9 CONTRAST", 0, 44, false, true);
        A->blit_status();
        A->blit_full();
    } else {
        /* Only the two raster pages change while sampling audio.  blit_page
           updates the radio LCD without publishing a K5Viewer frame, so
           explicitly mirror the new raster to UV Studio as well. */
        A->blit_page(3u);
        A->blit_page(4u);
        A->viewer_update();
    }
}

static void save_config(void)
{
    uint8_t cfg[APP_CFG_LEN] = {
        (uint8_t)g.threshold,
        (uint8_t)(g.speaker ? 1u : 0u)
    };
    g.A->cfg_save(cfg, APP_CFG_LEN);
}

static void tune(int8_t direction)
{
    const app_api_t *A = g.A;
    uint8_t band = g.channel.band;
    uint8_t step_index = g.channel.step_setting;
    if (band >= sizeof(BAND_LO) / sizeof(BAND_LO[0]) ||
        step_index >= sizeof(STEP_10HZ) / sizeof(STEP_10HZ[0]))
        return;

    uint32_t step = STEP_10HZ[step_index];
    uint32_t grid = g.frequency / step;
    uint32_t next = direction > 0 ? (grid + 1u) * step
                                  : (grid ? (grid - 1u) * step : 0u);
    if (next < BAND_LO[band] || next >= BAND_HI[band]) return;

    g.frequency = next;
    g.tuned = true;
    A->bk_write(REG_38, (uint16_t)next);
    A->bk_write(REG_39, (uint16_t)(next >> 16));
    A->tones_off_rx();             /* relock the receiver at the new frequency */
    A->set_af(APP_AF_FM);
    A->audio_path(g.speaker);
    draw(true);
}

static bool keys(void)
{
    const app_api_t *A = g.A;
    uint8_t k = A->get_key();
    if (k == APP_KEY_INVALID ||
        (k == g.prev_key && A->nav_dir(k) == 0)) {
        g.prev_key = k;
        return false;
    }
    g.prev_key = k;
    if (k == APP_KEY_EXIT) {
        g.running = false;
        return false;
    }
    if (k == KEY_AUDIO) {
        g.speaker = !g.speaker;
        A->audio_path(g.speaker);
        save_config();
        draw(true);
        return true;
    } else if (k == KEY_LESS && g.threshold > 8u) {
        g.threshold = (uint16_t)(g.threshold - 8u);
        save_config();
        draw(true);
        return true;
    } else if (k == KEY_MORE && g.threshold < 248u) {
        g.threshold = (uint16_t)(g.threshold + 8u);
        save_config();
        draw(true);
        return true;
    } else if (k == KEY_LEFT || k == KEY_RIGHT) {
        uint32_t max_scroll = HISTORY_COLS > VIEW_COLS
            ? HISTORY_COLS - VIEW_COLS : 0u;
        if (g.total < HISTORY_COLS && g.total > VIEW_COLS)
            max_scroll = g.total - VIEW_COLS;
        if (k == KEY_RIGHT) {
            g.scroll = g.scroll + 8u > max_scroll ? max_scroll : g.scroll + 8u;
        } else {
            g.scroll = g.scroll > 8u ? g.scroll - 8u : 0u;
        }
        draw(true);
        return true;
    }
    int8_t direction = A->nav_dir(k);
    if (direction) {
        tune(direction);
        return true;
    }
    return false;
}

static bool finish_pixel(void)
{
    uint32_t level = g.pixel_samples ? g.envelope_sum / g.pixel_samples : 0u;
    /* Track the low envelope slowly so the threshold remains useful across
       radios and volume settings. 7/9 adjust the separation from this floor. */
    if (g.noise_floor == 0u || level < g.noise_floor)
        g.noise_floor = level;
    else
        g.noise_floor += (level - g.noise_floor) >> 7;

    if (level > g.noise_floor + g.threshold)
        g.col_bits |= (uint16_t)(1u << g.row);
    g.row++;
    g.envelope_sum = 0;
    g.pixel_samples = 0;

    if (g.row >= ROWS) {
        g.history[g.total % HISTORY_COLS] = g.col_bits;
        g.total++;
        g.row = 0;
        g.col_bits = 0;
        if (++g.since_draw >= REFRESH_COLS) {
            g.since_draw = 0;
            draw(false);
            return true;
        }
    }
    return false;
}

static void receive(void)
{
    const app_api_t *A = g.A;
    uint32_t (*const clock)(void) = A->cycles_48mhz;
    uint16_t (*const sample)(void) = A->af_capture_sample;
    uint32_t next_sample = clock();
    g.next_pixel = next_sample + PIXEL_CYC;

    while (g.running) {
        while ((int32_t)(clock() - next_sample) < 0) { }
        next_sample += SAMPLE_CYC;
        int32_t centered = (int32_t)sample() - 2048;
        if (centered < 0) centered = -centered;
        g.envelope_sum += (uint32_t)centered;
        if (g.pixel_samples < 1000u) g.pixel_samples++;

        if ((int32_t)(clock() - g.next_pixel) >= 0) {
            bool drew = finish_pixel();
            g.next_pixel += PIXEL_CYC;
            if (g.row == 0u) {
                if (keys()) drew = true;
            }
            if (drew) {
                uint32_t now = clock();
                next_sample = now;
                g.next_pixel = now + PIXEL_CYC;
            }
            A->backlight_update();
        }
    }
}

__attribute__((section(".text.entry"), used))
void app_main(const app_api_t *api)
{
    uint16_t columns[HISTORY_COLS];
    uint8_t cfg[APP_CFG_LEN] = { 64u, 0u };
    g.A = api;
    g.history = columns;
    api->beam_get(&g.channel);
    g.frequency = api->rx_freq();
    g.total = 0;
    g.scroll = 0;
    g.prev_key = APP_KEY_INVALID;
    g.noise_floor = 0;
    g.since_draw = 0;
    g.running = true;
    api->cfg_load(cfg, APP_CFG_LEN);
    if (cfg[0] < 8u || cfg[0] > 248u) cfg[0] = 64u;
    g.threshold = cfg[0];
    g.speaker = cfg[1] == 1u;
    for (unsigned i = 0; i < HISTORY_COLS; ++i) columns[i] = 0;

    /* Start on the current VFO; tuning keys retune the receiver live. */
    api->set_af(APP_AF_FM);
    api->audio_path(g.speaker);
    api->af_capture_open();
    api->backlight_on();
    draw(true);
    receive();
    api->af_capture_close();
    api->audio_path(false);
    api->set_af(APP_AF_MUTE);
    if (g.tuned && api->vfo_stage) {
        g.channel.rx_frequency = g.frequency;
        api->vfo_stage(&g.channel);  /* persist live tuning when the app exits */
    }
}
