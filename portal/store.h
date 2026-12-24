#pragma once

#include "bytes.h"
#include "storage/boot_media.h"
#include "storage/device_password.h"
#include "storage/performance_files.h"
#include "storage/remote_token.h"

#include <glob.h>
#include <spawn.h>
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

extern char** environ;

namespace portal {

struct Places {
    std::string etc = "/etc";
    std::string run = "/run/aloop";
    std::string drive = "/media/aloop-usb";
    std::string web = "/opt/aloop/web";
    std::vector<std::string> bootMedia = aloop::bootMediaDirs();
    std::vector<std::string> deviceIds = { "/proc/device-tree/serial-number", "/sys/class/net/eth0/address", "/sys/class/net/wlan0/address" };

    std::string mediaDir() const {
        for (const std::string& dir : bootMedia)
            if (aloop::holdsBootFiles(dir)) return dir;
        return {};
    }
    bool driveMounted() const {
        struct stat self{}, parent{};
        return stat(drive.c_str(), &self) == 0 && stat((drive + "/..").c_str(), &parent) == 0 && (self.st_dev != parent.st_dev || getenv("ALOOP_PORTAL_TEST_DRIVE"));
    }
    std::string deviceId() const {
        for (const std::string& path : deviceIds) {
            std::string text, id;
            if (!aloop::readTextFile(path, text)) continue;
            for (const char c : text) if (std::isalnum((unsigned char)c)) id += (char)std::tolower((unsigned char)c);
            if (id.find_first_not_of('0') != std::string::npos) return id;
        }
        return {};
    }
    std::string driveDir() const {
        const std::string id = mediaDir().empty() ? deviceId() : std::string();
        return id.empty() || !driveMounted() ? std::string() : drive + "/aloop-performances/.portal-" + id;
    }
    std::string kitsDir() const {
        const std::string media = mediaDir();
        if (!media.empty() && access((media + "/factory-kits").c_str(), F_OK) == 0) return media + "/factory-kits";
        const std::string fetched = run + "/factory-kits";
        return access(fetched.c_str(), F_OK) == 0 ? fetched : std::string();
    }
};

inline int runTool(const std::vector<std::string>& args) {
    std::vector<char*> argv;
    for (const std::string& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    pid_t pid = 0;
    if (posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0) return -1;
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

class WritableMedia {
public:
    explicit WritableMedia(const std::string& dir) : dir_(dir) {
        if (dir_.empty()) return;
        ready_ = access(dir_.c_str(), W_OK) == 0;
        if (ready_) return;
        remounted_ = runTool({ "mount", "-o", "remount,rw", dir_ }) == 0;
        ready_ = remounted_;
    }
    ~WritableMedia() {
        if (!remounted_) return;
        sync();
        runTool({ "mount", "-o", "remount,ro", dir_ });
    }
    WritableMedia(const WritableMedia&) = delete;
    WritableMedia& operator=(const WritableMedia&) = delete;
    bool ready() const { return ready_; }

private:
    std::string dir_;
    bool ready_ = false, remounted_ = false;
};

class Jobs {
public:
    Jobs() : wake_(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)) {}
    ~Jobs() { if (worker_.joinable()) worker_.join(); close(wake_); }

    int fd() const { return wake_; }

    void run(std::function<void()> work, std::function<void()> done = {}) {
        waiting_.push_back({ std::move(work), std::move(done) });
        startNext();
    }

    void collect() {
        uint64_t count = 0;
        const ssize_t got = read(wake_, &count, sizeof count);
        (void)got;
        if (!running_ || !finished_.load(std::memory_order_acquire)) return;
        worker_.join();
        running_ = false;
        const std::function<void()> done = std::move(current_.done);
        startNext();
        if (done) done();
    }

    bool idle() const { return !running_ && waiting_.empty(); }

private:
    struct Job { std::function<void()> work, done; };

    void startNext() {
        if (running_ || waiting_.empty()) return;
        current_ = std::move(waiting_.front());
        waiting_.pop_front();
        running_ = true;
        finished_.store(false, std::memory_order_relaxed);
        worker_ = std::thread([this] {
            current_.work();
            finished_.store(true, std::memory_order_release);
            const uint64_t one = 1;
            const ssize_t put = write(wake_, &one, sizeof one);
            (void)put;
        });
    }

    int wake_;
    std::deque<Job> waiting_;
    Job current_;
    std::thread worker_;
    std::atomic<bool> finished_{false};
    bool running_ = false;
};

struct ConfLine { std::string key, value; bool commented = false; };

inline bool parseConfLine(const std::string& line, ConfLine& out) {
    std::string text = trimmed(line);
    out.commented = !text.empty() && text[0] == '#';
    if (out.commented) text = trimmed(text.substr(1));
    const size_t eq = text.find('=');
    if (eq == std::string::npos) return false;
    out.key = trimmed(text.substr(0, eq));
    out.value = trimmed(text.substr(eq + 1));
    return !out.key.empty() && out.key.find(' ') == std::string::npos;
}

class Conf {
public:
    explicit Conf(const std::string& text = "") : lines_(linesOf(text)) {}

    bool has(const std::string& key) const { return find(key, false) >= 0; }
    std::string get(const std::string& key) const {
        const int at = find(key, false);
        ConfLine l;
        if (at < 0 || !parseConfLine(lines_[(size_t)at], l)) return {};
        return l.value;
    }

    void set(const std::string& section, const std::string& key, const std::string& value) {
        const std::string line = key + " = " + value;
        int at = find(key, false);
        if (at < 0) at = find(key, true);
        if (at >= 0) { lines_[(size_t)at] = line; return; }
        const std::string head = "[" + section + "]";
        for (size_t i = 0; i < lines_.size(); i++)
            if (trimmed(lines_[i]) == head) { lines_.insert(lines_.begin() + (long)i + 1, line); return; }
        lines_.push_back("");
        lines_.push_back(head);
        lines_.push_back(line);
    }

    void unset(const std::string& key) {
        const int at = find(key, false);
        if (at >= 0) lines_[(size_t)at] = "# " + lines_[(size_t)at];
    }

    std::string text() const {
        std::string out;
        for (const std::string& l : lines_) out += l + "\n";
        return out;
    }

private:
    int find(const std::string& key, bool commented) const {
        int found = -1;
        ConfLine l;
        for (size_t i = 0; i < lines_.size(); i++)
            if (parseConfLine(lines_[i], l) && l.key == key && l.commented == commented) found = (int)i;
        return found;
    }

    std::vector<std::string> lines_;
};

constexpr const char* kSettingsUntilPowerOff[] = { "disable_core3_lv2", "debug_tap_seconds" };

inline bool endsAtPowerOff(const std::string& key) {
    for (const char* const name : kSettingsUntilPowerOff) if (key == name) return true;
    return false;
}

inline bool holdsASecret(const std::string& key) {
    for (const char* const word : { "token", "pass", "psk", "secret" }) if (key.find(word) != std::string::npos) return true;
    return false;
}

struct Change {
    int id = 0;
    int64_t atUs = 0;
    std::string label;
    std::string by;
    std::function<bool()> undo;
};

class Documents {
public:
    static constexpr size_t kLongestHistory = 60;

    Documents(const Places& places, Jobs& jobs) : places_(places), jobs_(jobs) {
        for (const char* const name : kDriveFiles) if (::access(kept(name).c_str(), F_OK) == 0) ours_.insert(name);
        aloop::readTextFile(kept("settings.conf"), settings_);
        forgetSettingsAPowerOffEnded();
        aloop::readTextFile(kept("access.conf"), access_);
        aloop::readTextFile(kept("layouts.json"), layouts_);
        prepareRemoteToken();
        if (!aloop::readTextFile(places_.etc + "/aloop-midimap.conf", midimap_)) aloop::readTextFile(kept("midimap.conf"), midimap_);
    }

    static void restoreAtBoot(const Places& places) {
        const std::string media = places.mediaDir();
        if (media.empty()) return;
        const std::string password = passwordOnCard(media);
        if (!password.empty() && !useRootHash(places, password)) fprintf(stderr, "[portal] the device password of the card could not be put in place\n");
        std::string settings, map, conf;
        if (aloop::readTextFile(media + "/aloop-portal/settings.conf", settings) && aloop::readTextFile(places.etc + "/aloop.conf", conf))
            writeFileWhole(places.etc + "/aloop.conf", applied(settings, conf));
        if (aloop::readTextFile(media + "/aloop-portal/midimap.conf", map)) writeFileWhole(places.etc + "/aloop-midimap.conf", map);
        publishRadioChoice(places, settings);
    }

    std::string confText() const {
        std::string text;
        aloop::readTextFile(places_.etc + "/aloop.conf", text);
        return text;
    }

    const std::string& settings() const { return settings_; }
    const std::string& midimap() const { return midimap_; }
    const std::string& access() const { return access_; }
    const std::string& layouts() const { return layouts_; }
    aloop::RemoteTokenChoice remoteTokenChoice() const {
        aloop::RemoteTokenChoice choice;
        for (const std::string& line : linesOf(confText())) aloop::RemoteTokenChoice::parseLine(line, choice);
        return choice;
    }
    std::string remoteToken() const {
        const aloop::RemoteTokenChoice choice = remoteTokenChoice();
        return choice.kind == aloop::RemoteTokenChoice::Kind::Device ? aloop::readDeviceRemoteToken(runToken()) : choice.owner;
    }
    bool makeRemoteToken(std::function<void(bool kept)> done = {}) {
        const std::string token = randomHex(aloop::kDeviceRemoteTokenChars / 2);
        if (!publishRemoteToken(token)) return false;
        keepRemoteToken(token, std::move(done));
        return true;
    }

    std::string rootHash() const {
        std::string shadow;
        aloop::readTextFile(places_.etc + "/shadow", shadow);
        return aloop::rootHashIn(shadow);
    }
    bool passwordLasts() const { return !places_.mediaDir().empty(); }

    void putPassword(const std::string& hash, std::function<void(bool)> done) {
        changePassword(hash, [hash](const std::string& media) {
            mkdir((media + "/aloop-portal").c_str(), 0700);
            return writeFileWhole(media + kPasswordFile, hash + "\n", 0600, true);
        }, std::move(done));
    }
    void resetPassword(std::function<void(bool)> done) {
        changePassword(aloop::kPublishedRootHash, [](const std::string& media) {
            return gone(media + kPasswordFile + ".new") && gone(media + kPasswordFile);
        }, std::move(done));
    }

    bool keepsAcrossPower() const { return !places_.mediaDir().empty() || !places_.driveDir().empty(); }

    struct FromDrive { std::map<std::string, std::vector<std::string>> settings; bool midimap = false; };

    FromDrive followDrive() {
        FromDrive news;
        if (!places_.driveMounted()) { onDrive_ = false; return news; }
        if (onDrive_) return news;
        onDrive_ = true;
        jobs_.run([drive = places_.drive] { removeSecretsFrom(drive); });
        const std::string dir = places_.driveDir();
        if (dir.empty()) return news;
        for (const std::string name : kDriveFiles) {
            std::string text;
            if (ours_.count(name) || !aloop::readTextFile(dir + "/" + name, text)) {
                const std::string mine = textNow(name);
                if (!mine.empty()) keep(name, mine);
                continue;
            }
            if (!adopt(name, text, news)) continue;
            ours_.insert(name);
            mkdir((places_.run + "/aloop-portal").c_str(), 0700);
            writeFileWhole(places_.run + "/aloop-portal/" + name, textNow(name));
        }
        return news;
    }

    bool putSettings(const std::map<std::string, std::string>& values, const std::map<std::string, std::string>& sectionOf) {
        Conf conf(confText());
        std::map<std::string, std::vector<std::string>> rows = overrides(settings_);
        for (const auto& [key, value] : values) {
            const auto section = sectionOf.find(key);
            if (section == sectionOf.end()) continue;
            auto row = rows.find(key);
            if (row == rows.end()) row = rows.emplace(key, std::vector<std::string>{ section->second, "", conf.has(key) ? conf.get(key) : "" }).first;
            if (value.empty()) {
                if (row->second[2].empty()) conf.unset(key); else conf.set(section->second, key, row->second[2]);
                rows.erase(row);
            } else {
                row->second[1] = value;
                conf.set(section->second, key, value);
            }
        }
        if (!writeFileWhole(places_.etc + "/aloop.conf", conf.text())) return false;
        settings_ = settingsText(rows);
        publishRadioChoice(places_, settings_);
        keep("settings.conf", settings_);
        return true;
    }

    bool putMidimap(const std::string& text) {
        if (!writeFileWhole(places_.etc + "/aloop-midimap.conf", text)) return false;
        midimap_ = text;
        keep("midimap.conf", text);
        return true;
    }
    void putAccess(const std::string& text) { access_ = text; keep("access.conf", text, 0600); }
    void putLayouts(const std::string& text) { layouts_ = text; keep("layouts.json", text); }

    std::string audioSetup() const {
        std::string text;
        const std::string media = places_.mediaDir();
        if (media.empty() || !aloop::readTextFile(media + "/audio-setup.txt", text)) aloop::readTextFile(places_.etc + "/aloop-audio-setup", text);
        return trimmed(text);
    }
    void putAudioSetup(const std::string& name) {
        writeFileWhole(places_.etc + "/aloop-audio-setup", name + "\n");
        const std::string media = places_.mediaDir();
        jobs_.run([media, name] {
            WritableMedia card(media);
            if (card.ready()) writeFileWhole(media + "/audio-setup.txt", name + "\n", 0644, true);
        });
    }

    int remember(const std::string& label, const std::string& by, std::function<bool()> undo) {
        history_.push_back({ ++lastChange_, monotonicUs(), label, by, std::move(undo) });
        if (history_.size() > kLongestHistory) history_.pop_front();
        return lastChange_;
    }
    const std::deque<Change>& history() const { return history_; }
    bool undo(int id, std::string& label) {
        for (size_t i = 0; i < history_.size(); i++) {
            if (history_[i].id != id) continue;
            const Change change = history_[i];
            history_.erase(history_.begin() + (long)i);
            label = change.label;
            return change.undo && change.undo();
        }
        return false;
    }

    static std::map<std::string, std::vector<std::string>> overrides(const std::string& text) {
        std::map<std::string, std::vector<std::string>> rows;
        for (const std::string& line : linesOf(text)) {
            std::vector<std::string> cell;
            size_t at = 0;
            for (;;) {
                const size_t tab = line.find('\t', at);
                cell.push_back(line.substr(at, tab == std::string::npos ? tab : tab - at));
                if (tab == std::string::npos) break;
                at = tab + 1;
            }
            if (cell.size() == 4) rows[cell[0]] = { cell[1], cell[2], cell[3] };
        }
        return rows;
    }

private:
    static constexpr const char* kDriveFiles[] = { "settings.conf", "layouts.json", "midimap.conf" };
    static constexpr const char* kSecretFiles[] = { "access.conf", "remote-token", "password" };
    static constexpr const char* kPasswordFile = "/aloop-portal/password";

    static bool gone(const std::string& path) { return unlink(path.c_str()) == 0 || errno == ENOENT; }

    static std::string passwordOnCard(const std::string& media) {
        for (const char* const suffix : { "", ".new" }) {
            std::string text;
            if (aloop::readTextFile(media + kPasswordFile + suffix, text) && !text.empty() && text.back() == '\n' && aloop::isRootHash(trimmed(text))) return trimmed(text);
        }
        return {};
    }

    static bool useRootHash(const Places& places, const std::string& hash) {
        std::string shadow;
        aloop::readTextFile(places.etc + "/shadow", shadow);
        return writeFileWhole(places.etc + "/shadow", aloop::withRootHash(shadow, hash), 0640);
    }

    void changePassword(const std::string& hash, std::function<bool(const std::string& media)> keepIt, std::function<void(bool)> done) {
        const auto good = std::make_shared<std::atomic<bool>>(false);
        jobs_.run([places = places_, before = rootHash(), hash, keepIt = std::move(keepIt), good] {
            if (!useRootHash(places, hash)) return;
            const std::string media = places.mediaDir();
            bool kept = media.empty();
            if (!kept) {
                WritableMedia card(media);
                kept = card.ready() && keepIt(media);
                if (kept) aloop::syncFolder(media + "/aloop-portal");
            }
            if (!kept && !before.empty()) useRootHash(places, before);
            good->store(kept);
        }, [good, done = std::move(done)] { done(good->load()); });
    }

    static bool goesToTheDrive(const std::string& name) {
        for (const char* const allowed : kDriveFiles) if (name == allowed) return true;
        return false;
    }

    static void removeSecretsFrom(const std::string& drive) {
        for (const char* const name : kSecretFiles) {
            glob_t found{};
            if (glob((drive + "/aloop-performances/.portal-*/" + name).c_str(), 0, nullptr, &found) == 0)
                for (size_t i = 0; i < found.gl_pathc; i++)
                    if (unlink(found.gl_pathv[i]) == 0) aloop::syncFolder(std::string(found.gl_pathv[i]).substr(0, std::string(found.gl_pathv[i]).rfind('/')));
            globfree(&found);
        }
    }

    static std::string withoutSecrets(const std::string& settings) {
        auto rows = overrides(settings);
        return std::erase_if(rows, [](const auto& row) { return holdsASecret(row.first); }) ? settingsText(rows) : settings;
    }

    std::string textNow(const std::string& name) const {
        if (name == "settings.conf") return settings_;
        return name == "layouts.json" ? layouts_ : midimap_;
    }

    bool adopt(const std::string& name, const std::string& text, FromDrive& news) {
        if (name == "settings.conf") {
            const std::string settings = withoutSecrets(text);
            if (!writeFileWhole(places_.etc + "/aloop.conf", applied(settings, confText()))) return false;
            settings_ = settings;
            forgetSettingsAPowerOffEnded();
            publishRadioChoice(places_, settings_);
            news.settings = overrides(settings_);
        } else if (name == "layouts.json") {
            layouts_ = text;
        } else {
            if (!writeFileWhole(places_.etc + "/aloop-midimap.conf", text)) return false;
            midimap_ = text;
            news.midimap = true;
        }
        return true;
    }

    static std::string applied(const std::string& settings, const std::string& confText) {
        Conf conf(confText);
        for (const auto& [key, row] : overrides(settings)) if (!endsAtPowerOff(key)) conf.set(row[0], key, row[1]);
        return conf.text();
    }

    static std::string settingsText(const std::map<std::string, std::vector<std::string>>& rows) {
        std::string text;
        for (const auto& [key, row] : rows) text += key + "\t" + row[0] + "\t" + row[1] + "\t" + row[2] + "\n";
        return text;
    }

    void forgetSettingsAPowerOffEnded() {
        const Conf inUse(confText());
        auto rows = overrides(settings_);
        if (std::erase_if(rows, [&](const auto& row) { return endsAtPowerOff(row.first) && inUse.get(row.first) != row.second[1]; })) settings_ = settingsText(rows);
    }

    static void publishRadioChoice(const Places& places, const std::string& settings) {
        const auto rows = overrides(settings);
        const auto row = rows.find("wifi_always_on");
        const std::string flag = places.run + "/wifi-always-on";
        if (row != rows.end() && row->second[1] == "1") { mkdir(places.run.c_str(), 0755); writeFileWhole(flag, ""); }
        else unlink(flag.c_str());
    }

    std::string runToken() const { return places_.run + "/remote-token"; }

    bool publishRemoteToken(const std::string& token) {
        mkdir(places_.run.c_str(), 0755);
        return aloop::isDeviceRemoteToken(token) && writeFileWhole(runToken(), token + "\n", 0600);
    }

    void keepRemoteToken(const std::string& token, std::function<void(bool kept)> done = {}) {
        const auto written = std::make_shared<std::atomic<bool>>(false);
        keep("remote-token", token + "\n", 0600, written, [=] { if (done) done(written->load()); });
    }

    void prepareRemoteToken() {
        if (remoteTokenChoice().kind != aloop::RemoteTokenChoice::Kind::Device) { unlink(runToken().c_str()); return; }
        const bool lasts = !places_.mediaDir().empty();
        const std::string valid = aloop::readDeviceRemoteToken(runToken()), onCard = aloop::readDeviceRemoteToken(kept("remote-token"));
        if (!valid.empty()) {
            if (valid != onCard && lasts) keepRemoteToken(valid);
            return;
        }
        if (publishRemoteToken(onCard)) return;
        if (!(lasts ? makeRemoteToken() : publishRemoteToken(randomHex(aloop::kDeviceRemoteTokenChars / 2)))) fprintf(stderr, "[portal] could not make a remote token: remote programs stay locked out\n");
    }

    std::string kept(const std::string& name) const {
        const std::string media = places_.mediaDir();
        return (media.empty() ? places_.run : media) + "/aloop-portal/" + name;
    }

    void keep(const std::string& name, const std::string& text, mode_t mode = 0644, std::shared_ptr<std::atomic<bool>> written = {}, std::function<void()> done = {}) {
        ours_.insert(name);
        const Places places = places_;
        jobs_.run([=] {
            const std::string media = places.mediaDir();
            if (media.empty()) return keepWithoutCard(places, name, text, mode, written);
            WritableMedia card(media);
            if (!card.ready()) { fprintf(stderr, "[portal] cannot write %s: %s lasts until power off\n", media.c_str(), name.c_str()); return; }
            mkdir((media + "/aloop-portal").c_str(), 0700);
            const bool ok = writeFileWhole(media + "/aloop-portal/" + name, text, mode, true);
            if (!ok) fprintf(stderr, "[portal] could not keep %s\n", name.c_str());
            if (written) written->store(ok);
        }, std::move(done));
    }

    static void keepWithoutCard(const Places& places, const std::string& name, const std::string& text, mode_t mode, const std::shared_ptr<std::atomic<bool>>& written) {
        mkdir((places.run + "/aloop-portal").c_str(), 0700);
        if (!writeFileWhole(places.run + "/aloop-portal/" + name, text, mode)) fprintf(stderr, "[portal] could not keep %s\n", name.c_str());
        if (!goesToTheDrive(name)) return;
        const std::string dir = places.driveDir();
        if (dir.empty()) { fprintf(stderr, "[portal] no boot card and no USB drive: %s lasts until power off\n", name.c_str()); return; }
        mkdir((places.drive + "/aloop-performances").c_str(), 0755);
        mkdir(dir.c_str(), 0700);
        const bool ok = writeFileWhole(dir + "/" + name, name == "settings.conf" ? withoutSecrets(text) : text, mode, true);
        if (!ok) fprintf(stderr, "[portal] could not keep %s on the USB drive\n", name.c_str());
        if (written) written->store(ok);
    }

    Places places_;
    Jobs& jobs_;
    std::set<std::string> ours_;
    bool onDrive_ = false;
    std::string settings_, midimap_, access_, layouts_;
    std::deque<Change> history_;
    int lastChange_ = 0;
};

}
