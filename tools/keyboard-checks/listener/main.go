package main

import (
	"encoding/binary"
	"encoding/hex"
	"errors"
	"flag"
	"fmt"
	"net"
	"os"
	"os/signal"
	"regexp"
	"strings"
	"syscall"
	"time"
	"unsafe"
)

const (
	learnedControls = "/etc/aloop-midimap.conf"
	setAside        = "/etc/aloop-midimap.conf.before-keyboard-checks"
	thereWasNone    = "none\n"
	portalSocket    = "/run/aloop/portal.sock"
	aloopLog        = "/var/log/aloop.log"
	reloadControls  = "U"
	usualLayout     = "M-VAVE SMK-37 SMK-dee"
	bluetoothFamily = 31
	hciProtocol     = 1
	monitorChannel  = 2
	noDevice        = 0xffff
	eventReceived   = 3
	dataReceived    = 5
	attributes      = 4
	notification    = 0x1b
	disconnected    = 0x05
	leMeta          = 0x3e
)

type monitorAddress struct{ family, device, channel uint16 }

func openMonitor() (int, error) {
	fd, err := syscall.Socket(bluetoothFamily, syscall.SOCK_RAW|syscall.SOCK_CLOEXEC, hciProtocol)
	if err != nil {
		return -1, err
	}
	at := monitorAddress{bluetoothFamily, noDevice, monitorChannel}
	if _, _, failed := syscall.Syscall(syscall.SYS_BIND, uintptr(fd), uintptr(unsafe.Pointer(&at)), unsafe.Sizeof(at)); failed != 0 {
		return -1, failed
	}
	patience := syscall.Timeval{Sec: 1}
	if err := syscall.SetsockoptTimeval(fd, syscall.SOL_SOCKET, syscall.SO_RCVTIMEO, &patience); err != nil {
		return -1, err
	}
	return fd, syscall.SetsockoptInt(fd, syscall.SOL_SOCKET, syscall.SO_TIMESTAMPNS, 1)
}

func arrivalOf(control []byte) int64 {
	messages, err := syscall.ParseSocketControlMessage(control)
	if err != nil {
		return time.Now().UnixNano()
	}
	for _, m := range messages {
		if m.Header.Level == syscall.SOL_SOCKET && m.Header.Type == syscall.SCM_TIMESTAMPNS && len(m.Data) >= 16 {
			return int64(binary.LittleEndian.Uint64(m.Data))*1e9 + int64(binary.LittleEndian.Uint64(m.Data[8:]))
		}
	}
	return time.Now().UnixNano()
}

type assembler struct{ waiting map[uint16][]byte }

func (a *assembler) notificationIn(packet []byte) []byte {
	if len(packet) < 4 {
		return nil
	}
	head := binary.LittleEndian.Uint16(packet)
	handle, continues := head&0x0fff, head>>12&3 == 1
	if continues {
		a.waiting[handle] = append(a.waiting[handle], packet[4:]...)
	} else {
		a.waiting[handle] = append([]byte(nil), packet[4:]...)
	}
	whole := a.waiting[handle]
	if len(whole) < 4 || len(whole) < 4+int(binary.LittleEndian.Uint16(whole)) {
		return nil
	}
	delete(a.waiting, handle)
	if binary.LittleEndian.Uint16(whole[2:]) != attributes || len(whole) < 8 || whole[4] != notification {
		return nil
	}
	return whole[7:]
}

func say(format string, values ...any) {
	if _, err := fmt.Printf(format+"\n", values...); err != nil {
		letPlayAgain()
		os.Exit(1)
	}
}

func layoutInUse() string {
	log, err := os.ReadFile(aloopLog)
	if err != nil {
		return usualLayout
	}
	found := regexp.MustCompile("reading Bluetooth \"[^\"]*\" \\((.+?) profile").FindAllSubmatch(log, -1)
	if len(found) == 0 {
		return usualLayout
	}
	return string(found[len(found)-1][1])
}

func tellPortal() error {
	to, err := net.DialUnix("unixgram", nil, &net.UnixAddr{Name: portalSocket, Net: "unixgram"})
	if err != nil {
		return err
	}
	defer to.Close()
	_, err = to.Write([]byte(reloadControls))
	return err
}

func letPlayAgain() error {
	before, err := os.ReadFile(setAside)
	if errors.Is(err, os.ErrNotExist) {
		return nil
	}
	if err != nil {
		return err
	}
	if string(before) == thereWasNone {
		err = os.Remove(learnedControls)
	} else {
		err = os.WriteFile(learnedControls, before, 0644)
	}
	if err != nil && !errors.Is(err, os.ErrNotExist) {
		return err
	}
	if err := tellPortal(); err != nil {
		return err
	}
	return os.Remove(setAside)
}

func keepFromPlaying(layout string) error {
	before, err := os.ReadFile(learnedControls)
	if errors.Is(err, os.ErrNotExist) {
		before, err = []byte(thereWasNone), nil
	}
	if err != nil {
		return err
	}
	var rows strings.Builder
	for number := 0; number < 128; number++ {
		for channel := 0; channel < 16; channel++ {
			fmt.Fprintf(&rows, "%s|note %d %d note 0 0 ignore\n", layout, channel, number)
		}
		for _, channel := range []int{0, 12, 15} {
			fmt.Fprintf(&rows, "%s|cc %d %d cc 0 0 ignore\n", layout, channel, number)
		}
	}
	if err := os.WriteFile(setAside, before, 0600); err != nil {
		return err
	}
	if err := os.WriteFile(learnedControls, []byte(rows.String()), 0644); err != nil {
		return err
	}
	return tellPortal()
}

func listen(fd int, until time.Time, stop <-chan os.Signal) {
	packet, control := make([]byte, 4096), make([]byte, 256)
	parts := assembler{map[uint16][]byte{}}
	aliveAt := time.Now()
	for time.Now().Before(until) {
		select {
		case <-stop:
			return
		default:
		}
		if time.Since(aliveAt) >= time.Second {
			say("A")
			aliveAt = time.Now()
		}
		n, m, _, _, err := syscall.Recvmsg(fd, packet, control, 0)
		if err != nil || n < 6 {
			continue
		}
		at, kind, body := arrivalOf(control[:m]), binary.LittleEndian.Uint16(packet), packet[6:n]
		if kind == dataReceived {
			if midi := parts.notificationIn(body); midi != nil {
				say("N %d %s", at, hex.EncodeToString(midi))
			}
		} else if kind == eventReceived && len(body) > 0 && body[0] == disconnected {
			say("E %d lost", at)
		} else if kind == eventReceived && len(body) > 3 && body[0] == leMeta && (body[2] == 1 || body[2] == 10) && body[3] == 0 {
			say("E %d connected", at)
		}
	}
}

func main() {
	seconds := flag.Int("seconds", 1200, "")
	mute := flag.Bool("mute", true, "")
	onlyRestore := flag.Bool("restore", false, "")
	flag.Parse()
	signal.Ignore(syscall.SIGPIPE)
	stop := make(chan os.Signal, 1)
	signal.Notify(stop, syscall.SIGTERM, syscall.SIGINT, syscall.SIGHUP)
	if err := letPlayAgain(); err != nil {
		say("F cannot put back what an earlier listener set aside: %v", err)
		os.Exit(1)
	}
	if *onlyRestore {
		say("I the keyboard plays the MC-420 again")
		return
	}
	fd, err := openMonitor()
	if err != nil {
		say("F the Bluetooth monitor does not open: %v", err)
		os.Exit(1)
	}
	if *mute {
		layout := layoutInUse()
		if err := keepFromPlaying(layout); err != nil {
			letPlayAgain()
			say("F the keyboard could not be kept from playing: %v", err)
			os.Exit(1)
		}
		say("I keys, pads, knobs and faders of \"%s\" do nothing on the MC-420 while this runs", layout)
	}
	listen(fd, time.Now().Add(time.Duration(*seconds)*time.Second), stop)
	if err := letPlayAgain(); err != nil {
		say("F the keyboard is still kept from playing: %v", err)
		os.Exit(1)
	}
	say("I the keyboard plays the MC-420 again")
}
