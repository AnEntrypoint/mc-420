#include "controller_labels.h"
#include "controller_panels.h"
#include "dial_turn.h"
#include "hold_table.h"
#include "keyboard_map.h"
#include "loop_strip.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace aloop;

namespace {

constexpr int kUnit = 46;

std::string esc(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '&') o += "&amp;";
        else if (c == '<') o += "&lt;";
        else if (c == '>') o += "&gt;";
        else if (c == '"') o += "&quot;";
        else o += c;
    }
    return o;
}

std::string slug(const std::string& s) {
    std::string o;
    for (char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) o += c;
        else if (c >= 'A' && c <= 'Z') o += (char)(c - 'A' + 'a');
        else if (!o.empty() && o.back() != '-') o += '-';
    }
    while (!o.empty() && o.back() == '-') o.pop_back();
    return o;
}

std::string brandOf(const ControllerProfile& p) {
    const std::string n = p.name;
    if (n.rfind("Push", 0) == 0) return "Ableton";
    const std::string id = p.usbIds;
    if (id.rfind("09e8", 0) == 0) return "Akai Professional";
    if (id.rfind("1235", 0) == 0) return "Novation";
    if (id.rfind("0944", 0) == 0) return "Korg";
    if (id.rfind("1c75", 0) == 0) return "Arturia";
    if (id.rfind("4353", 0) == 0) return "M-VAVE";
    if (id.rfind("1397", 0) == 0) return "Behringer";
    if (id.rfind("2982", 0) == 0) return "Ableton";
    if (id.rfind("13b2", 0) == 0) return "Alesis";
    if (id.rfind("0763", 0) == 0) return "M-Audio";
    if (id.rfind("17cc", 0) == 0) return "Native Instruments";
    if (id.rfind("2467", 0) == 0) return "Nektar";
    if (id.rfind("0582", 0) == 0) return "Roland";
    if (n.find("KeyStep") != std::string::npos) return "Arturia";
    for (const char* b : { "Nektar", "Roland", "Native Instruments", "Donner" }) if (n.find(b) != std::string::npos) return b;
    return "Other";
}

const char* categoryClass(Category c) {
    switch (c) {
    case Category::Looper: return "looper";
    case Category::Preset: return "preset";
    case Category::Modifier: return "mod";
    case Category::Transport: return "transport";
    case Category::FxBank: return "fxbank";
    case Category::Knob: return "knob";
    case Category::Keys: return "keys";
    case Category::Grid: return "gridfn";
    case Category::Repeat: return "repeat";
    case Category::Internal: return "internal";
    default: return "unmapped";
    }
}

const char* shapeClass(Shape s) {
    switch (s) {
    case Shape::Pad: return "pad";
    case Shape::Button: return "btn";
    case Shape::Knob: return "knobs";
    case Shape::Fader: return "fader";
    case Shape::Keys: return "keybed";
    default: return "strip";
    }
}

struct Device {
    std::string name;
    std::string brand;
    std::vector<const ControllerProfile*> ports;
};

const ControllerProfile* profileForPort(const Device& d, int port) {
    for (const ControllerProfile* p : d.ports) if (p->subdevice == port) return p;
    return d.ports.front();
}

int pageFor(int page) {
    return page >= 1 ? page : 1;
}

struct Rendered { std::string shortText, longText; Category cat; };

Rendered renderControl(const Device& d, const View& v, const Control& c) {
    const ControllerProfile& p = *profileForPort(d, c.port);
    MidiMsg in{ c.type, c.ch, c.d1, 127 };
    if (c.shape == Shape::Knob || c.shape == Shape::Fader) in.d2 = 64;
    if (c.type == kPitchBend) { in.d1 = 0; in.d2 = 64; }
    char raw[48];
    if (c.type == kPitchBend) std::snprintf(raw, sizeof raw, "pitch bend ch %d", c.ch + 1);
    else std::snprintf(raw, sizeof raw, "%s %d ch %d", isNoteType(c.type) ? "note" : "cc", c.d1, c.ch + 1);
    MidiMsg onTheMap;
    if (p.followsTheMap && routeOnTheMap(in, onTheMap) == MapRoute::Mapped) return { c.text, std::string(raw) + " -> " + c.text, Category::Knob };
    if (c.shape == Shape::Keys) {
        int k = 0;
        const ProfileRow* row = p.passthrough ? nullptr : matchRow(p, pageFor(v.page), in, k);
        if (p.passthrough || (row && row->outChannel == kApcKeybedChannel)) return { c.text, c.text + " -> keybed", Category::Keys };
        return { c.text, c.text + " (not mapped)", Category::Unmapped };
    }
    if (p.passthrough) {
        const std::string s = apcShort(in.type, in.channel, in.d1);
        return { c.text.empty() ? s : c.text, std::string(raw) + " -> " + apcLabel(in.type, in.channel, in.d1), apcCategory(in.type, in.channel, in.d1) };
    }
    int k = 0;
    const ProfileRow* row = matchRow(p, pageFor(v.page), in, k);
    if (!row) return { c.text.empty() ? "-" : c.text, std::string(raw) + " -> not mapped", Category::Unmapped };
    if (row->xform == Xform::Page) {
        const std::string t = row->outFirst ? "PAGE " + std::to_string(row->outFirst) : "PAGE";
        return { t, std::string(raw) + " -> " + (row->outFirst ? "show page " + std::to_string(row->outFirst) : "toggle page 1/2"), Category::Internal };
    }
    if (row->xform == Xform::PageNext || row->xform == Xform::PagePrev) {
        const bool next = row->xform == Xform::PageNext;
        return { next ? "PAGE+" : "PAGE-", std::string(raw) + " -> " + (next ? "next" : "previous") + " page (cycles 1-" + std::to_string(pageCountOf(p)) + ")", Category::Internal };
    }
    if (row->xform == Xform::PageHold) return { "PAGE " + std::to_string(row->outFirst), std::string(raw) + " -> page " + std::to_string(row->outFirst) + " while held", Category::Internal };
    if (row->xform == Xform::PageFader) return { "PADS", std::string(raw) + " -> pad page 1-" + std::to_string(row->outFirst) + " by position", Category::Internal };
    if (row->xform == Xform::OctaveDown || row->xform == Xform::OctaveUp) {
        const bool up = row->xform == Xform::OctaveUp;
        return { up ? "OCT+" : "OCT-", std::string(raw) + " -> octave " + (up ? "up" : "down") + " (grid keys)", Category::Internal };
    }
    const uint8_t d1 = row->outFixed ? row->outFirst : (uint8_t)(row->outFirst + k);
    const std::string rel = (row->xform == Xform::Relative2s || row->xform == Xform::RelativeSigned || row->xform == Xform::RelativeOffset || row->xform == Xform::EndlessAbsolute) ? " (endless)" : "";
    const std::string s = c.text.empty() ? apcShort(row->outType, row->outChannel, d1) : c.text + " " + apcShort(row->outType, row->outChannel, d1);
    return { s, std::string(raw) + " -> " + apcLabel(row->outType, row->outChannel, d1) + rel, apcCategory(row->outType, row->outChannel, d1) };
}

struct Target { char kind; int number; };

Target dialOrCc(uint8_t type, uint8_t channel, uint8_t d1) {
    if (isNoteType(type)) return channel == kApcKeybedChannel ? Target{ 'k', d1 } : Target{ 'n', d1 };
    for (int dial = 0; dial < kFxKnobCount; dial++) if (kFxKnobCcNumbers[dial] == d1) return { 'd', dial };
    const DialTurn turn = dialTurnOf(MidiMsg{ type, channel, d1, 64 });
    if (turn.set != DialSet::None) return { 'd', turn.dial };
    return { 'c', d1 };
}

Target targetOf(const Device& d, const View& v, const Control& c) {
    const ControllerProfile& p = *profileForPort(d, c.port);
    const MidiMsg in{ c.type, c.ch, c.d1, 64 };
    if (c.shape == Shape::Keys) return renderControl(d, v, c).cat == Category::Keys ? Target{ 'k', c.d1 } : Target{ '-', 0 };
    if (p.passthrough) return dialOrCc(in.type, in.channel, in.d1);
    MidiMsg onTheMap;
    if (p.followsTheMap && routeOnTheMap(in, onTheMap) == MapRoute::Mapped) return dialOrCc(onTheMap.type, onTheMap.channel, onTheMap.d1);
    int k = 0;
    const ProfileRow* row = matchRow(p, pageFor(v.page), in, k);
    if (!row) return { '-', 0 };
    if (isInternalXform(row->xform)) return { 'p', row->outFirst };
    return dialOrCc(row->outType, row->outChannel, row->outFixed ? row->outFirst : (uint8_t)(row->outFirst + k));
}

std::string holdsJson() {
    std::ostringstream o;
    for (const HoldRow& row : kHoldTable) {
        char colour[8];
        std::snprintf(colour, sizeof colour, "#%06x", (unsigned)row.colour);
        o << (row.held == kHoldTable[0].held ? "\n" : ",\n") << "{\"name\":\"" << row.name << "\",\"button\":" << (int)row.button << ",\"colour\":\"" << colour << "\",\"returns\":" << (row.returns ? "true" : "false")
          << ",\"keys\":" << (row.keys == KeysMeanwhile::AsAlways ? "false" : "true") << ",\"dials\":[";
        for (int d = 0; d < kDialsOfAHold; d++) {
            const HoldDialRow& dial = row.dials[d];
            o << (d ? "," : "") << "{\"picture\":" << (int)dial.picture << ",\"name\":\"" << dial.name << "\"";
            if (dial.travel == Travel::BothWaysFromTheMiddle) o << ",\"both\":true";
            if (dial.travel == Travel::WholeSteps) o << ",\"steps\":[" << dial.first.back << "," << dial.first.forward << "]";
            if (row.held == Hold::Loop && isASend((LoopValue)d)) o << ",\"follows\":true";
            o << "}";
        }
        o << "]}";
    }
    return o.str();
}

std::string panelsJson(const std::vector<Device>& devices) {
    std::ostringstream o;
    o << "{\"shelf\":{\"firstSound\":" << kFirstSoundNumber << ",\"firstKit\":" << kFirstKitNumber << ",\"soundHold\":" << (int)Hold::Live << ",\"kitHold\":" << (int)Hold::Drum << ",\"families\":[";
    for (int f = 0; f < kShelfFamilies; f++) o << (f ? "," : "") << "{\"name\":\"" << kSoundFamilyNames[f] << "\",\"note\":" << kApcBeatPadNotes[kShelfFamilies - 1 - f] << "}";
    o << "],\"shelves\":[";
    for (int s = 0; s < kSoundShelves; s++) {
        o << (s ? "," : "") << "{\"name\":\"" << kSoundShelfNames[s] << "\",\"note\":" << kApcLooperNote(s) << ",\"families\":[";
        for (int f = 0; f < kShelfFamilies; f++) o << (f ? "," : "") << "\"" << kSoundFamilyNames[s * kShelfFamilies + f] << "\"";
        o << "]}";
    }
    o << "],\"shapes\":[";
    for (int s = 0; s < kSoundShapes; s++) o << (s ? "," : "") << "\"" << kSoundShapeNames[s] << "\"";
    o << "]},\"holds\":[" << holdsJson() << "\n],\"panels\":[";
    for (size_t n = 0; n < devices.size(); n++) {
        const Device& d = devices[n];
        o << (n ? ",\n" : "\n") << "{\"name\":\"" << d.name << "\",\"profiles\":[";
        for (size_t p = 0; p < d.ports.size(); p++) o << (p ? "," : "") << d.ports[p] - kProfiles;
        o << "],\"views\":[";
        const Panel panel = panelFor(d.name);
        for (size_t v = 0; v < panel.views.size(); v++) {
            const View& view = panel.views[v];
            o << (v ? "," : "") << "{\"page\":" << view.page << ",\"controls\":[";
            for (size_t c = 0; c < view.controls.size(); c++) {
                const Control& control = view.controls[c];
                const Target target = targetOf(d, view, control);
                o << (c ? "," : "") << "[" << control.x << "," << control.y << "," << control.w << "," << control.h << ",\"" << shapeClass(control.shape) << "\",\"" << target.kind << "\"," << target.number << "]";
            }
            o << "]}";
        }
        o << "]}";
    }
    o << "\n]}\n";
    return o.str();
}

const char* kStyle = R"CSS(
  * { box-sizing: border-box; border-radius: 0; }
  :root { --ink: #000; --paper: #fff; --muted: #555; }
  body { margin: 0; padding: 16px; background: var(--paper); color: var(--ink); font: 13px/1.35 "Courier New", Courier, monospace; overflow-wrap: anywhere; }
  main { max-width: 1100px; margin: 0 auto; }
  a { color: var(--ink); }
  h1 { font-size: 30px; line-height: 1; margin: 0 0 6px; text-transform: uppercase; letter-spacing: -1px; }
  h2 { font-size: 14px; text-transform: uppercase; margin: 16px 0 6px; border-top: 4px solid var(--ink); padding-top: 4px; }
  h3 { font-size: 12px; text-transform: uppercase; margin: 10px 0 4px; }
  p { margin: 0 0 6px; }
  nav { margin: 0 0 10px; font-size: 12px; }
  table { width: 100%; border-collapse: collapse; border: 3px solid var(--ink); margin: 4px 0; }
  th, td { border: 2px solid var(--ink); padding: 3px 5px; text-align: left; vertical-align: top; }
  th { background: var(--ink); color: var(--paper); text-transform: uppercase; font-size: 11px; }
  .facts td:first-child { width: 160px; font-weight: 700; text-transform: uppercase; }
  .badge { display: inline-block; border: 2px solid var(--ink); padding: 0 5px; font-weight: 700; text-transform: uppercase; font-size: 11px; }
  .badge.warn { background: #ffd84d; }
  .badge.ok { background: #7bd88f; }
  .rule { border: 3px solid var(--ink); padding: 5px 7px; margin: 6px 0; }
  .scroll { overflow-x: auto; border: 3px solid var(--ink); padding: 10px; margin: 6px 0; }
  .panel { position: relative; }
  .c { position: absolute; border: 2px solid var(--ink); display: flex; align-items: center; justify-content: center; text-align: center; font-size: 10px; font-weight: 700; line-height: 1.05; padding: 1px; overflow: hidden; }
  .c.btn { border-radius: 6px; }
  .c.knobs { border-radius: 50%; }
  .c.fader { background-image: linear-gradient(90deg, transparent 44%, var(--ink) 44%, var(--ink) 56%, transparent 56%); }
  .c.keybed { background-image: repeating-linear-gradient(90deg, #fff 0, #fff 14px, var(--ink) 14px, var(--ink) 16px); color: var(--ink); }
  .c.fader span { background: var(--paper); color: var(--ink); padding: 0 2px; border: 2px solid var(--ink); }
  .c.keybed span { background: var(--paper); padding: 1px 4px; border: 2px solid var(--ink); }
  .looper { background: #7bd88f; }
  .preset { background: #ffd84d; }
  .mod { background: var(--ink); color: var(--paper); }
  .transport { background: #ff7a59; }
  .fxbank { background: #b9a3ff; }
  .knob { background: #7fd1ff; }
  .keys { background: #e8f1ff; }
  .gridfn { background: #ffb3d9; }
  .repeat { background: #ffa94d; }
  .internal { background: #c9c9c9; }
  .unmapped { background: repeating-linear-gradient(45deg, #fff 0, #fff 4px, #ddd 4px, #ddd 8px); color: var(--muted); font-weight: 400; }
  .legend { display: flex; flex-wrap: wrap; gap: 6px; margin: 6px 0; }
  .legend span { border: 2px solid var(--ink); padding: 1px 6px; font-size: 11px; font-weight: 700; }
  .cards { display: grid; grid-template-columns: repeat(auto-fill, minmax(240px, 1fr)); gap: 8px; }
  .card { border: 3px solid var(--ink); padding: 6px 8px; display: block; text-decoration: none; }
  .card:hover { background: #f2f2f2; }
  .card b { text-transform: uppercase; display: block; font-size: 13px; }
  .card small { display: block; color: var(--muted); }
  pre { border: 3px solid var(--ink); padding: 6px; overflow-x: auto; font-size: 12px; margin: 6px 0; }
  .foot { margin-top: 16px; font-size: 11px; border-top: 4px solid var(--ink); padding-top: 4px; }
)CSS";

std::string head(const std::string& title) {
    std::ostringstream o;
    o << "<!doctype html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n<title>" << esc(title)
      << "</title>\n<style>" << kStyle << "</style>\n</head>\n<body>\n<main>\n";
    return o.str();
}

const char* kLegend =
    "<div class=\"legend\"><span class=\"looper\">L looper</span><span class=\"preset\">P preset</span><span class=\"mod\">SHIFT / SUS / LIVE</span>"
    "<span class=\"transport\">stop / clear / export</span><span class=\"fxbank\">FX bank</span><span class=\"repeat\">microrepeat / speed</span>"
    "<span class=\"knob\">FX slot / pitch</span><span class=\"gridfn\">quant / gate / input / metronome</span><span class=\"keys\">keys</span>"
    "<span class=\"internal\">page / octave</span><span class=\"unmapped\">not mapped</span></div>\n";

std::string renderView(const Device& d, const View& v) {
    float w = 0, h = 0;
    for (const Control& c : v.controls) { w = std::max(w, c.x + c.w); h = std::max(h, c.y + c.h); }
    std::ostringstream o;
    if (!v.title.empty()) o << "<h3>" << esc(v.title) << "</h3>\n";
    o << "<div class=\"scroll\"><div class=\"panel\" style=\"width:" << (int)(w * kUnit) << "px;height:" << (int)(h * kUnit) << "px\">\n";
    for (const Control& c : v.controls) {
        const Rendered r = renderControl(d, v, c);
        const int pad = 3;
        o << "<div class=\"c " << shapeClass(c.shape) << ' ' << categoryClass(r.cat) << "\" style=\"left:" << (int)(c.x * kUnit) << "px;top:" << (int)(c.y * kUnit)
          << "px;width:" << (int)(c.w * kUnit - pad) << "px;height:" << (int)(c.h * kUnit - pad) << "px\" title=\"" << esc(r.longText) << "\">";
        if (c.shape == Shape::Keys || c.shape == Shape::Fader) o << "<span>" << esc(r.shortText) << "</span>"; else o << esc(r.shortText);
        o << "</div>\n";
    }
    o << "</div></div>\n";
    return o.str();
}

const char* ledText(const ControllerProfile& p) {
    switch (p.led.proto) {
    case LedProto::None: return "none (the device lights its own pads, or has no LEDs the host can drive)";
    case LedProto::ApcRaw: return "APC velocities, as sent by the looper";
    case LedProto::Sysex: return "SysEx per pad, in the device's colours";
    default: break;
    }
    if (p.led.blink == Blink::Software) return "note/CC velocity in the device palette; blink drawn in software at 2 Hz";
    return "note/CC velocity in the device palette; hardware blink";
}

std::string devicePage(const Device& d) {
    std::ostringstream o;
    o << head(d.name + " | aloop controllers");
    o << "<nav><a href=\"../index.html\">manual</a> / <a href=\"index.html\">controllers</a> / " << esc(d.name) << "</nav>\n";
    o << "<h1>" << esc(d.name) << "</h1>\n";
    const ControllerProfile& first = *d.ports.front();
    o << "<p>" << esc(d.brand) << ". " << esc(first.layout) << ".</p>\n";
    o << "<p>" << (first.witnessed ? "<span class=\"badge ok\">witnessed on hardware</span>" : "<span class=\"badge warn\">unwitnessed</span> mapped from public documentation; capture a real unit before relying on it.") << "</p>\n";
    o << "<table class=\"facts\">\n";
    o << "<tr><td>USB id</td><td>" << esc(first.usbIds[0] ? first.usbIds : "(matched by name)") << "</td></tr>\n";
    o << "<tr><td>Card name match</td><td>" << esc(first.cardNames) << "</td></tr>\n";
    o << "<tr><td>Ports</td><td>";
    for (size_t i = 0; i < d.ports.size(); i++) o << (i ? "; " : "") << "port " << (int)d.ports[i]->subdevice << ": " << esc(d.ports[i]->layout);
    o << "</td></tr>\n";
    o << "<tr><td>LED feedback</td><td>" << esc(ledText(first)) << "</td></tr>\n";
    bool init = false;
    for (const ControllerProfile* p : d.ports) init = init || p->initLen;
    o << "<tr><td>At open</td><td>" << (init ? "sends its mode-select message so the host owns the controls and LEDs; the exit message is sent at close" : "nothing to send") << "</td></tr>\n";
    o << "</table>\n";
    const Panel panel = panelFor(d.name);
    o << "<h2>Layout</h2>\n" << kLegend;
    if (!panel.notes.empty()) o << "<div class=\"rule\">" << esc(panel.notes) << "</div>\n";
    for (const View& v : panel.views) o << renderView(d, v);
    o << "<p>Hover a control for its message and what it does.</p>\n";
    for (const ControllerProfile* p : d.ports) {
        if (!p->rowCount) continue;
        o << "<h2>Messages, port " << (int)p->subdevice << "</h2>\n<table><tr><th>page</th><th>message</th><th>does</th></tr>\n";
        for (const MessageRow& m : messageRows(*p)) o << "<tr><td>" << esc(m.page) << "</td><td>" << esc(m.message) << "</td><td>" << esc(m.does) << "</td></tr>\n";
        o << "</table>\n";
    }
    if (first.passthrough) o << "<p>Every message passes through unchanged; see the <a href=\"../index.html\">manual</a> for what each control does.</p>\n";
    o << "<div class=\"foot\">Generated by <code>controller-site</code> from <code>src/control/controller_tables.h</code>. Unmapped messages are dropped.</div>\n</main>\n</body>\n</html>\n";
    return o.str();
}

std::string indexPage(const std::vector<Device>& devices) {
    std::ostringstream o;
    o << head("Controllers | aloop");
    o << "<nav><a href=\"../index.html\">manual</a> / controllers</nav>\n";
    o << "<h1>Controllers</h1>\n";
    o << "<p>Plug in any of these and aloop recognises it by its USB id, or by its name if the id is new. Every recognised controller is opened at once, so a grid and a keyboard play together. Each one is translated to the APC Key 25 controls, and the looper's lights are redrawn on its own LEDs in its own colours.</p>\n";
    o << "<p>" << devices.size() << " controllers. Only the APC Key 25 has been checked on hardware so far; the rest are mapped from the makers' documentation.</p>\n";
    o << "<h2>Shared layouts</h2>\n";
    o << "<div class=\"rule\"><b>8x8 grids</b> (APC mini, Launchpads, Push): the bottom five rows are the APC Key 25 grid, so a pad does the same thing on every grid. Row 6 is the perform row; rows 7-8 are a keyboard in fourths from middle C (C white, other notes blue, held green). Top or track buttons are the APC track buttons; side or scene buttons are microrepeat, then stop all, clear all and clip export.</div>\n";
    o << "<pre>row 8  keys  F4 ..\nrow 7  keys  C4 C#4 D4 D#4 E4 F4 F#4 G4\nrow 6  SHIFT SUS EXPORT STOP CLEAR LIVE OCT- OCT+\nrow 5  P9  P10 L17 L18 L19 L20 -    SH4\nrow 4  P7  P8  L13 L14 L15 L16 -    SH3\nrow 3  P5  P6  L9  L10 L11 L12 IN 2 SH2\nrow 2  P3  P4  L5  L6  L7  L8  IN 1 MET\nrow 1  P1  P2  L1  L2  L3  L4  QUANT AUTO</pre>\n";
    o << "<div class=\"rule\"><b>16 pads with LEDs</b> (Launchkey): page 1 is loopers 1-16; page 2 is loopers 17-20, live, the FX banks, sustain, export, stop, clear and microrepeat. The page button lights on page 2. The Launchkey MK2 has a third page (presets, input routing, shuffle) and moves sustain, export, stop and clear to its transport.</div>\n";
    o << "<div class=\"rule\"><b>Banked pads</b> (MPD218, nanoPAD2, MPK Mini): the device's own banks hold loopers, then functions, then presets.</div>\n";
    o << "<div class=\"rule\"><b>Keyboards</b>: keys play the keybed, the pitch wheel is the centre-sprung bend, the pedal is sustain.</div>\n";
    o << "<div class=\"rule\"><b>LED colours</b>: green playing, red recording, yellow paused, white held. Without hardware blink, blinking is drawn in software.</div>\n";
    std::map<std::string, std::vector<const Device*>> byBrand;
    std::vector<std::string> order;
    for (const Device& d : devices) {
        if (!byBrand.count(d.brand)) order.push_back(d.brand);
        byBrand[d.brand].push_back(&d);
    }
    for (const std::string& b : order) {
        o << "<h2>" << esc(b) << "</h2>\n<div class=\"cards\">\n";
        for (const Device* d : byBrand[b]) {
            const ControllerProfile& f = *d->ports.front();
            o << "<a class=\"card\" href=\"" << slug(d->name) << ".html\"><b>" << esc(d->name) << "</b><small>" << esc(f.layout) << "</small><small>"
              << esc(f.usbIds[0] ? f.usbIds : "matched by name") << " &middot; " << (f.led.proto == LedProto::None ? "no LED feedback" : "LED feedback")
              << " &middot; " << (f.witnessed ? "witnessed" : "unwitnessed") << "</small></a>\n";
        }
        o << "</div>\n";
    }
    o << "<div class=\"foot\">Generated by <code>controller-site</code> from <code>src/control/controller_tables.h</code>. A controller that is not listed opens as a raw APC surface with the control map.</div>\n</main>\n</body>\n</html>\n";
    return o.str();
}

}

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: controller-site <out dir> | --panels\n"); return 2; }
    const std::string dir = argv[1];
    std::vector<Device> devices;
    for (const ControllerProfile& p : kProfiles) {
        const std::string name = deviceName(p);
        Device* found = nullptr;
        for (Device& d : devices) if (d.name == name) found = &d;
        if (!found) { devices.push_back(Device{ name, brandOf(p), {} }); found = &devices.back(); }
        found->ports.push_back(&p);
    }
    if (dir == "--panels") {
        std::fputs(panelsJson(devices).c_str(), stdout);
        return 0;
    }
    int written = 0;
    auto write = [&](const std::string& file, const std::string& body) {
        FILE* f = std::fopen((dir + "/" + file).c_str(), "w");
        if (!f) { std::fprintf(stderr, "cannot write %s/%s\n", dir.c_str(), file.c_str()); std::exit(1); }
        std::fputs(body.c_str(), f);
        std::fclose(f);
        written++;
    };
    for (const Device& d : devices) {
        int unmapped = 0, total = 0;
        for (const View& v : panelFor(d.name).views) for (const Control& c : v.controls) {
            total++;
            if (renderControl(d, v, c).cat == Category::Unmapped) unmapped++;
        }
        if (getenv("CONTROLLER_SITE_REPORT")) std::printf("%-24s %3d controls %3d unmapped\n", d.name.c_str(), total, unmapped);
    }
    write("index.html", indexPage(devices));
    for (const Device& d : devices) write(slug(d.name) + ".html", devicePage(d));
    std::printf("controller-site: %d pages, %zu controllers\n", written, devices.size());
    return 0;
}
