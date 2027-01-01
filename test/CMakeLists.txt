cmake_minimum_required(VERSION 3.22)
project(mc420_host_tests C CXX)

get_filename_component(ALOOP_REPO ${CMAKE_CURRENT_SOURCE_DIR}/.. ABSOLUTE)
set(ALOOP_TEST_LANE glibc CACHE STRING "the host-test lane this build defines: glibc (ubuntu CI image), device (alpine CI image, the aloop flags) or slow")
set_property(CACHE ALOOP_TEST_LANE PROPERTY STRINGS glibc device slow)
set(ALOOP_TEST_TMPFS ${ALOOP_REPO}/.host-tests/usb CACHE PATH "tmpfs the USB recorder and REC checks write to; they skip when it is not mounted")
set(ALOOP_TEST_VFAT ${ALOOP_REPO}/.host-tests/stick CACHE PATH "FAT32 loop mount the REC checks write to; they skip when it is not mounted")
set(ALOOP_TEST_OUT ${CMAKE_BINARY_DIR}/out)
set(ALOOP_COMPILER_SHIMS ${CMAKE_BINARY_DIR}/compiler-shims)
file(MAKE_DIRECTORY ${ALOOP_TEST_OUT})
include(${CMAKE_CURRENT_SOURCE_DIR}/host-tests/checks.cmake)
aloop_compiler_shims()
aloop_read_bases(ALOOP_TEST_BASES)
list(APPEND ALOOP_TEST_BASES "ALOOP_TEST_TMPFS=${ALOOP_TEST_TMPFS}" "ALOOP_TEST_VFAT=${ALOOP_TEST_VFAT}")
set(ALOOP_ARM FALSE)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
  set(ALOOP_ARM TRUE)
endif()
enable_testing()

if(NOT ALOOP_TEST_LANE STREQUAL "glibc")
  add_subdirectory(${ALOOP_REPO}/src aloop EXCLUDE_FROM_ALL)
  foreach(target aloop_surge surge_bench surge_lookahead synth_patch_sound)
    if(TARGET ${target})
      target_include_directories(${target} BEFORE PRIVATE ${ALOOP_REPO}/src)
    endif()
  endforeach()
endif()
set(CMAKE_CXX_FLAGS "")
set(CMAKE_C_FLAGS "")
foreach(config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
  set(CMAKE_CXX_FLAGS_${config} "")
  set(CMAKE_C_FLAGS_${config} "")
endforeach()

if(ALOOP_TEST_LANE STREQUAL "glibc")
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(LILV REQUIRED IMPORTED_TARGET lilv-0)

  aloop_area(kernels)
  set(kernel_levels O2 "-O2")
  if(ALOOP_ARM)
    list(APPEND kernel_levels O3 "-O3" O3_a53 "-O3 -mcpu=cortex-a53" O3_a76 "-O3 -mcpu=cortex-a76")
  else()
    list(APPEND kernel_levels O3 "-O3")
  endif()
  while(kernel_levels)
    list(POP_FRONT kernel_levels suffix level)
    aloop_cxx(output_mix_${suffix} "-std=c++17 -Wall -Wextra -Werror ${level} test/output-mix/test.cpp")
    aloop_check("Block output and capture kernels match the per-sample loops [${level}]" "\"$<TARGET_FILE:output_mix_${suffix}>\"")
    if(suffix STREQUAL "O2" OR suffix STREQUAL "O3_a53")
      aloop_cxx(block_clock_${suffix} "-std=c++17 -Wall -Wextra -Werror ${level} test/block-clock/test.cpp")
      aloop_check("One output time per block from the playback status, filtered against read-time jitter [${level}]" "\"$<TARGET_FILE:block_clock_${suffix}>\"")
    endif()
  endwhile()
  if(ALOOP_ARM)
    aloop_cxx(output_mix_bench "-std=c++17 -O3 -mcpu=cortex-a53 test/output-mix/bench.cpp")
    aloop_check("Instructions per 128-frame block, per-sample loops against block kernels" [==[
for mode in per-sample block; do
  refs=$(valgrind --tool=callgrind --callgrind-out-file=/dev/null "$<TARGET_FILE:output_mix_bench>" "$mode" 20000 2>&1 | grep 'refs:' | tail -1 | sed 's/.*refs: *//; s/,//g')
  echo "$mode: $(( refs / 20000 )) instructions per block"
done
]==] LABELS counts)
  endif()

  set(swing_levels O3 "-O3 -fno-math-errno -fno-trapping-math")
  if(ALOOP_ARM)
    set(swing_levels O2_a76 "-O2 -march=armv8-a -mtune=cortex-a76" O2_a53 "-O2 -march=armv8-a -mtune=cortex-a53" O3_a53 "-O3 -fno-math-errno -fno-trapping-math -mtune=cortex-a53")
  endif()
  while(swing_levels)
    list(POP_FRONT swing_levels suffix level)
    aloop_cxx(swing_phase_${suffix} "-std=c++17 -Wall -Wextra -Werror ${level} test/swing-phase/test.cpp")
    aloop_check("The loop phase with swing, written in runs, against the per-sample loop, 60 to 200 bpm, every swing, blocks of 32 to 256, bit for bit [${level}]" "\"$<TARGET_FILE:swing_phase_${suffix}>\"")
  endwhile()
  aloop_check("A held value let go over 120 ms in steps of 5 ms: no click and no cut tail in the input levels, the filters, PITCH, the DUB gate and the throws" [==[
mkdir -p build/held-values
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I src/dsp -I effects/home/faust -o build/held-values/test test/held-values/test.cpp
build/held-values/test
]==])
  aloop_check("A loop's own filter, decay, start, pitch and sends: untouched at rest, no click, the loop keeps its place" "sh test/loop-own-sound/run.sh")
  aloop_check("The eight volume effects: untouched at rest, no click, never louder, locked to the place, and a take sounds as it was heard live" "sh test/volume-effects/run.sh")
  aloop_cxx(volume_effects_together "-std=c++17 -O2 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-format-truncation -I src/control -I src/storage test/volume-effects/together.cpp src/control/apc_grid.cpp src/control/apc_leds.cpp src/dsp/surge_synth_stub.cpp src/dsp/sample_pool.cpp src/dsp/loop_engine.cpp")
  aloop_check("The volume effects through the real pads, the looper desk and the loop engine: a loop under AUTOMATION, a take under live effects is shaped once, PLAY clears without a click" "\"$<TARGET_FILE:volume_effects_together>\"")

  aloop_area(chain)
  aloop_check("generate faust cpp" [==[
sh tools/chain-render/gen.sh
]==] SETUP chain-faust-cpp)
  aloop_check("build chain_render" [==[
g++ -O2 -std=c++17 -I tools/chain-render -I build/chain-render -I effects/home/faust -I dsp -o build/chain-render/chain_render tools/chain-render/chain_render.cpp
]==] SETUP chain-render NEEDS chain-faust-cpp)
  aloop_check("ensure audio corpus" [==[
if [ ! -f test-audio-corpus/instruments/piano_mid_C4.wav ]; then
  python3 tools/chain-render/make_corpus.py test-audio-corpus/instruments
fi
]==] SETUP corpus)
  aloop_check("dump neutral control zones" [==[
build/chain-render/chain_render in=test-audio-corpus/instruments/piano_mid_C4.wav out="$T/zone-dump.wav" mode=faust dump=1
]==] NEEDS chain-render corpus)
  aloop_check("render corpus" [==[
sh tools/chain-render/run.sh
]==] SETUP chain-rendered NEEDS chain-render corpus)
  aloop_check("analyze null residuals" [==[
sh tools/chain-render/report.sh
]==] NEEDS chain-rendered)
  aloop_check("render and check tap parity" [==[
sh tools/chain-render/parity.sh
]==] NEEDS chain-render corpus)

  aloop_area(io)
  aloop_cxx(alsa_device_select "-std=c++17 -Wall -Wextra -Werror test/alsa-device-select/test.cpp")
  aloop_check("Instrument interface auto-selection on fake sound-card trees" "\"$<TARGET_FILE:alsa_device_select>\"")
  aloop_cxx(hardware_watchdog "-std=c++17 -Wall -Wextra -Werror -pthread test/hardware-watchdog/test.cpp")
  aloop_check("The hardware watchdog is fed only while the engine advances" "\"$<TARGET_FILE:hardware_watchdog>\"")
  aloop_cxx(stop_signals "-std=c++17 -Wall -Wextra -Werror -pthread -I src/control test/stop-signals/test.cpp")
  aloop_check("SIGTERM and SIGINT wake the control loop at once and reach no other thread" "\"$<TARGET_FILE:stop_signals>\"")
  aloop_cxx(inject_gate "-std=c++17 -Wall -Wextra -Werror test/inject-gate/test.cpp")
  aloop_check("tcp/9401 asks a Wi-Fi client for the remote token before any MIDI passes, never blocks the MIDI loop, and a long silent hold is kept" "\"$<TARGET_FILE:inject_gate>\"")
  aloop_check("A client of tcp/9401 whose link is lost lets go of what it holds" [==[
T="$<TARGET_FILE:inject_gate>"
if unshare -Urn ip link set lo up 2>/dev/null; then unshare -Urn "$T" --link-lost
elif sudo -n unshare -n ip link set lo up 2>/dev/null; then sudo -n unshare -n "$T" --link-lost
else echo "SKIP: no network of its own may be made here; wifi-clock.yml runs this check outside the container"; exit 77; fi
]==])
  aloop_cxx(control_bind "-std=c++17 -Wall -Wextra -Werror -I src/control -I src/storage test/control-bind/test.cpp")
  aloop_check("Control reader binds every profiled controller and MIDI interface, never the clock receiver, on fake sound-card trees" "\"$<TARGET_FILE:control_bind>\"")
  aloop_cxx(input_routing "-std=c++17 -Wall -Wextra -Werror test/input-routing/test.cpp")
  aloop_check("KO2 interface forces processed-looped inputs" "\"$<TARGET_FILE:input_routing>\"")
  aloop_cxx(input_level "-std=c++17 -O2 -Wall -Wextra -Werror test/input-level/test.cpp")
  aloop_check("The level of each input: unity changes no bit, no step while it turns" "\"$<TARGET_FILE:input_level>\"")
  aloop_cxx(clock_routing "-std=c++17 -Wall -Wextra -Werror test/clock-routing/test.cpp")
  aloop_check("KO2 and DIN MIDI interfaces receive MIDI clock on fake card lists" "\"$<TARGET_FILE:clock_routing>\"")
  aloop_cxx(route_follow "-std=c++17 -Wall -Wextra -Werror test/route-follow/test.cpp")
  aloop_check("Instrument route follows plug and unplug while live" "\"$<TARGET_FILE:route_follow>\"")
  aloop_cxx(pcm_format "-std=c++17 -Wall -Wextra -Werror test/pcm-format/test.cpp")
  aloop_check("Native sample format conversion, on the NEON path" "\"$<TARGET_FILE:pcm_format>\"")
  aloop_cxx(control_file_watch "-std=c++17 -Wall -Wextra -Werror -I src/control test/control-file-watch/test.cpp")
  aloop_check("BLE-MIDI packets, the de-jitter timeline, the GATT client and pairing, with a negative control" "RUNNER_TEMP=\"$T\" sh test/ble-midi/run.sh")
  aloop_check("The lab keyboard: shut without its switch, asks for the token, then a link like any Bluetooth keyboard, with a negative control" "RUNNER_TEMP=\"$T\" sh test/lab-keyboard/run.sh")
  aloop_check("The SMK-37's link: the recorded conversation, its traffic counted, times to a light and to the screen, a stock keyboard gets nothing, with a negative control" "RUNNER_TEMP=\"$T\" sh test/keyboard-link/run.sh")
  aloop_check("The portal server speaks its protocol against a simulated instrument" [==[
PORTAL_DIR=$(mktemp -d /tmp/portal-XXXXXX)
trap 'rm -rf "$PORTAL_DIR"' EXIT
sh test/portal/run.sh "$PORTAL_DIR"
]==])
  aloop_check("A browser whose link is lost lets go of what it holds" [==[
PORTAL_DIR=$(mktemp -d /tmp/portal-link-XXXXXX)
trap 'rm -rf "$PORTAL_DIR"' EXIT
sh test/portal/link-lost.sh "$PORTAL_DIR"
]==])
  aloop_check("Device hot-plug and runtime file changes reach the control thread by inotify" "\"$<TARGET_FILE:control_file_watch>\" \"$T/cfw\"")
  aloop_check("Duplex clock servo holds the round trip flat" "sh test/duplex-drift/run.sh")
  aloop_check("The two-period ring returns to its held round trip after silent USB gaps" "sh test/round-trip-hold/run.sh")
  aloop_check("Duplex servo holds 256 at 64-frame KO2 periods over a 1024-frame ring" "sh test/duplex-period/run.sh")
  aloop_check("Remote MIDI verb turns UDP datagrams into controller bytes, answered when they arrive" "sh test/remote-midi/run.sh")
  aloop_check("Click-free seams stay within the tone step" "sh test/click-free/run.sh")
  aloop_check("Sample record and playback match the source, on the NEON path" "sh test/sample-path/run.sh")
  aloop_check("A stopped, erased or cleared loop fades out over 240 samples" "sh test/loop-stop-fade/run.sh")
  aloop_check("FROM THE TOP: every loop at its beginning on the next beat, muted ones too, a running take goes on, a shared bar stays" "sh test/from-the-top/run.sh")
  aloop_check("A loop's volume moves without a click and changes no sample while it stands still" "sh test/loop-volume/run.sh")
  aloop_check("Looper commands survive stalls and every erase and CLEAR_ALL can be undone in phase, under ASan, UBSan and TSan" "sh test/loop-undo/run.sh" TSAN)
  aloop_check("The ticker join stops its supplicant when the AP goes, the time runs out or it is told to" "sh test/ticker-join/run.sh")
  aloop_check("A held board refuses a restart, says who holds it, and runs out by itself" "sh test/restart-guard/run.sh")
  aloop_check("A rig script puts its loops, notes, inputs and synth back when it ends, throws or is killed, and stops at a real press" "node test/borrowed-rig/test.cjs")
  aloop_check("The bench asks only a wired port without a link for its link, so a sleeping host NIC sees the Pi come back" "node test/pi-bench/keep-port-awake.cjs")
  aloop_check("The bench reaches a port on the MC-420 through a command there, since its SSH server forwards nothing" "node test/pi-bench/tunnel.cjs")
  aloop_check("The parts the Pi bench runs on the board put the service, Wi-Fi and the sound card back, also when cut short" "sh test/pi-bench/remote.sh")
  aloop_check("The Pi bench passes every step on a simulated MC-420, leaves it as it was and prints no token" "node test/pi-bench/test.cjs whole" TIMEOUT 900)
  aloop_check("The Pi bench stops when somebody plays, cuts a hanging step, leaves other loops alone and refuses a loud input" "node test/pi-bench/test.cjs played,hanging,newImage,othersLoops,loudInput,tooLoud" TIMEOUT 900)
  aloop_check("The Pi bench reads the start depth, levels and the EP-40's start, and puts everything back when it is broken off or killed" "node test/pi-bench/test.cjs depth,levelsAndLoss,koStart,broken,killed" TIMEOUT 900)
  aloop_check("The clicks take does not clip, puts the synth dials back, and loops as quiet as silence are not measured" "node test/pi-bench/test.cjs clicks" TIMEOUT 600)
  aloop_check("Twenty loops under volume effects and full load are cleared without a click, and the EP-40 is read against the loop for as long as it plays" "node test/pi-bench/test.cjs fullLoad,koSync" TIMEOUT 900)
  aloop_check("The seven loop dials, moves that repeat and a long loop erased and undone are read from a recording, and each planted fault is found" "node test/loops-heard/test.cjs" TIMEOUT 900)
  aloop_check("The nightly run retakes a recording the computer spoiled and writes lines the proof page takes" "node test/night/test.cjs")
  aloop_check("The Pi bench pulls the network cable and resets the board, and both come back" "node test/pi-bench/test.cjs cableAndPower" TIMEOUT 600)
  aloop_check("Load and heat runs with every station dial up, puts all of them back at a real press, and names what the board did not give" "node test/pi-bench/test.cjs heat" TIMEOUT 900)
  aloop_check("The SD start-up timer times a simulated Pi, and refuses a pop, a start over the network and silence" "node test/sd-boot-time/test.cjs")
  aloop_check("The loopback witness hears pitch up to 8 kHz, keeps silence and noise invalid and survives a slow telemetry reply" "node tools/loopback-witness/loopback-witness.js --selftest")
  aloop_check("The two pitch-reference tools disagree as recorded, and each names the floor its verdict stands on" "node tools/pitch-reference/check-floor-rule.mjs")
  aloop_check("The netboot fetch keeps the GitHub token off curl's command line" "sh test/netboot-fetch/run.sh")
  aloop_check("A netboot root is rebuilt from an older one and a patch byte for byte, and a wrong base or a damaged patch is refused" "python3 -I test/image-patch/test.py")
  aloop_check("The served payload names its build, a pinned build is never replaced by another, and a reboot waits for the Pi lock" [==[
node tools/netboot/check-refresh-pinning.cjs
node tools/netboot/check-pinned-decision.cjs
node tools/netboot/check-poller-record.cjs
node tools/netboot/check-reboot-waits.cjs
]==])
  aloop_check("Two writers and a foreign clone lose no commit, and the commit hook touches no index entry or uncommitted file" "bash tools/git-hooks/check.sh \"$T/hook\"")
  aloop_check("The sound ledger excuses only the exact rows and fields a new entry names, and never judges against a refused render" [==[
python3 tools/sound-ledger/check.py "$T"
bash tools/sound-ledger/check-fetch.sh "$T/fetch"
]==])
  aloop_check("A release waits for the newest run of every check outside the pipeline" "node tools/ci/check-side-checks.cjs")
  aloop_check("Every library a program, plugin or library of the image needs is in the image" "sh test/prebuilt-root/libraries.sh")
  aloop_check("Sound starts before networking and sshd in the image" "sh test/sound-first/run.sh")
  aloop_check("The overlay holds every file once, with programs executable" "sh test/pack-apkovl/run.sh")
  aloop_check("Remembered math equals libm and fmod bit for bit" "sh test/remembered-math/run.sh")
  aloop_check("apkovl-swap rewrites config keys and the binary, keeping modes and owners" "sh test/apkovl-swap/run.sh")
  aloop_check("serve-netboot logs dnsmasq to its file, links the board serial and keeps the NIC awake" "sh test/netboot-serve/run.sh")
  aloop_check("Adaptive playback gate - KO2 stalls near the fixed 960 xruns, Pi 5 pattern at the 192 floor, decay after stalls" "sh test/playback-pacing/run.sh")
  aloop_check("rt-tune core layout script parses" "sh -n kernel/rt-tune.sh")
  aloop_check("Wi-Fi role election and the scan back-off" "sh test/autoap/election-test.sh")
  aloop_cxx(fb_parity "-std=c++17 -O2 -Wall -Wextra -I src test/display-parity/fb_blit_parity.cpp src/display/canvas.cpp src/display/gui.cpp src/display/status.cpp src/display/text_layout.cpp")
  aloop_check("Screens draw the same pixels as before the row-span blit and the change filter [fb_blit_parity]" "\"$<TARGET_FILE:fb_parity>\"")
  aloop_cxx(on_screen_parity "-std=c++17 -O2 -Wall -Wextra -I src test/display-parity/on_screen_parity.cpp src/display/canvas.cpp src/display/gui.cpp src/display/status.cpp src/display/text_layout.cpp")
  aloop_check("Screens draw the same pixels as before the row-span blit and the change filter [on_screen_parity]" "\"$<TARGET_FILE:on_screen_parity>\"")
  aloop_check("The gadget mirror is wanted only while a UDC reports a configured host, or when there is no gadget port at all" "sh test/usb-host-state/run.sh")
  aloop_cxx(sampler_event_ring_tsan "-std=c++17 -O1 -g -fsanitize=thread -Wall -Wextra -Werror -Wno-tsan -pthread -I src/dsp test/sampler-event-ring/test.cpp src/dsp/sample_pool.cpp")

  aloop_area(storage)
  aloop_check("sample_pool.cpp still builds alone with the flags the other workflows use"
    "g++ -std=c++17 -O1 -Wall -Wextra -Werror -c src/dsp/sample_pool.cpp -o \"$T/sample_pool.o\"")
  aloop_check("Loops survive SIGKILL, a torn or corrupt journal falls back, a resize re-creates, a live owner keeps the file, unset keeps today's pool (ASan and UBSan)"
    "sh test/pool-restart/run.sh")
  aloop_check("Every power-on gives the same base state from stores full of leftovers, and only a crash brings the loops back (ASan and UBSan)" "sh test/base-state/run.sh")
  add_library(testfx MODULE ${ALOOP_REPO}/test/lv2-inplace/testfx.cpp)
  target_compile_options(testfx PRIVATE -std=c++17 -O2)
  set_target_properties(testfx PROPERTIES PREFIX "" LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lv2/testfx.lv2)
  foreach(ttl manifest.ttl testfx.ttl)
    configure_file(${ALOOP_REPO}/test/lv2-inplace/${ttl} ${CMAKE_BINARY_DIR}/lv2/testfx.lv2/${ttl} COPYONLY)
  endforeach()
  aloop_cxx(lv2_inplace "-std=c++17 -O2 -I src test/lv2-inplace/harness.cpp src/host/lv2_host.cpp -ldl" PkgConfig::LILV)
  add_dependencies(lv2_inplace testfx)
  aloop_check("Plugins run in place on the caller's buffer" "\"$<TARGET_FILE:lv2_inplace>\" \"$<TARGET_FILE_DIR:testfx>/..\"")
  aloop_cxx(usb_convert "-std=c++17 -O2 -pthread -I src test/usb-storage/usb_recorder_convert.cpp src/storage/usb_recorder.cpp")
  aloop_check("The USB recorder writes the samples it was given" [==[
grep -qs " $ALOOP_TEST_TMPFS " /proc/mounts || { echo "$ALOOP_TEST_TMPFS is not a mount point: skipped"; exit 77; }
"$<TARGET_FILE:usb_convert>" "$ALOOP_TEST_TMPFS"
]==] LOCK usb-tmpfs)
  aloop_cxx(usb_overflow "-std=c++17 -O2 -pthread -I src -Wl,--wrap=write test/usb-storage/usb_recorder_overflow.cpp src/storage/usb_recorder.cpp")
  aloop_cxx(usb_overflow_tsan "-std=c++17 -O1 -g -fsanitize=thread -pthread -I src -Wl,--wrap=write test/usb-storage/usb_recorder_overflow.cpp src/storage/usb_recorder.cpp")
  aloop_check("On a full ring the USB recorder drops the incoming block, and a stalled drive write holds neither audio nor control" [==[
grep -qs " $ALOOP_TEST_TMPFS " /proc/mounts || { echo "$ALOOP_TEST_TMPFS is not a mount point: skipped"; exit 77; }
"$<TARGET_FILE:usb_overflow>" "$ALOOP_TEST_TMPFS"
]==] LOCK usb-tmpfs)
  aloop_check("On a full ring the USB recorder drops the incoming block, and a stalled drive write holds neither audio nor control [ThreadSanitizer]" [==[
grep -qs " $ALOOP_TEST_TMPFS " /proc/mounts || { echo "$ALOOP_TEST_TMPFS is not a mount point: skipped"; exit 77; }
"$<TARGET_FILE:usb_overflow_tsan>" "$ALOOP_TEST_TMPFS"
]==] LOCK usb-tmpfs TSAN)
  aloop_check("REC saves loops and sampler states bit for bit, an interrupted save harms nothing, the REC light follows [tmpfs, ASan and UBSan]" [==[
grep -qs " $ALOOP_TEST_TMPFS " /proc/mounts || { echo "$ALOOP_TEST_TMPFS is not a mount point: skipped"; exit 77; }
SANITIZE="-fsanitize=address,undefined" sh test/performance-save/run.sh "$ALOOP_TEST_TMPFS"
]==] LOCK usb-tmpfs SERIAL)
  aloop_check("REC saves loops and sampler states bit for bit, an interrupted save harms nothing, the REC light follows [FAT]" [==[
grep -qs " $ALOOP_TEST_VFAT " /proc/mounts || { echo "$ALOOP_TEST_VFAT is not a mount point: skipped"; exit 77; }
sh test/performance-save/run.sh "$ALOOP_TEST_VFAT"
]==] LOCK usb-vfat SERIAL)
  aloop_check("One REC save makes one syncfs, two fsyncs of the performances folder and one rename, on tmpfs and on FAT [tmpfs]" [==[
grep -qs " $ALOOP_TEST_TMPFS " /proc/mounts || { echo "$ALOOP_TEST_TMPFS is not a mount point: skipped"; exit 77; }
sh test/performance-save/one-save-syncs.sh "$ALOOP_TEST_TMPFS"
]==] LOCK usb-tmpfs SERIAL)
  aloop_check("One REC save makes one syncfs, two fsyncs of the performances folder and one rename, on tmpfs and on FAT [FAT]" [==[
grep -qs " $ALOOP_TEST_VFAT " /proc/mounts || { echo "$ALOOP_TEST_VFAT is not a mount point: skipped"; exit 77; }
sh test/performance-save/one-save-syncs.sh "$ALOOP_TEST_VFAT"
]==] LOCK usb-vfat SERIAL)
  aloop_cxx(kit_wait "-std=c++17 -O1 -pthread -I src test/netboot-fetch/kit_wait.cpp src/storage/performance_store.cpp src/storage/daw_projects.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp -lz")
  aloop_check("Factory kits arrive from a server that fails twice, after the old one-minute give-up, and the store reads them on arrival" "sh test/netboot-fetch/factory-kits.sh \"$<TARGET_FILE:kit_wait>\"")

  aloop_check("loop_journal.h builds alone at the shipped warning level" [==[
printf '#include "loop_journal.h"\nint main() { aloop::SamplePool pool; aloop::LoopJournal journal(pool, 48000); return journal.enabled() ? 1 : 0; }\n' > "$T/alone.cpp"
g++ -std=c++17 -O2 -Wall -Wextra -Werror -pthread -I src/dsp -c "$T/alone.cpp" -o "$T/alone.o"
]==])
  aloop_check("Loops recorded, published, SIGKILLed at random and inside a publish, restored in a fresh process and rendered bit for bit; no journal names a reused chunk; unset or fresh pools change nothing (ASan and UBSan)" "sh test/loop-journal/run.sh asan")
  aloop_check("The publisher thread against the audio thread, through stop, start, kills and restores (TSan)" "sh test/loop-journal/run.sh tsan" TSAN)

  aloop_area(link)
  aloop_check("Single writer, torn-free snapshot and wake fd under TSan; impose delay with and without the wake fd" "sh test/link-bridge/run.sh" TSAN SERIAL)
  aloop_check("Red check, the same single-writer test fails on the bridge before the change" "sh test/link-bridge/red-check.sh \"$ALOOP_LINK_BRIDGE_BASE\"" TSAN)
  if(ALOOP_ARM)
    aloop_check("audioRead instructions per call on ARM, before and after the seqlock" "sh test/link-bridge/arm-count.sh \"$ALOOP_LINK_BRIDGE_BASE\"" LABELS counts)
  endif()

  aloop_area(platform)
  set(audio_setups_flags "-std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror")
  aloop_cxx(audio_setups "${audio_setups_flags} test/audio-setups/test.cpp")
  aloop_cxx(audio_setups_alsa "${audio_setups_flags} -DALOOP_HAVE_ALSA test/audio-setups/test.cpp -lasound")
  aloop_check("Every row is well formed, and real /proc/asound/cards lines and HAT products find their rows"
    "\"$<TARGET_FILE:audio_setups>\" config/audio-setups.conf")
  aloop_check("The mixer writer builds against alsa-lib and reports a card that is not there"
    "\"$<TARGET_FILE:audio_setups_alsa>\" config/audio-setups.conf")
  aloop_check("The audio setup row picks the card, the overlay and the mixer" "sh test/audio-setup-script/run.sh")
  aloop_check("A USB stick plugged in while aloop runs is mounted and unmounted, with or without a partition table, by the real mdev and Alpine's rules" "sh test/usb-automount/run.sh")
  aloop_check("Wi-Fi goes off with no Link peer and no station, the wake brings it back, a cable-less Ethernet powers down" "sh test/net-idle/run.sh")
  aloop_check("A trial boot set is promoted so that the card boots after a power cut at any step, and a second run finishes it" "sh test/tryboot/run.sh")
  aloop_check("The device scripts parse under busybox ash" [==[
for f in image/audio-setup.sh image/net-idle.sh image/config/init-self-recovery.sh kernel/rt-tune.sh tools/netboot/etc/init.d/aloop tools/pi-window/promote-tryboot.sh; do
  busybox sh -n "$f"
  echo "ok $f"
done
]==])

  aloop_area(display)
  aloop_cxx(render_display "-O2 -std=c++17 -Wall -Wextra -Werror -I src tools/display-render/render_display.cpp src/display/status.cpp src/display/text_layout.cpp src/display/canvas.cpp src/display/gui.cpp")
  aloop_cxx(test_drivers "-O2 -std=c++17 -Wall -Wextra -Werror -I src tools/display-render/test_drivers.cpp src/display/drivers.cpp src/display/text_layout.cpp src/display/status.cpp src/display/canvas.cpp")
  aloop_check("Build the renderer and the protocol tests [display.cpp compiles]" "g++ -std=c++17 -Wall -Wextra -Werror -fsyntax-only -I src src/display/display.cpp")
  aloop_check("Protocol byte streams" "\"$<TARGET_FILE:test_drivers>\"")
  aloop_check("Render every layout for every scenario" [==[
mkdir -p "$ALOOP_TEST_OUT/display-render"
"$<TARGET_FILE:render_display>" "$ALOOP_TEST_OUT/display-render"
]==])

  aloop_area(sampler)
  set(granulator_flags "-O2 -std=c++17 -Wall -Wextra -I src/dsp/sampler")
  aloop_cxx(render_controls "${granulator_flags} tools/granulator-controls/render_controls.cpp src/dsp/sample_pool.cpp")
  aloop_cxx(render_playability "${granulator_flags} tools/granulator-playability/render_playability.cpp src/dsp/sample_pool.cpp")
  aloop_cxx(render_transpose "${granulator_flags} tools/granulator-transpose/render_transpose.cpp src/dsp/sample_pool.cpp")
  aloop_cxx(render_scan_reverse_size "${granulator_flags} tools/granulator-controls/render_scan_reverse_size.cpp src/dsp/sample_pool.cpp")
  aloop_check("Render the control cases and measure" "\"$<TARGET_FILE:render_controls>\" \"$ALOOP_TEST_OUT/granulator-controls.tsv\"")
  aloop_check("Render the playability cases and measure" "\"$<TARGET_FILE:render_playability>\" \"$ALOOP_TEST_OUT/granulator-playability.tsv\"")
  aloop_check("Render the transposition cases and measure" "\"$<TARGET_FILE:render_transpose>\" \"$ALOOP_TEST_OUT/granulator-transpose.tsv\"")
  aloop_check("Render the scan, reverse and grain-size cases and measure" "\"$<TARGET_FILE:render_scan_reverse_size>\" \"$ALOOP_TEST_OUT/granulator-scan-reverse-size.tsv\"")
  aloop_cxx(render_patches "-O2 -std=c++17 -Wall -Wextra -I src/dsp/sampler tools/granulator-patches/render_patches.cpp src/dsp/sample_pool.cpp")
  aloop_check("Generate the patch table from kGranPatches" "python3 tools/granulator-patches/generate_patches.py src/control/apc_grid.cpp \"$ALOOP_TEST_OUT/patches.tsv\"" SETUP granulator-patches)
  aloop_check("Render the held chord for each patch and measure" "\"$<TARGET_FILE:render_patches>\" \"$ALOOP_TEST_OUT/patches.tsv\" \"$ALOOP_TEST_OUT/granulator-patches.tsv\"" NEEDS granulator-patches)
  aloop_check("10^7 numbered events through the sampler ring and 400000 notes from a second thread, under ThreadSanitizer" "\"$<TARGET_FILE:sampler_event_ring_tsan>\"" TSAN)
  aloop_cxx(sampler_event_ring "-std=c++17 -O2 -Wall -Wextra -Werror -pthread -I src/dsp test/sampler-event-ring/test.cpp src/dsp/sample_pool.cpp")
  aloop_check("The same ring as a stress run on Armv8, 10^8 numbered events and 4x10^6 notes" "\"$<TARGET_FILE:sampler_event_ring>\" 10")
  aloop_cxx(sampler_interp "-std=c++17 -O2 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I src/dsp test/sampler-interp/test.cpp src/dsp/sample_pool.cpp")
  aloop_check("White noise at +7 and -5 semitones, droop and images against linear, the root key bit for bit" "\"$<TARGET_FILE:sampler_interp>\"")
  if(ALOOP_ARM)
    aloop_check("Instructions per 64-frame block before and after 5ea5ad6d, drums, transposed keys and 1/32 repeats" [==[
before="$T/before"
mkdir -p "$before/sampler"
git show "$ALOOP_SAMPLER_BASE":src/dsp/sampler/sampler.h > "$before/sampler/sampler.h"
git show "$ALOOP_SAMPLER_BASE":src/dsp/sample_pool.h > "$before/sample_pool.h"
git show "$ALOOP_SAMPLER_BASE":src/dsp/sample_pool.cpp > "$before/sample_pool.cpp"
for cpu in cortex-a53 cortex-a76; do
  g++ -std=c++17 -O3 -march=armv8-a -mtune=$cpu -I "$before" tools/sampler-bench/bench.cpp "$before/sample_pool.cpp" -o "$T/bench-before-$cpu"
  g++ -std=c++17 -O3 -march=armv8-a -mtune=$cpu -I src/dsp tools/sampler-bench/bench.cpp src/dsp/sample_pool.cpp -o "$T/bench-after-$cpu"
done
blocks=7500
printf '%-10s %-8s %14s %14s %8s\n' cpu scenario before after ratio
for cpu in cortex-a53 cortex-a76; do
  for scenario in drums keys repeat; do
    refs() { valgrind --tool=callgrind --toggle-collect='measured_*' --callgrind-out-file=/dev/null "$1" "$scenario" "$blocks" 2>&1 | grep 'refs:' | tail -1 | sed 's/.*refs: *//; s/,//g'; }
    b=$(refs "$T/bench-before-$cpu")
    a=$(refs "$T/bench-after-$cpu")
    test -n "$b" && test -n "$a" || { echo "valgrind counted nothing for $cpu $scenario" >&2; exit 1; }
    awk -v cpu="$cpu" -v s="$scenario" -v b="$b" -v a="$a" -v n="$blocks" 'BEGIN { printf "%-10s %-8s %14.0f %14.0f %8.3f\n", cpu, s, b / n, a / n, a / b }'
  done
done
]==] LABELS counts TIMEOUT 1500)
  endif()

  set(clip_sources "ALOOP_CLIP_SOURCES=src/dsp/sample_pool.h src/dsp/sampler/sampler.h src/storage/performance_audio.h src/storage/performance_store.h src/storage/performance_store.cpp")
  aloop_check("Every rendered sample is the same, bit for bit" [==[
tree="$T/before"
mkdir -p "$tree"
cp -r src "$tree/src"
for source in $ALOOP_CLIP_SOURCES; do git show "$ALOOP_CLIP_BASE:$source" > "$tree/$source"; done
for side in before after; do
  [ "$side" = before ] || tree=$PWD
  for harness in sampler-states/sampler-states-harness sequencer-voices/test; do
    g++ -std=c++17 -O2 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I "$tree/src/dsp" "test/$harness.cpp" "$tree/src/dsp/sample_pool.cpp" -o "$T/${harness%%/*}-$side"
  done
done
for harness in sampler-states sequencer-voices; do
  for side in before after; do
    "$T/$harness-$side" > "$T/$harness-$side.log"
    grep '^DIGEST' "$T/$harness-$side.log" > "$T/$harness-$side.digest"
    echo "$harness $side: $(cat "$T/$harness-$side.digest")"
  done
  cmp "$T/$harness-before.digest" "$T/$harness-after.digest"
done
]==] ENV ${clip_sources} TIMEOUT 1500)
  aloop_check("Count the chunks" [==[
tree="$T/before"
mkdir -p "$tree"
cp -r src "$tree/src"
for source in $ALOOP_CLIP_SOURCES; do git show "$ALOOP_FLOAT_CLIPS_BASE:$source" > "$tree/$source"; done
for side in before after; do
  [ "$side" = before ] || tree=$PWD
  g++ -std=c++17 -O2 -Wall -Wextra -Werror -pthread -I "$tree/src" tools/sampler-kit-chunks/kit_chunks.cpp "$tree/src/storage/performance_store.cpp" "$tree/src/storage/daw_projects.cpp" "$tree/src/dsp/loop_engine.cpp" "$tree/src/dsp/sample_pool.cpp" -lz -o "$T/kit-chunks-$side"
  "$T/kit-chunks-$side" assets/factory-kits > "$T/kit-chunks-$side.txt"
done
b=$(awk '/^TOTAL/ { print $2 }' "$T/kit-chunks-before.txt")
a=$(awk '/^TOTAL/ { print $2 }' "$T/kit-chunks-after.txt")
test -n "$b" && test -n "$a"
echo "factory kits: $b chunks with float clips, $a with int16 clips"
test $((a * 100)) -le $((b * 55))
]==] ENV ${clip_sources} LABELS counts)
  add_library(coded_drum_machine OBJECT ${ALOOP_REPO}/src/dsp/coded_drum_machine.c)
  target_compile_options(coded_drum_machine PRIVATE -O2 -Wall -Wextra -Wno-unused-function)
  set(coded_kit_sources "src/dsp/coded_kits.cpp src/storage/performance_store.cpp src/storage/daw_projects.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp -lz")
  aloop_cxx(coded_kits "-std=c++17 -O2 -Wall -Wextra -Werror -pthread -I src -I src/dsp test/coded-kits/test.cpp ${coded_kit_sources}" coded_drum_machine)
  aloop_check("A kit played from code answers every drum to strength, never repeats a hit, adds under 32 frames to a strike, chokes, gives way to a recording and comes back from a save" [==[
grep -qs " $ALOOP_TEST_TMPFS " /proc/mounts || { echo "$ALOOP_TEST_TMPFS is not a mount point: skipped"; exit 77; }
"$<TARGET_FILE:coded_kits>" assets/factory-kits "$ALOOP_TEST_TMPFS"
]==] LOCK usb-tmpfs SERIAL)
  aloop_check("A kit played from code with one strength, the same hit twice, a late strike, no choke, a kick without its drive or a save that forgets the code must fail" [==[
grep -qs " $ALOOP_TEST_TMPFS " /proc/mounts || { echo "$ALOOP_TEST_TMPFS is not a mount point: skipped"; exit 77; }
out=$("$<TARGET_FILE:coded_kits>" assets/factory-kits "$ALOOP_TEST_TMPFS") || { echo "$out"; exit 1; }
if echo "$out" | grep -qx "no coded kits"; then exit 0; fi
for fault in one-strength same-hits late no-choke lost-on-save no-drive; do
  ! CODED_KITS_FAULT=$fault "$<TARGET_FILE:coded_kits>" assets/factory-kits "$ALOOP_TEST_TMPFS" || { echo "planted fault $fault was not caught"; exit 1; }
done
]==] LOCK usb-tmpfs SERIAL)
  aloop_cxx(hold_dials "-std=c++17 -O2 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Werror -pthread -I src -I src/dsp test/hold-dials/test.cpp src/dsp/coded_kits.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp" coded_drum_machine)
  aloop_check("The DRUM, HALF and DOUBLE dials: nothing at rest to the last bit, drum pitch, decay, filter, drive and sends, GLIDE and STOP, and the loop back on its grid when they are let go" "\"$<TARGET_FILE:hold_dials>\"")
  aloop_cxx(kit_bar "-std=c++17 -O2 -Wall -Wextra -Werror -pthread -I src -I src/dsp tools/by-ear/kit-bar.cpp ${coded_kit_sources}" coded_drum_machine)
  aloop_cxx(kit_rehit "-std=c++17 -O2 -Wall -Wextra -Werror -pthread -I src test/kit-rehit/test.cpp src/storage/performance_store.cpp src/storage/daw_projects.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp -lz")
  aloop_check("Every pad of the five factory kits hit again every 10 to 250 ms through the real Sampler, against independent voices, and a whole-kit groove before and after the soft knee" "\"$<TARGET_FILE:kit_rehit>\" assets/factory-kits \"$ALOOP_TEST_OUT/kit-rehit.md\"")

  aloop_area(effects)
  aloop_check("Render the pre and post stages before and after, and measure the difference" [==[
sh test/faust-stage-diff/run.sh "${ALOOP_TEST_BEFORE:-HEAD^}" 0
]==] TIMEOUT 1200)
  aloop_check("BUILD and CLOUD: untouched at rest, clean after a drop, every dial over its whole range in level and without clicks, repeats on the beat, tails that end" "sh test/stations/run.sh")
  aloop_check("DUB's delay and reverb: same sound as the Faust equations, no click at 0, no old echo, throws that ring out, freeze that holds" "sh test/dub-space/run.sh")
  aloop_check("The whole mix filter, low cut, sweep, tape stop, phaser and flanger: bit for bit at rest, on the beat, no click at a press, a release or a change of side" "sh test/mix-punch/run.sh")
  aloop_check("The live input has no click when microrepeat, pitch bend or the high-pass starts, changes or stops" "sh test/pre-stage-seams/run.sh")
  aloop_check("Gate sidebands and square LFO click" [==[
sh test/dub-gate/run.sh
cat build/dub-gate/dub-gate.tsv 2>/dev/null || true
]==] LABELS counts)
  if(ALOOP_ARM)
    aloop_check("Every float bit pattern and every sample word converts byte for byte as before, through the 16-wide, 4-wide and tail paths, on unaligned buffers between guard pages [glibc]" "sh test/pcm-format-neon/run.sh host")
    aloop_check("Instructions per 128-frame stereo block, before and after" "sh test/pcm-format-neon/instructions.sh" LABELS counts)
  endif()
  aloop_check("The cached gate decides exactly as the full scan over 24 million random observes" "sh test/playback-pacing-cache/run.sh")
  aloop_check("Instructions per observe, before and after" "sh test/playback-pacing-cache/instructions.sh" LABELS counts)

  aloop_area(loop)
  aloop_check("C++ loop engine on the shared pool matches dsp/loop.dsp (ADR-111 tolerance -60 dB) fed the float and the double master phase; float against double positions per octave band for 64-beat loops" "sh tools/loop-engine-parity/run.sh")
  aloop_check("No loop slips when the master phase steps back or time is lost" "sh test/loop-slip/run.sh")
  aloop_check("A take starts at the press sample, backdated through the engine pre-roll or started inside the block, with its press phase moved with it" "sh test/loop-arm-lead/run.sh")
  aloop_cxx(long_take "-std=c++17 -O2 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-format-truncation -pthread -I src/control -I src/storage test/long-take/test.cpp src/control/apc_grid.cpp src/dsp/loop_engine.cpp src/dsp/surge_synth_stub.cpp src/dsp/sample_pool.cpp")
  aloop_check("A take left running for a minute closes itself whole and plays, one near the limit lands on the grid, an erased take's length bends no new one, a take whose grid goes or comes while it records plays from its press" "\"$<TARGET_FILE:long_take>\"")
  aloop_cxx(grid_share "-std=c++17 -O1 -g -Wall -Wextra -Werror -pthread test/grid-share/test.cpp src/link/grid_share.cpp")
  aloop_check("A held loop grid is announced, heard, forgotten and let go over UDP, and a device ignores its own announcement" "\"$<TARGET_FILE:grid_share>\"")
  aloop_cxx(grid_birth "-std=c++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined test/grid-birth/test.cpp")
  aloop_check("The first block of a new loop grid is heard on the press, the loaded phrase top or the returning place, not one block ahead" "\"$<TARGET_FILE:grid_birth>\"")
  aloop_check("The longest take in the loop timing model" "node tools/loop-quantization-sim/longest-take.js")
  aloop_check("A take whose grid goes or comes while it records plays from its press in the loop timing model" "node tools/loop-quantization-sim/take-anchor.js")
  aloop_check("KO2 loop feed records and plays the routed take" "sh test/ko2-loop-feed/run.sh")
  aloop_check("Loop engine instructions per 64-frame block before and after; the output is bit-identical while no volume moves" "sh tools/efficiency/loops-bench-ab.sh \"$ALOOP_LOOPS_BASE\"" LABELS counts TIMEOUT 1200)
  aloop_check("Smoketest" [==[
node tools/loop-quantization-sim/smoketest.js
]==])
  aloop_check("Two-device Link sync" [==[
node tools/loop-quantization-sim/two-device-sync.js
]==])
  aloop_check("Remote transport join" [==[
node tools/loop-quantization-sim/remote-join.js
]==])
  aloop_check("Late join after standalone take" [==[
node tools/loop-quantization-sim/join-late.js
]==])
  aloop_check("Master length lands before beat count" [==[
node tools/loop-quantization-sim/beat-count-race.js
]==])
  aloop_check("Read head tracks the shared grid" [==[
node tools/loop-quantization-sim/read-head-lineup.js
]==])
  aloop_check("Non-divisor take wraps seamlessly at the master downbeat" [==[
node tools/loop-quantization-sim/non-divisor-wrap.js
]==])
  aloop_check("Clear resets the device to startup defaults" [==[
node tools/loop-quantization-sim/clear-reset-defaults.js
]==])
  aloop_check("Retune after recording" [==[
node tools/loop-quantization-sim/tempo-change.js
]==])
  aloop_check("Link dropout and reconnect" [==[
node tools/loop-quantization-sim/dropout.js
]==])
  aloop_check("Arm on a fine-grid boundary" [==[
node tools/loop-quantization-sim/arm-boundary.js
]==])
  aloop_check("Mismatched master lengths" [==[
node tools/loop-quantization-sim/mismatched-masters.js
]==])
  aloop_check("Take recorded at a drifted tempo" [==[
node tools/loop-quantization-sim/tempo-drift-take.js
]==])
  aloop_check("Long take lands on the phrase grid with accept-all-beats" [==[
node tools/loop-quantization-sim/long-take-quantize.js
]==])
  aloop_check("Takes cut to the nearest exponent-list quant and land without a shift" [==[
node tools/loop-quantization-sim/exponent-quantize.js
]==])
  aloop_check("Accept-all-beats control must fail the exponent-list quant check" [==[
if node tools/loop-quantization-sim/exponent-quantize.js --all-beats; then
  echo "negative control unexpectedly passed"
  exit 1
fi
]==])
  aloop_check("Varispeed punch stays baked in the take" [==[
node tools/loop-quantization-sim/varispeed-record.js
]==])
  aloop_check("The punch of a take is the one held at the stop press" [==[
node tools/loop-quantization-sim/punch-after-stop.js
]==])
  aloop_check("Latching the punch at the take's end must fail" [==[
if node tools/loop-quantization-sim/punch-after-stop.js --legacy; then
  echo "negative control unexpectedly passed"
  exit 1
fi
]==])
  aloop_check("Varispeed release under Link snaps the read head back to the grid" [==[
node tools/loop-quantization-sim/varispeed-release-link.js
]==])
  aloop_check("Varispeed release legacy effSpeed rule must fail under Link" [==[
if node tools/loop-quantization-sim/varispeed-release-link.js --legacy; then
  echo "negative control unexpectedly passed"
  exit 1
fi
]==])
  aloop_check("First take owns the session tempo" [==[
node tools/loop-quantization-sim/first-loop-tempo-owner.js
]==])
  aloop_check("Takes latch the tempo ratio, never the phase trim" [==[
node tools/loop-quantization-sim/two-take-rate-lock.js
]==])
  aloop_check("First take phrase turnaround sits one loop before the press" [==[
node tools/loop-quantization-sim/first-take-phrase-offset.js
]==])
  aloop_check("First take peer-gate control must fail the tempo owner check" [==[
if node tools/loop-quantization-sim/first-take-phrase-offset.js --legacy-peer-gate; then
  echo "negative control unexpectedly passed"
  exit 1
fi
]==])
  aloop_check("First take origin on the record-press sample" [==[
node tools/loop-quantization-sim/first-take-origin.js
]==])
  aloop_check("The first loop stays on the press grid when the Link origin is imposed with a peer" [==[
node tools/loop-quantization-sim/impose-quantum-first-take.js
]==])
  aloop_check("Impose-quantum control must fail on a stale loop quantum" [==[
if node tools/loop-quantization-sim/impose-quantum-first-take.js --legacy; then
  echo "negative control unexpectedly passed"
  exit 1
fi
]==])
  aloop_check("Join race holds a stale peer count at the tempo gate" [==[
node tools/loop-quantization-sim/join-race-tempo-authority.js
]==])
  aloop_check("CI workflow contract" [==[
node tools/ci-contract-check.js
]==])
  aloop_check("An empty slave takes the grid its peer announces and keeps it through its own take" [==[
node tools/loop-quantization-sim/empty-slave-adopt.js
]==])
  aloop_check("A peer that does not announce its grid must not be adopted" [==[
if node tools/loop-quantization-sim/empty-slave-adopt.js --no-announce; then
  echo "negative control unexpectedly passed"
  exit 1
fi
]==])
  aloop_check("Resample backdate tracks the measured fold latency" [==[
node tools/loop-quantization-sim/resample-backdate.js
]==])
  aloop_check("Resample impulse lands on the master grid" [==[
node tools/loop-quantization-sim/resample-impulse-landing.js
]==])
  aloop_check("Fold error on the 128-quantum capture" [==[
node tools/loop-quantization-sim/loop-quantum-fold.js
]==])
  aloop_check("128-beat phase capture folds at the loop quantum for rb=3/5/6/7" [==[
node tools/loop-quantization-sim/phase-capture-128-fold.js
]==])
  aloop_check("Rebase keeps the 128-beat phase capture on the loop grid at rb=3/5/6/7" [==[
node tools/loop-quantization-sim/phase-capture-128-rebase.js
]==])
  aloop_check("Shipped C++ captures phase at the loop quantum" [==[
node tools/loop-quantization-sim/device-loop-quantum-capture.js
]==])
  aloop_check("Visual beat cue software send stays on the Link beat grid" [==[
node tools/loop-quantization-sim/visual-beat-cue.js
]==])
  aloop_check("Visual beat cue +20 ms negative control must fail" [==[
if node tools/loop-quantization-sim/visual-beat-cue.js --control; then
  echo "negative control unexpectedly passed"
  exit 1
fi
node tools/loop-quantization-sim/visual-beat-cue.js --assert-control
]==])
  aloop_check("First-take metronome beat index locks to the take grid" [==[
node tools/loop-quantization-sim/first-take-beat-index.js
]==])
  aloop_check("First-take metronome shared-grid control must fail" [==[
if node tools/loop-quantization-sim/first-take-beat-index.js --no-fix; then
  echo "negative control unexpectedly passed"
  exit 1
fi
node tools/loop-quantization-sim/first-take-beat-index.js --assert-no-fix
]==])
  aloop_check("MIDI clock follower keeps every pulse through stalls, jumps and full ports" [==[
sh test/clock-follower/run.sh
]==])
  aloop_check("The KO gets the clock at power-on and its Start only with the first loop, on that loop's top" "sh test/ko-start/run.sh")
  aloop_check("Metronome flash starts and ends on the Link timeline with a bar colour" [==[
node tools/loop-quantization-sim/led-flash-schedule.js
]==])
  aloop_check("Metronome refresh-cadence control must fail" [==[
if node tools/loop-quantization-sim/led-flash-schedule.js --no-fix; then
  echo "negative control unexpectedly passed"
  exit 1
fi
node tools/loop-quantization-sim/led-flash-schedule.js --assert-no-fix
]==])
  aloop_check("Visual beat cue one-step-behind LED index control must fail" [==[
if node tools/loop-quantization-sim/visual-beat-cue.js --no-index-fix; then
  echo "negative control unexpectedly passed"
  exit 1
fi
node tools/loop-quantization-sim/visual-beat-cue.js --assert-no-index-fix
]==])
  aloop_check("Backwards phrase rebase does not emit a false boundary under the shipped ESP guard" [==[
node tools/loop-quantization-sim/phrase-rebase-backwards.js
]==])
  aloop_check("Backwards phrase rebase no-fix control must fail" [==[
if node tools/loop-quantization-sim/phrase-rebase-backwards.js --no-fix; then
  echo "negative control unexpectedly passed"
  exit 1
fi
node tools/loop-quantization-sim/phrase-rebase-backwards.js --no-fix --assert-control
]==])
  aloop_check("Backwards phrase rebase stale-hold one-step control must fail" [==[
if node tools/loop-quantization-sim/phrase-rebase-backwards.js --stale-hold; then
  echo "negative control unexpectedly passed"
  exit 1
fi
node tools/loop-quantization-sim/phrase-rebase-backwards.js --stale-hold --assert-stale-hold
]==])
  aloop_check("Fuzz" [==[
node tools/loop-quantization-sim/fuzz.js --trials=3000 --events=50
]==])

  aloop_area(pitch)
  aloop_cxx(pitch_bench "-O3 -std=c++17 -Wall -I effects/home/faust -I tools/pitch-tracker-bench tools/pitch-tracker-bench/bench.cpp")
  aloop_cxx(pitch_shift "-O3 -std=c++17 -Wall -I effects/home/faust -I tools/pitch-tracker-bench tools/pitch-tracker-bench/shift.cpp")
  aloop_check("Level-normalise the corpus and render the synthetic note changes" [==[
work="$ALOOP_TEST_OUT/pitch-tracker-bench"
rm -rf "$work"
node tools/corpus-level/normalise-corpus.mjs --src test-audio-corpus/instruments --out "$work/normalised" --rms 0.1
mkdir -p "$work/traces"
"$<TARGET_FILE:pitch_bench>" synth "$work"
]==] SETUP pitch-bench-corpus)
  aloop_check("Track the corpus with the legacy and new trackers and run the pitch-lock guard" [==[
work="$ALOOP_TEST_OUT/pitch-tracker-bench"
"$<TARGET_FILE:pitch_bench>" "$work/traces" "$work"/normalised/*.wav "$work/synth_leaps.f32" "$work/synth_vibrato.f32"
args=""
for f in "$work"/traces/*.new.f32; do args="$args $f ${f%.new.f32}.newg.f32"; done
"$<TARGET_FILE:pitch_bench>" guard $args
]==] SETUP pitch-bench-traces NEEDS pitch-bench-corpus)
  aloop_check("Tracker gate" [==[
work="$ALOOP_TEST_OUT/pitch-tracker-bench"
python3 tools/pitch-tracker-bench/score.py --traces "$work/traces" --trackers legacy,new,newg --truth "$work/synth_truth.f32" --out "$ALOOP_TEST_OUT/pitch-tracker-bench.json" --assert
]==] NEEDS pitch-bench-traces)
  aloop_check("Shifter gate" "\"$<TARGET_FILE:pitch_shift>\"")
  aloop_cxx(dsp_cli "-O2 -std=c++17 -I tools/dsp-cli -I effects/home/faust tools/dsp-cli/dsp_cli.cpp -lm -lpthread")
  aloop_cxx(formant_meter "-O2 -std=c++17 tools/formant-lab/formant_meter.cpp -lm")
  set(dsp_cli_env "DSP_CLI=$<TARGET_FILE:dsp_cli>")
  aloop_check("Build dsp_cli from the committed Faust codegen" "\"$<TARGET_FILE:dsp_cli>\" --list-zones")
  aloop_check("Measure the vocoder/formant layer over the corpus" [==[
python3 tools/formant-lab/measure-formant.py \
  --dsp-cli "$<TARGET_FILE:dsp_cli>" --meter "$<TARGET_FILE:formant_meter>" \
  --enforce authority,am,see,ripple,lmedian
]==] NEEDS corpus)
  aloop_check("Run interval-harmonizer onset accuracy check" "python3 test/pitch-tracker-transient/verify_highoctave_transient.py" ENV ${dsp_cli_env})
  aloop_check("Run plosive/mid-sustain-burst regression check" "python3 test/pitch-tracker-transient/verify_plosive_transient.py" ENV ${dsp_cli_env})
  aloop_check("Run chord correctness + voice-steal click-safety check" "python3 test/pitch-tracker-transient/verify_chord_and_voice_steal.py" ENV ${dsp_cli_env})
  aloop_check("Run formant vocal-morph control check" "python3 test/pitch-tracker-transient/verify_formant_morph.py" ENV ${dsp_cli_env})
  aloop_check("Run voice-as-bass diagnostic (non-blocking)" "python3 test/pitch-tracker-transient/verify_voice_as_bass.py" ENV ${dsp_cli_env})
  aloop_check("Without thresholds no number is printed" [==[
set +e
out=$(node tools/corpus-pitch-metric/measure.mjs --corpus test-audio-corpus/instruments --dsp-cli "$<TARGET_FILE:dsp_cli>" 2>&1)
rc=$?
set -e
if [ "$rc" -ne 2 ]; then printf '%s\n' "$out"; exit 1; fi
if printf '%s' "$out" | grep -Eq '[0-9]+\.[0-9]+'; then
  printf '%s\n' "$out"
  echo "a measurement was printed before thresholds were supplied"
  exit 1
fi
echo "refused with exit 2 and no measurement printed"
]==])
  aloop_check("Measure the corpus against its measured peaks" [==[
node tools/corpus-pitch-metric/measure.mjs \
  --corpus test-audio-corpus/instruments \
  --dsp-cli "$<TARGET_FILE:dsp_cli>" \
  --thresholds tools/corpus-pitch-metric/thresholds.json \
  --baseline tools/corpus-pitch-metric/baseline.json \
  --out "$ALOOP_TEST_OUT/corpus-pitch-metric.json"
]==])
  aloop_check("Known offsets, tempo changes, drift, missing kicks and beat slips are read back" "python3 test/kick-grid/test.py")

  aloop_area(control)
  aloop_cxx(controller_profile_harness "-std=c++17 -Wall -Wextra -I src/control -I src/storage test/controller-profile/controller-profile-harness.cpp")
  aloop_check("Every profile routes to a handled APC message, LEDs render, APC passes through unchanged" "\"$<TARGET_FILE:controller_profile_harness>\"")
  aloop_check("docs/CONTROLLERS.md matches the tables" [==[
"$<TARGET_FILE:controller_profile_harness>" --layouts > "$T/CONTROLLERS.md"
diff -u docs/CONTROLLERS.md "$T/CONTROLLERS.md"
]==])
  aloop_cxx(controller_site "-std=c++17 -Wall -Wextra -Werror -I src/control -I src/storage test/controller-profile/controller-site.cpp")
  aloop_check("docs/controllers/ pages match the tables" [==[
mkdir -p "$T/controllers"
"$<TARGET_FILE:controller_site>" "$T/controllers"
diff -r docs/controllers "$T/controllers"
]==])
  aloop_check("web/panels.json holds the controllers and holds of the tables" [==[
"$<TARGET_FILE:controller_site>" --panels > "$T/panels.json"
diff -u web/panels.json "$T/panels.json"
]==])
  aloop_check("The MIDI loop and clock compile against ALSA with every profile" [==[
for f in midi midi_clock; do g++ -std=c++17 -Wall -Wextra -Werror -fsyntax-only -I src/control -I src src/control/$f.cpp; done
]==])
  aloop_cxx(input_edges "-std=c++17 -Wall -Wextra -Werror -I src/control -I src/storage test/input-edges/test.cpp")
  aloop_check("Repeated note-ons and stray note-offs are dropped per source, and a closed source releases what it held" "\"$<TARGET_FILE:input_edges>\"")
  aloop_check("Wrong-expectation control must fail" [==[
if "$<TARGET_FILE:controller_profile_harness>" --wrong-expectation; then
  echo "negative control unexpectedly passed"
  exit 1
fi
]==] LABELS negative-control)
  aloop_cxx(led_beat_pad_harness "-std=c++17 -Wall -Wextra -I src/control -I src/storage test/led-beat-pad/led-beat-pad-harness.cpp src/control/apc_leds.cpp")
  aloop_check("Every beat is a visible change, every flash and background is sent, join and leave keep flashing" "\"$<TARGET_FILE:led_beat_pad_harness>\"")
  aloop_check("Pre-gap control must fail the visibility check" [==[
if "$<TARGET_FILE:led_beat_pad_harness>" --no-gap; then
  echo "negative control unexpectedly passed"
  exit 1
fi
]==] LABELS negative-control)
  set(play_flags "-std=c++17 -O2 -g -fsanitize=address,undefined -Wall -Wextra -Werror")
  aloop_cxx(play_mode "${play_flags} test/play-mode/test.cpp")
  aloop_check("The play-mode and parameters buttons, stored patterns and their lights" "\"$<TARGET_FILE:play_mode>\"")
  aloop_cxx(play_grid "${play_flags} -Wno-format-truncation -I src/control -I src/storage test/play-grid/test.cpp src/control/apc_grid.cpp src/control/apc_leds.cpp src/dsp/surge_synth_stub.cpp src/dsp/sample_pool.cpp")
  foreach(share RANGE 1 4)
    aloop_check("Real pads, keys and dials through the grid, the sampler and the lights [${share} of 4]" "\"$<TARGET_FILE:play_grid>\" ${share} 4")
  endforeach()
  aloop_cxx(moves_repeat "${play_flags} -Wno-format-truncation -I src/control -I src/storage test/moves-repeat/test.cpp src/control/apc_grid.cpp src/control/apc_leds.cpp src/dsp/surge_synth_stub.cpp src/dsp/sample_pool.cpp")
  aloop_check("What a hand does to a loop repeats with it: levels, held pads, synth dials, flat settings, undo, clear, saved performances; global dials do not" "\"$<TARGET_FILE:moves_repeat>\"")
  aloop_cxx(sound_shelf "${play_flags} -Wno-format-truncation -I src/control -I src/storage test/sound-shelf/test.cpp src/control/apc_grid.cpp src/control/apc_leds.cpp src/dsp/surge_synth_stub.cpp src/dsp/sample_pool.cpp")
  aloop_check("LIVE held chooses a sound from the grid, DRUM held a kit: a pad keeps what it was pressed as, a take runs on, undo brings the sound back" "\"$<TARGET_FILE:sound_shelf>\"")
  aloop_cxx(automation "${play_flags} -Wno-format-truncation -I src/control -I src/storage test/automation/test.cpp src/control/apc_grid.cpp src/control/apc_leds.cpp src/dsp/surge_synth_stub.cpp src/dsp/sample_pool.cpp")
  aloop_cxx(landing "${play_flags} -Wno-format-truncation -I src/control -I src/storage test/landing/test.cpp src/control/apc_grid.cpp src/control/apc_leds.cpp src/dsp/surge_synth_stub.cpp src/dsp/sample_pool.cpp")
  aloop_check("QUANT held gathers loops and an arrangement for the next bar, BUILD held starts a build of 4, 8 or 16 bars that drops by itself" "\"$<TARGET_FILE:landing>\"")
  aloop_check("AUTOMATION on held loops, inputs and the live input: moves repeat, takes inherit, CLEAR ALL and undo carry everything" "\"$<TARGET_FILE:automation>\"")
  aloop_check("Planted: a touched pad that also presses its loop is seen" [==[
if "$<TARGET_FILE:automation>" --a-touched-pad-also-presses; then
  echo "negative control unexpectedly passed"
  exit 1
fi
]==] LABELS negative-control)
  aloop_check("No script and no header keeps a hold or tap time of its own" "node test/press-times/test.cjs")
  set(whole_grid "src/control/apc_grid.cpp src/control/apc_leds.cpp src/dsp/surge_synth_stub.cpp src/dsp/sample_pool.cpp")
  foreach(percent 70 140)
    set(other_times "-std=c++17 -O2 -g -Wall -Wextra -Werror -Wno-format-truncation -pthread -DALOOP_PRESS_TIMES_PERCENT=${percent} -I src/control -I src/storage")
    foreach(program play-grid moves-repeat sound-shelf automation landing)
      string(REPLACE "-" "_" target "${program}_at_${percent}")
      aloop_cxx(${target} "${other_times} test/${program}/test.cpp ${whole_grid}")
      set(shares 1)
      if(program STREQUAL "play-grid")
        set(shares 1 2 3 4)
      endif()
      foreach(share IN LISTS shares)
        if(program STREQUAL "play-grid")
          aloop_check("test/${program} takes its press times from the code: every hold and tap at ${percent} % [${share} of 4]" "\"$<TARGET_FILE:${target}>\" ${share} 4")
        else()
          aloop_check("test/${program} takes its press times from the code: every hold and tap at ${percent} %" "\"$<TARGET_FILE:${target}>\"")
        endif()
      endforeach()
    endforeach()
    aloop_cxx(long_take_at_${percent} "${other_times} test/long-take/test.cpp src/dsp/loop_engine.cpp ${whole_grid}")
    aloop_check("test/long-take takes its press times from the code: every hold and tap at ${percent} %" "\"$<TARGET_FILE:long_take_at_${percent}>\"")
    aloop_cxx(together_at_${percent} "${other_times} test/volume-effects/together.cpp src/dsp/loop_engine.cpp ${whole_grid}")
    aloop_check("test/volume-effects/together takes its press times from the code: every hold and tap at ${percent} %" "\"$<TARGET_FILE:together_at_${percent}>\"")
    aloop_cxx(preset_buttons_at_${percent} "${other_times} test/preset-buttons/preset-buttons-harness.cpp")
    aloop_check("test/preset-buttons takes its press times from the code: every hold and tap at ${percent} %" "\"$<TARGET_FILE:preset_buttons_at_${percent}>\"")
    aloop_cxx(play_mode_at_${percent} "${other_times} test/play-mode/test.cpp")
    aloop_check("test/play-mode takes its press times from the code: every hold and tap at ${percent} %" "\"$<TARGET_FILE:play_mode_at_${percent}>\"")
  endforeach()
  set(random_player "-std=c++17 -O2 -g -rdynamic -Wall -Wextra -Werror -Wno-format-truncation -pthread -I src/control -I src/storage test/random-player/player.cpp src/dsp/loop_engine.cpp ${whole_grid}")
  aloop_cxx(random_player "${random_player}")
  aloop_cxx(random_player_sanitized "${random_player} -fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all")
  aloop_check("The random player finds each planted fault by its own rule and shrinks it" "\"$<TARGET_FILE:random_player>\" prove")
  aloop_check("The random player's kept finds stay mended [ASan and UBSan]" "\"$<TARGET_FILE:random_player_sanitized>\" cases test/random-player/cases")
  aloop_check("Two hands play for a minute and nothing that must hold gives way" "\"$<TARGET_FILE:random_player>\" search 1 1 60")
  aloop_cxx(flight_recorder "-std=c++17 -O2 -g -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror -pthread -I src/control test/flight-recorder/test.cpp")
  aloop_check("The flight recorder gives back every press to the bit, over a crash, when full and while it is written" "\"$<TARGET_FILE:flight_recorder>\" \"$T\"")
  aloop_check("Planted: a recorder that gives back another age is seen" "! \"$<TARGET_FILE:flight_recorder>\" \"$T\" planted" LABELS negative-control)
  aloop_cxx(every_function "-std=c++17 -O2 -g -Wall -Wextra -Werror -Wno-format-truncation -Wno-unused-result -pthread -DALOOP_STUB_SYNTH_IS_THERE -I src/control -I src/storage test/every-function/every-function.cpp src/dsp/loop_engine.cpp ${whole_grid}")
  aloop_check("Every hold, button, SHIFT job and dial changes exactly what it should, while it is held and after" "\"$<TARGET_FILE:every_function>\" check test/every-function/what-changes.tsv")
  aloop_check("Planted: every function that is dead, and every dial that does its neighbour's job, is seen" "\"$<TARGET_FILE:every_function>\" prove test/every-function/what-changes.tsv")
  aloop_cxx(self_test "-std=c++17 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror -I src/control test/self-test/test.cpp")
  aloop_check("The self test finds what is broken, plays every press nobody asked for and calls nothing good that it did not see" "\"$<TARGET_FILE:self_test>\"")
  foreach(fault clock pad sound)
    aloop_check("Planted: a self test that does not see the broken ${fault} is seen" "! \"$<TARGET_FILE:self_test>\" ${fault}" LABELS negative-control)
  endforeach()
  aloop_cxx(one_clock "${play_flags} -I src/control test/one-clock/test.cpp")
  aloop_check("The KO gets one clock beside an SMK-37 and an APC, and its notes from the keyboard touch no loop" "\"$<TARGET_FILE:one_clock>\"")
  aloop_cxx(sequencer_voices "${play_flags} -I src/dsp test/sequencer-voices/test.cpp src/dsp/sample_pool.cpp")
  aloop_check("Sampler and synth notes land on their sample, a drum clear keeps the keys, repeats keep two voices, hats choke, held keys are never stolen" "\"$<TARGET_FILE:sequencer_voices>\"")
  aloop_cxx(preset_buttons_harness "-std=c++17 -Wall -Wextra -Werror -I src/control test/preset-buttons/preset-buttons-harness.cpp")
  aloop_check("Taps, stores, sampler states, clears and their lights" "\"$<TARGET_FILE:preset_buttons_harness>\"")
  aloop_cxx(drum_store_harness "-std=c++17 -O1 -Wall -Wextra -Werror -I src/dsp test/drum-store/drum-store-harness.cpp src/dsp/sample_pool.cpp")
  aloop_check("A stored drum keeps its audio, a failed store keeps the previous drum, a clear frees its chunks" "\"$<TARGET_FILE:drum_store_harness>\"")
  aloop_check("The no-Surge stub still compiles against the header" "g++ -std=c++17 -Wall -Wextra -Werror -c -I src -o \"$T/surge_synth_stub.o\" src/dsp/surge_synth_stub.cpp")

  aloop_area(telemetry)
  aloop_cxx(block_flight "-std=c++17 -O2 -Wall -Wextra -Werror -I src test/block-flight/test.cpp")
  aloop_check("Every block's work, processor time and late start stand in the flight record, and the longest of the minute and since the start are the true ones" "\"$<TARGET_FILE:block_flight>\"")
  aloop_check("A block record with a lost bit, a wrapped stall, a minute that never quietens or a blind sum must fail" [==[
for fault in lost-bit wraps never-quiet blind-sum; do
  ! BLOCK_FLIGHT_FAULT=$fault "$<TARGET_FILE:block_flight>" || { echo "planted fault $fault was not caught"; exit 1; }
done
]==])
  aloop_check("Recorded status replies, positive control" "node test/status-fields-verify/verify-status-fields.js")
  aloop_check("Positive and negative controls" "node test/status-fields-verify/run-controls.js")
  aloop_cxx(nonfinite_harness "-std=c++17 -Wall -Wextra -Werror test/telemetry-json/nonfinite-harness.cpp")
  aloop_check("Non-finite telemetry numbers print as JSON null" [==[
set -o pipefail
"$<TARGET_FILE:nonfinite_harness>" | node test/telemetry-json/verify-nonfinite.js
]==])
  aloop_check("The binary reads its own build id and names its commit only from its own build record" [==[
g++ -std=c++17 -O2 -Wall -Wextra -Werror -Wl,--build-id test/build-identity/test.cpp -o "$T/build-identity"
"$T/build-identity" "$(readelf -n "$T/build-identity" | sed -n 's/.*Build ID: //p')"
]==])
  aloop_cxx(query_harness "-std=c++17 -O2 -Wall -Wextra -Werror -pthread test/telemetry-json/query-harness.cpp src/control/telemetry.cpp")
  aloop_check("Status queries are answered when they arrive, status.json is written at most once a second" "\"$<TARGET_FILE:query_harness>\"")
  aloop_check("Four device-only verifier names and gate" "node test/status-fields-verify/check-hardware-verifier-names.js")

  aloop_area(ci)
  aloop_check("Archive anchors resolve" "node tools/check-archive-anchors.js")
  aloop_check("Every script the docs run directly is 100755 in git with a #! line" "node tools/check-script-modes.cjs")
  aloop_check("Syntax" "node --check tools/witness-summary/summarise.mjs")
  aloop_check("NOT DETECTED keeps its own verdict" [==[
printf '%s\n' '[loopback-witness] LOCK note=60 expect 261.63 Hz measured NOT DETECTED (seg rms 0.012000 silent rms 0.000100 peak 0.030000)' > "$T/nd.txt"
node tools/witness-summary/summarise.mjs --json "$T/nd.txt" | node -e 'let s="";process.stdin.on("data",d=>s+=d).on("end",()=>{const r=JSON.parse(s);if(r.verdict!=="NOT_DETECTED"){console.error("verdict "+r.verdict);process.exit(1)}console.log("verdict "+r.verdict)})'
]==])
  aloop_check("INVALID keeps its own verdict" [==[
printf '%s\n' '[loopback-witness] LOCK note=62 expect 293.66 Hz INVALID (seg rms 0.000100 silent rms 0.000090 0.9 dB over silent, need 10 dB, 3 valid hops): no measurement' > "$T/inv.txt"
node tools/witness-summary/summarise.mjs --json "$T/inv.txt" | node -e 'let s="";process.stdin.on("data",d=>s+=d).on("end",()=>{const r=JSON.parse(s);if(r.verdict!=="INVALID"){console.error("verdict "+r.verdict);process.exit(1)}console.log("verdict "+r.verdict)})'
]==])
  aloop_check("Octave jump count is parsed" [==[
printf '%s\n' '[loopback-witness] octave jumps in first 2s: 2 [t=300ms 500ms] of 20 valid hops' > "$T/jumps.txt"
node tools/witness-summary/summarise.mjs --json "$T/jumps.txt" | node -e 'let s="";process.stdin.on("data",d=>s+=d).on("end",()=>{const r=JSON.parse(s);if(r.octave_jumps!==2||r.valid_hops!==20){console.error(JSON.stringify(r));process.exit(1)}console.log("octave_jumps "+r.octave_jumps)})'
]==])
  aloop_check("A one-sample phase spike is not a persistent excursion" [==[
printf '%s\n' '1792768968000 1 true 120 0 1' '1792768969000 1 true 120 0 1' '1792768970000 1 true 120 0.151 1' '1792768971000 1 true 120 0 1' > "$T/spike.txt"
printf '%s\n' '1792768968000 1 true 120 0 1' '1792768969000 1 true 120 0.151 1' '1792768970000 1 true 120 0.160 1' '1792768971000 1 true 120 0 1' > "$T/run2.txt"
node tools/witness-summary/summarise.mjs --json "$T/spike.txt" | node -e 'let s="";process.stdin.on("data",d=>s+=d).on("end",()=>{const r=JSON.parse(s);if(r.phase_err_max!==0.151||r.phase_err_persistent!==0){console.error(JSON.stringify(r));process.exit(1)}console.log("spike max "+r.phase_err_max+" persistent "+r.phase_err_persistent)})'
node tools/witness-summary/summarise.mjs --json "$T/run2.txt" | node -e 'let s="";process.stdin.on("data",d=>s+=d).on("end",()=>{const r=JSON.parse(s);if(r.phase_err_max!==0.16||r.phase_err_persistent!==1){console.error(JSON.stringify(r));process.exit(1)}console.log("run max "+r.phase_err_max+" persistent "+r.phase_err_persistent)})'
]==])
endif()

if(ALOOP_TEST_LANE STREQUAL "device")
  aloop_area(io)
  aloop_cxx(fixed_format_harness "-std=c++17 -O2 -Wall -Wextra -Werror test/telemetry-json/fixed-format-harness.cpp")
  aloop_check("Telemetry number formatting equals snprintf under musl" "\"$<TARGET_FILE:fixed_format_harness>\"")
  aloop_check("Remembered math equals libm and fmod bit for bit [musl]" "sh test/remembered-math/run.sh")
  aloop_check("Every float bit pattern and every sample word converts byte for byte as before, through the 16-wide, 4-wide and tail paths, on unaligned buffers between guard pages [musl]" "sh test/pcm-format-neon/run.sh host")
  aloop_device_cxx(pcm_format_aloop_flags "-Wall -Wextra -Werror test/pcm-format/test.cpp")
  aloop_check("Native sample format conversion, on the NEON path [aloop flags]" "\"$<TARGET_FILE:pcm_format_aloop_flags>\"" LABELS aloop-flags)

  aloop_area(loop)
  set(ALOOP_FAUST_PREGENERATED ${ALOOP_REPO}/build/host-tests/faust CACHE PATH "Faust C++ that test/host-tests/codegen.sh wrote in the ubuntu CI image; Faust runs only there")
  if(NOT EXISTS ${ALOOP_FAUST_PREGENERATED}/gen_loop.cpp)
    message(FATAL_ERROR "${ALOOP_FAUST_PREGENERATED}/gen_loop.cpp is missing: run sh test/host-tests/codegen.sh in the ubuntu CI image first")
  endif()
  aloop_device_cxx(loop_parity_aloop_flags "-I ${ALOOP_FAUST_PREGENERATED} tools/loop-engine-parity/parity.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp")
  aloop_check("C++ loop engine on the shared pool matches dsp/loop.dsp (ADR-111 tolerance -60 dB) fed the float and the double master phase; float against double positions per octave band for 64-beat loops [aloop flags]" "\"$<TARGET_FILE:loop_parity_aloop_flags>\"" LABELS aloop-flags)
  aloop_device_cxx(phase_precision_aloop_flags "tools/loop-engine-parity/phase-precision.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp")
  aloop_check("C++ loop engine on the shared pool matches dsp/loop.dsp (ADR-111 tolerance -60 dB) fed the float and the double master phase; float against double positions per octave band for 64-beat loops [aloop flags, phase precision]" "\"$<TARGET_FILE:phase_precision_aloop_flags>\"" LABELS aloop-flags)
  aloop_device_cxx(loop_slip_aloop_flags "test/loop-slip/test.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp")
  aloop_check("No loop slips when the master phase steps back or time is lost [aloop flags]" "\"$<TARGET_FILE:loop_slip_aloop_flags>\"" LABELS aloop-flags)
  aloop_device_cxx(phrase_anchor "test/phrase-anchor/phrase_anchor.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp")
  aloop_check("Take speed survives tempo drift" "\"$<TARGET_FILE:phrase_anchor>\" take-speed" LABELS aloop-flags)
  aloop_check("Grid snap never drops recorded content" "\"$<TARGET_FILE:phrase_anchor>\" content" LABELS aloop-flags)
  aloop_check("Content phase anchor" "\"$<TARGET_FILE:phrase_anchor>\" phase-anchor" LABELS aloop-flags)
  aloop_check("Master length jitter" "\"$<TARGET_FILE:phrase_anchor>\" jitter" LABELS aloop-flags)
  foreach(contraction off fast)
    aloop_device_cxx(phrase_anchor_contract_${contraction} "test/phrase-anchor/phrase_anchor.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp")
    target_compile_options(phrase_anchor_contract_${contraction} PRIVATE -ffp-contract=${contraction})
  endforeach()
  aloop_check("Fused multiply-adds change the loop engine's samples on the shipped ISA, so its checks build with the aloop flags" [==[
"$<TARGET_FILE:phrase_anchor_contract_off>" dump "$T/contract-off.f32"
"$<TARGET_FILE:phrase_anchor_contract_fast>" dump "$T/contract-fast.f32"
if cmp -s "$T/contract-off.f32" "$T/contract-fast.f32"; then
  echo "-ffp-contract=off and -ffp-contract=fast rendered the drifted takes bit for bit alike"
  exit 1
fi
echo "-ffp-contract=off and =fast differ in $(cmp -l "$T/contract-off.f32" "$T/contract-fast.f32" | wc -l) bytes of the drifted takes"
]==] LABELS aloop-flags)
endif()

if(ALOOP_TEST_LANE STREQUAL "slow")
  aloop_check("FEEDBACK at 110 % for five minutes stays in level at every tempo and TIME, with SHIMMER, SCATTER and tape stop on top" "sh test/runaway/run.sh" TIMEOUT 1500)
  aloop_area(link)
  aloop_check("The bridge builds warning-free against Link and wakes, publishes and applies through it" "sh test/link-bridge/real-link.sh \"${FETCHCONTENT_BASE_DIR}/abletonlink-src\"")

  aloop_area(control)
  aloop_cxx(note_sequencer "-std=c++17 -O2 -g -fsanitize=address,undefined -Wall -Wextra -Werror test/note-sequencer/test.cpp")
  aloop_check("Note repeat, arp and pattern stay on the loop clock, 30 minutes per rate and 100 passes" "\"$<TARGET_FILE:note_sequencer>\"")

  aloop_area(sampler)
  aloop_cxx(sampler_states "-std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I src/dsp test/sampler-states/sampler-states-harness.cpp src/dsp/sample_pool.cpp")
  aloop_check("Sampler states switch without a click, a leak or a changed sound" "\"$<TARGET_FILE:sampler_states>\"")

  aloop_area(synth)
  aloop_cxx(synth_patch_model "-std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I src test/synth-patch/model.cpp src/dsp/surge_synth_stub.cpp")
  aloop_cxx(shelf_bank "-std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I src test/shelf-bank/test.cpp")
  aloop_check("The 64 numbered places offer exactly the canonical passed list, the 192 others every other sound once" "\"$<TARGET_FILE:shelf_bank>\" web/shelf.json")
  aloop_check("Every sound and every patch dial fits the screen, reads back, comes back and steps round" "\"$<TARGET_FILE:synth_patch_model>\"")
  if(TARGET synth_patch_sound)
    add_custom_target(synth_patch_sound_for_checks ALL DEPENDS synth_patch_sound)
    aloop_check("Every patch dial turns under held notes without the heap and returns to the sound as it came; the sounds are levelled; motion follows the tempo" "HOME=/tmp \"$<TARGET_FILE:synth_patch_sound>\"" TIMEOUT 1200)
  endif()
  if(TARGET surge_lookahead)
    add_custom_target(surge_lookahead_for_checks ALL DEPENDS surge_lookahead)
    aloop_check("Inline equals depth 1 one block early and depth 3 three blocks early bit-exact; timed notes at depth 3 and inline; keybed onset; fallback in a chord; the start-up decision" "HOME=/tmp SYNTH_LOOKAHEAD_PACED=0 sh test/synth-lookahead/run.sh \"$<TARGET_FILE:surge_lookahead>\"" TIMEOUT 1200)
    aloop_check("A stalled worker is late at depths 1 and 2 and never at depth 3, paced by the clock on a machine that keeps pace" "HOME=/tmp \"$<TARGET_FILE:surge_lookahead>\"" SERIAL TIMEOUT 600)
  endif()

  aloop_area(effects)
  aloop_check("The poly bank follows the audio-thread tracker and renders what it rendered before" "sh test/shared-tracker-follow/run.sh \"$ALOOP_STF_BASE\"" TIMEOUT 1500)
  aloop_check("PreStage against the Faust pre stage, output difference and callgrind cost per 64-frame block" [==[
sh test/pre-stage-parity/run.sh
cat build/pre-stage-parity/cost.tsv build/pre-stage-parity/summary.txt 2>/dev/null || true
]==] LABELS counts TIMEOUT 2700)
  aloop_check("Parity on the corpus and instructions per 64-frame block" [==[
sh test/post-parity/run.sh
cat build/post-parity/post-parity.tsv build/post-parity/instructions.tsv 2>/dev/null || true
]==] LABELS counts TIMEOUT 1800)

  aloop_area(pitch)
  aloop_check("Run pitchtracker_ac.dsp steady-state accuracy check" "python3 test/pitch-tracker-transient/verify_ac_tracker_steadystate_bias.py" LOCK pitchtracker-render TIMEOUT 1500)
  aloop_check("Measure octave stability under a timbre shift" "python3 test/pitch-tracker-transient/verify_ac_tracker_timbre_shift.py" LOCK pitchtracker-render TIMEOUT 1500)
  aloop_check("Diagnose isolated floor-estimator convergence (no main lowpass loop)" "python3 test/pitch-tracker-transient/diag_isolate_floor.py" LOCK pitchtracker-render TIMEOUT 1500)
  aloop_check("Trace main-loop y trajectory (baseline vs frequency-scaled main tracker)" "python3 test/pitch-tracker-transient/diag_trace_main_loop.py" LOCK pitchtracker-render TIMEOUT 1500)

  aloop_area(loop)
  aloop_check("Phrase-anchor scenarios on dsp/loop.dsp under the pinned DawDreamer, the reference the C++ phrase-anchor checks port" [==[
if [ ! -d "${ALOOP_DAWDREAMER:-}" ]; then
  echo "dsp/loop.dsp and the phrase-anchor scripts already passed under DawDreamer at this content hash: skipped"
  exit 77
fi
export PYTHONPATH="$ALOOP_DAWDREAMER"
python3 test/phrase-anchor/verify_take_speed_at_drift.py
python3 test/phrase-anchor/verify_take_content_integrity.py
python3 test/phrase-anchor/verify_phase_anchor.py
python3 test/phrase-anchor/verify_masterlen_jitter.py
mkdir -p .host-tests/reference-passed
sha256sum dsp/loop.dsp test/phrase-anchor/*.py > .host-tests/reference-passed/loop-dsp.sha256
]==] LABELS reference TIMEOUT 1800)
endif()
