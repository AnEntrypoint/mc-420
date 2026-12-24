#include "controller_labels.h"
#include "deliberate_clear.h"
#include "own_sequencer_guard.h"
#include "keyboard_clock.h"
#include "keyboard_map.h"
#include "input_edges.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace aloop;

static int g_failed = 0;
static int g_checked = 0;

#include <cmath>

static void expect(bool ok, const char* what, int a = 0, int b = 0, const char* ctx = "") {
    g_checked++;
    if (!ok) { g_failed++; std::printf("FAIL %s %s (%d, %d)\n", ctx, what, a, b); }
}

static const ControllerProfile& byName(const char* name) {
    for (const ControllerProfile& p : kProfiles) if (!std::strcmp(p.name, name)) return p;
    std::printf("FAIL no profile named %s\n", name);
    std::exit(1);
}

static int mapOne(ControllerSurface& s, MidiMsg in, MidiMsg& out) {
    MidiMsg o[ControllerSurface::kMaxOut];
    const int n = s.map(in, o);
    if (n > 0) out = o[0];
    return n;
}

static bool apcHandled(const MidiMsg& m) {
    if (m.type == kControlChange && m.d1 == kSustainCc) return true;
    if (m.channel == kApcKeybedChannel) return isNoteType(m.type);
    if (m.channel != kApcPadChannel) return false;
    if (m.type == kControlChange) {
        if (m.d1 >= kApcDialTurnFirstCc && m.d1 < kApcDialTurnFirstCc + kFxKnobCount) return true;
        if (m.d1 >= kApcStationDialTurnFirstCc && m.d1 < kApcStationDialTurnFirstCc + kFxKnobCount) return true;
        if (m.d1 >= kApcPlayedDialTurnFirstCc && m.d1 < kApcPlayedDialTurnFirstCc + kPlayedDials) return true;
        if (m.d1 == kApcModWheelCc || m.d1 == kApcAbsolutePitchCc || m.d1 == kApcLpSlopeCc || m.d1 == kApcSynthModulationCc || m.d1 == kApcTouchedLoopVolumeCc || m.d1 == kApcAllLoopsVolumeCc) return true;
        for (int k = 0; k < kFxKnobCount; k++) if (kFxKnobCcNumbers[k] == m.d1) return true;
        return false;
    }
    if (!isNoteType(m.type)) return false;
    const int d = m.d1;
    if (d < kApcRows * kApcCols) return true;
    const int buttons[] = { kApcBtnShift, kApcLiveLedNote, kApcBtnDubFx, kApcBtnBuild, kApcBtnCloud, kApcBtnSampleRec, kApcBtnDrumRec,
                            kApcBtnStopAllNote, kApcBtnClearAllNote, kApcBtnRec, kApcBtnHalfSpeed, kApcBtnDoubleSpeed, 82, 83, 84, 85, 86,
                            kApcReceiverTransportNote, kApcTapTempoNote, kApcKeyboardPatternNote };
    for (int b : buttons) if (b == d) return true;
    return false;
}

static void parser() {
    MidiParser p;
    MidiMsg m{};
    const uint8_t stream[] = { 0x90, 60, 100, 62, 0, 0xF8, 0xB0, 7, 0xF8, 99, 0xF0, 1, 2, 3, 0xF7, 0xC1, 5, 0xD2, 40, 0xE0, 0, 64 };
    std::vector<MidiMsg> got;
    for (uint8_t b : stream) if (p.feed(b, m)) got.push_back(m);
    expect(got.size() == 6, "parser yields six messages", (int)got.size());
    if (got.size() == 6) {
        expect(got[0].type == kNoteOn && got[0].d1 == 60 && got[0].d2 == 100, "note on");
        expect(got[1].type == kNoteOn && got[1].d1 == 62 && got[1].d2 == 0, "running status");
        expect(got[2].type == kControlChange && got[2].d1 == 7 && got[2].d2 == 99, "realtime byte inside a message is skipped");
        expect(got[3].type == kProgramChange && got[3].channel == 1 && got[3].d1 == 5, "program change is two bytes");
        expect(got[4].type == kChannelPressure && got[4].channel == 2 && got[4].d1 == 40, "channel pressure is two bytes");
        expect(got[5].type == kPitchBend && got[5].d2 == 64, "pitch bend after sysex");
    }
    MidiParser q;
    const uint8_t sysexData[] = { 0xF0, 0x10, 0x20, 0x30, 0xF7 };
    int n = 0;
    for (uint8_t b : sysexData) if (q.feed(b, m)) n++;
    expect(n == 0, "sysex payload is not parsed as messages", n);
}

static void apcPassthrough() {
    const ControllerProfile& apc = byName("APC Key 25");
    ControllerSurface s(apc);
    for (int type : { 0x80, 0x90, 0xB0, 0xE0 }) for (int ch : { 0, 1 }) for (int d1 = 0; d1 < 128; d1 += 7) {
        MidiMsg in = { (uint8_t)type, (uint8_t)ch, (uint8_t)d1, 64 }, out{};
        expect(mapOne(s, in, out) == 1 && std::memcmp(&in, &out, sizeof in) == 0, "APC Key 25 passes every message unchanged", type, d1);
    }
    ControllerSurface g(genericProfile());
    MidiMsg in = { kNoteOn, 0, 5, 9 }, out{};
    expect(mapOne(g, in, out) == 1 && std::memcmp(&in, &out, sizeof in) == 0, "unrecognised device passes through");

    uint8_t shadow[128] = {};
    bool valid[128] = {};
    shadow[3] = kLedRedBlink; valid[3] = true;
    shadow[64] = 127; valid[64] = true;
    std::vector<std::vector<uint8_t>> sent;
    s.flush(shadow, valid, 0, [&](const uint8_t* b, size_t n) { sent.emplace_back(b, b + n); return true; });
    expect(sent.size() == 2, "APC raw LED output sends only written notes", (int)sent.size());
    expect(sent.size() == 2 && sent[0] == std::vector<uint8_t>{ 0x90, 3, kLedRedBlink } && sent[1] == std::vector<uint8_t>{ 0x90, 64, 127 }, "APC raw LED bytes are the APC bytes");
    sent.clear();
    s.flush(shadow, valid, 999, [&](const uint8_t* b, size_t n) { sent.emplace_back(b, b + n); return true; });
    expect(sent.empty(), "APC raw LED output coalesces", (int)sent.size());
}

static void mpkMiniMk3() {
    const ControllerProfile& mpk = byName("MPK Mini mk3");
    ControllerSurface s(mpk);
    for (int note = 0; note < 128; note++) {
        MidiMsg out{};
        expect(mapOne(s, { kNoteOn, kMpkKeysChannel, (uint8_t)note, 100 }, out) == 1 && out.channel == kApcKeybedChannel && out.d1 == note && out.d2 == 100, "MPK key", note);
        expect(mapOne(s, { kNoteOff, kMpkKeysChannel, (uint8_t)note, 0 }, out) == 1 && out.type == kNoteOff && out.d1 == note, "MPK key off", note);
    }
    for (int pad = 0; pad < 16; pad++) {
        MidiMsg out{};
        expect(mapOne(s, { kNoteOn, kMpkPadsChannel, mpkPadNote(pad), 90 }, out) == 1 && out.type == kNoteOn && out.channel == kApcPadChannel && out.d1 == mpkPadApcNote(pad), "MPK pad", pad);
        expect(mapOne(s, { kNoteOn, kMpkPadsChannel, mpkPadNote(pad), 0 }, out) == 1 && out.type == kNoteOff && out.d1 == mpkPadApcNote(pad), "MPK pad velocity 0 is a release", pad);
    }
    for (int pad = 0; pad < 8; pad++) {
        const uint8_t n = mpkPadApcNote(pad);
        expect(gridLooperIndex(n / kApcCols, n % kApcCols) == pad, "MPK bank A reaches looper", pad);
    }
    for (int k = 0; k < kFxKnobCount; k++) {
        MidiMsg out{};
        expect(mapOne(s, { kControlChange, 5, (uint8_t)(kMpkKnobFirstCc + k), 77 }, out) == 1 && out.d1 == kFxKnobCcNumbers[k] && out.d2 == 77 && out.channel == kApcPadChannel, "MPK knob", k);
    }
    MidiMsg out{};
    expect(mapOne(s, { kPitchBend, 0, 0, 90 }, out) == 1 && out.type == kControlChange && out.d1 == kApcAbsolutePitchCc && out.d2 == 90, "MPK joystick X");
    expect(mapOne(s, { kControlChange, 0, 20, 1 }, out) == 0, "MPK unmapped CC dropped");
    expect(mapOne(s, { kNoteOn, 3, mpkPadNote(0), 100 }, out) == 0, "MPK pad on the wrong channel dropped");
}

static void registry() {
    const ControllerProfile* f[kMaxProfilesPerCard] = {};
    expect(profilesForIdentity("09e8:0027", "", f, kMaxProfilesPerCard) == 1 && !std::strcmp(f[0]->name, "APC Key 25"), "APC Key 25 id");
    expect(profilesForIdentity("09e8:1049", "", f, kMaxProfilesPerCard) == 1 && !std::strcmp(f[0]->name, "MPK Mini mk3"), "MPK Mini mk3 AT32 id");
    expect(profilesForIdentity("09e8:004e", "", f, kMaxProfilesPerCard) == 2, "APC Key 25 mk2 opens both ports");
    expect(profilesForIdentity("1235:0102", "", f, kMaxProfilesPerCard) == 2, "Launchkey Mini MK3 opens both ports");
    expect(profilesForIdentity("0763:410b", "AIR 192 6", f, kMaxProfilesPerCard) == 0, "an audio interface is not a controller");
    expect(profilesForIdentity("dead:beef", "USB-Audio - Launchpad X Focusrite - Novation Launchpad X at usb", f, kMaxProfilesPerCard) == 1 && !std::strcmp(f[0]->name, "Launchpad X"), "name fallback prefers the longest match");
    expect(profilesForIdentity("", "USB-Audio - APC Key 25 mk2", f, kMaxProfilesPerCard) == 2 && !std::strncmp(f[0]->name, "APC Key 25 mk2", 14), "name fallback picks the mk2 over the mk1");
    expect(profilesForIdentity("", "USB-Audio - Launchpad Mini MK3", f, kMaxProfilesPerCard) == 1 && !std::strcmp(f[0]->name, "Launchpad Mini MK3"), "name fallback Launchpad Mini MK3");
    expect(profilesForIdentity("1235:0145", "", f, kMaxProfilesPerCard) == 2 && !std::strcmp(f[0]->name, "Launchkey MK4 DAW"), "Launchkey 49 MK4");
    expect(profilesForIdentity("1235:0140", "", f, kMaxProfilesPerCard) == 2 && !std::strcmp(f[0]->name, "Launchkey MK3 DAW"), "Launchkey 88 MK3");
    expect(profilesForIdentity("", "USB-Audio - Launchkey Mini MK3", f, kMaxProfilesPerCard) == 2 && !std::strcmp(f[0]->name, "Launchkey Mini MK3 DAW"), "Mini MK3 by name beats the older Mini");
    expect(profilesForIdentity("1235:014b", "", f, kMaxProfilesPerCard) == 1 && !std::strcmp(f[0]->name, "Launch Control XL 3 DAW"), "LCXL3 with device id 4");
    expect(profilesForIdentity("0763:0039", "", f, kMaxProfilesPerCard) == 2 && f[0]->subdevice == 2, "Oxygen Pro 49 opens its DAW port");
    expect(profilesForIdentity("09e8:0043", "", f, kMaxProfilesPerCard) == 1 && !std::strcmp(f[0]->name, "Fire"), "Akai Fire");
    expect(profilesForIdentity("", "USB-Audio - MPK mini Plus", f, kMaxProfilesPerCard) == 1 && !std::strcmp(f[0]->name, "MPK mini Plus / IV"), "MPK mini Plus by name");
    expect(profilesForIdentity("", "USB-Audio - Scarlett 2i2 USB", f, kMaxProfilesPerCard) == 0, "Scarlett is not a controller");
    for (size_t a = 0; a < kProfileCount; a++) for (size_t b = a + 1; b < kProfileCount; b++) {
        const ControllerProfile& pa = kProfiles[a];
        const ControllerProfile& pb = kProfiles[b];
        const char* id = pa.usbIds;
        while (*id) {
            while (*id == ' ') id++;
            char one[16] = {0};
            size_t n = 0;
            while (id[n] && id[n] != ' ' && n < 15) { one[n] = id[n]; n++; }
            id += n;
            if (!n) break;
            if (usbIdListed(pb.usbIds, one)) expect(pa.subdevice != pb.subdevice, "two profiles share a USB id only on different ports", (int)a, (int)b, pa.name);
        }
    }
}

static MidiMsg pressOf(const ProfileRow& row) {
    return { isNoteType(row.inType) ? kNoteOn : row.inType, (uint8_t)(row.inChannel < 0 ? 0 : row.inChannel), row.inFirst, 127 };
}

static MidiMsg releaseOf(const ProfileRow& row) {
    MidiMsg m = pressOf(row);
    m.d2 = 0;
    return m;
}

static bool goToPage(ControllerSurface& t, const ControllerProfile& p, int page) {
    MidiMsg o[2];
    for (int step = 0; step < (int)(2 * kMaxProfileRows) && t.page() != page; step++) {
        for (size_t q = 0; q < p.rowCount; q++) if (p.rows[q].xform == Xform::PageFader)
            t.map({ kControlChange, (uint8_t)p.rows[q].inChannel, p.rows[q].inFirst, (uint8_t)(pageFaderFirst(page, p.rows[q].outFirst) + kPageFaderHysteresis) }, o);
        if (t.page() == page) break;
        for (size_t q = 0; q < p.rowCount; q++) if (p.rows[q].xform == Xform::PageHold && p.rows[q].outFirst == page) t.map(pressOf(p.rows[q]), o);
        if (t.page() == page) break;
        const ProfileRow* use = nullptr;
        for (size_t q = 0; q < p.rowCount && !use; q++) if (p.rows[q].xform == Xform::Page && p.rows[q].outFirst == page) use = &p.rows[q];
        for (size_t q = 0; q < p.rowCount && !use; q++) {
            const Xform x = p.rows[q].xform;
            if (x == Xform::PageNext || (x == Xform::Page && p.rows[q].outFirst == 0)) use = &p.rows[q];
        }
        if (!use) return false;
        t.map(pressOf(*use), o);
        t.map(releaseOf(*use), o);
    }
    return t.page() == page;
}

static void everyProfile() {
    for (const ControllerProfile& p : kProfiles) {
        ControllerSurface s(p);
        expect(s.slotCount() < kMaxLedSlots, "LED slots fit", s.slotCount(), kMaxLedSlots, p.name);
        if (p.rowCount) expect(p.rowCount <= kMaxProfileRows, "rows fit", (int)p.rowCount, 0, p.name);
        if (p.led.proto == LedProto::Velocity) for (int c = 0; c < kColourCount; c++) expect(p.led.rgb[c] < 128, "palette is 7-bit", c, p.led.rgb[c], p.name);
        if (p.initLen) expect(p.init[0] & 0x80, "init starts with a status byte", 0, 0, p.name);
        for (size_t i = 0; i < p.initLen; i++) if (p.init[i] == 0xF0) {
            size_t j = i + 1;
            while (j < p.initLen && p.init[j] != 0xF7) { expect(p.init[j] < 0x80, "init sysex body is 7-bit", (int)j, p.init[j], p.name); j++; }
            expect(j < p.initLen, "init sysex is terminated", (int)i, 0, p.name);
        }
        for (size_t r = 0; r < p.rowCount; r++) {
            const ProfileRow& row = p.rows[r];
            const bool internal = isInternalXform(row.xform);
            expect(row.inFirst <= row.inLast, "row range ordered", (int)r, 0, p.name);
            if (!internal) {
                const int span = row.outFixed ? 0 : row.inLast - row.inFirst;
                for (int k = 0; k <= span; k++) {
                    MidiMsg m = { row.outType, row.outChannel, (uint8_t)(row.outFirst + k), 1 };
                    expect(apcHandled(m), "row lands on a message the MIDI loop handles", (int)r, m.d1, p.name);
                }
            }
            for (size_t q = r + 1; q < p.rowCount; q++) {
                const ProfileRow& o = p.rows[q];
                if (!rowTypeMatches(row.inType, o.inType) && !rowTypeMatches(o.inType, row.inType)) continue;
                if (row.page && o.page && row.page != o.page) continue;
                const bool chOverlap = row.inChannel == kAnyChannel || o.inChannel == kAnyChannel || row.inChannel == o.inChannel;
                const bool rangeOverlap = row.inType == kPitchBend || (row.inFirst <= o.inLast && o.inFirst <= row.inLast);
                expect(!(chOverlap && rangeOverlap), "no row is shadowed by an earlier one", (int)r, (int)q, p.name);
            }
        }
        if (p.passthrough) continue;
        const int pageCount = ControllerSurface(p).pageCount();
        for (int page = 1; page <= pageCount; page++) {
            for (size_t r = 0; r < p.rowCount; r++) {
                const ProfileRow& row = p.rows[r];
                if (row.page && row.page != page) continue;
                if (isInternalXform(row.xform)) continue;
                if (row.inType == kPitchBend) continue;
                ControllerSurface t(p);
                if (!goToPage(t, p, page)) { expect(false, "every page is reachable", page, 0, p.name); break; }
                MidiMsg in = { isNoteType(row.inType) ? kNoteOn : row.inType, (uint8_t)(row.inChannel < 0 ? 0 : row.inChannel), row.inLast, 100 };
                MidiMsg o[2];
                if (row.xform == Xform::EndlessAbsolute) t.map({ in.type, in.channel, in.d1, 90 }, o);
                const int n = t.map(in, o);
                expect(n >= 1, "each row's last input is reached", (int)r, page, p.name);
                if (n >= 1) expect(apcHandled(o[0]), "reached input lands on a handled message", (int)r, o[0].d1, p.name);
            }
        }
    }
}

static int loopersReachable(const ControllerProfile& p) {
    bool seen[kLooperCount] = {};
    for (size_t r = 0; r < p.rowCount; r++) {
        const ProfileRow& row = p.rows[r];
        if (row.outChannel != kApcPadChannel || !isNoteType(row.outType)) continue;
        const int span = row.outFixed ? 0 : row.inLast - row.inFirst;
        for (int k = 0; k <= span; k++) {
            const int n = row.outFirst + k;
            const int l = n < kApcRows * kApcCols ? gridLooperIndex(n / kApcCols, n % kApcCols) : -1;
            if (l >= 0) seen[l] = true;
        }
    }
    int c = 0;
    for (bool b : seen) c += b;
    return c;
}

static void gridLayouts() {
    for (const char* name : { "APC mini", "APC mini mk2", "Launchpad", "Launchpad MK2", "Launchpad X", "Launchpad Mini MK3", "Launchpad Pro", "Launchpad Pro MK3", "Push 2", "Push 1", "APC40 mkII", "APC Key 25 mk2 control", "M-VAVE SMK-37 PRO", "MPD218", "nanoPAD2", "nanoKONTROL2", "Launch Control XL", "X-TOUCH MINI", "Launchkey MK3 DAW", "Launchkey Mini MK3 DAW", "Launchkey MK4 DAW", "Launchkey Mini MK4 DAW", "Launchkey MK2 InControl", "Launchkey Mini mk1/mk2 InControl", "Launch Control XL 3 DAW", "FLkey DAW", "Fire", "APC64", "Oxygen Pro DAW", "Code series DAW", "KeyLab mkII DAW" })
        expect(loopersReachable(byName(name)) == kLooperCount, "all 20 loopers reachable", loopersReachable(byName(name)), 0, name);
    for (const char* name : { "MPK249 / MPK261", "MPD232", "MPD226", "Alesis VI", "MiniLab 3" })
        expect(loopersReachable(byName(name)) >= 8, "at least 8 loopers reachable", loopersReachable(byName(name)), 0, name);
    for (const char* name : { "MPK249 / MPK261", "MPD232", "MPD226", "Alesis VI" })
        expect(loopersReachable(byName(name)) == 16, "16 pads reach loopers 1-16", loopersReachable(byName(name)), 0, name);
}

static void launchpadX() {
    const ControllerProfile& p = byName("Launchpad X");
    ControllerSurface s(p);
    MidiMsg out{};
    expect(mapOne(s, { kNoteOn, 0, 11, 100 }, out) == 1 && out.channel == 0 && out.d1 == 0, "bottom-left pad is APC note 0");
    expect(mapOne(s, { kNoteOn, 0, 53, 100 }, out) == 1 && out.d1 == 34, "row 5 col 3 is APC note 34 (looper 18)");
    expect(mapOne(s, { kNoteOn, 0, 61, 40 }, out) == 1 && out.d1 == kApcBtnShift && out.d2 == 127, "perform row col 1 is SHIFT, gated to 127");
    expect(mapOne(s, { kNoteOn, 0, 61, 0 }, out) == 1 && out.type == kNoteOff && out.d1 == kApcBtnShift, "SHIFT release");
    expect(mapOne(s, { kNoteOn, 0, 62, 9 }, out) == 1 && out.type == kControlChange && out.d1 == kSustainCc && out.d2 == 127, "perform row col 2 is sustain down");
    expect(mapOne(s, { kNoteOn, 0, 62, 0 }, out) == 1 && out.type == kControlChange && out.d1 == kSustainCc && out.d2 == 0, "sustain up");
    expect(mapOne(s, { kControlChange, 0, 91, 127 }, out) == 1 && out.type == kNoteOn && out.d1 == 64, "top row button 1 is track 1 (live)");
    expect(mapOne(s, { kControlChange, 0, 91, 0 }, out) == 1 && out.type == kNoteOff && out.d1 == 64, "top row release");
    expect(mapOne(s, { kControlChange, 0, 89, 127 }, out) == 1 && out.d1 == 82, "right column top is microrepeat 1");
    expect(mapOne(s, { kControlChange, 0, 19, 127 }, out) == 1 && out.d1 == kApcBtnRec, "right column bottom is save to USB");
    expect(mapOne(s, { kNoteOn, 0, 71, 100 }, out) == 1 && out.channel == kApcKeybedChannel && out.d1 == 60 && out.d2 == 100, "row 7 col 1 is middle C");
    expect(mapOne(s, { kNoteOn, 0, 81, 100 }, out) == 1 && out.d1 == 65, "row 8 is a fourth up");
    expect(mapOne(s, { kNoteOn, 0, 68, 127 }, out) == 0 && s.octave() == 1, "octave up is internal");
    expect(mapOne(s, { kNoteOn, 0, 71, 0 }, out) == 1 && out.type == kNoteOff && out.d1 == 60, "release of a key pressed before the octave change keeps its note");
    expect(mapOne(s, { kNoteOn, 0, 71, 90 }, out) == 1 && out.d1 == 72, "a new press sounds an octave up");
    expect(mapOne(s, { kNoteOn, 0, 67, 127 }, out) == 0 && s.octave() == 0, "octave down");
    expect(mapOne(s, { kNoteOn, 0, 71, 0 }, out) == 1 && out.d1 == 72, "release keeps the octave of its press");
    expect(mapOne(s, { kPolyPressure, 0, 11, 50 }, out) == 0, "aftertouch is dropped");

    uint8_t shadow[128] = {};
    bool valid[128] = {};
    for (int i = 0; i < 128; i++) valid[i] = true;
    shadow[2] = kLedGreen;
    shadow[3] = kLedRedBlink;
    std::vector<std::vector<uint8_t>> sent;
    auto rec = [&](const uint8_t* b, size_t n) { sent.emplace_back(b, b + n); return true; };
    s.flush(shadow, valid, 0, rec);
    bool green = false, flashBase = false, flashTop = false, shiftIdle = false, keyC = false, keyD = false;
    for (auto& m : sent) {
        if (m == std::vector<uint8_t>{ 0x90, 13, 21 }) green = true;
        if (m == std::vector<uint8_t>{ 0x90, 14, 0 }) flashBase = true;
        if (m == std::vector<uint8_t>{ 0x91, 14, 5 }) flashTop = true;
        if (m == std::vector<uint8_t>{ 0x90, 61, 3 }) shiftIdle = true;
        if (m == std::vector<uint8_t>{ 0x90, 71, 3 }) keyC = true;
        if (m == std::vector<uint8_t>{ 0x90, 73, 45 }) keyD = true;
    }
    expect(green, "looper 1 playing lights pad 13 green");
    expect(flashBase && flashTop, "recording looper flashes red over off on channel 2");
    expect(shiftIdle, "SHIFT pad idles white");
    expect(keyC && keyD, "keys light C white and other notes blue");
    const size_t first = sent.size();
    s.flush(shadow, valid, 10, rec);
    expect(sent.size() == first, "second flush sends nothing", (int)(sent.size() - first));
    mapOne(s, { kNoteOn, 0, 73, 100 }, out);
    s.flush(shadow, valid, 20, rec);
    expect(sent.size() == first + 1 && sent.back() == std::vector<uint8_t>{ 0x90, 73, 21 }, "a held key lights green");
}

static void launchpadMk1() {
    const ControllerProfile& p = byName("Launchpad");
    ControllerSurface s(p);
    MidiMsg out{};
    expect(mapOne(s, { kNoteOn, 0, 112, 127 }, out) == 1 && out.d1 == 0, "mk1 bottom-left (note 112) is APC note 0");
    expect(mapOne(s, { kNoteOn, 0, 7, 127 }, out) == 1 && out.channel == kApcKeybedChannel && out.d1 == 72, "mk1 top-right is the top key");
    expect(mapOne(s, { kNoteOn, 0, 8, 127 }, out) == 1 && out.d1 == 82, "mk1 first scene button");
    expect(mapOne(s, { kControlChange, 0, 104, 127 }, out) == 1 && out.d1 == 64, "mk1 top row");
    uint8_t shadow[128] = {};
    bool valid[128] = {};
    shadow[2] = kLedYellowBlink; valid[2] = true;
    std::vector<std::vector<uint8_t>> sent;
    auto rec = [&](const uint8_t* b, size_t n) { sent.emplace_back(b, b + n); return true; };
    s.flush(shadow, valid, 0, rec);
    bool on = false;
    for (auto& m : sent) if (m == std::vector<uint8_t>{ 0x90, 114, 62 }) on = true;
    expect(on, "mk1 yellow uses the bi-colour velocity");
    sent.clear();
    s.flush(shadow, valid, kSoftBlinkHalfPeriodMs, rec);
    expect(sent.size() == 1 && sent[0] == std::vector<uint8_t>{ 0x90, 114, 12 }, "mk1 software blink turns the pad off in the second half period", (int)sent.size());
}

static void everyControllerLetsGo() {
    for (const ControllerProfile& p : kProfiles) {
        ControllerSurface s(p);
        s.hears({ kNoteOn, 0, 60, 100 });
        s.hears({ kNoteOn, 0, 64, 100 });
        s.hears({ kNoteOff, 0, 64, 0 });
        s.hears({ kNoteOn, 3, 70, 100 });
        std::vector<MidiMsg> owed;
        s.releasesOwedTo({ kControlChange, 0, kAllNotesOffCc, 0 }, [&](const MidiMsg& m) { owed.push_back(m); });
        const bool onlyItsChannel = owed.size() == 1 && owed[0].type == kNoteOff && owed[0].d1 == 60 && !s.holdsAnythingOn(0) && s.holdsAnythingOn(3);
        owed.clear();
        s.releasesOwedTo({ kControlChange, 3, kAllSoundOffCc, 0 }, [&](const MidiMsg& m) { owed.push_back(m); });
        const bool andThePedal = owed.size() == 2 && owed[0].d1 == 70 && owed[1].type == kControlChange && owed[1].d1 == kSustainCc && owed[1].d2 == 0;
        expect(onlyItsChannel && andThePedal, p.name);
    }
}

static void everyLightGoesOut() {
    uint8_t shadow[128];
    bool valid[128];
    for (int n = 0; n < 128; n++) {
        shadow[n] = kLedGreen;
        valid[n] = true;
    }
    for (const ControllerProfile& p : kProfiles) {
        if (p.led.proto == LedProto::None) continue;
        ControllerSurface s(p);
        std::map<std::vector<uint8_t>, uint8_t> lit;
        const auto note = [&](const uint8_t* m, size_t n) {
            if (n == 3) lit[{ m[0], m[1] }] = m[2];
            return true;
        };
        for (int k = 0; k < 40; k++) s.flush(shadow, valid, (unsigned)k * 10, note);
        s.goesDark();
        for (int k = 0; k < 40; k++) s.flush(shadow, valid, 1000u + (unsigned)k * 10, note);
        bool dark = true;
        for (const auto& [where, value] : lit) dark = dark && (value == p.led.rgb[cOff] || value == p.led.singleOff || value == 0);
        expect(dark, p.name);
    }
}

static void relativeAndTrigger() {
    const ControllerProfile& p = byName("Push 2");
    ControllerSurface s(p);
    MidiMsg out{};
    expect(mapOne(s, { kControlChange, 0, 71, 5 }, out) == 1 && out.d1 == kApcDialTurnFirstCc && out.d2 == kDialTurnCentre + 5, "a relative encoder clockwise is a turn of its dial");
    expect(mapOne(s, { kControlChange, 0, 71, 127 }, out) == 1 && out.d2 == kDialTurnCentre - 1, "relative encoder anticlockwise");
    bool alwaysTurns = true;
    for (int i = 0; i < 40; i++) alwaysTurns = mapOne(s, { kControlChange, 0, 71, 120 }, out) == 1 && out.d2 == kDialTurnCentre - 8 && alwaysTurns;
    expect(alwaysTurns, "it never comes to an end of its own", out.d2);
    expect(mapOne(s, { kPitchBend, 0, 0, 64 }, out) == 1 && out.d1 == kApcModWheelCc && out.d2 == 64, "touch strip is the centre-sprung bend");
}

static void pages() {
    const ControllerProfile& p = byName("Launchkey Mini MK3 DAW");
    ControllerSurface s(p);
    MidiMsg out{};
    expect(mapOne(s, { kNoteOn, 0, 112, 100 }, out) == 1 && out.d1 == apcLooper(0), "page 1 bottom-left is looper 1");
    expect(mapOne(s, { kNoteOn, 0, 96, 100 }, out) == 1 && out.d1 == apcLooper(8), "page 1 top-left is looper 9");
    expect(mapOne(s, { kControlChange, 0, 104, 127 }, out) == 0 && s.page() == 2, "scene button flips to page 2");
    expect(mapOne(s, { kNoteOn, 0, 112, 100 }, out) == 1 && out.d1 == apcLooper(16), "page 2 bottom-left is looper 17");
    expect(mapOne(s, { kNoteOn, 0, 96, 100 }, out) == 1 && out.type == kControlChange && out.d1 == kSustainCc, "page 2 top-left is sustain");
    expect(mapOne(s, { kControlChange, 0, 104, 127 }, out) == 0 && s.page() == 1, "scene button flips back");
    expect(mapOne(s, { kControlChange, 15, 21, 30 }, out) == 1 && out.d1 == 48, "pot 1 is APC knob 1");
}

static void fire() {
    const ControllerProfile& p = byName("Fire");
    ControllerSurface s(p);
    MidiMsg out{};
    expect(mapOne(s, { kNoteOn, 0, 104, 100 }, out) == 1 && out.d1 == apcLooper(0), "Fire bottom row col 3 is looper 1");
    expect(mapOne(s, { kNoteOn, 0, 110, 100 }, out) == 1 && out.d1 == 32, "Fire right half bottom row is APC grid row 5");
    expect(mapOne(s, { kNoteOn, 0, 94, 100 }, out) == 1 && out.d1 == kApcBtnShift, "Fire right half row 2 starts with SHIFT");
    expect(mapOne(s, { kNoteOn, 0, 78, 100 }, out) == 1 && out.channel == kApcKeybedChannel && out.d1 == 60, "Fire right half row 3 is middle C");
    expect(mapOne(s, { kControlChange, 0, 0x10, 0x7F }, out) == 1 && out.d1 == kApcDialTurnFirstCc && out.d2 == kDialTurnCentre - 1, "Fire volume encoder turns dial 1");
    uint8_t shadow[128] = {};
    bool valid[128] = {};
    shadow[2] = kLedGreen; valid[2] = true;
    std::vector<std::vector<uint8_t>> sent;
    mapOne(s, { kNoteOn, 0, 0x30, 127 }, out);
    s.flush(shadow, valid, 0, [&](const uint8_t* b, size_t n) { sent.emplace_back(b, b + n); return true; });
    bool pad = false, shift = false;
    for (auto& m : sent) {
        if (m == std::vector<uint8_t>{ 0xF0, 0x47, 0x7F, 0x43, 0x65, 0x00, 0x04, 50, 0, 127, 0, 0xF7 }) pad = true;
        if (m == std::vector<uint8_t>{ 0xB0, 0x30, 4 }) shift = true;
    }
    expect(pad, "Fire looper 1 playing sends the RGB pad SysEx for pad 50 in green");
    expect(shift, "Fire held SHIFT lights its two-colour button bright amber (4) with a CC");
}

static void nanoKontrol2Leds() {
    const ControllerProfile& p = byName("nanoKONTROL2");
    expect(p.sysexReply != nullptr && p.initLen == sizeof kNanoKontrol2DumpRequest, "nanoKONTROL2 asks for its scene at open and answers it");
    uint8_t data[kNanoKontrol2DataLen];
    for (size_t i = 0; i < sizeof data; i++) data[i] = (uint8_t)((i * 37 + 11) & 0xFF);
    data[kNanoKontrol2LedModeIndex] = 0;
    std::vector<uint8_t> dump = { 0xF0, 0x42, 0x40 };
    dump.insert(dump.end(), kNanoKontrol2SceneHeader, kNanoKontrol2SceneHeader + sizeof kNanoKontrol2SceneHeader);
    uint8_t packed[kNanoKontrol2PackedLen + 8];
    const size_t pn = korgPack(data, sizeof data, packed, sizeof packed);
    expect(pn == kNanoKontrol2PackedLen, "339 data bytes pack to 388", (int)pn);
    dump.insert(dump.end(), packed, packed + pn);
    dump.push_back(0xF7);
    expect(dump.size() == 402, "a scene dump is 402 bytes", (int)dump.size());
    MidiParser parser;
    MidiMsg m{};
    const uint8_t* sx = nullptr;
    size_t sxLen = 0;
    bool got = false;
    for (uint8_t b : dump) { parser.feed(b, m); if (parser.takeSysex(sx, sxLen)) got = true; }
    expect(got && sxLen == dump.size(), "the parser hands over the whole SysEx", (int)sxLen);
    uint8_t reply[512];
    const size_t rn = p.sysexReply(sx, sxLen, reply, sizeof reply);
    expect(rn == dump.size(), "the reply is a whole scene", (int)rn);
    expect(rn && std::memcmp(reply, dump.data(), 13) == 0 && reply[rn - 1] == 0xF7, "the reply keeps the scene header");
    uint8_t back[kNanoKontrol2DataLen + 8];
    const size_t bn = korgUnpack(reply + 13, kNanoKontrol2PackedLen, back, sizeof back);
    bool same = bn == kNanoKontrol2DataLen && back[kNanoKontrol2LedModeIndex] == 1;
    for (size_t i = 0; same && i < kNanoKontrol2DataLen; i++) if (i != kNanoKontrol2LedModeIndex && back[i] != data[i]) same = false;
    expect(same, "only the LED mode byte changes, to External");
    for (size_t i = 13; i + 1 < rn; i++) if (reply[i] & 0x80) { expect(false, "reply body is 7-bit", (int)i); break; }
    expect(p.sysexReply(reply, rn, reply, sizeof reply) == 0, "a scene already in External mode is not sent again");
    std::vector<uint8_t> other = dump;
    other[8] = 0x11;
    expect(p.sysexReply(other.data(), other.size(), reply, sizeof reply) == 0, "an unrelated SysEx is ignored");
}

static void apc40Mk2() {
    const ControllerProfile& p = byName("APC40 mkII");
    ControllerSurface s(p);
    MidiMsg out{};
    expect(mapOne(s, { kNoteOn, 0, 2, 127 }, out) == 1 && out.d1 == apcLooper(0), "APC40 grid bottom row col 3 is looper 1");
    expect(mapOne(s, { kNoteOn, 0, 0x52, 127 }, out) == 1 && out.d1 == 82, "APC40 scene 1 is microrepeat 1/1");
    for (int i = 0; i < 8; i++) expect(mapOne(s, { kNoteOn, (uint8_t)i, 0x33, 127 }, out) == 1 && out.channel == kApcPadChannel && out.d1 == kApcTrackFirst + i, "APC40 track select is the APC track button", i);
    expect(mapOne(s, { kNoteOn, 0, 0x34, 127 }, out) == 1 && out.d1 == kApcBtnShift, "APC40 clip stop 1 is SHIFT");
    expect(mapOne(s, { kNoteOn, 1, 0x34, 127 }, out) == 1 && out.type == kControlChange && out.d1 == kSustainCc && out.d2 == 127, "APC40 clip stop 2 is sustain");
    expect(mapOne(s, { kNoteOn, 1, 0x34, 0 }, out) == 1 && out.type == kControlChange && out.d2 == 0, "APC40 sustain releases");
    expect(mapOne(s, { kNoteOn, 0, 0x30, 100 }, out) == 1 && out.channel == kApcKeybedChannel && out.d1 == 60, "APC40 record arm 1 is middle C");
    expect(mapOne(s, { kNoteOn, 7, 0x31, 100 }, out) == 1 && out.channel == kApcKeybedChannel && out.d1 == 72, "APC40 solo 8 is a fourth above the arm row");
    expect(mapOne(s, { kNoteOn, 0, 0x42, 100 }, out) == 1 && out.channel == kApcKeybedChannel && out.d1 == 75, "APC40 A/B row is the top keys row");
    expect(mapOne(s, { kNoteOn, 0, 0x60, 127 }, out) == 0 && s.octave() == 1, "APC40 bank right is octave up");
    expect(mapOne(s, { kNoteOn, 0, 0x30, 100 }, out) == 1 && out.d1 == 72, "APC40 keys follow the octave");
    expect(mapOne(s, { kNoteOn, 0, 0x5B, 127 }, out) == 1 && out.d1 == kApcBtnClearAllNote, "APC40 play is clear all, as on the APC Key 25");
    expect(mapOne(s, { kNoteOn, 0, 0x5D, 127 }, out) == 1 && out.d1 == kApcBtnRec, "APC40 record is save to USB");
    expect(mapOne(s, { kNoteOn, 0, 0x66, 127 }, out) == 1 && out.d1 == kApcBtnSampleRec, "APC40 session is sample rec");
    expect(mapOne(s, { kNoteOn, 0, 0x58, 127 }, out) == 1 && out.d1 == kApcBtnBuild, "APC40 sends is BUILD");
    for (int i = 0; i < 8; i++) expect(mapOne(s, { kControlChange, (uint8_t)i, 7, 99 }, out) == 1 && out.d1 == fxSlot(i) && out.d2 == 99, "APC40 fader is its FX slot", i);
    expect(mapOne(s, { kControlChange, 0, 15, 64 }, out) == 1 && out.d1 == kApcAbsolutePitchCc, "APC40 crossfader is absolute pitch");
    expect(mapOne(s, { kControlChange, 0, 14, 64 }, out) == 1 && out.d1 == kApcLpSlopeCc, "APC40 master fader is LP slope");
    expect(kApcKey25LpSlopeKnobCc >= 48 && kApcKey25LpSlopeKnobCc <= 55 && kApcKey25LpSlopeKnobCc != kApcAbsolutePitchCc, "Key 25 LP slope knob is a knob CC, not absolute pitch", kApcKey25LpSlopeKnobCc);
    expect(kFxKnobCcNumbers[7] == kApcKey25LpSlopeKnobCc, "Key 25 LP slope knob is dial 8, on DUB's second layer", kFxKnobCcNumbers[7]);
    expect(std::fabs(relativeKnobValue(0.5f, 1) - (0.5f + 1.0f / 127.0f)) < 1e-6f, "relative +1 adds 1/127");
    expect(std::fabs(relativeKnobValue(0.5f, 127) - (0.5f - 1.0f / 127.0f)) < 1e-6f, "relative 127 subtracts 1/127");
    expect(relativeKnobValue(0.5f, 64) == 0.0f, "relative 64 from 0.5 is -64/127 and clamps at 0");
    expect(relativeKnobValue(0.0f, 127) == 0.0f, "relative clamps at 0");
    expect(relativeKnobValue(1.0f, 1) == 1.0f, "relative clamps at 1");
    { float v = 0.0f; for (int i = 0; i < 127; i++) v = relativeKnobValue(v, 1); expect(std::fabs(v - 1.0f) < 1e-5f, "127 steps of +1 reach 1", (int)(v * 1000)); }
    { float v = 1.0f; for (int i = 0; i < 127; i++) v = relativeKnobValue(v, 127); expect(std::fabs(v) < 1e-5f, "127 steps of -1 reach 0", (int)(v * 1000)); }
    expect(mapOne(s, { kControlChange, 0, 52, 64 }, out) == 1 && out.d1 == kApcAbsolutePitchCc, "APC40 track knob 5 is the APC knob 5");
    uint8_t shadow[128] = {};
    bool valid[128] = {};
    shadow[kApcLiveLedNote] = kLedGreen; valid[kApcLiveLedNote] = true;
    std::vector<std::vector<uint8_t>> sent;
    s.flush(shadow, valid, 0, [&](const uint8_t* b, size_t n) { sent.emplace_back(b, b + n); return true; });
    bool track1 = false, track8 = false;
    for (auto& m : sent) {
        if (m == std::vector<uint8_t>{ 0x90, 0x33, 1 }) track1 = true;
        if (m.size() == 3 && m[0] == 0x97 && m[1] == 0x33) track8 = true;
    }
    expect(track1, "APC40 live engaged lights track select 1 on channel 1");
    expect(track8, "APC40 track select 8 LED is addressed on channel 8");
}

static void launchkeyMk2() {
    const ControllerProfile& p = byName("Launchkey MK2 InControl");
    ControllerSurface s(p);
    MidiMsg out{};
    expect(s.pageCount() == 3, "Launchkey MK2 has three pad pages", s.pageCount());
    expect(mapOne(s, { kNoteOn, 15, 112, 100 }, out) == 1 && out.d1 == apcLooper(0), "Launchkey MK2 page 1 bottom-left is looper 1");
    expect(mapOne(s, { kNoteOn, 15, 104, 127 }, out) == 0 && s.page() == 2, "upper round button steps to page 2");
    expect(mapOne(s, { kNoteOn, 15, 96, 100 }, out) == 1 && out.d1 == kApcBtnSampleRec, "page 2 top-left is sample rec");
    expect(mapOne(s, { kNoteOn, 15, 102, 100 }, out) == 1 && out.d1 == 86, "page 2 top row ends on microrepeat 1/16");
    expect(mapOne(s, { kNoteOn, 15, 104, 127 }, out) == 0 && s.page() == 3, "upper round button steps to page 3");
    expect(mapOne(s, { kNoteOn, 15, 112, 100 }, out) == 1 && out.d1 == apcPreset(0), "page 3 bottom-left is preset 1");
    expect(mapOne(s, { kNoteOn, 15, 97, 100 }, out) == 1 && out.d1 == apcPreset(9), "page 3 top row holds preset 10");
    expect(mapOne(s, { kNoteOn, 15, 98, 100 }, out) == 1 && out.d1 == kApcInputRoutePadNotes[0], "page 3 has input 1 routing");
    expect(mapOne(s, { kNoteOn, 15, 103, 100 }, out) == 1 && out.d1 == kApcBeatPadNotes[3], "page 3 top-right is shuffle 4");
    expect(mapOne(s, { kNoteOn, 15, 104, 127 }, out) == 0 && s.page() == 1, "upper round button wraps to page 1");
    expect(mapOne(s, { kControlChange, 15, 102, 127 }, out) == 1 && out.d1 == kApcPadAutomation, "track left is AUTOMATION, held over any page");
    expect(mapOne(s, { kControlChange, 15, 103, 127 }, out) == 1 && out.type == kControlChange && out.d1 == kSustainCc, "track right is sustain");
    expect(mapOne(s, { kControlChange, 15, 115, 127 }, out) == 1 && out.d1 == kApcBtnClearAllNote, "play is clear all");
    expect(mapOne(s, { kControlChange, 15, 117, 127 }, out) == 1 && out.d1 == kApcBtnRec, "record is save to USB");
    expect(mapOne(s, { kControlChange, 15, 112, 127 }, out) == 1 && out.d1 == kApcBtnHalfSpeed, "rewind is half speed");
    for (int i = 0; i < 8; i++) {
        expect(mapOne(s, { kControlChange, 15, (uint8_t)(21 + i), 70 }, out) == 1 && out.d1 == apcKnob(i), "pot is the APC knob", i);
        expect(mapOne(s, { kControlChange, 15, (uint8_t)(41 + i), 70 }, out) == 1 && out.d1 == fxSlot(i), "fader is its FX slot", i);
        expect(mapOne(s, { kControlChange, 15, (uint8_t)(51 + i), 127 }, out) == 1 && out.type == kNoteOn && out.d1 == kApcTrackFirst + i, "fader button is the APC track button", i);
    }
    uint8_t shadow[128] = {};
    bool valid[128] = {};
    shadow[kApcBtnDubFx] = kLedGreen; valid[kApcBtnDubFx] = true;
    std::vector<std::vector<uint8_t>> sent;
    s.flush(shadow, valid, 0, [&](const uint8_t* b, size_t n) { sent.emplace_back(b, b + n); return true; });
    bool dub = false;
    for (auto& m : sent) if (m == std::vector<uint8_t>{ 0xBF, 54, 127 }) dub = true;
    expect(dub, "Dub bank lights fader button 4 with a channel 16 CC");
}

static void releaseFollowsPress() {
    const ControllerProfile& p = byName("Launchkey MK2 InControl");
    ControllerSurface s(p);
    MidiMsg out{};
    expect(mapOne(s, { kNoteOn, 15, 112, 100 }, out) == 1 && out.type == kNoteOn && out.d1 == apcLooper(0), "hold looper 1 on page 1");
    mapOne(s, { kNoteOn, 15, 104, 127 }, out);
    mapOne(s, { kNoteOn, 15, 104, 0 }, out);
    expect(s.page() == 2, "page flipped while the pad is held");
    expect(mapOne(s, { kNoteOn, 15, 112, 0 }, out) == 1 && out.type == kNoteOff && out.d1 == apcLooper(0), "the release still reaches looper 1, not looper 17");
    expect(mapOne(s, { kNoteOn, 15, 118, 100 }, out) == 1 && out.d1 == kApcBtnBuild, "hold BUILD on page 2");
    mapOne(s, { kNoteOn, 15, 104, 127 }, out);
    mapOne(s, { kNoteOn, 15, 104, 127 }, out);
    expect(s.page() == 1, "back on page 1 with BUILD held");
    expect(mapOne(s, { kNoteOn, 15, 113, 100 }, out) == 1 && out.d1 == apcLooper(1), "BUILD held + looper 2 press reaches looper 2");
    expect(mapOne(s, { kNoteOn, 15, 118, 0 }, out) == 1 && out.type == kNoteOff && out.d1 == kApcBtnBuild, "BUILD releases as BUILD, not looper 7");
    const ControllerProfile& lp = byName("Launchkey Mini MK3 DAW");
    ControllerSurface m(lp);
    expect(mapOne(m, { kControlChange, 15, 21, 90 }, out) == 1 && out.d2 == 90, "a pot turn is not latched");
    expect(mapOne(m, { kControlChange, 15, 21, 0 }, out) == 1 && out.d1 == 48 && out.d2 == 0, "a pot at zero is a value, not a release");
}

static void triggerXform() {
    ProfileRow rows[] = { ccTrigger(0, 20, kApcBtnShift) };
    ControllerProfile p = makeProfile("t", "", "", 0, rows, 1, noLeds(), nullptr, 0, nullptr, 0, false, false, "");
    ControllerSurface s(p);
    MidiMsg o[2];
    expect(s.map({ kControlChange, 0, 20, 127 }, o) == 2 && o[0].type == kNoteOn && o[1].type == kNoteOff, "a toggle CC becomes press + release");
    expect(s.map({ kControlChange, 0, 20, 0 }, o) == 0, "a toggle CC's off value is ignored");
}

static void smk37() {
    const ControllerProfile& p = byName("M-VAVE SMK-37 PRO");
    const uint8_t bottom[8] = { 36, 37, 38, 39, 44, 45, 46, 47 }, top[8] = { 40, 41, 42, 43, 48, 49, 50, 51 };
    const uint8_t faderFor[5] = { 5, 40, 64, 90, 127 };
    const int wanted[5][16] = {
        { 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63 },
        { 2, 3, 4, 5, 10, 11, 12, 13, 18, 19, 20, 21, 26, 27, 28, 29 },
        { 34, 35, 36, 37, 81, 64, 91, 98, 82, 83, 84, 85, 86, 70, 71, 93 },
        { 0, 8, 16, 24, 32, 65, 91, 98, 1, 9, 17, 25, 33, 66, 88, 87 },
        { 67, 68, 69, 7, 81, 6, 91, 98, 30, 38, 14, 22, 15, 23, 31, 39 },
    };
    ControllerSurface s(p);
    MidiMsg out{};
    bool reached[128] = {};
    for (int page = 0; page < 5; page++) {
        expect(mapOne(s, { kControlChange, 0, 67, faderFor[page] }, out) == 0 && s.page() == page + 1, "SMK-37 fader 4 picks the pad page", page, s.page());
        for (int pad = 0; pad < 16; pad++) {
            const uint8_t note = pad < 8 ? bottom[pad] : top[pad - 8];
            const uint8_t ch = page == 0 ? kApcKeybedChannel : kApcPadChannel;
            const uint8_t velocity = page < 2 ? 33 : 127;
            expect(mapOne(s, { kNoteOn, 9, note, 33 }, out) == 1 && out.type == kNoteOn && out.channel == ch && out.d1 == wanted[page][pad] && out.d2 == velocity, "SMK-37 pad press", page + 1, pad + 1);
            expect(mapOne(s, { kNoteOff, 9, note, 0 }, out) == 1 && out.type == kNoteOff && out.channel == ch && out.d1 == wanted[page][pad], "SMK-37 pad release", page + 1, pad + 1);
            if (page) reached[wanted[page][pad]] = true;
        }
    }
    for (int note = 0; note < 128; note++) {
        const MidiMsg m{ kNoteOn, kApcPadChannel, (uint8_t)note, 127 };
        if (note != kApcKeyboardPatternNote && apcHandled(m) && std::string(apcShort(m.type, m.channel, m.d1)) != "-") expect(reached[note], "every grid action is on an SMK-37 pad", note);
    }
    expect(mapOne(s, { kNoteOn, 9, 47, 100 }, out) == 1 && out.d1 == kApcBtnShift, "SHIFT is held on the sound page");
    mapOne(s, { kControlChange, 0, 67, 90 }, out);
    expect(mapOne(s, { kNoteOn, 9, 46, 100 }, out) == 1 && out.d1 == kApcBtnClearAllNote, "PLAY is beside SHIFT on the next page too");
    expect(mapOne(s, { kNoteOff, 9, 47, 0 }, out) == 1 && out.type == kNoteOff && out.d1 == kApcBtnShift, "SHIFT releases after the page moved");
    for (int page = 1; page < 5; page++) {
        const uint8_t edge = (uint8_t)pageFaderFirst(page + 1, 5);
        mapOne(s, { kControlChange, 0, 67, (uint8_t)(pageFaderFirst(page, 5) + 8) }, out);
        mapOne(s, { kControlChange, 0, 67, edge }, out);
        mapOne(s, { kControlChange, 0, 67, (uint8_t)(edge - 1) }, out);
        mapOne(s, { kControlChange, 0, 67, (uint8_t)(edge + 1) }, out);
        expect(s.page() == page, "a fader resting on a page edge does not flicker", page, s.page());
        mapOne(s, { kControlChange, 0, 67, (uint8_t)(edge + kPageFaderHysteresis) }, out);
        expect(s.page() == page + 1, "past the edge the page turns", page, s.page());
    }
    for (int k = 0; k < 128; k++) expect(mapOne(s, { kNoteOn, 0, (uint8_t)k, 77 }, out) == 1 && out.channel == kApcKeybedChannel && out.d1 == k && out.d2 == 77, "SMK-37 keys play their own notes at every octave", k);
    for (int k = 0; k < 8; k++) expect(mapOne(s, { kControlChange, 5, (uint8_t)(48 + k), 99 }, out) == 1 && out.channel == 0 && out.d1 == fxSlot(k) && out.d2 == 99, "SMK-37 knob is its dial", k);
    expect(mapOne(s, { kControlChange, 0, 64, 127 }, out) == 1 && out.d1 == kSustainCc && out.d2 == 127, "fader 1 and the pedal are sustain");
    expect(mapOne(s, { kControlChange, 0, 64, 40 }, out) == 1 && out.d2 == 40, "fader 1 below the middle lets go");
    expect(mapOne(s, { kControlChange, 0, 65, 50 }, out) == 1 && out.d1 == kApcSynthModulationCc, "fader 2 is synth modulation");
    expect(mapOne(s, { kControlChange, 0, 66, 50 }, out) == 1 && out.d1 == kApcLpSlopeCc, "fader 3 is LP slope");
    expect(mapOne(s, { kPitchBend, 0, 0, 64 }, out) == 1 && out.d1 == kApcAbsolutePitchCc && out.d2 == 64, "pitch wheel bends");
    expect(mapOne(s, { kControlChange, 0, 1, 0 }, out) == 1 && out.d1 == kApcSynthModulationCc, "the mod wheel at rest never bends the pitch");
    expect(mapOne(s, { kChannelPressure, 9, 80, 0 }, out) == 0, "pad aftertouch is dropped");
    const ControllerProfile* found[kMaxProfilesPerCard] = {};
    expect(profilesForIdentity("4353:b64b", "", found, kMaxProfilesPerCard) == 1 && found[0] == &p, "found by USB id");
    expect(profilesForIdentity("4353:0001", "SMK-37 Elite", found, kMaxProfilesPerCard) == 1 && found[0] == &p, "found by card name");
    for (const char* name : { "SMK-37 Pro_BLE", "SMK-37 Elite_BLE" }) expect(&bleProfileFor(name) == &p && blePasskeyByName(name) == 123456, "found by Bluetooth name", 0, 0, name);
    ControllerSurface again(p);
    again.resumePage(4);
    expect(again.page() == 4, "a keyboard that comes back keeps its pad page");
}

static void smkSynth() {
    const ControllerProfile& p = byName("M-VAVE SMK-37 SMKSYNTH");
    const int wanted[4][16] = {
        { 2, 3, 4, 5, 10, 11, 12, 13, 18, 19, 20, 21, 26, 27, 28, 29 },
        { 34, 35, 36, 37, 81, 64, 91, 98, 82, 83, 84, 85, 86, 70, 71, 93 },
        { 0, 8, 16, 24, 32, 65, 91, 98, 1, 9, 17, 25, 33, 66, 88, 87 },
        { 67, 68, 69, 7, 81, 6, 91, 98, 30, 38, 14, 22, 15, 23, 31, 39 },
    };
    const uint8_t holds[4] = { 0, 119, 112, 113 };
    ControllerSurface s(p);
    MidiMsg out{};
    bool reached[128] = {};
    for (int page = 0; page < 4; page++) {
        if (page) expect(mapOne(s, { kControlChange, 0, holds[page], 127 }, out) == 0 && s.page() == page + 1, "SMKSYNTH button held picks the pad page", page, s.page());
        for (int pad = 0; pad < 16; pad++) {
            const uint8_t note = (uint8_t)(36 + pad);
            expect(mapOne(s, { kNoteOn, 9, note, 33 }, out) == 1 && out.channel == kApcPadChannel && out.d1 == wanted[page][pad] && out.d2 == (page ? 127 : 33), "SMKSYNTH pad press", page, pad);
            expect(mapOne(s, { kNoteOff, 9, note, 0 }, out) == 1 && out.type == kNoteOff && out.d1 == wanted[page][pad], "SMKSYNTH pad release", page, pad);
            reached[wanted[page][pad]] = true;
        }
        if (page) expect(mapOne(s, { kControlChange, 0, holds[page], 0 }, out) == 0 && s.page() == 1, "letting go brings the loopers back", page, s.page());
    }
    for (int note = 0; note < 128; note++) {
        const MidiMsg m{ kNoteOn, kApcPadChannel, (uint8_t)note, 127 };
        if (note != kApcKeyboardPatternNote && apcHandled(m) && std::string(apcShort(m.type, m.channel, m.d1)) != "-") expect(reached[note], "every grid action is on an SMKSYNTH pad", note);
    }
    mapOne(s, { kControlChange, 0, 119, 127 }, out);
    mapOne(s, { kNoteOn, 9, 44, 90 }, out);
    mapOne(s, { kControlChange, 0, 119, 0 }, out);
    expect(mapOne(s, { kNoteOff, 9, 44, 0 }, out) == 1 && out.type == kNoteOff && out.d1 == 82, "a pad pressed on a held page ends there after the button is let go");
    mapOne(s, { kControlChange, 0, 112, 127 }, out);
    mapOne(s, { kControlChange, 0, 113, 127 }, out);
    mapOne(s, { kControlChange, 0, 113, 0 }, out);
    expect(s.page() == 3, "with two buttons held the one left picks the page", s.page());
    mapOne(s, { kControlChange, 0, 112, 0 }, out);
    expect(s.page() == 1, "then the loopers", s.page());
    const struct { uint8_t cc; int note; } buttons[] = { { 86, 98 }, { 118, 64 }, { 85, 66 }, { 117, 65 }, { 115, 81 }, { 110, 88 }, { 111, 87 } };
    for (const auto& b : buttons) {
        expect(mapOne(s, { kControlChange, 0, b.cc, 127 }, out) == 1 && out.type == kNoteOn && out.channel == kApcPadChannel && out.d1 == b.note, "SMKSYNTH button press", b.cc, out.d1);
        expect(mapOne(s, { kControlChange, 0, b.cc, 0 }, out) == 1 && out.type == kNoteOff && out.d1 == b.note, "SMKSYNTH button release", b.cc, out.d1);
    }
    for (int k = 0; k < 8; k++) {
        const uint8_t cc = (uint8_t)(70 + k);
        expect(mapOne(s, { kControlChange, 0, cc, 90 }, out) == 0, "the first message of a knob only tells where it stands", k);
        expect(mapOne(s, { kControlChange, 0, cc, 93 }, out) == 1 && out.type == kControlChange && out.d1 == 40 + k && out.d2 == 67, "a knob turns its dial by what it moved", k, out.d2);
        expect(mapOne(s, { kControlChange, 0, cc, 89 }, out) == 1 && out.d2 == 60, "and back", k, out.d2);
        expect(mapOne(s, { kControlChange, 0, cc, 1 }, out) == 0, "a jump, as after a restart or another MAP, turns nothing", k);
        mapOne(s, { kControlChange, 0, cc, 0 }, out);
        expect(mapOne(s, { kControlChange, 0, cc, 0 }, out) == 1 && out.d2 < 64, "at its lower end it still turns down", k, out.d2);
        mapOne(s, { kControlChange, 0, 123, 0 }, out);
        expect(mapOne(s, { kControlChange, 0, cc, 20 }, out) == 0, "after its all-notes-off a knob's place is unknown again", k);
        for (uint8_t v : { 50, 98, 127 }) mapOne(s, { kControlChange, 0, cc, v }, out);
        expect(mapOne(s, { kControlChange, 0, cc, 127 }, out) == 1 && out.d2 > 64, "at its upper end it still turns up", k, out.d2);
    }
    for (int k = 0; k < 128; k++) expect(mapOne(s, { kNoteOn, 0, (uint8_t)k, 77 }, out) == 1 && out.channel == kApcKeybedChannel && out.d1 == k && out.d2 == 77, "SMKSYNTH keys play their own notes", k);
    expect(mapOne(s, { kControlChange, 0, 20, 50 }, out) == 1 && out.d1 == kApcLpSlopeCc, "fader 1 is LP slope");
    expect(mapOne(s, { kControlChange, 0, 21, 50 }, out) == 1 && out.d1 == kApcSynthModulationCc, "fader 2 is synth modulation");
    expect(mapOne(s, { kControlChange, 0, 22, 50 }, out) == 1 && out.d1 == kApcTouchedLoopVolumeCc && out.d2 == 50, "fader 3 is the last touched loop's volume");
    expect(mapOne(s, { kControlChange, 0, 23, 50 }, out) == 1 && out.d1 == kApcAllLoopsVolumeCc && out.d2 == 50, "fader 4 is the volume of all loops");
    expect(mapOne(s, { kControlChange, 0, 64, 127 }, out) == 1 && out.d1 == kSustainCc && out.d2 == 127, "the pedal is sustain");
    expect(mapOne(s, { kPitchBend, 0, 0, 64 }, out) == 1 && out.d1 == kApcAbsolutePitchCc && out.d2 == 64, "the pitch wheel bends");
    for (uint8_t ch = 0; ch < 16; ch++) for (uint8_t cc : { 120, 123 }) expect(mapOne(s, { kControlChange, ch, cc, 0 }, out) == 0, "entering or leaving MIDI MODE presses nothing", ch, cc);
    for (uint8_t ch = 1; ch < 16; ch++) if (ch != 9) for (uint8_t d = 0; d < 128; d++) for (uint8_t type : { kNoteOn, kControlChange })
        expect(mapOne(s, { type, ch, d, 0 }, out) == 0 && mapOne(s, { type, ch, d, 90 }, out) == 0, "its parts B to D and other key channels reach nothing here", ch, d);
    mapOne(s, { kControlChange, 0, 119, 127 }, out);
    mapOne(s, { kControlChange, 0, 123, 0 }, out);
    expect(s.page() == 1 && mapOne(s, { kNoteOn, 9, 42, 90 }, out) == 1 && out.d1 == 12, "all notes off lets a held page go when its release was lost", s.page());
    expect(mapOne(s, { kControlChange, 0, 119, 0 }, out) == 0 && s.page() == 1, "the late release changes nothing");
    expect(mapOne(s, { kControlChange, 0, 1, 0 }, out) == 0 && mapOne(s, { kControlChange, 0, 1, 0 }, out) == 1, "the wheel's zero that comes with it leaves the modulation alone, a real one does not");
    DeliberateClear clear;
    const MidiMsg play{ kNoteOn, kApcPadChannel, kApcBtnClearAllNote, 127 }, playUp{ kNoteOff, kApcPadChannel, kApcBtnClearAllNote, 0 };
    expect(clear.swallows(4, play, false, 1000) && clear.swallows(4, playUp, false, 500000) && !clear.waits(), "a short press never clears all");
    expect(clear.swallows(4, play, false, 1000) && !clear.takeDue(1000 + DeliberateClear::kHoldMicros - 1) && clear.takeDue(1000 + DeliberateClear::kHoldMicros) && !clear.waits(), "a held one does, once");
    expect(!clear.takeTap(), "a hold is no tap");
    expect(clear.swallows(4, play, false, 5000000) && clear.swallows(4, { kNoteOff, play.channel, play.d1, 0 }, false, 5100000) && clear.takeTap() && !clear.takeTap() && !clear.waits(), "a short tap on CLEAR ALL is told apart, once");
    expect(clear.swallows(4, play, false, 9000000) && clear.swallows(4, { kNoteOff, play.channel, play.d1, 0 }, false, 9900000) && !clear.takeTap(), "a hold let go early does nothing");
    const MidiMsg turn{ kControlChange, kApcPadChannel, kApcPlayedDialTurnFirstCc, 70 }, stop{ kNoteOn, kApcPadChannel, kApcBtnStopAllNote, 100 };
    expect(!clear.aimsAt(4, turn) && clear.swallows(4, play, false, 20000000) && clear.aimsAt(4, turn) && clear.aimsAt(4, turn) && !clear.waits() && !clear.takeDue(40000000), "a knob turned under CLEAR ALL goes back to base, and nothing is cleared");
    expect(clear.aimsAt(4, stop) && clear.swallows(4, { kNoteOff, play.channel, play.d1, 0 }, false, 20200000) && !clear.takeTap() && clear.aimsAt(4, { kNoteOff, stop.channel, stop.d1, 0 }) && !clear.aimsAt(4, stop), "it ends with CLEAR ALL, and no release leaks");
    const MidiMsg undo{ kNoteOn, kApcPadChannel, (uint8_t)kApcUndoNote, 100 };
    expect(clear.swallows(4, undo, false, 50000000) && !clear.clearsWhenDue() && !clear.takeDue(60000000) && clear.aimsAt(4, turn) && clear.swallows(4, { kNoteOff, undo.channel, undo.d1, 0 }, false, 61000000) && !clear.takeTap(), "a held UNDO brings to base as well, however long, and never clears");
    expect(!clear.swallows(4, playUp, false, 2000000), "and its release passes");
    expect(!clear.swallows(4, play, true, 1000) && !clear.waits(), "with SHIFT it is undo, at once");
    clear.swallows(4, play, false, 1000);
    clear.forget(5);
    expect(clear.waits(), "another keyboard leaving changes nothing");
    clear.forget(4);
    expect(!clear.waits(), "its own keyboard leaving cancels it");
    const ControllerProfile* found[kMaxProfilesPerCard] = {};
    expect(profilesForIdentity("1209:0001", "Felucca", found, kMaxProfilesPerCard) == 1 && found[0] == &p, "SMKSYNTH found by its USB name");
    expect(profilesForIdentity("1209:0001", "", found, kMaxProfilesPerCard) == 0, "its USB id is a shared test id and proves nothing");
    expect(&bleProfileFor("SMKSYNTH") == &p && bleNameHasProfile("SMKSYNTH") && blePasskeyByName("SMKSYNTH") < 0, "SMKSYNTH found by its Bluetooth name, without a passkey");
    expect(lineNamesAny(" 2 [Felucca        ]: USB-Audio - Felucca", kKeyboardsWithAudio), "its USB sound card is left out of the audio choice");
    ControllerSurface again(p);
    again.resumePage(3);
    expect(again.page() == 1, "a held page never outlives its keyboard", again.page());
}

struct GuardedKeyboard {
    OwnSequencerGuard guard;
    std::vector<std::pair<MidiMsg, int64_t>> heard;
    int abandoned = 0;
    int64_t now = 1000000;

    explicit GuardedKeyboard(const ControllerProfile& p) : guard(p) {}
    size_t send(const MidiMsg& m, int64_t afterMicros = 1000) {
        now += afterMicros;
        heard.clear();
        guard.take(m, now, [&] { abandoned++; }, [&](const MidiMsg& out, int64_t at) { heard.push_back({ out, at }); });
        return heard.size();
    }
    void transport(uint8_t b) { guard.tempoByte(b, now += 1000); }
    bool pressIsTaken(uint8_t channel, uint8_t note) {
        const int64_t struck = now + 1000;
        const bool waited = send({ kNoteOn, channel, note, 90 }) == 0;
        const bool proven = send({ kChannelPressure, channel, 20, 0 }, 12000) == 1;
        return waited && proven && heard[0].first.type == kNoteOn && heard[0].first.d1 == note && heard[0].first.d2 == 90 && heard[0].second == struck;
    }
};

static void smk420HasTwoNames() {
    const ControllerProfile& p = linkedKeyboardProfile();
    const ControllerProfile* found[kMaxProfilesPerCard];
    for (const char* name : { "SMK-420", "SMK420", "SMK-420 1A2B", "SMK37 Instrument" }) {
        expect(&bleProfileFor(name) == &p && blePasskeyByName(name) == 123456, "our keyboard is known over Bluetooth by its new and its old name", 0);
        expect(profilesForIdentity("1209:0001", name, found, kMaxProfilesPerCard) == 1 && found[0] == &p, "and over USB", 0);
    }
    expect(&bleProfileFor("SMK-37 Pro_BLE") != &p, "the factory keyboard stays itself", 0);
}

static void everythingTheSmk420SendsIsHeard() {
    ControllerSurface s(linkedKeyboardProfile());
    const auto arrives = [&](uint8_t type, int channel, int number) {
        const MidiMsg raw{ type, (uint8_t)(channel - 1), (uint8_t)number, 127 };
        MidiMsg out[ControllerSurface::kMaxOut];
        const MapRoute route = routeOnTheMap(raw, out[0]);
        const bool heard = route == MapRoute::Mapped || (route == MapRoute::AsPlayed && s.map(raw, out) == 1);
        expect(heard, "every number in docs/SMK37-LINK.md arrives", channel, number);
    };
    for (int note = 36; note <= 63; note++) arrives(kNoteOn, 10, note);
    for (int note = 0; note < 128; note++) arrives(kNoteOn, 13, note);
    arrives(kPitchBend, 13, 0);
    arrives(kControlChange, 13, 1);
    arrives(kControlChange, 13, kSustainCc);
    for (int cc = 0; cc <= 49; cc++) arrives(kControlChange, 15, cc);
    for (int cc : { 112, 113, 114 }) arrives(kControlChange, 15, cc);
    for (int note : { 1, 2 }) arrives(kNoteOn, 15, note);
    for (int note : { 95, 81, 94, 91, 88, 93, 64, 65, 66, 98, 82, 83, 84, 85, 86, 70, 71, 110, 109, 105, 106, 111, 0, 1, 8, 9, 16, 17, 24, 25, 32, 33 }) arrives(kNoteOn, 16, note);
    for (int note = 40; note <= 47; note++) arrives(kNoteOn, 16, note);
    for (int note = 113; note <= 127; note++) arrives(kNoteOn, 16, note);
    for (int cc = 20; cc <= 56; cc++) arrives(kControlChange, 16, cc);
    for (int cc = 70; cc <= 73; cc++) arrives(kControlChange, 16, cc);
}

static void smk37OpenPadsNeedPressure() {
    const ControllerProfile& p = byName("M-VAVE SMK37 OPEN");
    constexpr uint8_t padChannels[3] = { 9, 6, 5 };
    for (uint8_t ch : padChannels) {
        GuardedKeyboard k(p);
        for (int note = 0; note < 128; note++) {
            expect(k.send({ kNoteOn, ch, (uint8_t)note, 127 }) == 0 && k.send({ kNoteOff, ch, (uint8_t)note, 0 }, 2000000) == 0, "a key played on a pad track presses nothing, however long it is held", ch, note);
        }
        for (int note = 48; note < 88; note++) {
            expect(k.pressIsTaken(ch, (uint8_t)note), "a pad's pressure proves the press, which keeps its own time and velocity", ch, note);
            k.send({ kChannelPressure, ch, 0, 0 });
            expect(k.send({ kNoteOff, ch, (uint8_t)note, 0 }) == 1 && k.heard[0].first.type == kNoteOff, "a proven pad releases once", ch, note);
            expect(k.send({ kNoteOff, ch, (uint8_t)note, 0 }) == 0, "a second release is nothing", ch, note);
        }
        k.send({ kNoteOn, ch, 78, 90 });
        expect(k.send({ kChannelPressure, ch, 40, 0 }, OwnSequencerGuard::kPressureProvesWithinMicros + 1) == 0, "pressure long after a note does not prove it", ch);
        k.send({ kNoteOff, ch, 78, 0 });
        k.send({ kChannelPressure, ch, 0, 0 });
        k.send({ kNoteOn, ch, 50, 90 });
        k.send({ kNoteOn, ch, 78, 90 }, 85000);
        expect(k.send({ kChannelPressure, ch, 40, 0 }, 5000) == 0, "late pressure does not press another note instead", ch);
        k.send({ kNoteOff, ch, 50, 0 });
        k.send({ kNoteOff, ch, 78, 0 });
        k.send({ kChannelPressure, ch, 0, 0 });
        k.send({ kNoteOn, ch, 48, 90 });
        expect(k.send({ kChannelPressure, ch, 0, 0 }) == 0, "pressure zero proves nothing", ch);
        expect(k.send({ kChannelPressure, (uint8_t)(ch == 9 ? 6 : 9), 50, 0 }) == 0, "another channel's pressure proves nothing here", ch);
        expect(k.send({ kChannelPressure, ch, 50, 0 }) == 1, "the pad itself is proven", ch);
        for (uint8_t note : { 78, 54, 60 }) {
            expect(k.send({ kNoteOn, ch, note, 127 }) == 0 && k.send({ kChannelPressure, ch, (uint8_t)(51 + note % 9), 0 }) == 0, "with a pad held, no key or pattern note presses anything, however the pressure moves", ch, note);
            expect(k.send({ kNoteOff, ch, note, 0 }, 1300000) == 0, "nor erases when held", ch, note);
        }
        k.send({ kChannelPressure, ch, 0, 0 });
        expect(k.send({ kNoteOff, ch, 48, 0 }) == 1, "the held pad releases", ch);
        k.send({ kNoteOn, ch, 78, 90 });
        k.send({ kNoteOn, ch, 50, 90 }, 30000);
        expect(k.send({ kChannelPressure, ch, 50, 0 }) == 0, "a key just before a pad: neither is guessed", ch);
        k.send({ kChannelPressure, ch, 0, 0 });
        k.send({ kNoteOff, ch, 78, 0 });
        k.send({ kNoteOff, ch, 50, 0 });
        for (uint8_t note = 48; note < 56; note++) {
            expect(k.pressIsTaken(ch, note), "a roll with releases counts every pad", ch, note);
            k.send({ kChannelPressure, ch, 0, 0 });
            k.send({ kNoteOff, ch, note, 0 });
        }
        expect(k.pressIsTaken(ch, 79), "SHIFT is a pad like any other", ch);
        for (int note = 0; note < 128; note++) {
            if (note == 79) continue;
            const bool undoOrSynth = note == 74 || note == 78 || (note == 54 && ch != 9);
            expect(k.send({ kNoteOn, ch, (uint8_t)note, 90 }) == (undoOrSynth ? 1u : 0u), "with SHIFT held only PLAY, which undoes, and CLOUD pass", ch, note);
            k.send({ kNoteOff, ch, (uint8_t)note, 0 });
        }
        expect(k.send({ kNoteOn, ch, 74, 90 }) == 1, "SHIFT is still held", ch);
        const int abandonedBefore = k.abandoned;
        expect(k.send({ kControlChange, ch, 120, 0 }) == 2 && k.heard[0].first.type == kNoteOff && k.heard[1].first.type == kNoteOff && k.abandoned == abandonedBefore + 1, "all sound off releases the held pads and first drops their hold gestures", ch);
        expect(k.send({ kNoteOff, ch, 74, 0 }) == 0 && k.pressIsTaken(ch, 50), "a pad works again after a recovery", ch);
    }

    GuardedKeyboard connectedWhilePlaying(p);
    int pressed = 0;
    for (int step = 0; step < 512; step++) for (uint8_t ch : padChannels) {
        const uint8_t note = (uint8_t)(48 + step % 40);
        pressed += (int)connectedWhilePlaying.send({ kNoteOn, ch, note, 100 }, 40000);
        pressed += (int)connectedWhilePlaying.send({ kNoteOff, ch, note, 0 }, 40000);
    }
    expect(pressed == 0, "patterns press nothing when no Start was ever seen", pressed);

    GuardedKeyboard k(p);
    expect(k.send({ kNoteOn, 4, 60, 90 }) == 1 && k.heard[0].second == k.now, "the keys on track 5 sound at once");
    k.transport(kTransportStart);
    expect(k.send({ kNoteOff, 4, 60, 0 }) == 1, "a key held before its sequencer started still releases");
    expect(k.send({ kNoteOn, 4, 61, 90 }) == 0, "its running sequencer plays nothing on track 5");
    expect(k.pressIsTaken(9, 48), "a pad still works while its sequencer runs");
    k.send({ kChannelPressure, 9, 0, 0 });
    k.send({ kNoteOff, 9, 48, 0 });
    k.send({ kNoteOn, 9, 60, 90 });
    k.send({ kNoteOn, 9, 49, 90 });
    expect(k.send({ kChannelPressure, 9, 30, 0 }) == 0, "a pad struck on top of a pattern note is refused rather than guessed");
    k.transport(kTransportStop);
    expect(k.send({ kControlChange, 9, 120, 0 }) == 0 && k.send({ kNoteOn, 4, 62, 90 }) == 0, "a Stop from a port recovery does not count as a stop");
    k.transport(kTransportStop);
    expect(k.send({ kNoteOn, 4, 62, 90 }, 200000) == 1, "the keys are back once it stops");
    expect(k.send({ kControlChange, 4, 120, 0 }) == 1 && k.heard[0].first.d1 == 62 && k.heard[0].first.type == kNoteOff, "a recovery cannot leave a synth note hanging");
    expect(k.send({ kControlChange, 5, 7, 50 }) == 1 && k.send({ kPitchBend, 4, 0, 70 }) == 1 && k.send({ kControlChange, 4, 64, 0 }) == 1, "faders, wheels and the pedal pass");

    GuardedKeyboard factory(byName("M-VAVE SMK-37 PRO"));
    factory.transport(kTransportStart);
    expect(factory.send({ kNoteOn, 9, 36, 90 }) == 1 && factory.send({ kChannelPressure, 9, 30, 0 }) == 1 && factory.send({ kControlChange, 0, 120, 1 }) == 1, "a controller without its own sequencer passes everything at once");
}

static void smkDee() {
    const ControllerProfile& p = byName("M-VAVE SMK-37 SMK-dee");
    const int loopers[16] = { 2, 3, 4, 5, 10, 11, 12, 13, 18, 19, 20, 21, 26, 27, 28, 29 };
    const int bankB[3][16] = {
        { 34, 35, 36, 37, 81, 64, 91, 98, 82, 83, 84, 85, 86, 70, 71, 93 },
        { 0, 8, 16, 24, 32, 65, 91, 98, 1, 9, 17, 25, 33, 66, 88, 87 },
        { 67, 68, 69, 7, kApcKeyboardPatternNote, 6, 91, 98, 30, 38, 14, 22, 15, 23, 31, 39 },
    };
    const uint8_t faderFor[3] = { 10, 64, 120 };
    ControllerSurface s(p);
    MidiMsg out{};
    bool reached[128] = {};
    for (uint8_t pageFaderCc : { 73, 77 }) for (int page = 2; page >= 0; page--) {
        expect(mapOne(s, { kControlChange, 0, pageFaderCc, faderFor[page] }, out) == 0 && s.page() == page + 1, "SMK-dee fader 4 picks what pad bank B does, in either fader bank", page, s.page());
        for (int pad = 0; pad < 16; pad++) {
            const uint8_t a = (uint8_t)(36 + (pad + 8) % 16), b = (uint8_t)(52 + (pad + 8) % 16);
            expect(mapOne(s, { kNoteOn, 9, a, 33 }, out) == 1 && out.channel == kApcPadChannel && out.d1 == loopers[pad] && out.d2 == 33, "SMK-dee pad bank A is always the loopers", page, pad);
            expect(mapOne(s, { kNoteOff, 9, a, 0 }, out) == 1 && out.type == kNoteOff && out.d1 == loopers[pad], "and releases", page, pad);
            expect(mapOne(s, { kNoteOn, 9, b, 33 }, out) == 1 && out.channel == kApcPadChannel && out.d1 == bankB[page][pad] && out.d2 == 127, "SMK-dee pad bank B press", page, pad);
            expect(mapOne(s, { kNoteOff, 9, b, 0 }, out) == 1 && out.type == kNoteOff && out.d1 == bankB[page][pad], "SMK-dee pad bank B release", page, pad);
            reached[loopers[pad]] = reached[bankB[page][pad]] = true;
        }
    }
    for (int note = 0; note < 128; note++) {
        const MidiMsg m{ kNoteOn, kApcPadChannel, (uint8_t)note, 127 };
        if (apcHandled(m) && std::string(apcShort(m.type, m.channel, m.d1)) != "-") expect(reached[note], "every grid action is on an SMK-dee pad", note);
    }
    for (int k = 0; k < 16; k++) {
        const uint8_t cc = (uint8_t)(20 + k);
        expect(mapOne(s, { kControlChange, 0, cc, 66 }, out) == 0, "the first message of an SMK-dee knob only tells where it stands", k);
        expect(mapOne(s, { kControlChange, 0, cc, 68 }, out) == 1 && out.d1 == (k < 8 ? 102 + k : 70 + k - 8) && out.d2 == 66, "knob bank A turns the eight fixed dials, bank B the station's", k, out.d2);
        for (uint8_t v : { 100, 127 }) mapOne(s, { kControlChange, 0, cc, v }, out);
        expect(mapOne(s, { kControlChange, 0, cc, 127 }, out) == 1 && out.d2 > 64, "at its upper end it still turns up", k, out.d2);
    }
    for (uint8_t bank : { 70, 74 }) {
        expect(mapOne(s, { kControlChange, 0, (uint8_t)(bank + 1), 50 }, out) == 1 && out.d1 == kApcAllLoopsVolumeCc && out.d2 == 50, "SMK-dee fader 2 is the volume of all loops", bank);
        expect(mapOne(s, { kControlChange, 0, (uint8_t)(bank + 2), 50 }, out) == 1 && out.d1 == kApcTouchedLoopVolumeCc && out.d2 == 50, "SMK-dee fader 3 is the last touched loop's volume", bank);
    }
    for (uint8_t slope : { 70, 74 }) expect(mapOne(s, { kControlChange, 0, slope, 50 }, out) == 1 && out.d1 == kApcLpSlopeCc, "SMK-dee fader 1 is LP slope", slope);
    for (uint8_t ch = 0; ch < 16; ch++) if (ch != 9) {
        expect(mapOne(s, { kNoteOn, ch, 60, 77 }, out) == 1 && out.channel == kApcKeybedChannel && out.d1 == 60 && out.d2 == 77, "SMK-dee keys play on any channel but the pads'", ch);
        mapOne(s, { kNoteOff, ch, 60, 0 }, out);
        expect(mapOne(s, { kPitchBend, ch, 0, 64 }, out) == 1 && out.d1 == kApcAbsolutePitchCc, "its pitch wheel bends", ch);
        expect(mapOne(s, { kControlChange, ch, 1, 0 }, out) == 1 && out.d1 == kApcSynthModulationCc, "its mod wheel modulates", ch);
    }
    expect(s.mayLoseReleases() && !s.pagesAreHeld(), "a slip on clear all is held back, and the page stays");
    const ControllerProfile* found[kMaxProfilesPerCard] = {};
    expect(profilesForIdentity("1209:0001", "Melodee FM-1", found, kMaxProfilesPerCard) == 1 && found[0] == &p, "SMK-dee found by its USB name");
    expect(&bleProfileFor("SMK-dee 1A2B") == &p && blePasskeyByName("SMK-dee 1A2B") < 0, "SMK-dee found by its Bluetooth name, without a passkey");
    expect(lineNamesAny(" 2 [FM1            ]: USB-Audio - Melodee FM-1", kKeyboardsWithAudio), "its USB sound card is left out of the audio choice");
}

static void anyBluetoothKeyboard() {
    const ControllerProfile& p = bleProfileFor("Stage Piano 88");
    expect(&p == &bluetoothMidiProfile() && !bleNameHasProfile("Stage Piano 88"), "a keyboard nobody knows gets the map for any keyboard");
    ControllerSurface s(p);
    MidiMsg out{};
    for (uint8_t ch = 0; ch < 16; ch++) {
        expect(mapOne(s, { kNoteOn, ch, 60, 77 }, out) == 1 && out.channel == kApcKeybedChannel && out.d1 == 60 && out.d2 == 77, "its keys play on every channel", ch);
        mapOne(s, { kNoteOff, ch, 60, 0 }, out);
        expect(mapOne(s, { kPitchBend, ch, 0, 64 }, out) == 1 && out.d1 == kApcAbsolutePitchCc, "its pitch wheel bends", ch);
        for (int cc = 0; cc < 128; cc++) {
            const int count = mapOne(s, { kControlChange, ch, (uint8_t)cc, 127 }, out);
            const bool plays = cc == 1 || cc == kSustainCc;
            expect(count == (plays ? 1 : 0) && (!plays || (out.type == kControlChange && out.d1 == (cc == 1 ? kApcSynthModulationCc : kSustainCc))), "the wheel and the pedal play, no other control does anything", ch, cc);
        }
        for (int program = 0; program < 128; program++) expect(mapOne(s, { 0xC0, ch, (uint8_t)program, 0 }, out) == 0, "a program change does nothing", ch, program);
    }
    expect(bleTaughtName(p, "Stage|Piano 88") == "Stage?Piano 88" && bleTaughtName(byName("M-VAVE SMK-37 SMK-dee"), "SMK-dee 1A2B") == "M-VAVE SMK-37 SMK-dee", "what is taught belongs to the one keyboard, or to the known model");
}

static void smkDeePlaysUsOnlyInItsControllerMode() {
    using Mode = TwoModeKeyboard::Mode;
    const ControllerProfile& p = byName("M-VAVE SMK-37 SMK-dee");
    constexpr MidiMsg loopPad{ kNoteOn, 9, 36, 90 }, trackNote{ kNoteOn, 1, 60, 90 }, keyOnOne{ kNoteOn, 0, 60, 90 }, keyMoved{ kNoteOn, 12, 60, 90 }, knob{ kControlChange, 0, 20, 64 };
    auto allNotesOff = [](GuardedKeyboard& k, std::initializer_list<int> channels) { k.now += 1000000; for (int ch : channels) k.send({ kControlChange, (uint8_t)ch, 123, 0 }, 1000); k.now += 60000; };
    auto entersControllerMode = [&](GuardedKeyboard& k, int channel) { allNotesOff(k, { channel, channel, channel, channel }); };
    auto stops = [&](GuardedKeyboard& k) { allNotesOff(k, { 0, 1, 2, 3, 4, 5, 6, 7, 9 }); };
    auto release = [](MidiMsg pressed) { pressed.type = kNoteOff; pressed.d2 = 0; return pressed; };

    GuardedKeyboard fresh(p);
    fresh.transport(kClockPulse);
    expect(fresh.send(keyOnOne) == 0 && fresh.send(trackNote) == 0 && fresh.send(loopPad) == 0 && fresh.send({ kPitchBend, 0, 0, 90 }) == 0, "just connected, it may be playing its own synth: nothing sounds here and no loop is touched");
    for (uint8_t ch = 0; ch < 16; ch++) fresh.send({ kNoteOn, ch, 60, 90 });
    expect(fresh.guard.twoModes().mode() == Mode::Unknown, "no note proves its controller mode, its extra tracks may use any channel");
    expect(fresh.send(knob) == 1 && fresh.send(loopPad) == 1 && fresh.send(keyOnOne) == 1, "a knob only sends in its controller mode, so it opens everything");

    GuardedKeyboard k(p);
    entersControllerMode(k, 0);
    k.transport(kClockPulse);
    for (int note = 0; note < 128; note++) expect(k.send({ kNoteOn, 0, (uint8_t)note, 1 }) == 1 && k.send({ kNoteOff, 0, (uint8_t)note, 0 }) == 1, "while its sequence stands still every key plays, on channel 1 too", note);
    k.send(keyOnOne);
    k.transport(kTransportStart);
    expect(k.send(release(keyOnOne)) == 1, "a key held as its sequence starts still releases");
    for (uint8_t ch = 0; ch < 12; ch++) if (ch != 9) expect(k.send({ kNoteOn, ch, 60, 90 }) == 0, "its running sequence and its extra tracks play nothing here", ch);
    expect(k.send(keyMoved) == 1 && k.send(loopPad) == 1 && k.send({ kPitchBend, 0, 0, 90 }) == 1, "moved keys, pads and wheels play beside it");
    for (uint8_t ch = 0; ch < 12; ch++) expect(k.send({ kNoteOff, ch, 60, 0 }) == 0, "and its pattern lets go of no held key", ch);
    expect(k.send(release(keyMoved)) == 1 && k.send(release(keyMoved)) == 0, "only the player does, once");

    for (bool stopByteFirst : { true, false }) {
        k.transport(kTransportStart);
        if (stopByteFirst) k.transport(kTransportStop);
        stops(k);
        if (!stopByteFirst) k.transport(kTransportStop);
        k.transport(kClockPulse);
        expect(k.guard.twoModes().mode() == Mode::PlaysUs && k.send(keyOnOne) == 1 && k.send(loopPad) == 1 && k.send({ kNoteOn, 4, 62, 90 }) == 1, "its STOP is never a switch, and at rest the keys play on whatever channel they are", stopByteFirst);
    }
    k.send(keyMoved);
    k.now += 100000;
    MidiMsg otherChannel = release(keyMoved);
    otherChannel.channel = 5;
    k.transport(kClockPulse);
    expect(k.send(otherChannel) == 1, "a key let go after its channel was changed still releases");

    allNotesOff(k, { 0, 1, 2, 3 });
    expect(k.send(keyOnOne) == 0 && k.send(trackNote) == 0 && k.send(keyMoved) == 0 && k.guard.twoModes().mode() == Mode::ItsOwnSynth, "back in its synth mode its notes stay its own");
    for (uint8_t ch = 0; ch < 16; ch++) for (uint8_t type : { kNoteOn, kPitchBend }) expect(k.send({ type, ch, 40, 90 }) == 0, "nothing at all passes in its synth mode", ch);
    stops(k);
    expect(k.guard.twoModes().mode() == Mode::ItsOwnSynth, "a stop there changes nothing");
    entersControllerMode(k, 6);
    k.transport(kTransportStart);
    expect(k.send(keyMoved) == 1 && k.send({ kNoteOn, 6, 60, 90 }) == 0, "the way back is heard at once");
    allNotesOff(k, { 0, 1, 2, 9 });
    entersControllerMode(k, 0);
    expect(k.send(loopPad) == 0, "drums routed to the pads' channel press no loop while they run");
    k.transport(kTransportStop);
    expect(k.send(loopPad) == 1, "and the pads are back when they stop");

    GuardedKeyboard sounds(p);
    for (int load = 0; load < 12; load++) sounds.send({ kControlChange, 0, 123, 0 }, 30000);
    expect(sounds.guard.twoModes().mode() == Mode::Unknown, "browsing its sounds is not a switch");

    GuardedKeyboard met(p);
    entersControllerMode(met, 0);
    met.transport(kClockPulse);
    met.send(trackNote);
    expect(met.send(keyOnOne, 100000) == 0, "another track's note shows a sequence that ran before we met");
    met.now += 5000000;
    met.transport(kClockPulse);
    expect(met.send(keyOnOne) == 1, "and once the tracks rest the keys are back");

    GuardedKeyboard following(p);
    entersControllerMode(following, 0);
    expect(following.send(keyOnOne) == 0 && following.send(trackNote) == 0, "when it does not lead nobody says whether its sequence runs, so channels 1 to 12 stay its own");
    expect(following.send(keyMoved) == 1, "and the moved keys play");
    following.guard.toggleKeyboardPattern();
    expect(following.guard.twoModes().patternWanted(), "the pattern pad asks for its pattern");
    stops(following);
    expect(!following.guard.twoModes().patternWanted() && following.guard.twoModes().mode() == Mode::PlaysUs, "stopped on the keyboard, the pad starts it with one press again");
    for (int stop = 0; stop < 3; stop++) {
        stops(following);
        expect(following.send(keyOnOne) == 0 && following.send(loopPad) == 1 && following.send(keyMoved) == 1, "however often it stops without a word, pads and moved keys play on", stop);
    }

    GuardedKeyboard again(p);
    entersControllerMode(again, 0);
    again.transport(kTransportStart);
    GuardedKeyboard oneTrack(p);
    oneTrack.now = again.now;
    oneTrack.guard.resumeModes(again.guard.twoModes(), oneTrack.now);
    for (int beat = 0; beat < 40; beat++) {
        oneTrack.transport(kClockPulse);
        expect(oneTrack.send(keyOnOne, 500000) == 0, "a one-track pattern that ran through the gap stays out", beat);
    }
    oneTrack.transport(kTransportStop);
    expect(oneTrack.send(keyOnOne) == 1, "until it stops");
    GuardedKeyboard onUsbToo(p);
    onUsbToo.now = again.now;
    onUsbToo.guard.shareModes(again.guard.twoModes());
    onUsbToo.now += 6000000;
    onUsbToo.transport(kClockPulse);
    expect(onUsbToo.send(keyOnOne) == 0 && onUsbToo.send(loopPad) == 1, "plugged in by USB beside the radio, it is known to run");

    GuardedKeyboard drums(p);
    allNotesOff(drums, { 0, 1, 2, 9 });
    entersControllerMode(drums, 0);
    expect(drums.send(loopPad) == 1, "at rest the pads play");
    drums.guard.toggleKeyboardPattern();
    expect(drums.send(loopPad) == 0, "drums on the pads' channel stay out while they follow our clock");
    GuardedKeyboard drumsBack(p);
    drumsBack.now = drums.now;
    drumsBack.guard.resumeModes(drums.guard.twoModes(), drumsBack.now);
    for (int beat = 0; beat < 20; beat++) expect(drumsBack.send(loopPad, 500000) == 0, "and after a gap in the radio", beat);

    GuardedKeyboard backOnOne(p);
    entersControllerMode(backOnOne, 0);
    backOnOne.transport(kClockPulse);
    backOnOne.send(keyMoved);
    backOnOne.send(release(keyMoved));
    expect(backOnOne.send(keyOnOne) == 1, "keys moved away and back to channel 1 play");

    GuardedKeyboard returned(p);
    returned.now = again.now;
    returned.guard.resumeModes(again.guard.twoModes(), returned.now);
    returned.transport(kClockPulse);
    expect(returned.send(loopPad) == 1 && returned.send(keyOnOne) == 0, "after a short gap in the radio the pads play on, and a pattern that ran is not heard");
    returned.now += 5000000;
    returned.transport(kClockPulse);
    expect(returned.send(keyOnOne) == 1, "a stop missed in the gap does not silence the keys for good");
}

static void smkDeeKeysOnAnyChannel() {
    const ControllerProfile& p = byName("M-VAVE SMK-37 SMK-dee");
    constexpr MidiMsg knob{ kControlChange, 0, 20, 64 };
    auto on = [](int ch, int note) { return MidiMsg{ kNoteOn, (uint8_t)ch, (uint8_t)note, 90 }; };
    auto off = [](int ch, int note) { return MidiMsg{ kNoteOff, (uint8_t)ch, (uint8_t)note, 0 }; };
    auto pulses = [](GuardedKeyboard& k, int n) { for (int i = 0; i < n; i++) { k.now += 19000; k.transport(kClockPulse); } };
    for (int ch = 1; ch < 12; ch++) {
        if (ch == 9) continue;
        GuardedKeyboard bent(p);
        bent.send(knob);
        bent.transport(kClockPulse);
        bent.send({ kPitchBend, (uint8_t)ch, 0, 70 });
        expect(bent.send(on(ch, 60)) == 1 && bent.send(off(ch, 60)) == 1, "the pitch wheel tells where the keys are, and they play at once", ch);
        for (int i = 0; i < 9; i++) expect(bent.send(on(0, 60)) == 1 && bent.send(off(0, 60)) == 1, "moved back to channel 1 they play on", ch, i);
        bent.send({ kPitchBend, (uint8_t)ch, 0, 70 });
        expect(bent.send(on(ch, 60)) == 1 && bent.send(off(ch, 60)) == 1, "and away again", ch);
        bent.transport(kTransportStart);
        bent.send({ kPitchBend, (uint8_t)ch, 0, 64 });
        expect(bent.send(on(ch, 60)) == 0, "while its sequence runs the wheel opens nothing", ch);

        GuardedKeyboard late(p);
        late.send(knob);
        late.transport(kClockPulse);
        expect(late.send(on(ch, 60)) == 0, "a note before the wheel may be a pattern's", ch);
        late.send({ kPitchBend, (uint8_t)ch, 0, 70 });
        for (int beat = 0; beat < 20; beat++) {
            late.transport(kClockPulse);
            expect(late.send(on(ch, 60), 500000) == 0, "so a pattern on the keys' channel stays out after the wheel moved", ch, beat);
        }
        for (int i = 0; i < 5; i++) { late.now += 1000000; late.transport(kClockPulse); }
        expect(late.send(on(ch, 60)) == 1 && late.send(off(ch, 60)) == 1 && late.send(on(ch, 62)) == 1, "and after four seconds of rest the keys play", ch);

        GuardedKeyboard rested(p);
        rested.send(knob);
        pulses(rested, TwoModeKeyboard::kQuietPulsesProveRest - 1);
        expect(rested.send(on(ch, 60)) == 0, "just short of four quiet bars it stays shut", ch);
        pulses(rested, TwoModeKeyboard::kQuietPulsesProveRest);
        expect(rested.send(on(ch, 60)) == 1, "four bars without a note prove that its sequence rests", ch);
    }
    GuardedKeyboard runs(p);
    runs.send(knob);
    for (int bar = 0; bar < 40; bar++) {
        pulses(runs, 96);
        expect(runs.send(on(1, 60)) == 0, "a pattern that was running when it connected never proves itself at rest", bar);
        runs.send(off(1, 60));
    }
    GuardedKeyboard gaps(p);
    gaps.send(knob);
    pulses(gaps, 300);
    gaps.now += 3000000;
    pulses(gaps, 300);
    expect(gaps.send(on(1, 60)) == 0, "bars with a hole in the clock count anew");

    GuardedKeyboard repeats(p);
    repeats.send(knob);
    repeats.transport(kTransportStop);
    repeats.send(on(0, 60));
    expect(repeats.send(on(0, 60)) == 2 && repeats.heard[0].first.type == kNoteOff && repeats.heard[1].first.type == kNoteOn, "a key whose release NOTE REPEAT swallowed ends and plays when it is pressed again");
    expect(repeats.send(off(0, 60)) == 1 && repeats.send(off(0, 60)) == 0, "and is let go once");
    repeats.send(on(0, 62));
    expect(repeats.send(on(3, 62)) == 2 && repeats.heard[0].first.channel == 0 && repeats.heard[0].first.type == kNoteOff && repeats.heard[1].first.channel == 3, "also after the keys were moved");
    expect(repeats.send(off(3, 62)) == 1 && repeats.send(off(0, 62)) == 0, "and leaves nothing held on the old channel");
    repeats.send(on(9, 36));
    expect(repeats.send(on(9, 36)) == 1, "a pad is never let go by a second press, so no loop is touched");
}

struct SmkDeeOverRadio {
    const ControllerProfile& profile = byName("M-VAVE SMK-37 SMK-dee");
    InputEdges edges;
    ModesAcrossLinks modes;
    std::unique_ptr<OwnSequencerGuard> guard;
    std::unique_ptr<ControllerSurface> surface;
    int source = InputEdges::kNoSource;
    int64_t now = 1000000;
    std::vector<MidiMsg> played;

    SmkDeeOverRadio() { connect(); }
    void connect() {
        guard = std::make_unique<OwnSequencerGuard>(profile);
        surface = std::make_unique<ControllerSurface>(profile);
        source = edges.open();
        modes.resume(profile, *guard, now);
    }
    void drop() {
        played.clear();
        modes.leave(profile, *guard, now);
        edges.close(source, [&](const MidiMsg& m) { played.push_back(m); });
        guard.reset();
    }
    void transport(uint8_t b) { guard->tempoByte(b, now += 1000); }
    void clockFor(int pulses) { for (int i = 0; i < pulses; i++) { now += 19000; transport(kClockPulse); } }
    int send(const MidiMsg& in) {
        now += 1000;
        played.clear();
        guard->take(in, now, [] {}, [&](const MidiMsg& heard, int64_t) {
            MidiMsg out[ControllerSurface::kMaxOut];
            const int n = surface->map(heard, out);
            for (int i = 0; i < n; i++) if (edges.admit(source, out[i], InputEdges::laneOf(heard))) played.push_back(out[i]);
        });
        return (int)played.size();
    }
    int count(uint8_t type) const { return (int)std::count_if(played.begin(), played.end(), [type](const MidiMsg& m) { return m.type == type; }); }
};

static void smkDeeLosesTheRadioWhilePlaying() {
    constexpr MidiMsg knob{ kControlChange, 0, 20, 64 };
    auto on = [](int ch, int note) { return MidiMsg{ kNoteOn, (uint8_t)ch, (uint8_t)note, 90 }; };
    auto off = [](int ch, int note) { return MidiMsg{ kNoteOff, (uint8_t)ch, (uint8_t)note, 0 }; };
    for (const bool sequenceRuns : { false, true }) {
        const int keys = sequenceRuns ? 12 : 0;
        SmkDeeOverRadio k;
        k.send(knob);
        k.transport(sequenceRuns ? kTransportStart : kTransportStop);
        for (int drop = 0; drop < 3; drop++) {
            k.transport(kClockPulse);
            for (int note : { 60, 64, 67 }) expect(k.send(on(keys, note)) == 1, "a chord plays", note, drop);
            expect(k.send(on(9, 36)) == 1, "with a loop pad", sequenceRuns, drop);
            k.drop();
            expect(k.count(kNoteOff) == 4 && k.played.size() == 4, "the link drops: three keys and a pad are let go, each once", (int)k.played.size(), drop);
            k.now += 2000000;
            k.connect();
            for (int note : { 60, 64, 67 }) expect(k.send(off(keys, note)) == 0, "a release that comes after the return ends nothing twice", note, drop);
            expect(k.send(off(9, 36)) == 0, "nor does the pad's", sequenceRuns, drop);
            k.transport(kClockPulse);
            for (int ch = 0; sequenceRuns && ch < 9; ch++) expect(k.send(on(ch, 50)) == 0 && k.send(off(ch, 50)) == 0, "its running pattern stays out after the return", ch, drop);
            expect(k.send(on(keys, 60)) == 1 && k.send(off(keys, 60)) == 1, "the keys play again without a knob", sequenceRuns, drop);
            expect(k.send(on(9, 37)) == 1 && k.send(off(9, 37)) == 1, "and so do the pads", sequenceRuns, drop);
            k.now += 5000000;
        }
    }
    SmkDeeOverRadio away;
    away.send(knob);
    away.send(on(9, 36));
    away.drop();
    away.now += ModesAcrossLinks::kOutlivesLinkMicros + 1;
    away.connect();
    away.transport(kClockPulse);
    expect(away.send(on(9, 36)) == 0 && away.send(on(12, 60)) == 0, "away longer than ten seconds it may have been switched off: nothing plays");
    away.send(knob);
    expect(away.send(on(9, 36)) == 1 && away.send(on(12, 60)) == 1, "until a knob moves");
    for (const int64_t absence : { (int64_t)2000000, ModesAcrossLinks::kOutlivesLinkMicros + 1, (int64_t)600000000 }) for (int drops = 1; drops <= 2; drops++) {
        SmkDeeOverRadio k;
        k.send(knob);
        expect(k.send(on(9, 44)) == 1, "a pad starts recording a loop", (int)(absence / 1000000), drops);
        for (int drop = 0; drop < drops; drop++) {
            k.drop();
            k.now += absence;
            k.connect();
        }
        k.guard->finishesRecordings([](const MidiMsg& pad) { return pad.d1 == 44; });
        const bool longAway = absence >= ModesAcrossLinks::kOutlivesLinkMicros;
        expect(k.send(off(9, 44)) == 0, "the late release does nothing", (int)(absence / 1000000), drops);
        if (longAway) expect(k.send(on(9, 45)) == 0 && k.send(on(0, 60)) == 0, "after a long absence another pad starts nothing", drops);
        expect(k.send(on(9, 44)) == 1 && k.send(off(9, 44)) == 1, "the pad of the loop that records finishes it, however long the link was away", (int)(absence / 1000000), drops);
    }
    SmkDeeOverRadio itsOwn;
    itsOwn.drop();
    itsOwn.now += ModesAcrossLinks::kOutlivesLinkMicros + 1;
    itsOwn.connect();
    itsOwn.guard->finishesRecordings([](const MidiMsg&) { return true; });
    expect(itsOwn.send(on(9, 44)) == 0, "a keyboard that never played the MC-420 finishes nothing");
}

static void keyboardFollowsOurClock() {
    ClockTimeline line;
    line.valid = true;
    line.bpm = 125.0;
    line.atMicros = 0;
    line.beat = 0.3;
    KeyboardClock clock;
    std::vector<std::pair<int64_t, uint8_t>> sent;
    bool wanted = false, stoppedByItself = false;
    int64_t now = 0;
    auto runUntil = [&](int64_t end) {
        for (; now < end; now = std::max(now + 1, clock.nextWakeMicros()))
            clock.serve(now, line, 5000, wanted, stoppedByItself, [&](const uint8_t* m, size_t n, int64_t late) {
                expect(late >= 0 && late < 1000 && m[n - 1] == 0xF8, "every message ends in a pulse and knows how late it is");
                sent.push_back({ now, m[0] });
            });
    };
    auto count = [&](uint8_t b) { return (int)std::count_if(sent.begin(), sent.end(), [b](const auto& s) { return s.second == b; }); };
    runUntil(4000000);
    expect(sent.front().second == 0xFC && count(0xFC) == 1 && count(0xFA) == 0, "it is told to follow, and nothing starts by itself");
    expect(std::abs((int)sent.size() - 200) <= 2, "24 pulses a beat", (int)sent.size());
    wanted = true;
    runUntil(8000000);
    expect(count(0xFA) == 1, "the pad starts it once", count(0xFA));
    for (const auto& s : sent) if (s.second == 0xFA) {
        const double pulse = line.pulseAt(s.first + 5000);
        expect(std::fabs(pulse / 96.0 - std::round(pulse / 96.0)) < 0.01, "on a bar");
    }
    wanted = false;
    const int64_t asked = now;
    runUntil(9000000);
    expect(count(0xFC) == 2 && std::count_if(sent.begin(), sent.end(), [&](const auto& s) { return s.second == 0xFC && s.first >= asked && s.first < asked + 25000; }) == 1, "and stops it at once");
    wanted = true;
    runUntil(13000000);
    wanted = false;
    stoppedByItself = true;
    sent.clear();
    runUntil(14000000);
    expect(count(0xFC) == 0 && sent.size() > 40, "stopped on the keyboard, it is not stopped again under the player's next chord");
    wanted = true;
    stoppedByItself = false;
    runUntil(18000000);
    expect(count(0xFA) == 1, "and the pad starts it with one press", count(0xFA));
    sent.clear();
    line.valid = false;
    runUntil(18500000);
    expect(sent.empty(), "without a tempo it is sent nothing");
}

static void smk37Open() {
    const ControllerProfile& p = byName("M-VAVE SMK37 OPEN");
    struct Layer { uint8_t channel, firstNote; int wanted[16]; };
    const Layer loopers{ 9, 48, { 2, 3, 4, 5, 10, 11, 12, 13, 18, 19, 20, 21, 26, 27, 28, 29 } };
    const Layer perform{ 6, 48, { 34, 35, 36, 37, 81, 64, 91, 98, 82, 83, 84, 85, 86, 70, 71, 93 } };
    const Layer arrange{ 5, 48, { 0, 8, 16, 24, 32, 65, 91, 98, 1, 9, 17, 25, 33, 66, 88, 87 } };
    Layer sound{ 9, 72, { 67, 68, 69, 7, 81, 6, 91, 98, 30, 38, 14, 22, 15, 23, 31, 39 } };
    std::vector<Layer> layers{ loopers, perform, arrange, sound };
    for (uint8_t ch : { 6, 5 }) { sound.channel = ch; layers.push_back(sound); }
    ControllerSurface s(p);
    MidiMsg out{};
    bool reached[128] = {};
    for (size_t l = 0; l < layers.size(); l++) for (int pad = 0; pad < 16; pad++) {
        const Layer& layer = layers[l];
        const uint8_t note = (uint8_t)(layer.firstNote + pad);
        expect(mapOne(s, { kNoteOn, layer.channel, note, 33 }, out) == 1 && out.type == kNoteOn && out.channel == kApcPadChannel && out.d1 == layer.wanted[pad] && out.d2 == (l ? 127 : 33), "SMK37 OPEN pad press", (int)l, pad + 1);
        expect(mapOne(s, { kNoteOff, layer.channel, note, 0 }, out) == 1 && out.type == kNoteOff && out.d1 == layer.wanted[pad], "SMK37 OPEN pad release", (int)l, pad + 1);
        reached[layer.wanted[pad]] = true;
    }
    for (int note = 0; note < 128; note++) {
        const MidiMsg m{ kNoteOn, kApcPadChannel, (uint8_t)note, 127 };
        if (note != kApcKeyboardPatternNote && apcHandled(m) && std::string(apcShort(m.type, m.channel, m.d1)) != "-") expect(reached[note], "every grid action is on an SMK37 OPEN pad", note);
    }
    for (int k = 0; k < 128; k++) expect(mapOne(s, { kNoteOn, 4, (uint8_t)k, 77 }, out) == 1 && out.channel == kApcKeybedChannel && out.d1 == k && out.d2 == 77, "SMK37 OPEN keys on track 5 play their own notes at every octave", k);
    const uint8_t faderChannel[4] = { 4, 5, 6, 9 };
    for (int k = 0; k < 4; k++) expect(mapOne(s, { kControlChange, faderChannel[k], 7, 99 }, out) == 1 && out.channel == 0 && out.d1 == fxSlot(k) && out.d2 == 99, "SMK37 OPEN fader of tracks 5 to 8 is its dial", k);
    expect(mapOne(s, { kControlChange, 4, 64, 127 }, out) == 1 && out.d1 == kSustainCc && out.d2 == 127, "SMK37 OPEN pedal is sustain");
    expect(mapOne(s, { kPitchBend, 4, 0, 64 }, out) == 1 && out.d1 == kApcAbsolutePitchCc && out.d2 == 64, "SMK37 OPEN pitch wheel bends");
    expect(mapOne(s, { kControlChange, 4, 1, 0 }, out) == 1 && out.d1 == kApcSynthModulationCc, "SMK37 OPEN mod wheel at rest never bends the pitch");
    for (uint8_t ch = 0; ch < 16; ch++) {
        expect(mapOne(s, { kChannelPressure, ch, 80, 0 }, out) == 0, "SMK37 OPEN pad pressure is dropped", ch);
        expect(mapOne(s, { kControlChange, ch, 120, 0 }, out) == 0, "SMK37 OPEN all-sound-off is no control of ours", ch);
        const bool given = ch == 4 || ch == 5 || ch == 6 || ch == 9;
        if (given) continue;
        for (uint8_t d = 0; d < 128; d++) for (uint8_t type : { kNoteOn, kNoteOff, kControlChange, kPitchBend })
            expect(mapOne(s, { type, ch, d, 90 }, out) == 0, "tracks 1 to 4 are the keyboard's own and reach nothing here", ch, d);
    }

    MidiParser parser;
    int messages = 0;
    for (uint8_t b : { 0xF8, 0xFA, 0xF8, 0xF8, 0xFB, 0xF2, 0x10, 0x20, 0xF8, 0xFC, 0xFE }) { MidiMsg m{}; if (parser.feed((uint8_t)b, m)) messages++; }
    expect(messages == 0, "its clock, start, continue, stop and song position never become a message", messages);

    const ControllerProfile* found[kMaxProfilesPerCard] = {};
    for (const char* name : { "SMK37 Open", "SMK37 Pro Open", "SMK37 Elite Open" }) expect(profilesForIdentity("ffff:0001", name, found, kMaxProfilesPerCard) == 1 && found[0] == &p, "open firmware found by card name", 0, 0, name);
    expect(profilesForIdentity("3654:7756", "", found, kMaxProfilesPerCard) == 1 && found[0] == &p, "open firmware found by USB id");
    for (const char* name : { "SMK37 Pro Open_BLE", "SMK37 Elite Open_BLE" })
        expect(&bleProfileFor(name) == &p && bleNameHasProfile(name) && blePasskeyByName(name) < 0, "open firmware found by Bluetooth name, no passkey guessed", 0, 0, name);
    for (const char* name : { "SMK-37 Pro_BLE", "SMK-37 Elite_BLE" }) expect(&bleProfileFor(name) != &p, "the factory firmware keeps its own profile", 0, 0, name);
    for (const char* line : { " 2 [Open           ]: USB-Audio - SMK37 Open" }) expect(lineNamesAny(line, kKeyboardsWithAudio), "its USB sound card is left out of the audio choice", 0, 0, line);
}

static void printLayouts() {
    std::printf("# Controller layouts\n\n"
        "Generated by `controller-profile-harness --layouts` from `src/control/controller_tables.h` and `src/control/controller_registry.h`; CI fails if this file drifts from the tables.\n\n"
        "Every controller is detected by its USB id (`/proc/asound/cardN/usbid`), falling back to its card name in `/proc/asound/cards`. Each recognised controller is opened at the same time, so a grid and a keyboard can be used together. Its messages are rewritten to the APC Key 25 message the looper already handles, and the APC LED state is redrawn on its own LEDs in its own colours.\n\n"
        "## Shared layouts\n\n"
        "**8x8 grids** (APC mini, Launchpads, Push): the bottom five rows are the APC Key 25 grid exactly, so a pad does the same thing on every grid. Row 6 is the perform row. Rows 7 and 8 are a keyboard in fourths starting at middle C, C pads white and the rest blue, a held key green.\n\n"
        "```\n"
        "row 8  keys  F4 ..                                      (a fourth above row 7)\n"
        "row 7  keys  C4 C#4 D4 D#4 E4 F4 F#4 G4\n"
        "row 6  SHIFT  sustain  clip-export  stop-all  clear-all  live  oct-  oct+\n"
        "row 5  preset9 preset10 looper17 looper18 looper19 looper20 -        shuffle4\n"
        "row 4  preset7 preset8  looper13 .. looper16                 -        shuffle3\n"
        "row 3  preset5 preset6  looper9  .. looper12                 input2   shuffle2\n"
        "row 2  preset3 preset4  looper5  .. looper8                  input1   metronome/shuffle1\n"
        "row 1  preset1 preset2  looper1  .. looper4                  quant    gate-mod\n"
        "```\n\n"
        "The top or track buttons are the APC track buttons (live, sample rec, drum rec, DUB, BUILD, CLOUD, half speed, double speed). The scene buttons are microrepeat 1/1 to 1/16, then stop all, clear all and clip export.\n\n"
        "**16-pad controllers with LEDs** (Launchkey) have two pages. Page 1 holds loopers 1-16. Page 2 holds loopers 17-20, live, the three FX banks, sustain, clip export, stop all, clear all and microrepeat. The page button lights while page 2 is up. The Launchkey MK2 has a third page (presets, input routing, shuffle) and moves sustain, export, stop and clear to its transport.\n\n"
        "**Banked pad controllers** (MPD218, nanoPAD2) use the device's own banks: bank A loopers 1-16, bank B loopers 17-20 and the functions, bank C the presets and grid functions.\n\n"
        "**Keyboards** play the keybed, their pitch wheel is the centre-sprung bend, and their sustain pedal is the sustain pedal.\n\n"
        "LED colours: green playing, red recording (blinking), yellow paused, white held. Devices without hardware blink blink in software at 2 Hz.\n");
    for (const ControllerProfile& p : kProfiles) {
        std::printf("\n## %s\n\n", p.name);
        std::printf("- USB id: %s\n", p.usbIds[0] ? p.usbIds : "(none)");
        std::printf("- card name match: %s\n", p.cardNames);
        std::printf("- port: %d\n", p.subdevice);
        std::printf("- layout: %s\n", p.layout);
        std::printf("- LED feedback: %s\n", p.led.proto == LedProto::None ? "none" : p.led.proto == LedProto::ApcRaw ? "APC velocities" : p.led.proto == LedProto::Sysex ? "SysEx per pad" : "note/CC velocity");
        std::printf("- status: %s\n", p.witnessed ? "witnessed on hardware" : "UNWITNESSED: table from public documentation, capture a real unit before relying on it");
        if (!p.rowCount) continue;
        std::printf("\n| page | message | does |\n| --- | --- | --- |\n");
        for (const MessageRow& m : messageRows(p)) std::printf("| %s | %s | %s |\n", m.page.c_str(), m.message.c_str(), m.does.c_str());
    }
}

int main(int argc, char** argv) {
    bool wrong = false;
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--layouts")) { printLayouts(); return 0; }
        if (!std::strcmp(argv[i], "--wrong-expectation")) wrong = true;
    }
    everyControllerLetsGo(); everyLightGoesOut();
    parser(); apcPassthrough(); mpkMiniMk3(); registry(); everyProfile(); gridLayouts();
    launchpadX(); launchpadMk1(); fire(); nanoKontrol2Leds(); relativeAndTrigger(); pages(); triggerXform();
    apc40Mk2(); launchkeyMk2(); releaseFollowsPress(); smk37(); smkSynth(); smkDee(); anyBluetoothKeyboard(); smkDeePlaysUsOnlyInItsControllerMode(); smkDeeKeysOnAnyChannel(); smkDeeLosesTheRadioWhilePlaying(); keyboardFollowsOurClock(); smk37Open(); smk420HasTwoNames(); everythingTheSmk420SendsIsHeard(); smk37OpenPadsNeedPressure();
    if (wrong) expect(mpkPadApcNote(0) == 99, "negative control: pad 1 expected on the wrong note");
    std::printf("controller-profile: %d checks, %d failed, %zu profiles\n", g_checked, g_failed, kProfileCount);
    return g_failed == 0 ? 0 : 1;
}
