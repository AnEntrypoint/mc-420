#include "daw_projects.h"

#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
#include <zlib.h>

namespace aloop {

namespace {

constexpr const char* kFastestGzipMode = "wb1";

bool gzipWriteFile(const std::string& path, const std::string& content) {
    gzFile f = gzopen(path.c_str(), kFastestGzipMode);
    if (!f) return false;
    int written = gzwrite(f, content.data(), (unsigned)content.size());
    int rc = gzclose(f);
    return written == (int)content.size() && rc == Z_OK;
}

std::string xmlEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

std::string buildAbletonAls(const std::vector<std::string>& clipFilenames, int sampleRate) {
    std::string xml;
    xml += "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    xml += "<Ableton MajorVersion=\"5\" MinorVersion=\"11.0_11300\" SchemaChangeCount=\"3\" Creator=\"aloop\" Revision=\"\">\n";
    xml += "  <LiveSet>\n";
    xml += "    <Tracks>\n";
    int trackId = 1;
    for (auto& fname : clipFilenames) {
        std::string escName = xmlEscape(fname);
        xml += "      <AudioTrack Id=\"" + std::to_string(trackId) + "\">\n";
        xml += "        <Name><EffectiveName Value=\"" + escName + "\"/></Name>\n";
        xml += "        <DeviceChain>\n";
        xml += "          <MainSequencer>\n";
        xml += "            <ClipSlotList>\n";
        xml += "              <ClipSlot Id=\"0\">\n";
        xml += "                <ClipSlot>\n";
        xml += "                  <Value>\n";
        xml += "                    <AudioClip Id=\"" + std::to_string(trackId) + "0\" Time=\"0\">\n";
        xml += "                      <SampleRef>\n";
        xml += "                        <FileRef>\n";
        xml += "                          <RelativePath Value=\"" + escName + "\"/>\n";
        xml += "                          <Name Value=\"" + escName + "\"/>\n";
        xml += "                        </FileRef>\n";
        xml += "                        <SampleUsageHint Value=\"0\"/>\n";
        xml += "                        <DefaultDuration Value=\"" + std::to_string(sampleRate) + "\"/>\n";
        xml += "                        <DefaultSampleRate Value=\"" + std::to_string(sampleRate) + "\"/>\n";
        xml += "                      </SampleRef>\n";
        xml += "                      <Name Value=\"" + escName + "\"/>\n";
        xml += "                    </AudioClip>\n";
        xml += "                  </Value>\n";
        xml += "                </ClipSlot>\n";
        xml += "              </ClipSlot>\n";
        xml += "            </ClipSlotList>\n";
        xml += "          </MainSequencer>\n";
        xml += "        </DeviceChain>\n";
        xml += "      </AudioTrack>\n";
        trackId++;
    }
    xml += "    </Tracks>\n";
    xml += "  </LiveSet>\n";
    xml += "</Ableton>\n";
    return xml;
}

}

namespace {

void appendVarInt(std::vector<uint8_t>& buf, uint32_t v) {
    uint8_t stack[5];
    int n = 0;
    do {
        stack[n++] = (uint8_t)(v & 0x7F);
        v >>= 7;
    } while (v != 0);
    for (int i = n - 1; i >= 0; i--) {
        uint8_t b = stack[i];
        if (i > 0) b |= 0x80;
        buf.push_back(b);
    }
}

void appendByteEvent(std::vector<uint8_t>& buf, uint8_t id, uint8_t v) {
    buf.push_back(id);
    buf.push_back(v);
}
void appendWordEvent(std::vector<uint8_t>& buf, uint8_t id, uint16_t v) {
    buf.push_back(id);
    buf.push_back((uint8_t)(v & 0xFF));
    buf.push_back((uint8_t)((v >> 8) & 0xFF));
}
void appendAsciiTextEvent(std::vector<uint8_t>& buf, uint8_t id, const std::string& s) {
    std::string withNul = s + '\0';
    buf.push_back(id);
    appendVarInt(buf, (uint32_t)withNul.size());
    for (char c : withNul) buf.push_back((uint8_t)c);
}
void appendUnicodeTextEvent(std::vector<uint8_t>& buf, uint8_t id, const std::string& asciiSrc) {
    std::vector<uint8_t> utf16;
    for (char c : asciiSrc) { utf16.push_back((uint8_t)c); utf16.push_back(0); }
    utf16.push_back(0); utf16.push_back(0);
    buf.push_back(id);
    appendVarInt(buf, (uint32_t)utf16.size());
    for (uint8_t b : utf16) buf.push_back(b);
}

constexpr uint8_t kFlpByte = 0;
constexpr uint8_t kFlpWord = 64;
constexpr uint8_t kFlpText = 192;

constexpr uint8_t kChannelIsEnabled = kFlpByte + 0;
constexpr uint8_t kChannelType = kFlpByte + 21;
constexpr uint8_t kChannelNew = kFlpWord + 0;
constexpr uint8_t kChannelName = kFlpText;
constexpr uint8_t kChannelSamplePath = kFlpText + 4;
constexpr uint8_t kProjectLoopActive = kFlpByte + 9;
constexpr uint8_t kProjectTitle = kFlpText + 2;
constexpr uint8_t kProjectFLVersion = kFlpText + 7;
constexpr uint8_t kChannelTypeSampler = 0;

bool writeFlpFile(const std::string& path, const std::vector<std::string>& clipFilenames, int ppq) {
    std::vector<uint8_t> events;

    appendUnicodeTextEvent(events, kProjectTitle, "aloop clip export");
    appendAsciiTextEvent(events, kProjectFLVersion, "20.9.2.2963");
    appendByteEvent(events, kProjectLoopActive, 1);

    for (size_t i = 0; i < clipFilenames.size(); i++) {
        appendWordEvent(events, kChannelNew, (uint16_t)i);
        appendByteEvent(events, kChannelType, kChannelTypeSampler);
        appendByteEvent(events, kChannelIsEnabled, 1);
        appendUnicodeTextEvent(events, kChannelName, clipFilenames[i]);
        appendUnicodeTextEvent(events, kChannelSamplePath, clipFilenames[i]);
    }

    std::vector<uint8_t> file;
    file.push_back('F'); file.push_back('L'); file.push_back('h'); file.push_back('d');
    file.push_back(6); file.push_back(0); file.push_back(0); file.push_back(0);
    uint16_t format = 0;
    file.push_back((uint8_t)(format & 0xFF)); file.push_back((uint8_t)((format >> 8) & 0xFF));
    uint16_t nChannels = (uint16_t)clipFilenames.size();
    file.push_back((uint8_t)(nChannels & 0xFF)); file.push_back((uint8_t)((nChannels >> 8) & 0xFF));
    uint16_t ppqU16 = (uint16_t)ppq;
    file.push_back((uint8_t)(ppqU16 & 0xFF)); file.push_back((uint8_t)((ppqU16 >> 8) & 0xFF));

    file.push_back('F'); file.push_back('L'); file.push_back('d'); file.push_back('t');
    uint32_t eventsSize = (uint32_t)events.size();
    for (int i = 0; i < 4; i++) file.push_back((uint8_t)((eventsSize >> (8 * i)) & 0xFF));
    file.insert(file.end(), events.begin(), events.end());

    int fd = open(path.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd < 0) return false;
    ssize_t wrote = write(fd, file.data(), file.size());
    close(fd);
    return wrote == (ssize_t)file.size();
}

}

void writeDawProjects(const std::string& folder, const std::vector<std::string>& clipFilenames, int sampleRate) {
    const std::string alsPath = folder + "/aloop-clips.als";
    if (!gzipWriteFile(alsPath, buildAbletonAls(clipFilenames, sampleRate)))
        fprintf(stderr, "[performance] failed to write %s\n", alsPath.c_str());
    const std::string flpPath = folder + "/aloop-clips.flp";
    if (!writeFlpFile(flpPath, clipFilenames, 96))
        fprintf(stderr, "[performance] failed to write %s\n", flpPath.c_str());
}

}
