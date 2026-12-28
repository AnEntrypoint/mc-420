#include "store.h"

#include "../../src/control/apc_leds.h"
#include "../../src/control/grid_dispatch.h"
#include "../../src/control/looper_commands.h"
#include "../../src/dsp/audio_thread.h"
#include "../../src/dsp/loop_journal.h"
#include "../../src/dsp/surge_synth.h"
#include "../../src/host/lv2_host.h"
#include "../../src/link/link_bridge.h"
#include "../../src/storage/performance_store.h"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <vector>

using namespace aloop;
namespace fs = std::filesystem;

namespace { std::string g_pluggedInDrive; }

extern "C" int __real_stat(const char* path, struct stat* found);
extern "C" int __wrap_stat(const char* path, struct stat* found) {
    const int result = __real_stat(path, found);
    if (result == 0 && g_pluggedInDrive == path) found->st_dev ^= 1;
    return result;
}

namespace {
int failures = 0;
int looksForALoad = 0;
PerformanceStore* g_store = nullptr;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) failures++;
}
}

namespace aloop {
int activeSampleRate() { return 48000; }
PerformanceStore* AudioThread::performances() { return g_store; }
int AudioThread::blockSizeSamples() const { return 64; }
AudioThread::Telemetry AudioThread::snapshotTelemetryWithoutBeatMark() const { return {}; }
Sampler* AudioThread::sampler() const { return nullptr; }
SurgeSynth* AudioThread::synth() const { return nullptr; }
Lv2Host* AudioThread::homeFx() const { return nullptr; }
void LinkBridge::imposeTempo(double) {}
void LinkBridge::resetTempoAuthority() {}
void LinkBridge::setLocalTransportPlaying(bool) {}
LinkBridge::BeatNow LinkBridge::beatNow() const { return {}; }
LinkSnapshot LinkBridge::audioRead() const { return {}; }
Lv2Host::ControlHandle Lv2Host::resolveControl(const std::string&) const { return {}; }
}

namespace {
constexpr int kRate = 48000;
constexpr int kFrames = 128;
constexpr double kLoopFrames = 24000.0;
constexpr size_t kPoolBytes = (size_t)256 * SamplePool::kChunkSamples * sizeof(float);
constexpr int kSavedButton = 3;
constexpr int kMostBlocks = 20000;

void put(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    check(portal::writeFileWhole(path.string(), text), "leftover written: " + path.filename().string());
}

std::string textOf(const fs::path& path) {
    std::string text;
    readTextFile(path.string(), text);
    return text;
}

struct Machine {
    fs::path root, drive;
    portal::Places places;
    std::string imageConf = textOf("config/aloop.conf");

    explicit Machine(const fs::path& scratch) : root(scratch), drive(scratch / "usb") {
        g_pluggedInDrive = drive.string();
        places.etc = (root / "etc").string();
        places.run = (root / "run").string();
        places.drive = drive.string();
        places.bootMedia = { (root / "card").string() };
        fs::create_directories(root / "card");
        put(root / "card/audio-setup.txt", "usb\n");
    }
    void powerOn() {
        fs::remove_all(places.etc);
        fs::remove_all(places.run);
        fs::create_directories(places.etc);
        fs::create_directories(places.run);
        portal::writeFileWhole(places.etc + "/aloop.conf", imageConf);
        portal::Documents::restoreAtBoot(places);
    }
    portal::Conf conf() const { return portal::Conf(textOf(places.etc + "/aloop.conf")); }
};

void finish(portal::Jobs& jobs) {
    while (!jobs.idle()) {
        pollfd done{ jobs.fd(), POLLIN, 0 };
        poll(&done, 1, 1000);
        jobs.collect();
    }
}

void settingsKeepOnlyDeviceSetup(Machine& m) {
    m.powerOn();
    const std::map<std::string, std::string> sections = {
        { "latency_trim_samples", "audio" }, { "disable_core3_lv2", "effects" }, { "debug_tap_seconds", "storage" } };
    {
        portal::Jobs jobs;
        portal::Documents page(m.places, jobs);
        check(page.putSettings({ { "latency_trim_samples", "17" }, { "disable_core3_lv2", "1" }, { "debug_tap_seconds", "40" } }, sections), "last night the page wrote a device setting and two test settings");
        page.putMidimap("Some Keys|cc 0 21 cc 0 48 direct\n");
        finish(jobs);
    }
    check(m.conf().get("disable_core3_lv2") == "1", "until the power goes, the effects bypass holds");
    {
        portal::Jobs jobs;
        portal::Documents page(m.places, jobs);
        check(portal::Documents::overrides(page.settings()).count("disable_core3_lv2") == 1, "a page server that restarts still shows the bypass as changed");
        check(page.putSettings({ { "disable_core3_lv2", "" } }, sections) && !m.conf().has("disable_core3_lv2"), "and can still put it back to its default");
        check(page.putSettings({ { "disable_core3_lv2", "1" } }, sections), "the bypass is on when the power goes");
        finish(jobs);
    }
    m.powerOn();
    check(textOf(m.root / "card/aloop-portal/settings.conf").find("disable_core3_lv2") != std::string::npos, "the card still names the bypass");
    check(m.conf().get("latency_trim_samples") == "17", "power-on: the device setting is applied");
    check(textOf(m.places.etc + "/aloop-midimap.conf").find("Some Keys") == 0, "power-on: the learned map is back");
    check(!m.conf().has("disable_core3_lv2"), "power-on: the effects are not bypassed");
    check(!m.conf().has("debug_tap_seconds"), "power-on: the debug tap is off");
    portal::Jobs jobs;
    portal::Documents page(m.places, jobs);
    const auto shown = portal::Documents::overrides(page.settings());
    check(shown.count("latency_trim_samples") == 1 && shown.count("disable_core3_lv2") == 0 && shown.count("debug_tap_seconds") == 0, "power-on: the page shows only the device setting as changed");
    finish(jobs);
}

void anyBootMediumIsFound(const fs::path& scratch) {
    const fs::path media = scratch / "media";
    const std::string root = media.string();
    const std::vector<std::string> usual = { root + "/mmcblk0p1", root + "/mmcblk1p1", root + "/sda1" };
    fs::create_directories(media / "sdb1");
    put(media / "aloop-usb/audio-setup.txt", "usb\n");
    check(bootMediaDirs(root) == usual, "boot medium: with nothing else there, the three usual places in their old order");
    put(media / "nvme0n1p1/aloop.apkovl.tar.gz", "");
    std::vector<std::string> withDisk = usual;
    withDisk.push_back(root + "/nvme0n1p1");
    check(bootMediaDirs(root) == withDisk, "boot medium: a disk that holds an MC-420 image counts, a stick without one and the data drive do not");
    portal::Places places;
    places.bootMedia = bootMediaDirs(root);
    check(places.mediaDir() == root + "/nvme0n1p1", "boot medium: a board started from that disk keeps its settings there");
    put(media / "mmcblk0p1/audio-setup.txt", "usb\n");
    places.bootMedia = bootMediaDirs(root);
    check(places.mediaDir() == root + "/mmcblk0p1", "boot medium: a card is still taken first");
}

struct Netbooted : Machine {
    explicit Netbooted(const fs::path& scratch) : Machine(scratch) {
        places.bootMedia = { (root / "no-card").string() };
        isDevice("10000000ABCD0123");
        fs::create_directories(drive);
    }
    void isDevice(const std::string& serial) {
        put(root / "serial", serial + std::string(1, '\0'));
        places.deviceIds = { (root / "serial").string() };
    }
    void plug(bool in) { g_pluggedInDrive = in ? drive.string() : std::string(); }
    fs::path folder(const std::string& id) const { return drive / kPerformancesFolder / (".portal-" + id); }
};

bool driveNames(const fs::path& drive, const std::string& what) {
    for (const auto& entry : fs::recursive_directory_iterator(drive)) {
        if (entry.path().filename().string().find(what) != std::string::npos) return true;
        if (entry.is_regular_file() && textOf(entry.path()).find(what) != std::string::npos) return true;
    }
    return false;
}

void theDriveKeepsTheSetupOfABoardWithoutACard(const fs::path& scratch) {
    const std::map<std::string, std::string> sections = { { "latency_trim_samples", "audio" }, { "disable_core3_lv2", "effects" }, { "token", "remote" }, { "wifi_password", "wifi" } };
    const std::string browsers = "id1\tbrowserkey\tPhone\n";
    const auto nothingSecretOn = [&](const Netbooted& m, const std::string& remote) {
        for (const std::string& what : { std::string("access.conf"), std::string("remote-token"), std::string("browserkey"), remote, std::string("ownerstoken"), std::string("radiokey") })
            if (what.empty() || driveNames(m.drive, what)) return false;
        return true;
    };
    Netbooted m(scratch);
    m.plug(false);
    m.powerOn();
    std::string remote;
    {
        portal::Jobs jobs;
        portal::Documents page(m.places, jobs);
        page.followDrive();
        check(!page.keepsAcrossPower(), "no card, no drive: the page says that nothing lasts");
        page.putLayouts("first layouts");
        finish(jobs);
        check(fs::is_empty(m.drive), "no card, no drive: nothing is written under the empty mount point");
        m.plug(true);
        page.followDrive();
        check(page.keepsAcrossPower(), "no card, a drive: the page says that changes last");
        check(page.putSettings({ { "latency_trim_samples", "17" }, { "disable_core3_lv2", "1" } }, sections), "no card, a drive: settings are taken");
        page.putMidimap("Some Keys|cc 0 21 cc 0 48 direct\n");
        page.putAccess(browsers);
        bool toldKept = true;
        check(page.makeRemoteToken([&](bool kept) { toldKept = kept; }), "no card, a drive: a new remote token is made");
        finish(jobs);
        remote = page.remoteToken();
        check(!toldKept, "and the page is told that it lasts only until power-off");
        check(nothingSecretOn(m, remote), "no paired browser and no remote token is on the drive, by name or by content");
        check(page.putSettings({ { "token", "ownerstoken" }, { "wifi_password", "radiokey" } }, sections), "a setting that holds a secret is taken");
        finish(jobs);
        check(nothingSecretOn(m, remote) && driveNames(m.drive, "latency_trim_samples"), "and stays off the drive, while the other settings are on it");
        check(textOf(m.places.run + "/aloop-portal/access.conf") == browsers, "until power-off a page server that restarts still knows the browsers");
    }
    const fs::path mine = m.folder("10000000abcd0123"), others = m.folder("feed");
    const std::string planted = "0123456789abcdef0123456789abcdef";
    for (const fs::path& folder : { mine, others }) {
        put(folder / "access.conf", "id9\tplantedkey\tStranger\n");
        put(folder / "remote-token", planted + "\n");
    }
    put(others / "layouts.json", "theirs");
    put(mine / "settings.conf", textOf(mine / "settings.conf") + "token\tremote\tplantedowner\t\n");
    check(textOf(m.folder("10000000abcd0123") / "layouts.json") == "first layouts", "a change made before the drive came is written to it when it comes");
    m.powerOn();
    {
        portal::Jobs jobs;
        portal::Documents page(m.places, jobs);
        const auto news = page.followDrive();
        check(news.midimap && news.settings.count("latency_trim_samples") == 1, "power-on: the page server is told what came back from the drive");
        check(m.conf().get("latency_trim_samples") == "17" && !m.conf().has("disable_core3_lv2"), "power-on: the device setting is applied and the test setting is not");
        check(textOf(m.places.etc + "/aloop-midimap.conf").find("Some Keys") == 0 && page.layouts() == "first layouts", "power-on: the learned map and the layouts are back");
        check(page.access().empty(), "power-on: browsers pair again, and one named on the drive does not get in");
        check(!page.remoteToken().empty() && page.remoteToken() != remote && page.remoteToken() != planted && !m.conf().has("token"), "power-on: the remote token is a new one, and none is taken from the drive");
        finish(jobs);
        check(!driveNames(m.drive, "access.conf") && !driveNames(m.drive, "remote-token"), "both files that an earlier version left on the drive are gone, from every board's folder");
        check(textOf(others / "layouts.json") == "theirs" && textOf(mine / "layouts.json") == "first layouts" && fs::exists(mine / "midimap.conf") && fs::exists(mine / "settings.conf"), "and nothing else is");
    }
    m.powerOn();
    m.plug(false);
    {
        portal::Jobs jobs;
        portal::Documents page(m.places, jobs);
        page.followDrive();
        page.putLayouts("newer layouts");
        finish(jobs);
        m.plug(true);
        page.followDrive();
        finish(jobs);
        check(page.layouts() == "newer layouts" && textOf(m.folder("10000000abcd0123") / "layouts.json") == "newer layouts", "a late drive never undoes a change made since the start");
        check(m.conf().get("latency_trim_samples") == "17", "and still gives back what was not changed");
        m.plug(false);
        page.followDrive();
        fs::remove_all(m.folder("10000000abcd0123"));
        m.plug(true);
        page.followDrive();
        finish(jobs);
        check(textOf(mine / "layouts.json") == "newer layouts" && fs::exists(mine / "midimap.conf") && fs::exists(mine / "settings.conf"), "another drive gets the whole setup");
    }
    m.isDevice("00000000FFFF0001");
    m.powerOn();
    {
        portal::Jobs jobs;
        portal::Documents page(m.places, jobs);
        page.followDrive();
        finish(jobs);
        check(!m.conf().has("latency_trim_samples") && page.layouts().empty(), "the same drive in another MC-420 brings it nothing");
    }
    m.places.bootMedia = { (m.root / "card").string() };
    m.isDevice("20000000ABCD0999");
    m.powerOn();
    {
        portal::Jobs jobs;
        portal::Documents page(m.places, jobs);
        page.followDrive();
        page.putLayouts("on the card");
        page.putAccess(browsers);
        bool toldKept = false;
        page.makeRemoteToken([&](bool kept) { toldKept = kept; });
        finish(jobs);
        const std::string onCard = page.remoteToken();
        check(toldKept && textOf(m.root / "card/aloop-portal/access.conf") == browsers && textOf(m.root / "card/aloop-portal/remote-token") == onCard + "\n", "a board with a boot card keeps its browsers and its token on the card");
        m.powerOn();
        portal::Documents again(m.places, jobs);
        check(again.access() == browsers && again.remoteToken() == onCard, "and has both after the next power-on");
        check(textOf(m.root / "card/aloop-portal/layouts.json") == "on the card" && !fs::exists(m.folder("20000000abcd0999")), "a board with a boot card keeps everything on the card, as before");
    }
}

void gridStartsAtBase(const Machine& m) {
    const fs::path saved = m.drive / kPerformancesFolder;
    put(saved / "20261222-2300-0001/performance.json", "{\"format\": 2, \"order\": 1, \"button\": " + std::to_string(kSavedButton) + ", \"bpm\": 133, \"beats\": 16, \"loops\": [], \"buttons\": []}\n");
    put(saved / ".trash-20261222-2200-0001/performance.json", "{\"format\": 2, \"order\": 0, \"button\": 5}\n");
    put(saved / ".saving-20261222-2330-0002/performance.json", "{\"format\": 2, \"order\": 2, \"button\": 6}\n");

    PerformanceStore store(m.drive.string(), kRate);
    g_store = &store;
    auto params = std::make_unique<ParamStore>();
    ApcGrid::bindAll(*params);
    auto grid = std::make_unique<ApcGrid>();
    AudioThread audio;
    float silent[kLooperCount] = {};
    store.refreshList();
    for (unsigned ms = 1000; ms < 6000 && store.savedButtons() == 0; ms += 10) usleep(1000);
    for (unsigned ms = 6000; ms < 16000; ms += 10) {
        grid->pollHolds(ms, GridTelemetry{ silent, silent, silent, 0.0f }, *params, nullptr, &audio);
        if (store.loadState() != PerformanceLoad::Idle || grid->loadingPerformance() >= 0) looksForALoad++;
    }
    check(store.savedButtons() == 1u << kSavedButton, "power-on: the stored performance waits on its button, the deleted and the unfinished one do not");
    check(looksForALoad == 0, "power-on: ten seconds pass and nothing loads by itself");

    LooperCommand command;
    int commands = 0;
    while (looperCommands().pop(command)) commands++;
    check(commands == 0, "power-on: the loops get no command");
    bool noLoops = true;
    for (int lp = 0; lp < kLooperCount; lp++) noLoops = noLoops && !grid->looperHasContent(lp);
    check(noLoops && grid->isEmpty(), "power-on: no loops");
    check(grid->allLoopsVolume() == 1.0f, "power-on: the loops' common volume is full");
    check(!grid->undoAvailable(), "power-on: there is nothing to undo");
    check(grid->activeBank() == FxBank::Dub, "power-on: the bank is Dub");
    check(!grid->synthEngaged() && !grid->synthKnobs(), "power-on: the synth is off");
    check(!grid->liveEngaged() && !grid->shiftHeld() && !grid->drumRecordMode(), "power-on: no key mode is held over");
    check(grid->play().mode() == PlayMode::Free, "power-on: the keys are in free play, not repeat or sequence");
    check(!grid->play().hasPattern() && !grid->play().patternRuns(), "power-on: no pattern is held or playing");
    check(!grid->chosenKit().there(), "power-on: no kit is playing");
    bool noButtons = true;
    for (int p = 0; p < kPresetCount; p++) noButtons = noButtons && grid->presetLight(p) == PresetLight::Off;
    check(noButtons, "power-on: every arrangement button is dark, nothing is preloaded");

    const struct { const char* name; float value; } base[] = {
        { "cmd/sustain_latch", 1.0f }, { "cmd/input1_recordable", 1.0f }, { "cmd/input2_recordable", 1.0f }, { "cmd/quant_all_beats", 0.0f },
        { "cmd/fx_bank", 0.0f }, { "cmd/master_len", 0.0f }, { "cmd/recorded_beats", 0.0f }, { "cmd/halfspeed", 0.0f }, { "cmd/doublespeed", 0.0f },
        { "fx/reverb", 0.0f }, { "fx/delay", 0.0f }, { "fx/hp", 0.0f }, { "fx/lp", 1.0f }, { "fx/lpres", 0.0f }, { "fx/pitch", 0.0f },
        { "fx/formant", 0.0f }, { "fx/monitorfold", 0.0f }, { "fx/microrepeat_div", 0.0f }, { "fx/pitchbend_engaged", 0.0f },
        { "fx/shuffle/mode", 0.0f }, { "fx/gate/mode", 0.0f }, { "fx/dubgate/amt", 0.0f }, { "fx/dublfo/depth", 0.0f } };
    for (const auto& b : base) check(params->getBySlot(params->getSlot(b.name), -1.0f) == b.value, std::string("power-on: ") + b.name + " is at its base value");
    g_store = nullptr;
}

struct Zones {
    std::map<std::string, float*> at;
    std::string box;
    void openVerticalBox(const char* label) { box = label; }
    void closeBox() {}
    void add(const char* label, float* zone) { at[box + "/" + label] = zone; }
    void addButton(const char* label, float* zone) { add(label, zone); }
    void addCheckButton(const char* label, float* zone) { add(label, zone); }
    void addHorizontalSlider(const char* label, float* zone, float, float, float, float) { add(label, zone); }
    void addHorizontalBargraph(const char* label, float* zone, float, float) { add(label, zone); }
};

void theKeyboardsKitStepReachesAFactoryKit(const Machine& m) {
    constexpr unsigned kEveryKit = (1u << kFactoryKits) - 1u;
    PerformanceStore store(m.drive.string(), kRate, { "assets/factory-kits" });
    g_store = &store;
    auto grid = std::make_unique<ApcGrid>();
    auto sampler = std::make_unique<Sampler>();
    LoopEngine loops(&samplePool());
    for (int waited = 0; waited < 60000 && store.kitsReady() != kEveryKit; waited++) {
        store.captureBlock(loops, sampler.get(), 0.0, kFrames);
        if (waited * kFrames > kRate) usleep(1000);
    }
    check(store.kitsReady() == kEveryKit, "every factory kit is read");
    check(!sampler->drumLoaded(0), "before the step the sampler has no kit");
    grid->stepKit(1, sampler.get());
    std::vector<float> out(kFrames);
    for (int b = 0; b < 100 && !sampler->drumLoaded(0); b++) sampler->renderInto(out.data(), kFrames);
    check(sampler->drumLoaded(0), "the keyboard's kit step loads a factory kit");
    g_store = nullptr;
}

template <class Body> int inChild(Body body) {
    std::fflush(stdout);
    const pid_t child = fork();
    if (child == 0) {
        failures = 0;
        body();
        std::fflush(stdout);
        _exit(failures ? 1 : 0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return status;
}

void playUntilKilled(const std::string& poolFile) {
    setenv(SamplePool::kSharedPathVariable, poolFile.c_str(), 1);
    SamplePool pool;
    pool.init(kPoolBytes);
    LoopJournal journal(pool, kRate);
    journal.recover();
    journal.start();
    LoopEngine engine(&pool);
    Zones zones;
    engine.buildUserInterface(&zones);
    std::vector<float> in(kFrames, 0.25f), sum(kFrames), solo[LoopEngine::kLoopers];
    std::vector<double> phase(kFrames);
    float* solos[LoopEngine::kLoopers];
    for (int lp = 0; lp < LoopEngine::kLoopers; lp++) { solo[lp].resize(kFrames); solos[lp] = solo[lp].data(); }
    double at = 0.0;
    uint64_t publishedWhenSettled = 0;
    const int finishBlock = (int)kLoopFrames / kFrames - 4;
    for (int b = 0; b < kMostBlocks; b++) {
        *zones.at.at("looper 0/rec") = b < finishBlock ? 1.0f : 0.0f;
        *zones.at.at("looper 0/finishtarget") = (float)kLoopFrames;
        *zones.at.at("looper 0/finishreq") = b == finishBlock ? 1.0f : 0.0f;
        *zones.at.at("looper 0/play") = 1.0f;
        for (double& p : phase) { p = at; at = std::fmod(at + 1.0, kLoopFrames); }
        const LoopEngine::Inputs inputs{ in.data(), phase.data(), 0.0f, 1.0f, 1.0f, (float)kLoopFrames, 0.0f, 1.0f, 0.0f };
        engine.compute(kFrames, inputs, sum.data(), solos);
        LoopJournal::Master master;
        master.phase = phase[kFrames - 1];
        master.phaseSlope = 1.0;
        master.audioSampleCount = (int64_t)(b + 1) * kFrames;
        master.heardMicros = (double)master.audioSampleCount * 1e6 / kRate;
        master.masterLen = (float)kLoopFrames;
        master.recordedBeats = 1.0f;
        master.recordedBpm = 120.0f;
        master.effSpeed = 1.0f;
        master.manualSpeed = 1.0f;
        master.masterLooper = 0;
        journal.afterBlock(engine, master, kFrames);
        const uint64_t published = journal.stats().published;
        if (engine.takeState(0) == LoopEngine::TakeState::Settled) {
            if (publishedWhenSettled == 0) publishedWhenSettled = published + 1;
            if (published > publishedWhenSettled + 1) kill(getpid(), SIGKILL);
        }
        usleep(200);
    }
    check(false, "the loop was never journaled");
}

void loopsAtStart(const std::string& poolFile, bool expected, const char* what) {
    setenv(SamplePool::kSharedPathVariable, poolFile.c_str(), 1);
    SamplePool pool;
    pool.init(kPoolBytes);
    LoopJournal journal(pool, kRate);
    const bool returned = journal.recover() == LoopJournal::Recovery::Restored && journal.restoredControls().loops == 1u;
    check(pool.shared() && pool.resumed() == expected && returned == expected, what);
}

void onlyACrashBringsLoopsBack(const Machine& m) {
    const std::string poolFile = (m.root / "aloop-pool").string();
    const int died = inChild([&] { playUntilKilled(poolFile); });
    check(WIFSIGNALED(died) && WTERMSIG(died) == SIGKILL, "the looper is killed while a loop plays");
    check(inChild([&] { loopsAtStart(poolFile, true, "crash restart: the loop comes back"); }) == 0, "crash restart as expected");
    fs::remove(poolFile);
    check(inChild([&] { loopsAtStart(poolFile, false, "power-on: memory is empty and no loop comes back"); }) == 0, "power-on as expected");
}
}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <scratch folder>\n", argv[0]);
        return 2;
    }
    for (const char* mode : { "/run/aloop/input_modes", "/run/aloop/quant_mode", "/run/aloop/sustain_latch" })
        if (fs::exists(mode)) {
            std::fprintf(stderr, "%s exists: this machine runs an aloop, so its start is no power-on\n", mode);
            return 1;
        }
    anyBootMediumIsFound(fs::path(argv[1]) / "any-medium");
    theDriveKeepsTheSetupOfABoardWithoutACard(fs::path(argv[1]) / "netbooted");
    Machine machine(argv[1]);
    onlyACrashBringsLoopsBack(machine);
    settingsKeepOnlyDeviceSetup(machine);
    gridStartsAtBase(machine);
    check(inChild([&] { theKeyboardsKitStepReachesAFactoryKit(machine); }) == 0, "the keyboard's kit step as expected");
    std::printf("%s: %d failure(s)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
