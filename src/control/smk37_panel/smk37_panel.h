/* SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2026 lanmower
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
#ifndef SMK37_PANEL_H
#define SMK37_PANEL_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum {
    SMK37_PANEL_LOOPS = 20, SMK37_PANEL_DIALS = 8, SMK37_PANEL_PADS = 16, SMK37_PANEL_FADERS = 4,
    SMK37_PANEL_HELD = 71, SMK37_PANEL_SLOTS = 112, SMK37_PANEL_SLOT_TEXT = 24, SMK37_PANEL_EVERY_PORT = 255,
    SMK37_PANEL_UNKNOWN = 255
};
enum smk37_panel_control { SMK37_PANEL_NOTE_OFF, SMK37_PANEL_NOTE_ON, SMK37_PANEL_CC };
enum smk37_panel_flag { SMK37_PANEL_LOOPS_EXIST = 1, SMK37_PANEL_PATTERN_PLAYS = 2 };

struct smk37_panel_state {
    uint8_t lights[128];
    uint8_t levels[SMK37_PANEL_LOOPS];
    uint8_t dials[SMK37_PANEL_DIALS];
    char dial_names[SMK37_PANEL_DIALS][11];
    uint8_t dial_page, slope, modulation, flags, sends_clock;
    uint16_t bpm10;
    uint8_t beat, beats;
    char line[41];
};

struct smk37_panel_host {
    void *context;
    void (*send)(void *context, unsigned port, const uint8_t *message, size_t bytes);
    void (*control)(void *context, enum smk37_panel_control kind, unsigned channel, unsigned number, unsigned value);
    void (*level)(void *context, unsigned loop, unsigned value);
    void (*start)(void *context, int wanted);
};

struct smk37_panel_slot { uint8_t x, y, w, h, paper, ink, scale; char text[SMK37_PANEL_SLOT_TEXT + 1]; };
struct smk37_panel_shared { uint32_t changed_at; uint8_t value, reported, waits_for_echo; };
struct smk37_panel_leds { uint8_t pads[SMK37_PANEL_PADS][3]; uint32_t lamps, blinking; };

struct smk37_panel {
    struct smk37_panel_host host;
    struct smk37_panel_state state;
    uint32_t now, announced, heard, play_since, page_since, line_until;
    uint16_t session;
    uint8_t connected, port, model, active, visiting, sequence, states, resend;
    uint8_t page, page_button, page_before, page_held, page_used, bank, play_held, cleared, octave_buttons;
    int8_t octave;
    struct { uint8_t channel, note; } held[SMK37_PANEL_HELD];
    struct smk37_panel_shared levels[SMK37_PANEL_LOOPS], dials[SMK37_PANEL_DIALS], slope, modulation;
    uint8_t dial_page;
    uint8_t position[SMK37_PANEL_FADERS + 2], positions_known, engaged;
    char line[41];
    struct smk37_panel_leds leds, leds_sent;
    struct smk37_panel_slot slots[SMK37_PANEL_SLOTS], slots_sent[SMK37_PANEL_SLOTS];
    unsigned next_slot;
};

void smk37_panel_init(struct smk37_panel *panel, const struct smk37_panel_host *host, unsigned session);
int smk37_panel_receive(struct smk37_panel *panel, uint32_t now_ms, unsigned port, const uint8_t *message, size_t bytes);
uint32_t smk37_panel_poll(struct smk37_panel *panel, uint32_t now_ms, const struct smk37_panel_state *state, unsigned room);
void smk37_panel_close(struct smk37_panel *panel);

#ifdef __cplusplus
}
#endif
#endif
