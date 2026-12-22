#include "../../src/dsp/usb_host_state.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

using aloop::UsbHostState;

static int failures = 0;
static void expect(const char* what, bool ok) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

static void writeState(const std::string& root, const char* port, const char* state) {
    const std::string dir = root + "/" + port;
    mkdir(dir.c_str(), 0755);
    FILE* f = std::fopen((dir + "/state").c_str(), "w");
    std::fputs(state, f);
    std::fclose(f);
}

int main() {
    char rootTemplate[] = "/tmp/udc-XXXXXX";
    const std::string root = mkdtemp(rootTemplate);
    const std::string udc = root + "/udc";

    expect("no udc class: no gadget port, the mirror keeps writing", aloop::usbHostState(udc) == UsbHostState::NoGadgetPort && aloop::usbMirrorWanted(aloop::usbHostState(udc)));
    mkdir(udc.c_str(), 0755);
    expect("an empty udc class: no gadget port", aloop::usbHostState(udc) == UsbHostState::NoGadgetPort);
    writeState(udc, "fe980000.usb", "not attached\n");
    expect("a port with no host: away, the mirror stops", aloop::usbHostState(udc) == UsbHostState::Away && !aloop::usbMirrorWanted(UsbHostState::Away));
    writeState(udc, "fe980000.usb", "suspended\n");
    expect("a suspended host is away", aloop::usbHostState(udc) == UsbHostState::Away);
    writeState(udc, "fe980000.usb", "configured\n");
    expect("a configured host is listening", aloop::usbHostState(udc) == UsbHostState::Listening && aloop::usbMirrorWanted(UsbHostState::Listening));
    writeState(udc, "1000480000.usb", "not attached");
    expect("one configured port of two is listening", aloop::usbHostState(udc) == UsbHostState::Listening);
    writeState(udc, "fe980000.usb", "default\n");
    expect("no configured port of two is away", aloop::usbHostState(udc) == UsbHostState::Away);
    writeState(udc, "fe980000.usb", "configuredx\n");
    expect("a state that only starts with configured is away", aloop::usbHostState(udc) == UsbHostState::Away);

    const int removed = std::system(("rm -rf '" + root + "'").c_str());
    expect("the fake udc tree is removed", removed == 0);
    std::printf("usb-host-state: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
