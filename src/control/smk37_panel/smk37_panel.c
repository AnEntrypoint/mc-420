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
#include "smk37_panel.h"
#include <string.h>

enum { ANNOUNCE_MS = 1000, TIMEOUT_MS = 3000, VISIT_MS = 350, CLEAR_HOLD_MS = 1000, HOLD_ANNOUNCE_MS = 250, HOLD_PROOF_MS = 750, LINE_MS = 3000, ECHO_MS = 400 };
enum { UNKNOWN = SMK37_PANEL_UNKNOWN, NOTHING_HELD = 255 };
enum { ANNOUNCE = 1, PADS, LAMPS, SLOT, BYE = 15, HELLO = 0x41, MODE, INPUT, RELEASE, REFRESH, START };
enum { KIND_BUTTON, KIND_KEY, KIND_PAD = 3, KIND_ENCODER, KIND_PEDAL = 6, KIND_FADER };
enum { KEYS = 37, BUTTONS = 18, FADER_PITCH = 4, FADER_MODULATION, ENCODER_CENTRE = 64 };
enum { CONTROLS_CHANNEL, KEYBED_CHANNEL };
enum { FIRST_KEY = 48, FIRST_DRUM = 48, OCTAVES_DOWN = -4, OCTAVES_UP = 3 };
enum {
    BUTTON_SHIFT, BUTTON_FADER_BANK, BUTTON_LEFT, BUTTON_RIGHT, BUTTON_OCTAVE_DOWN, BUTTON_OCTAVE_UP,
    BUTTON_ARP, BUTTON_NOTE_REPEAT, BUTTON_SCALE, BUTTON_CHORD, BUTTON_GLOBE, BUTTON_SWITCH,
    BUTTON_PATCH, BUTTON_PARA, BUTTON_FX, BUTTON_SEQ, BUTTON_PLAY, BUTTON_REC, LAMP_PLAY_TWIN
};
enum {
    NOTE_QUANTISE = 6, NOTE_GATE = 7, NOTE_INPUT_1 = 14, NOTE_SHUFFLE_1 = 15, NOTE_INPUT_2 = 22, NOTE_SHUFFLE_2 = 23,
    NOTE_PLAY_MODE = 30, NOTE_SHUFFLE_3 = 31, NOTE_PARAMETERS = 38, NOTE_SHUFFLE_4 = 39,
    NOTE_LIVE = 64, NOTE_SAMPLE_REC, NOTE_DRUM_REC, NOTE_DUB, NOTE_GUITAR, NOTE_LOFI, NOTE_HALF, NOTE_DOUBLE,
    NOTE_STOP_ALL = 0x51, NOTE_REPEAT_1, NOTE_REPEAT_2, NOTE_REPEAT_4, NOTE_REPEAT_8, NOTE_REPEAT_16,
    NOTE_KO, NOTE_TAP, NOTE_CLEAR_ALL = 0x5b, NOTE_SAVE = 0x5d, NOTE_SHIFT = 0x62, NOTE_NONE = 255
};
enum { CC_PITCH = 52, CC_SLOPE = 56, CC_MODULATION = 58, CC_SUSTAIN = 64 };
enum { SOUND_BANK = SMK37_PANEL_LOOPS / SMK37_PANEL_FADERS, FADER_BANKS };
enum { PAGE_LOOPS, PAGE_DRUMS, PAGE_PERFORM, PAGE_ARRANGE, PAGE_SETUP, PAGES };
enum { BLINK = 64, LEFT = 8 };
enum {
    BLACK = 0, GREY = 0x29, SILVER = 0x56, WHITE = 0x7f, ORANGE = 0x70, AMBER = 0x74, GREEN = 0x1c, RED = 0x64, SLATE = 0x05
};

struct assignment { char label[5]; uint8_t note; };
static const struct assignment assignments[PAGES - PAGE_PERFORM][SMK37_PANEL_PADS] = {
    {{"L17", 34}, {"L18", 35}, {"L19", 36}, {"L20", 37},
     {"STOP", NOTE_STOP_ALL}, {"LIVE", NOTE_LIVE}, {"KO", NOTE_KO}, {"TAP", NOTE_TAP},
     {"1/1", NOTE_REPEAT_1}, {"1/2", NOTE_REPEAT_2}, {"1/4", NOTE_REPEAT_4}, {"1/8", NOTE_REPEAT_8},
     {"1/16", NOTE_REPEAT_16}, {"HALF", NOTE_HALF}, {"DBL", NOTE_DOUBLE}, {"SAVE", NOTE_SAVE}},
    {{"A1", 0}, {"A3", 8}, {"A5", 16}, {"A7", 24}, {"A9", 32},
     {"SREC", NOTE_SAMPLE_REC}, {"", NOTE_NONE}, {"", NOTE_NONE},
     {"A2", 1}, {"A4", 9}, {"A6", 17}, {"A8", 25}, {"A10", 33},
     {"DREC", NOTE_DRUM_REC}, {"TAP", NOTE_TAP}, {"KO", NOTE_KO}},
    {{"DUB", NOTE_DUB}, {"GTR", NOTE_GUITAR}, {"LOFI", NOTE_LOFI}, {"GATE", NOTE_GATE},
     {"STOP", NOTE_STOP_ALL}, {"QNT", NOTE_QUANTISE}, {"LIVE", NOTE_LIVE}, {"TAP", NOTE_TAP},
     {"MODE", NOTE_PLAY_MODE}, {"PAR", NOTE_PARAMETERS}, {"IN 1", NOTE_INPUT_1}, {"IN 2", NOTE_INPUT_2},
     {"SH 1", NOTE_SHUFFLE_1}, {"SH 2", NOTE_SHUFFLE_2}, {"SH 3", NOTE_SHUFFLE_3}, {"SH 4", NOTE_SHUFFLE_4}}
};
static const char page_names[PAGES][9] = {"LOOPS", "DRUMS", "PERFORM", "ARRANGE", "SETUP"};
static const uint8_t dial_controls[SMK37_PANEL_DIALS] = {48, 49, 50, 51, 54, 55, 57, 53};
static const uint8_t header[5] = {0xf0, 0x7d, 0x4d, 0x34, 1};

static unsigned loop_note(unsigned loop) { return loop / 4U * 8U + 2U + loop % 4U; }

static void put(struct smk37_panel *p, unsigned port, unsigned type, const uint8_t *payload, unsigned bytes)
{
    uint8_t message[128];
    memcpy(message, header, sizeof header);
    message[5] = (uint8_t)type;
    if (bytes) memcpy(message + 6, payload, bytes);
    message[6 + bytes] = 0xf7;
    if (type >= PADS && type <= SLOT) p->states = (p->states + 1U) & 127U;
    p->host.send(p->host.context, port, message, bytes + 7U);
}

static void control(struct smk37_panel *p, enum smk37_panel_control kind, unsigned channel, unsigned number, unsigned value)
{ p->host.control(p->host.context, kind, channel, number, value); }

static void set_cc(struct smk37_panel *p, unsigned number, unsigned value)
{ control(p, SMK37_PANEL_CC, CONTROLS_CHANNEL, number, value); }

static void tap_note(struct smk37_panel *p, unsigned note)
{
    control(p, SMK37_PANEL_NOTE_ON, CONTROLS_CHANNEL, note, 127);
    control(p, SMK37_PANEL_NOTE_OFF, CONTROLS_CHANNEL, note, 0);
}

static unsigned is_held(const struct smk37_panel *p, unsigned channel, unsigned note)
{
    for (unsigned i = 0; i < SMK37_PANEL_HELD; ++i)
        if (p->held[i].note == note && p->held[i].channel == channel) return 1;
    return 0;
}

static void let_go(struct smk37_panel *p, unsigned at)
{
    unsigned note = p->held[at].note, channel = p->held[at].channel;
    p->held[at].note = NOTHING_HELD;
    if (note != NOTHING_HELD && !is_held(p, channel, note)) control(p, SMK37_PANEL_NOTE_OFF, channel, note, 0);
}

static void hold(struct smk37_panel *p, unsigned at, unsigned channel, unsigned note, unsigned velocity)
{
    let_go(p, at);
    if (note > 127) return;
    if (!is_held(p, channel, note)) control(p, SMK37_PANEL_NOTE_ON, channel, note, velocity);
    p->held[at].channel = (uint8_t)channel;
    p->held[at].note = (uint8_t)note;
}

static void release_everything(struct smk37_panel *p)
{
    for (unsigned i = 0; i < SMK37_PANEL_HELD; ++i) let_go(p, i);
    if (p->position[FADER_PITCH] != 64) set_cc(p, CC_PITCH, 64);
    p->position[FADER_PITCH] = 64;
    set_cc(p, CC_SUSTAIN, 0);
    p->play_held = p->page_held = p->octave_buttons = 0;
}

static unsigned within_reach(unsigned previous, unsigned value, unsigned target)
{
    int gap = (int)value - (int)target, gap_before = (int)previous - (int)target;
    return (gap > -2 && gap < 2) || (gap < 0) != (gap_before < 0);
}

static void change_here(struct smk37_panel *p, struct smk37_panel_shared *shared, unsigned value)
{
    shared->value = (uint8_t)value;
    shared->changed_at = p->now;
    shared->waits_for_echo = 1;
}

static unsigned adopt(struct smk37_panel *p, struct smk37_panel_shared *shared, unsigned reported)
{
    shared->reported = (uint8_t)reported;
    if (shared->waits_for_echo && p->now - shared->changed_at < ECHO_MS) return 0;
    shared->waits_for_echo = 0;
    if (shared->value == reported) return 0;
    shared->value = (uint8_t)reported;
    return 1;
}

static unsigned fader_loop(const struct smk37_panel *p, unsigned fader) { return p->bank * SMK37_PANEL_FADERS + fader; }

static struct smk37_panel_shared *fader_target(struct smk37_panel *p, unsigned fader)
{
    if (fader == FADER_MODULATION) return &p->modulation;
    if (p->bank != SOUND_BANK) return &p->levels[fader_loop(p, fader)];
    return fader ? NULL : &p->slope;
}

static void fader_moved(struct smk37_panel *p, unsigned fader, unsigned value)
{
    unsigned bit = 1U << fader, previous = p->positions_known & bit ? p->position[fader] : value;
    struct smk37_panel_shared *target = fader_target(p, fader);
    p->position[fader] = (uint8_t)value;
    p->positions_known |= bit;
    if (!target || target->value == UNKNOWN) return;
    if (!(p->engaged & bit) && within_reach(previous, value, target->value)) p->engaged |= bit;
    if (!(p->engaged & bit) || value == target->value) return;
    change_here(p, target, value);
    if (fader == FADER_MODULATION) set_cc(p, CC_MODULATION, value);
    else if (p->bank == SOUND_BANK) set_cc(p, CC_SLOPE, value);
    else p->host.level(p->host.context, fader_loop(p, fader), value);
}

static void let_go_of_moved_targets(struct smk37_panel *p)
{
    for (unsigned i = 0; i <= FADER_MODULATION; ++i) {
        const struct smk37_panel_shared *target = i == FADER_PITCH ? NULL : fader_target(p, i);
        unsigned position = p->position[i];
        if (!target || position > target->value + 1U || position + 1U < target->value) p->engaged &= (uint8_t)~(1U << i);
    }
}

static void turn_dial(struct smk37_panel *p, unsigned dial, int steps)
{
    struct smk37_panel_shared *shared = &p->dials[dial];
    if (shared->value == UNKNOWN) return;
    int size = steps < 0 ? -steps : steps, value = shared->value + steps * (size > 3 ? 3 : size > 1 ? 2 : 1);
    value = value < 0 ? 0 : value > 127 ? 127 : value;
    if (value == shared->value) return;
    change_here(p, shared, (unsigned)value);
    set_cc(p, dial_controls[dial], (unsigned)value);
}

static unsigned page_of(unsigned button)
{
    switch (button) {
    case BUTTON_LEFT: return PAGE_LOOPS;
    case BUTTON_RIGHT: return PAGE_DRUMS;
    case BUTTON_NOTE_REPEAT: return PAGE_PERFORM;
    case BUTTON_PATCH: return PAGE_ARRANGE;
    case BUTTON_GLOBE: return PAGE_SETUP;
    default: return PAGES;
    }
}

static unsigned note_of(unsigned button)
{
    switch (button) {
    case BUTTON_SHIFT: return NOTE_SHIFT;
    case BUTTON_ARP: return NOTE_PLAY_MODE;
    case BUTTON_SCALE: return NOTE_LIVE;
    case BUTTON_CHORD: return NOTE_LOFI;
    case BUTTON_PARA: return NOTE_GUITAR;
    case BUTTON_FX: return NOTE_DUB;
    case BUTTON_SEQ: return NOTE_PARAMETERS;
    case BUTTON_REC: return NOTE_SAVE;
    default: return NOTE_NONE;
    }
}

static unsigned at_button(unsigned button) { return KEYS + SMK37_PANEL_PADS + button; }
static unsigned shift_held(const struct smk37_panel *p) { return p->held[at_button(BUTTON_SHIFT)].note != NOTHING_HELD; }

static void press_pad(struct smk37_panel *p, unsigned pad, unsigned velocity)
{
    unsigned at = KEYS + pad;
    p->page_used = 1;
    if (p->page == PAGE_LOOPS) hold(p, at, CONTROLS_CHANNEL, loop_note(pad), 127);
    else if (p->page == PAGE_DRUMS) hold(p, at, KEYBED_CHANNEL, FIRST_DRUM + pad, velocity);
    else hold(p, at, CONTROLS_CHANNEL, assignments[p->page - PAGE_PERFORM][pad].note, 127);
}

static void press_octave(struct smk37_panel *p, unsigned button)
{
    p->octave_buttons |= (uint8_t)(1U << (button - BUTTON_OCTAVE_DOWN));
    int octave = p->octave_buttons == 3 ? 0 : p->octave + (button == BUTTON_OCTAVE_UP ? 1 : -1);
    if (octave >= OCTAVES_DOWN && octave <= OCTAVES_UP) p->octave = (int8_t)octave;
}

static void press_play(struct smk37_panel *p)
{
    if (shift_held(p)) {
        tap_note(p, NOTE_CLEAR_ALL);
        return;
    }
    tap_note(p, NOTE_STOP_ALL);
    p->play_held = 1;
    p->cleared = 0;
    p->play_since = p->now;
}

static void press_button(struct smk37_panel *p, unsigned button)
{
    unsigned page = page_of(button);
    if (page < PAGES) {
        p->page_before = p->page;
        p->page = (uint8_t)page;
        p->page_button = (uint8_t)button;
        p->page_held = 1;
        p->page_used = 0;
        p->page_since = p->now;
    } else if (button == BUTTON_FADER_BANK) {
        p->bank = (uint8_t)((p->bank + (shift_held(p) ? FADER_BANKS - 1 : 1)) % FADER_BANKS);
        p->engaged &= 1U << FADER_MODULATION;
    } else if (button == BUTTON_OCTAVE_DOWN || button == BUTTON_OCTAVE_UP) press_octave(p, button);
    else if (button == BUTTON_PLAY) press_play(p);
    else hold(p, at_button(button), CONTROLS_CHANNEL, note_of(button), 127);
}

static void release_button(struct smk37_panel *p, unsigned button)
{
    if (button == BUTTON_PLAY) p->play_held = 0;
    if (button == BUTTON_OCTAVE_DOWN || button == BUTTON_OCTAVE_UP) p->octave_buttons &= (uint8_t)~(1U << (button - BUTTON_OCTAVE_DOWN));
    if (p->page_held && p->page_button == button) {
        p->page_held = 0;
        if (p->page_used || p->now - p->page_since >= VISIT_MS) p->page = p->page_before;
    }
    let_go(p, at_button(button));
}

static void input(struct smk37_panel *p, unsigned kind, unsigned id, unsigned value)
{
    if (kind == KIND_KEY && id < KEYS) {
        int note = FIRST_KEY + (int)id + 12 * p->octave;
        if (value) hold(p, id, KEYBED_CHANNEL, note >= 0 ? (unsigned)note : NOTE_NONE, value);
        else let_go(p, id);
    } else if (kind == KIND_PAD && id < SMK37_PANEL_PADS) {
        if (value) press_pad(p, id, value);
        else let_go(p, KEYS + id);
    } else if (kind == KIND_BUTTON && id < BUTTONS) {
        if (value) press_button(p, id);
        else release_button(p, id);
    } else if (kind == KIND_ENCODER && id < SMK37_PANEL_DIALS) turn_dial(p, id, (int)value - ENCODER_CENTRE);
    else if (kind == KIND_PEDAL) set_cc(p, CC_SUSTAIN, value ? 127 : 0);
    else if (kind == KIND_FADER && id == FADER_PITCH) {
        if (value != p->position[FADER_PITCH]) set_cc(p, CC_PITCH, value);
        p->position[FADER_PITCH] = (uint8_t)value;
    } else if (kind == KIND_FADER && id <= FADER_MODULATION) fader_moved(p, id, value);
}

static void disconnect(struct smk37_panel *p)
{
    if (!p->connected) return;
    release_everything(p);
    p->host.start(p->host.context, 0);
    p->connected = p->active = 0;
}

static void send_everything(struct smk37_panel *p)
{
    memset(p->slots_sent, 255, sizeof p->slots_sent);
    p->resend = 1;
}

static void hello(struct smk37_panel *p, unsigned port, const uint8_t *payload)
{
    if ((payload[1] | (unsigned)payload[2] << 7) != p->session) return;
    if (!p->connected) {
        p->connected = 1;
        p->sequence = 0;
        p->positions_known = p->engaged = 0;
        p->position[FADER_PITCH] = 64;
        send_everything(p);
    }
    p->port = (uint8_t)port;
    p->model = payload[0];
    p->active = payload[3];
}

int smk37_panel_receive(struct smk37_panel *p, uint32_t now, unsigned port, const uint8_t *m, size_t bytes)
{
    if (!m || bytes < 7 || memcmp(m, header, sizeof header) || m[bytes - 1] != 0xf7) return 0;
    p->now = now;
    unsigned type = m[5], count = (unsigned)bytes - 7U;
    const uint8_t *payload = m + 6;
    if (type == HELLO && count >= 4) hello(p, port, payload);
    if (!p->connected) return 1;
    p->heard = p->now;
    p->port = (uint8_t)port;
    if (type == MODE && count >= 2) {
        if (p->active != payload[0]) p->engaged = p->positions_known = 0;
        p->active = payload[0];
        p->visiting = payload[1];
    } else if (type == REFRESH) send_everything(p);
    else if (type == START && count >= 1) p->host.start(p->host.context, payload[0]);
    else if ((type == INPUT && count >= 4) || (type == RELEASE && count >= 1)) {
        if (payload[0] != p->sequence || type == RELEASE) release_everything(p);
        p->sequence = (payload[0] + 1U) & 127U;
        if (type == INPUT) input(p, payload[1], payload[2], payload[3]);
    }
    return 1;
}

static void adopt_state(struct smk37_panel *p, const struct smk37_panel_state *state)
{
    unsigned moved = 0;
    if (state->dial_page != p->dial_page)
        for (unsigned i = 0; i < SMK37_PANEL_DIALS; ++i) p->dials[i].waits_for_echo = 0;
    p->dial_page = state->dial_page;
    for (unsigned i = 0; i < SMK37_PANEL_DIALS; ++i) (void)adopt(p, &p->dials[i], state->dials[i]);
    for (unsigned i = 0; i < SMK37_PANEL_LOOPS; ++i) moved |= adopt(p, &p->levels[i], state->levels[i]);
    moved |= adopt(p, &p->slope, state->slope);
    moved |= adopt(p, &p->modulation, state->modulation);
    if (moved) let_go_of_moved_targets(p);
    p->state = *state;
}

static unsigned pad_note(const struct smk37_panel *p, unsigned pad)
{
    if (p->page == PAGE_LOOPS) return loop_note(pad);
    return p->page == PAGE_DRUMS ? NOTE_NONE : assignments[p->page - PAGE_PERFORM][pad].note;
}

static unsigned light_of(const struct smk37_panel *p, unsigned note) { return note < 128 ? p->state.lights[note] : 0; }
static unsigned light_blinks(unsigned light) { return light == 2 || light == 4 || light == 6; }

static void build_leds(struct smk37_panel *p)
{
    static const uint8_t resting[PAGES][3] = {{0, 2, 8}, {8, 0, 8}, {0, 6, 6}, {6, 3, 0}, {4, 4, 4}};
    static const uint8_t bright[4][3] = {{0, 48, 0}, {56, 0, 0}, {48, 32, 0}, {32, 32, 32}};
    static const uint8_t struck[3] = {48, 0, 48};
    memset(&p->leds, 0, sizeof p->leds);
    for (unsigned pad = 0; pad < SMK37_PANEL_PADS; ++pad) {
        unsigned note = pad_note(p, pad), light = light_of(p, note);
        if (note == NOTE_NONE && p->page != PAGE_DRUMS) continue;
        const uint8_t *color = light ? bright[light > 6 ? 3 : (light - 1U) / 2U] : resting[p->page];
        if (p->page == PAGE_DRUMS && p->held[KEYS + pad].note != NOTHING_HELD) color = struck;
        memcpy(p->leds.pads[pad], color, 3);
        if (light_blinks(light)) p->leds.pads[pad][0] |= BLINK;
    }
    uint32_t lamps = 1U << BUTTON_SWITCH;
    for (unsigned button = 0; button < BUTTONS; ++button) {
        unsigned light = light_of(p, note_of(button));
        if (page_of(button) == p->page || light) lamps |= 1U << button;
        if (light_blinks(light)) p->leds.blinking |= 1U << button;
    }
    if (shift_held(p)) lamps |= 1U << BUTTON_SHIFT;
    if (p->bank) lamps |= 1U << BUTTON_FADER_BANK;
    if (p->octave < 0) lamps |= 1U << BUTTON_OCTAVE_DOWN;
    if (p->octave > 0) lamps |= 1U << BUTTON_OCTAVE_UP;
    if (p->state.flags & (SMK37_PANEL_LOOPS_EXIST | SMK37_PANEL_PATTERN_PLAYS) && !(p->state.beat & 1U))
        lamps |= 1U << BUTTON_PLAY | 1U << LAMP_PLAY_TWIN;
    p->leds.lamps = lamps;
}

static void box(struct smk37_panel *p, unsigned x, unsigned y, unsigned w, unsigned h, unsigned paper)
{
    if (p->next_slot >= SMK37_PANEL_SLOTS) return;
    struct smk37_panel_slot *slot = &p->slots[p->next_slot++];
    memset(slot, 0, sizeof *slot);
    slot->x = (uint8_t)(x / 2);
    slot->y = (uint8_t)(y / 2);
    slot->w = (uint8_t)(w / 2);
    slot->h = (uint8_t)(h / 2);
    slot->paper = (uint8_t)paper;
}

static void words(struct smk37_panel *p, const char *text, unsigned scale, unsigned ink)
{
    struct smk37_panel_slot *slot = &p->slots[p->next_slot - 1U];
    slot->scale = (uint8_t)scale;
    slot->ink = (uint8_t)ink;
    strncpy(slot->text, text, SMK37_PANEL_SLOT_TEXT);
}

static char *write_number(char *to, unsigned value)
{
    char digits[6];
    unsigned count = 0;
    do digits[count++] = (char)('0' + value % 10U); while (value /= 10U);
    while (count) *to++ = digits[--count];
    *to = 0;
    return to;
}

static unsigned light_ink(unsigned light) { return light <= 2 ? GREEN : light <= 4 ? RED : light <= 6 ? AMBER : WHITE; }

static unsigned switch_is_scale(const struct smk37_panel *p) { return p->model & 2U; }

static void draw_head(struct smk37_panel *p)
{
    box(p, 0, 0, 90, 26, ORANGE);
    words(p, "MC-420", 2, BLACK);
    box(p, 90, 0, 60, 26, ORANGE);
    words(p, page_names[p->page], 1, BLACK);
    box(p, 150, 0, 90, 26, ORANGE);
    words(p, p->visiting ? switch_is_scale(p) ? "RELEASE SCALE" : "RELEASE BT: OUT" : shift_held(p) ? "SHIFT" : "", 1, BLACK);
}

static void draw_time(struct smk37_panel *p)
{
    char text[12], *end = write_number(text, p->state.bpm10 / 10U);
    *end++ = '.';
    write_number(end, p->state.bpm10 % 10U);
    box(p, 2, 30, 74, 18, BLACK);
    words(p, p->state.bpm10 ? text : "", 2 | LEFT, WHITE);
    unsigned beats = p->state.beats ? p->state.beats : 1, width = 156 / beats & ~1U, beat = p->state.beat % beats;
    box(p, 80, 34, 156, 10, GREY);
    box(p, 80 + beat * width, 34, width < 4 ? 4 : width, 10, ORANGE);
}

static void draw_loops(struct smk37_panel *p)
{
    for (unsigned i = 0; i < SMK37_PANEL_LOOPS; ++i) {
        unsigned light = light_of(p, loop_note(i));
        box(p, 2 + 10 * i + i / 4 * 10, 52, 8, 8, light ? light_ink(light) : GREY);
    }
}

static void draw_pads(struct smk37_panel *p)
{
    for (unsigned pad = 0; pad < SMK37_PANEL_PADS; ++pad) {
        char label[5] = {0};
        unsigned light = light_of(p, pad_note(p, pad));
        if (p->page >= PAGE_PERFORM) memcpy(label, assignments[p->page - PAGE_PERFORM][pad].label, sizeof label);
        else {
            label[0] = p->page == PAGE_LOOPS ? 'L' : 'D';
            write_number(label + 1, pad + 1U);
        }
        unsigned struck = p->page == PAGE_DRUMS && p->held[KEYS + pad].note != NOTHING_HELD;
        box(p, 2 + 30 * (pad & 7U), pad < 8 ? 64 : 92, 28, 26, struck ? ORANGE : light ? light_ink(light) : label[0] ? SLATE : BLACK);
        words(p, label, 1, light || struck ? BLACK : SILVER);
    }
}

static void draw_dials(struct smk37_panel *p)
{
    for (unsigned i = 0; i < SMK37_PANEL_DIALS; ++i) {
        unsigned x = 2 + 60 * (i & 3U), y = i < 4 ? 122 : 152, value = p->dials[i].value;
        char number[6] = "", plain[3] = {'K', (char)('1' + i), 0}, name[10] = {0};
        memcpy(name, p->state.dial_names[i], 9);
        if (value < 128) write_number(number, value);
        box(p, x, y, 56, 8, BLACK);
        words(p, name[0] ? name : plain, 1 | LEFT, SILVER);
        box(p, x, y + 8, 56, 16, BLACK);
        words(p, number, 2 | LEFT, WHITE);
        box(p, x, y + 24, 54, 2, GREY);
        box(p, x, y + 24, value < 128 ? (value * 54U + 63U) / 127U & ~1U : 0, 2, ORANGE);
    }
}

static void draw_faders(struct smk37_panel *p)
{
    char name[12] = "SLOPE", *end = name;
    if (p->bank != SOUND_BANK) {
        *end++ = 'L';
        end = write_number(end, fader_loop(p, 0) + 1U);
        *end++ = '-';
        write_number(end, fader_loop(p, 3) + 1U);
    }
    box(p, 2, 188, 40, 10, BLACK);
    words(p, name, 1 | LEFT, SILVER);
    for (unsigned i = 0; i < SMK37_PANEL_FADERS; ++i) {
        const struct smk37_panel_shared *target = fader_target(p, i);
        unsigned x = 44 + 50 * i, value = target ? target->value : UNKNOWN, known = value < 128, bit = 1U << i;
        unsigned engaged = p->engaged & bit, seen = p->positions_known & bit, position = p->position[i];
        box(p, x, 188, known ? 44 : 0, 10, GREY);
        box(p, x, 188, known ? (value * 44U + 63U) / 127U & ~1U : 0, 10, engaged ? ORANGE : SILVER);
        box(p, x + position * 42U / 127U, 186, known && seen && !engaged ? 2 : 0, 14, AMBER);
        box(p, x, 202, 44, 8, BLACK);
        words(p, !known || !seen || engaged ? "" : position < value ? "UP" : "DOWN", 1, AMBER);
    }
}

static void draw_line(struct smk37_panel *p)
{
    const char *line = p->play_held && !p->cleared ? "HOLD PLAY TO CLEAR ALL" : p->line[0] ? p->line
        : p->state.line[0] ? p->state.line : switch_is_scale(p) ? "SCALE: BACK TO THE SYNTH" : "BT: BACK TO THE KEYBOARD";
    char part[SMK37_PANEL_SLOT_TEXT + 1] = {0};
    unsigned length = (unsigned)strlen(line), first = length < 20 ? length : 20;
    memcpy(part, line, first);
    box(p, 2, 224, 120, 16, BLACK);
    words(p, part, 1 | LEFT, WHITE);
    box(p, 122, 224, 118, 16, BLACK);
    words(p, line + first, 1 | LEFT, WHITE);
}

static unsigned send_leds(struct smk37_panel *p)
{
    unsigned bytes = 0;
    if (p->resend || memcmp(p->leds.pads, p->leds_sent.pads, sizeof p->leds.pads)) {
        uint8_t payload[1 + 3 * SMK37_PANEL_PADS];
        unsigned first = 0, last = SMK37_PANEL_PADS - 1;
        while (!p->resend && !memcmp(p->leds.pads[first], p->leds_sent.pads[first], 3)) ++first;
        while (!p->resend && !memcmp(p->leds.pads[last], p->leds_sent.pads[last], 3)) --last;
        payload[0] = (uint8_t)first;
        memcpy(payload + 1, p->leds.pads[first], 3 * (last - first + 1));
        put(p, p->port, PADS, payload, 1 + 3 * (last - first + 1));
        bytes += 8 + 3 * (last - first + 1);
    }
    if (p->resend || p->leds.lamps != p->leds_sent.lamps || p->leds.blinking != p->leds_sent.blinking) {
        uint8_t payload[6];
        for (unsigned i = 0; i < 3; ++i) {
            payload[i] = p->leds.lamps >> 7 * i & 127U;
            payload[3 + i] = p->leds.blinking >> 7 * i & 127U;
        }
        put(p, p->port, LAMPS, payload, sizeof payload);
        bytes += 13;
    }
    p->leds_sent = p->leds;
    p->resend = 0;
    return bytes;
}

static unsigned send_slots(struct smk37_panel *p, unsigned bytes, unsigned room)
{
    for (unsigned i = 0; i < p->next_slot; ++i) {
        if (!memcmp(&p->slots[i], &p->slots_sent[i], sizeof p->slots[i])) continue;
        if (bytes >= room) return 1;
        uint8_t payload[8 + SMK37_PANEL_SLOT_TEXT] = {(uint8_t)i};
        unsigned length = (unsigned)strlen(p->slots[i].text);
        memcpy(payload + 1, &p->slots[i], 7);
        memcpy(payload + 8, p->slots[i].text, length);
        put(p, p->port, SLOT, payload, 8 + length);
        bytes += 15 + length;
        p->slots_sent[i] = p->slots[i];
    }
    return 0;
}

static void wake_at(const struct smk37_panel *p, uint32_t *wait, uint32_t deadline)
{
    int32_t left = (int32_t)(deadline - p->now);
    if (left < 0) left = 0;
    if ((uint32_t)left < *wait) *wait = (uint32_t)left;
}

static void wake_for_echo(const struct smk37_panel *p, uint32_t *wait, const struct smk37_panel_shared *shared, unsigned count)
{
    for (unsigned i = 0; i < count; ++i)
        if (shared[i].waits_for_echo && shared[i].value != shared[i].reported) wake_at(p, wait, shared[i].changed_at + ECHO_MS);
}

static uint32_t announce_interval(const struct smk37_panel *p)
{ return p->connected && p->play_held && !p->cleared ? HOLD_ANNOUNCE_MS : ANNOUNCE_MS; }

static uint32_t time_to_next(const struct smk37_panel *p)
{
    uint32_t wait = ANNOUNCE_MS;
    wake_at(p, &wait, p->announced + announce_interval(p));
    wake_for_echo(p, &wait, p->levels, SMK37_PANEL_LOOPS);
    wake_for_echo(p, &wait, p->dials, SMK37_PANEL_DIALS);
    wake_for_echo(p, &wait, &p->slope, 1);
    wake_for_echo(p, &wait, &p->modulation, 1);
    if (!p->connected) return wait;
    wake_at(p, &wait, p->heard + TIMEOUT_MS);
    if (p->play_held && !p->cleared && p->now - p->play_since < CLEAR_HOLD_MS) wake_at(p, &wait, p->play_since + CLEAR_HOLD_MS);
    if (p->line[0]) wake_at(p, &wait, p->line_until);
    return wait;
}

static void announce(struct smk37_panel *p)
{
    const uint8_t payload[5] = {0, p->session & 127U, p->session >> 7, p->states, p->state.sends_clock != 0};
    p->announced = p->now;
    put(p, SMK37_PANEL_EVERY_PORT, ANNOUNCE, payload, sizeof payload);
}

void smk37_panel_init(struct smk37_panel *p, const struct smk37_panel_host *host, unsigned session)
{
    memset(p, 0, sizeof *p);
    memset(p->held, NOTHING_HELD, sizeof p->held);
    p->host = *host;
    p->session = session & 0x3fffU;
    p->position[FADER_PITCH] = 64;
    p->announced = 0U - ANNOUNCE_MS;
}

uint32_t smk37_panel_poll(struct smk37_panel *p, uint32_t now, const struct smk37_panel_state *state, unsigned room)
{
    p->now = now;
    adopt_state(p, state);
    if (p->connected && now - p->heard >= TIMEOUT_MS) disconnect(p);
    if (now - p->announced >= announce_interval(p)) announce(p);
    if (!p->connected) return time_to_next(p);
    if (p->play_held && !p->cleared && now - p->play_since >= CLEAR_HOLD_MS && p->heard - p->play_since >= HOLD_PROOF_MS) {
        p->cleared = 1;
        tap_note(p, NOTE_CLEAR_ALL);
        strcpy(p->line, "CLEARED - SHIFT+PLAY UNDOES");
        p->line_until = now + LINE_MS;
    }
    if (p->line[0] && (int32_t)(now - p->line_until) >= 0) p->line[0] = 0;
    p->next_slot = 0;
    draw_head(p);
    draw_time(p);
    draw_loops(p);
    draw_pads(p);
    draw_dials(p);
    draw_faders(p);
    draw_line(p);
    build_leds(p);
    return room && send_slots(p, send_leds(p), room) ? 0 : time_to_next(p);
}

void smk37_panel_close(struct smk37_panel *p)
{
    put(p, SMK37_PANEL_EVERY_PORT, BYE, NULL, 0);
    disconnect(p);
}
