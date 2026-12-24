#include "control_file_watch.h"
#include "remote_midi.h"
#include <poll.h>
#include <sys/stat.h>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <string>

using namespace aloop;

static int failures = 0;
static void expect(bool ok, const char* what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}
static void writeFile(const std::string& p, const char* text) {
    FILE* f = fopen(p.c_str(), "w");
    fputs(text, f);
    fclose(f);
}
static bool readable(int fd) {
    pollfd p{fd, POLLIN, 0};
    return poll(&p, 1, 0) == 1 && (p.revents & POLLIN);
}

int main(int argc, char** argv) {
    const std::string root = argc > 1 ? argv[1] : "/tmp/aloop-cfw";
    const std::string dev = root + "/dev", snd = dev + "/snd", run = root + "/run";
    mkdir(root.c_str(), 0755); mkdir(dev.c_str(), 0755); mkdir(run.c_str(), 0755);
    ControlFilePaths paths; paths.devDir = dev; paths.soundDir = snd; paths.runtimeDir = run;
    ControlFileWatch w(paths);
    expect(w.fd() >= 0, "inotify fd opened");
    expect(w.soundDevicesWatched(), "sound devices watched through the parent before the sound dir exists");
    expect(w.runtimeDirWatched(), "runtime dir watched");
    ControlFileChanges c = w.drain();
    expect(!c.soundDevices && !c.latencyTrim, "quiet tree reports nothing");
    mkdir(snd.c_str(), 0755);
    expect(readable(w.fd()), "sound dir creation wakes poll");
    c = w.drain();
    expect(c.soundDevices, "sound dir creation reported");
    writeFile(snd + "/midiC1D0", "");
    c = w.drain();
    expect(c.soundDevices, "device node creation reported");
    unlink((snd + "/midiC1D0").c_str());
    c = w.drain();
    expect(c.soundDevices, "device node removal reported");
    rmdir(snd.c_str());
    c = w.drain();
    expect(c.soundDevices && w.soundDevicesWatched(), "sound dir removal reported and parent re-armed");
    mkdir(snd.c_str(), 0755);
    c = w.drain();
    expect(c.soundDevices, "sound dir re-creation reported");
    writeFile(snd + "/pcmC2D0c", "");
    c = w.drain();
    expect(c.soundDevices, "node in re-created sound dir reported");
    writeFile(run + "/input_modes", "11");
    c = w.drain();
    expect(!c.latencyTrim && !c.soundDevices, "unrelated runtime file ignored");
    writeFile(run + "/latency_trim", "12");
    expect(readable(w.fd()), "latency trim write wakes poll");
    c = w.drain();
    expect(c.latencyTrim && !c.soundDevices, "latency trim write reported");
    writeFile(run + "/latency_trim.tmp", "13");
    w.drain();
    rename((run + "/latency_trim.tmp").c_str(), (run + "/latency_trim").c_str());
    c = w.drain();
    expect(c.latencyTrim, "latency trim atomic rename reported");
    expect(!readable(w.fd()), "drained fd no longer readable");

    RemoteMidiQueue& q = remoteMidiQueue();
    std::vector<uint8_t> scratch;
    scratch.reserve(RemoteMidiQueue::kCapacity);
    q.drainInto(scratch);
    expect(scratch.empty() && !readable(q.wakeFd()), "empty remote queue drains nothing and does not wake");
    const uint8_t note[3] = {0x90, 60, 100};
    expect(q.push(note, 3), "remote push accepted");
    expect(readable(q.wakeFd()), "remote push wakes poll");
    q.clearWake();
    q.drainInto(scratch);
    expect(scratch.size() == 3 && scratch[1] == 60, "remote bytes drained in order");
    expect(!readable(q.wakeFd()), "wake cleared");
    const uint8_t* before = scratch.data();
    q.push(note, 3); q.clearWake(); q.drainInto(scratch);
    q.push(note, 3); q.clearWake(); q.drainInto(scratch);
    expect(scratch.size() == 3 && scratch.capacity() >= RemoteMidiQueue::kCapacity, "scratch keeps its capacity across drains");
    (void)before;
    std::vector<uint8_t> big(RemoteMidiQueue::kCapacity + 1, 0xF8);
    expect(!q.push(big.data(), big.size()), "over-capacity push refused");
    expect(q.drain().empty(), "drain() still returns the pending bytes as a vector");
    printf("%s (%d failures)\n", failures ? "CONTROL FILE WATCH: FAIL" : "CONTROL FILE WATCH: PASS", failures);
    return failures ? 1 : 0;
}
