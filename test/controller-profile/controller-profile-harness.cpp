#include "controller_registry.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace aloop;

static int g_failed = 0;
static int g_checked = 0;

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
        if (m.d1 == kApcModWheelCc || m.d1 == kApcAbsolutePitchCc || m.d1 == kApcLpSlopeCc) return true;
        for (int k = 0; k < kFxKnobCount; k++) if (kFxKnobCcNumbers[k] == m.d1) return true;
        return false;
    }
    if (!isNoteType(m.type)) return false;
    const int d = m.d1;
    if (d < kApcRows * kApcCols) return true;
    const int buttons[] = { kApcBtnShift, kApcLiveLedNote, kApcBtnDubFx, kApcBtnGuitarFx, kApcBtnLofiFx, kApcBtnSampleRec, kApcBtnDrumRec,
                            kApcBtnStopAllNote, kApcBtnClearAllNote, kApcBtnRec, kApcBtnHalfSpeed, kApcBtnDoubleSpeed, 82, 83, 84, 85, 86 };
    for (int b : buttons) if (b == d) return true;
    return false;
}

static std::string apcLabel(uint8_t type, uint8_t ch, uint8_t d1) {
    char buf[64];
    if (type == kControlChange && d1 == kSustainCc) return "sustain";
    if (ch == kApcKeybedChannel) { std::snprintf(buf, sizeof buf, "key %d", d1); return buf; }
    if (type == kControlChange) {
        if (d1 == kApcModWheelCc) return "pitch bend (centre-sprung)";
        if (d1 == kApcAbsolutePitchCc) return "absolute pitch";
        if (d1 == kApcLpSlopeCc) return "LP slope";
        for (int k = 0; k < kFxKnobCount; k++) if (kFxKnobCcNumbers[k] == d1) { std::snprintf(buf, sizeof buf, "FX slot %d", k + 1); return buf; }
        std::snprintf(buf, sizeof buf, "cc%d", d1);
        return buf;
    }
    const int row = d1 / kApcCols, col = d1 % kApcCols;
    if (d1 < kApcRows * kApcCols) {
        const int looper = gridLooperIndex(row, col);
        if (looper >= 0) { std::snprintf(buf, sizeof buf, "looper %d", looper + 1); return buf; }
        const int preset = gridPresetIndex(row, col);
        if (preset >= 0) { std::snprintf(buf, sizeof buf, "preset %d", preset + 1); return buf; }
        if (d1 == kApcQuantModePadNote) return "quant mode";
        if (d1 == kApcPadGateMod) return "gate mod";
        if (d1 == kApcInputRoutePadNotes[0]) return "input 1 route";
        if (d1 == kApcInputRoutePadNotes[1]) return "input 2 route";
        for (int g = 0; g < 4; g++) if (d1 == kApcBeatPadNotes[g]) { std::snprintf(buf, sizeof buf, g ? "shuffle %d" : "metronome / shuffle %d", g + 1); return buf; }
        std::snprintf(buf, sizeof buf, "grid %d", d1);
        return buf;
    }
    switch (d1) {
    case kApcBtnShift: return "SHIFT";
    case kApcLiveLedNote: return "live pitch engage";
    case kApcBtnSampleRec: return "sample rec";
    case kApcBtnDrumRec: return "drum rec";
    case kApcBtnDubFx: return "Dub FX bank";
    case kApcBtnGuitarFx: return "Guitar FX bank";
    case kApcBtnLofiFx: return "LofiFx / granulator";
    case kApcBtnHalfSpeed: return "half speed";
    case kApcBtnDoubleSpeed: return "double speed";
    case kApcBtnStopAllNote: return "stop all";
    case kApcBtnClearAllNote: return "clear all";
    case kApcBtnRec: return "clip export";
    default: break;
    }
    if (d1 >= 82 && d1 <= 86) { std::snprintf(buf, sizeof buf, "microrepeat 1/%d", 1 << (d1 - 82)); return buf; }
    std::snprintf(buf, sizeof buf, "note %d", d1);
    return buf;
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
            const bool internal = row.xform == Xform::Page || row.xform == Xform::OctaveDown || row.xform == Xform::OctaveUp;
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
        for (int page = 1; page <= 2; page++) {
            for (size_t r = 0; r < p.rowCount; r++) {
                const ProfileRow& row = p.rows[r];
                if (row.page && row.page != page) continue;
                if (row.xform == Xform::Page || row.xform == Xform::OctaveDown || row.xform == Xform::OctaveUp) continue;
                if (row.inType == kPitchBend) continue;
                ControllerSurface t(p);
                if (page == 2) {
                    for (size_t q = 0; q < p.rowCount; q++) if (p.rows[q].xform == Xform::Page && (p.rows[q].outFirst == 2 || p.rows[q].outFirst == 0)) {
                        MidiMsg press = { isNoteType(p.rows[q].inType) ? kNoteOn : p.rows[q].inType, (uint8_t)(p.rows[q].inChannel < 0 ? 0 : p.rows[q].inChannel), p.rows[q].inFirst, 127 };
                        MidiMsg o[2];
                        t.map(press, o);
                        break;
                    }
                    if (t.page() != 2) break;
                }
                MidiMsg in = { isNoteType(row.inType) ? kNoteOn : row.inType, (uint8_t)(row.inChannel < 0 ? 0 : row.inChannel), row.inLast, 100 };
                MidiMsg o[2];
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
    for (const char* name : { "APC mini", "APC mini mk2", "Launchpad", "Launchpad MK2", "Launchpad X", "Launchpad Mini MK3", "Launchpad Pro", "Launchpad Pro MK3", "Push 2", "Push 1", "APC40 mkII", "APC Key 25 mk2 control", "MPD218", "nanoPAD2", "nanoKONTROL2", "Launch Control XL", "X-TOUCH MINI", "Launchkey MK3 DAW", "Launchkey Mini MK3 DAW" })
        expect(loopersReachable(byName(name)) == kLooperCount, "all 20 loopers reachable", loopersReachable(byName(name)), 0, name);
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
    expect(mapOne(s, { kControlChange, 0, 19, 127 }, out) == 1 && out.d1 == kApcBtnRec, "right column bottom is clip export");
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

static void relativeAndTrigger() {
    const ControllerProfile& p = byName("Push 2");
    ControllerSurface s(p);
    MidiMsg out{};
    expect(mapOne(s, { kControlChange, 0, 71, 5 }, out) == 1 && out.d1 == 48 && out.d2 == 69, "relative encoder clockwise from the centre");
    expect(mapOne(s, { kControlChange, 0, 71, 127 }, out) == 1 && out.d2 == 68, "relative encoder anticlockwise");
    for (int i = 0; i < 40; i++) mapOne(s, { kControlChange, 0, 71, 120 }, out);
    expect(out.d2 == 0, "relative encoder clamps at 0", out.d2);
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

static void triggerXform() {
    ProfileRow rows[] = { ccTrigger(0, 20, kApcBtnShift) };
    ControllerProfile p = makeProfile("t", "", "", 0, rows, 1, noLeds(), nullptr, 0, nullptr, 0, false, false, "");
    ControllerSurface s(p);
    MidiMsg o[2];
    expect(s.map({ kControlChange, 0, 20, 127 }, o) == 2 && o[0].type == kNoteOn && o[1].type == kNoteOff, "a toggle CC becomes press + release");
    expect(s.map({ kControlChange, 0, 20, 0 }, o) == 0, "a toggle CC's off value is ignored");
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
        "The top or track buttons are the APC track buttons (live, sample rec, drum rec, Dub, Guitar, LofiFx, half speed, double speed). The scene buttons are microrepeat 1/1 to 1/16, then stop all, clear all and clip export.\n\n"
        "**16-pad controllers with LEDs** (Launchkey) have two pages. Page 1 holds loopers 1-16. Page 2 holds loopers 17-20, live, the three FX banks, sustain, clip export, stop all, clear all and microrepeat. The page button lights while page 2 is up.\n\n"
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
        for (size_t r = 0; r < p.rowCount; r++) {
            const ProfileRow& row = p.rows[r];
            const char* kind = isNoteType(row.inType) ? "note" : row.inType == kControlChange ? "cc" : row.inType == kPitchBend ? "pitch bend" : "msg";
            char ch[8];
            if (row.inChannel == kAnyChannel) std::snprintf(ch, sizeof ch, "any"); else std::snprintf(ch, sizeof ch, "%d", row.inChannel + 1);
            char msg[48];
            if (row.inType == kPitchBend) std::snprintf(msg, sizeof msg, "pitch bend ch %s", ch);
            else if (row.inFirst == row.inLast) std::snprintf(msg, sizeof msg, "%s %d ch %s", kind, row.inFirst, ch);
            else std::snprintf(msg, sizeof msg, "%s %d-%d ch %s", kind, row.inFirst, row.inLast, ch);
            std::string does;
            switch (row.xform) {
            case Xform::Page: does = row.outFirst ? "page " + std::to_string(row.outFirst) : "toggle page 1/2"; break;
            case Xform::OctaveDown: does = "octave down (grid keys)"; break;
            case Xform::OctaveUp: does = "octave up (grid keys)"; break;
            default:
                if (row.outFixed || row.inFirst == row.inLast) does = apcLabel(row.outType, row.outChannel, row.outFirst);
                else if (row.outChannel == kApcKeybedChannel) does = "keys " + std::to_string(row.outFirst) + "-" + std::to_string(row.outFirst + row.inLast - row.inFirst);
                else {
                    for (int k = 0; k <= row.inLast - row.inFirst; k++) {
                        if (k) does += ", ";
                        does += apcLabel(row.outType, row.outChannel, (uint8_t)(row.outFirst + k));
                    }
                }
                if (row.xform == Xform::Relative2s || row.xform == Xform::RelativeSigned || row.xform == Xform::RelativeOffset) does += " (relative)";
                break;
            }
            std::printf("| %s | %s | %s |\n", row.page ? std::to_string(row.page).c_str() : "all", msg, does.c_str());
        }
    }
}

int main(int argc, char** argv) {
    bool wrong = false;
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--layouts")) { printLayouts(); return 0; }
        if (!std::strcmp(argv[i], "--wrong-expectation")) wrong = true;
    }
    parser(); apcPassthrough(); mpkMiniMk3(); registry(); everyProfile(); gridLayouts();
    launchpadX(); launchpadMk1(); relativeAndTrigger(); pages(); triggerXform();
    if (wrong) expect(mpkPadApcNote(0) == 99, "negative control: pad 1 expected on the wrong note");
    std::printf("controller-profile: %d checks, %d failed, %zu profiles\n", g_checked, g_failed, kProfileCount);
    return g_failed == 0 ? 0 : 1;
}
