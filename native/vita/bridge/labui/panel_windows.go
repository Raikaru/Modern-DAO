//go:build windows && amd64

// Package labui provides the Windows panel for DAO Trail Lab. It owns only
// the window. All pairing, test activity and persistence belong to the caller.
package labui

import (
	"errors"
	"fmt"
	"runtime"
	"strings"
	"sync"
	"syscall"
	"unsafe"
)

type Settings struct {
	Folder, FTP string
	Paired      bool
	USB         bool
	Stock       bool
	CardConfig  string
}

// Each device operation is a separate exchange. Show the outcome of the
// last exchange independently from whether the worker is running.
type LinkState uint32

const (
	Checking LinkState = iota
	Waiting
	Verified
)

// Actions run serially off the window thread. Setup should return when
// staging finishes. Start and Resume should launch work and return promptly.
// Pause should stop work before returning. Status supplies short, public text.
type Actions struct {
	Setup      func(Settings) error
	CardConfig func() string
	Start      func() error
	Pause      func()
	Status     func() string
	Link       func() LinkState
	Resume     func() error
}

type operation int

const (
	idle operation = iota
	setup
	start
	pause
	resume
	status
)

type request struct {
	op       operation
	settings Settings
}

type response struct {
	op         operation
	cardConfig string
	text       string
	err        error
	link       LinkState
}

// Only this goroutine calls the supplied functions. The queues hold at most
// one status poll and one command. Never send Go pointers through Windows.
func (p *panel) worker(a Actions) {
	defer close(p.stopped)
	running := false
	for job := range p.jobs {
		r := response{op: job.op}
		switch job.op {
		case setup:
			r.err = a.Setup(job.settings)
			if r.err == nil && a.CardConfig != nil {
				r.cardConfig = a.CardConfig()
			}
		case start:
			r.err = a.Start()
			running = r.err == nil
		case pause:
			a.Pause()
			running = false
		case resume:
			r.err = a.Resume()
			running = r.err == nil
		case status:
			r.text = a.Status()
			if a.Link != nil {
				r.link = a.Link()
			}
		}
		p.responses <- r
		post.Call(p.hwnd, wmResult, 0, 0)
	}
	if running { // The message loop exited unexpectedly, without WM_CLOSE.
		a.Pause()
	}
}

type panel struct {
	window
	controls
	jobs                    chan request
	responses               chan response
	stopped                 chan struct{}
	busy                    operation
	paired, started, paused bool
	polling, closing, done  bool
	instructions            bool
	cardConfig              string
	usb                     bool
	stock                   bool
	checkDrive              bool
	link                    LinkState
}

func (p *panel) editDrive() {
	p.checkDrive, p.started, p.paired, p.paused = false, false, false, false
	p.link = Checking
	p.address.text("")
	p.showPage()
	p.feedback("Select the drive with your original DAO files and pairing.\nUse SD2Vita if it holds ux0. Keep the original Windows account.\nThe panel checks the existing files before copying.", false)
	p.address.focus()
}

func (p *panel) poll() {
	if p.started && !p.paused && !p.polling && !p.closing && p.busy == idle {
		p.polling = true
		p.jobs <- request{op: status}
	}
}

func (p *panel) begin(op operation) {
	if p.closing || p.busy != idle {
		return
	}
	job := request{op: op}
	switch op {
	case setup:
		if p.paired {
			return
		}
		job.settings = Settings{Folder: strings.Trim(p.folder.value(), "\""), FTP: p.address.value(), USB: p.usb}
		if job.settings.Folder == "" || job.settings.FTP == "" {
			if p.usb {
				p.feedback("Enter the DAO Vita Bench folder and the VitaShell drive letter.", true)
			} else {
				p.feedback("Enter the DAO Vita Bench folder and the FTP address with its port.", true)
			}
			if job.settings.Folder == "" {
				p.folder.focus()
			} else {
				p.address.focus()
			}
			return
		}
		if p.usb {
			p.feedback("Checking the selected Vita drive. Leave the cable connected until verification finishes.", false)
		} else {
			p.feedback("Keep VitaShell FTP open while the files transfer. This may take a few minutes.", false)
		}
	case start:
		if !p.paired || p.started {
			return
		}
		p.feedback("Starting DAO Trail Lab…", false)
	case pause:
		if !p.started || p.paused {
			return
		}
		p.feedback("Pausing tests…", false)
	case resume:
		if !p.paused {
			return
		}
		p.feedback("Resuming tests…", false)
	}
	p.busy = op
	p.updateButtons()
	p.jobs <- job
}

// Wait for an in-progress action before stopping the worker. Closing during
// setup never starts tests or abruptly interrupts a transfer.
func (p *panel) close() {
	p.closing = true
	p.updateButtons()
	if p.busy != idle {
		p.feedback("Waiting for the current operation to finish before closing…", false)
		return
	}
	if p.started && !p.paused {
		p.feedback("Stopping tests…", false)
		p.busy = pause
		p.jobs <- request{op: pause}
		return
	}
	p.done = true
}

func (p *panel) finish(r response) {
	if r.op == status {
		p.polling = false
		if !p.closing && p.busy == idle && !p.paused && r.text != "" {
			if p.link != r.link {
				p.link = r.link
				if p.link == Verified {
					p.instructions = false
				}
				p.showHelp()
				p.updateButtons()
			}
			p.feedback(r.text, p.link == Waiting)
		}
		return
	}
	p.busy = idle
	if r.err == nil {
		switch r.op {
		case setup:
			p.paired, p.instructions = true, true
			p.cardConfig = r.cardConfig
		case start, resume:
			p.link = Checking
			p.started, p.paused = true, false
		case pause:
			p.paused = true
		}
	}
	if p.closing {
		p.close()
		return
	}
	if r.err != nil {
		p.feedback(r.err.Error(), true)
	} else if r.op == setup {
		p.showPage()
		p.begin(start)
		return
	} else if r.op == pause {
		if p.checkDrive {
			p.editDrive()
			return
		}
		p.feedback("Paused. Choose Resume when the Vita is ready.", false)
	} else {
		p.feedback("Waiting for test status…", false)
		p.poll()
	}
	p.updateButtons()
}

var (
	runLock  sync.Mutex
	active   *panel // accessed only on the window thread
	callback = syscall.NewCallback(windowProc)
)

func windowProc(h, msg, w, l uintptr) uintptr {
	if p := active; p != nil && p.hwnd == h {
		switch msg {
		case wmCommand:
			if w>>16 == 0 {
				p.command(w & 0xffff)
			} // BN_CLICKED
			return 0
		case wmClose:
			p.close()
			return 0
		case wmTimer:
			p.poll()
			if p.started && !p.paused && !p.closing && p.busy == idle {
				p.awake.keepAwakeOnAC()
			}
			return 0
		case wmResult:
			select {
			case result := <-p.responses:
				p.finish(result)
			default:
			}
			return 0
		case wmStaticColor:
			if palette, ok := p.colors[control(l)]; ok {
				setTextColor.Call(w, palette.text)
				setBackgroundColor.Call(w, palette.background)
				return palette.brush
			}
		}
	}
	ret, _, _ := defaultProc.Call(h, msg, w, l)
	return ret
}

// Run shows one visible window until the user closes it. A paired launch or
// successful setup automatically calls Start. Closing stops any active worker.
func Run(initial Settings, a Actions) error {
	if (!initial.Paired && a.Setup == nil) || a.Start == nil || a.Resume == nil || a.Pause == nil || a.Status == nil {
		return errors.New("missing DAO Trail Lab callback")
	}
	if !runLock.TryLock() {
		return errors.New("DAO Trail Lab is already open in this process")
	}
	defer runLock.Unlock()
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()
	defer useDPI()()
	sizing, err := screenLayout()
	if err != nil {
		return err
	}
	module, _, _ := moduleHandle.Call(0)
	cursor, _, _ := loadCursor.Call(0, 32512) // IDC_ARROW
	p := &panel{
		window: window{layout: sizing, module: module, colors: make(map[control]paint)},
		paired: initial.Paired, usb: initial.USB, stock: initial.Stock, cardConfig: initial.CardConfig,
		jobs: make(chan request, 2), responses: make(chan response, 2), stopped: make(chan struct{}),
	}
	defer func() {
		for _, obj := range p.objects {
			deleteObject.Call(obj)
		}
	}()
	p.body = p.paint(0x1a2b3a, 0xffffff)
	if p.err != nil {
		return p.err
	}
	class := windowClass{callback: callback, module: module, cursor: cursor, background: p.body.brush, name: wide("DAOTrailLabPanel")}
	atom, _, err := registerClass.Call(uintptr(unsafe.Pointer(&class)))
	if atom == 0 {
		return fmt.Errorf("register window class: %w", err)
	}
	defer unregisterClass.Call(atom, module)
	title := "DAO Trail Lab"
	if initial.USB {
		title = "DAO Trail USB"
	}
	if initial.Stock {
		title = "DAO Trail - VitaCompanion USB"
	}
	hwnd, _, err := createWindow.Call(0, atom, uintptr(unsafe.Pointer(wide(title))), wsOverlapped,
		uintptr(p.x), uintptr(p.y), uintptr(p.w), uintptr(p.h), 0, 0, module, 0)
	if hwnd == 0 {
		return fmt.Errorf("create window: %w", err)
	}
	p.hwnd, active = hwnd, p
	defer func() { active = nil; destroyWindow.Call(hwnd) }()
	p.build(initial)
	if p.err != nil {
		return p.err
	}
	if id, _, err := setTimer.Call(hwnd, 1, 1000, 0); id == 0 {
		return fmt.Errorf("create status timer: %w", err)
	}

	go p.worker(a)
	defer func() { close(p.jobs); <-p.stopped }()
	p.showPage()
	control(hwnd).show(true)
	if p.paired {
		p.begin(start)
	} else {
		p.folder.focus()
	}
	for !p.done {
		var m message
		ok, _, err := getMessage.Call(uintptr(unsafe.Pointer(&m)), 0, 0, 0)
		if int32(ok) <= 0 {
			if int32(ok) == -1 {
				return fmt.Errorf("read window message: %w", err)
			}
			break
		}
		if m.id == wmKeyDown && p.shortcut(control(m.window), m.w) {
			continue
		}
		if handled, _, _ := isDialogMessage.Call(hwnd, uintptr(unsafe.Pointer(&m))); handled == 0 {
			translateMessage.Call(uintptr(unsafe.Pointer(&m)))
			dispatchMessage.Call(uintptr(unsafe.Pointer(&m)))
		}
	}
	return nil
}
