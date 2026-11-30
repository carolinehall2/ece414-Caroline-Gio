#include <stdio.h>
#include <stdint.h>
#include "pico/stdlib.h"
#include "TFTMaster.h"
#include "system_state.h"
#include "display_fsm.h"

// Subtle gray accents (RGB565)
#define UI_DIVIDER_GRAY 0x4208
#define UI_TICK_GRAY    0x8410

// Vertical EQ bar geometry (320x240 landscape)
#define EQ_BAR_W        56
#define EQ_BAR_H        116
#define EQ_BAR_Y        46
#define EQ_INNER_W      (EQ_BAR_W - 4)
#define EQ_INNER_H      (EQ_BAR_H - 4)
#define EQ_INNER_Y      (EQ_BAR_Y + 2)

#define BASS_X          34
#define MID_X           132
#define TREBLE_X        230

// Horizontal Volume bar geometry (bottom)
#define VOL_BAR_X       20
#define VOL_BAR_Y       200
#define VOL_BAR_W       280
#define VOL_BAR_H       28
#define VOL_INNER_X     (VOL_BAR_X + 2)
#define VOL_INNER_Y     (VOL_BAR_Y + 2)
#define VOL_INNER_W     (VOL_BAR_W - 4)
#define VOL_INNER_H     (VOL_BAR_H - 4)

static int old_bass_h   = -1;
static int old_mid_h    = -1;
static int old_treble_h = -1;
static int old_vol_w    = -1;

static int old_bass_pct   = -1;
static int old_mid_pct    = -1;
static int old_treble_pct = -1;
static int old_vol_pct    = -1;

static int clamp_pct(int v) {
    if (v < 0) return 0;
    if (v > 100) return 100;
    return v;
}

static void draw_eq_frame(short x, const char *label, short label_x, unsigned short accent) {
    // Crisp white outer border + 50% midpoint tick marks
    tft_drawRect(x, EQ_BAR_Y, EQ_BAR_W, EQ_BAR_H, ILI9340_WHITE);
    short mid_y = EQ_INNER_Y + (EQ_INNER_H / 2);
    tft_drawFastHLine(x - 5, mid_y, 4, UI_TICK_GRAY);
    tft_drawFastHLine(x + EQ_BAR_W + 1, mid_y, 4, UI_TICK_GRAY);

    // Colored label below bar
    tft_setTextSize(1);
    tft_setTextColor(accent);
    tft_setCursor(label_x, EQ_BAR_Y + EQ_BAR_H + 5);
    tft_writeString((char *)label);
}

static void draw_percent_label(short x, short y, int pct, unsigned short color) {
    char buf[8];
    snprintf(buf, sizeof(buf), "%3d%%", pct);
    tft_setTextSize(1);
    tft_setTextColor2(color, ILI9340_BLACK);
    tft_setCursor(x, y);
    tft_writeString(buf);
}

static void update_vertical_bar(short bar_x, int new_h, int *old_h, unsigned short color) {
    if (new_h == *old_h) {
        return;
    }

    short inner_x = bar_x + 2;

    if (*old_h < 0) {
        // Initial draw
        if (new_h < EQ_INNER_H) {
            tft_fillRect(inner_x, EQ_INNER_Y, EQ_INNER_W, EQ_INNER_H - new_h, ILI9340_BLACK);
        }
        if (new_h > 0) {
            tft_fillRect(inner_x, EQ_INNER_Y + (EQ_INNER_H - new_h), EQ_INNER_W, new_h, color);
        }
    } else if (new_h > *old_h) {
        // Bar grew: paint only the new slice
        int delta = new_h - *old_h;
        tft_fillRect(inner_x, EQ_INNER_Y + (EQ_INNER_H - new_h), EQ_INNER_W, delta, color);
    } else {
        // Bar shrank: erase only the removed slice
        int delta = *old_h - new_h;
        tft_fillRect(inner_x, EQ_INNER_Y + (EQ_INNER_H - *old_h), EQ_INNER_W, delta, ILI9340_BLACK);
    }

    *old_h = new_h;
}

static void update_volume_bar(int new_w, int *old_w) {
    if (new_w == *old_w) {
        return;
    }

    if (*old_w < 0) {
        // Initial draw
        if (new_w > 0) {
            tft_fillRect(VOL_INNER_X, VOL_INNER_Y, new_w, VOL_INNER_H, ILI9340_MAGENTA);
        }
        if (new_w < VOL_INNER_W) {
            tft_fillRect(VOL_INNER_X + new_w, VOL_INNER_Y, VOL_INNER_W - new_w, VOL_INNER_H, ILI9340_BLACK);
        }
    } else if (new_w > *old_w) {
        // Volume increased: paint only the added strip
        tft_fillRect(VOL_INNER_X + *old_w, VOL_INNER_Y, new_w - *old_w, VOL_INNER_H, ILI9340_MAGENTA);
    } else {
        // Volume decreased: erase only the removed strip
        tft_fillRect(VOL_INNER_X + new_w, VOL_INNER_Y, *old_w - new_w, VOL_INNER_H, ILI9340_BLACK);
    }

    *old_w = new_w;
}

void display_fsm_init(void) {
    tft_init_hw();
    tft_begin();
    tft_setRotation(1); // 320x240 landscape
    tft_fillScreen(ILI9340_BLACK);

    // Centered header + divider
    tft_setTextColor(ILI9340_WHITE);
    tft_setTextSize(2);
    tft_setCursor(112, 7);
    tft_writeString("DJ BOARD");
    tft_drawFastHLine(12, 28, 296, UI_DIVIDER_GRAY);

    // 3 large EQ bar frames
    draw_eq_frame(BASS_X,   "BASS",   50,  ILI9340_CYAN);
    draw_eq_frame(MID_X,    "MID",    151, ILI9340_GREEN);
    draw_eq_frame(TREBLE_X, "TREBLE", 240, ILI9340_YELLOW);

    // Lower section divider + Volume bar frame
    tft_drawFastHLine(12, 180, 296, UI_DIVIDER_GRAY);
    tft_setTextSize(1);
    tft_setTextColor(ILI9340_MAGENTA);
    tft_setCursor(VOL_BAR_X, 188);
    tft_writeString("VOLUME");

    tft_drawRect(VOL_BAR_X, VOL_BAR_Y, VOL_BAR_W, VOL_BAR_H, ILI9340_WHITE);

    // Reset cached state so first tick draws all bars immediately
    old_bass_h   = -1;
    old_mid_h    = -1;
    old_treble_h = -1;
    old_vol_w    = -1;

    old_bass_pct   = -1;
    old_mid_pct    = -1;
    old_treble_pct = -1;
    old_vol_pct    = -1;
}

void display_fsm_tick(void) {
    uint32_t snap = system_state_knob_snapshot();

    int vol_pct    = clamp_pct((int)(snap & 0xFFu));
    int bass_pct   = clamp_pct((int)((snap >> 8) & 0xFFu));
    int mid_pct    = clamp_pct((int)((snap >> 16) & 0xFFu));
    int treble_pct = clamp_pct((int)((snap >> 24) & 0xFFu));

    // Scale 0-100% to inner pixel dimensions
    int new_bass_h   = (bass_pct   * EQ_INNER_H)  / 100;
    int new_mid_h    = (mid_pct    * EQ_INNER_H)  / 100;
    int new_treble_h = (treble_pct * EQ_INNER_H)  / 100;
    int new_vol_w    = (vol_pct    * VOL_INNER_W) / 100;

    // Update EQ bars + percentage readouts
    update_vertical_bar(BASS_X,   new_bass_h,   &old_bass_h,   ILI9340_CYAN);
    update_vertical_bar(MID_X,    new_mid_h,    &old_mid_h,    ILI9340_GREEN);
    update_vertical_bar(TREBLE_X, new_treble_h, &old_treble_h, ILI9340_YELLOW);

    if (bass_pct != old_bass_pct) {
        draw_percent_label(50, 35, bass_pct, ILI9340_WHITE);
        old_bass_pct = bass_pct;
    }
    if (mid_pct != old_mid_pct) {
        draw_percent_label(148, 35, mid_pct, ILI9340_WHITE);
        old_mid_pct = mid_pct;
    }
    if (treble_pct != old_treble_pct) {
        draw_percent_label(246, 35, treble_pct, ILI9340_WHITE);
        old_treble_pct = treble_pct;
    }

    // Update bottom magenta Volume bar + percentage readout
    update_volume_bar(new_vol_w, &old_vol_w);
    if (vol_pct != old_vol_pct) {
        draw_percent_label(276, 188, vol_pct, ILI9340_WHITE);
        old_vol_pct = vol_pct;
    }
}