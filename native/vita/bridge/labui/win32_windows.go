//go:build windows && amd64

package labui

import (
	"fmt"
	"strings"
	"syscall"
	"unsafe"
)

// The panel uses only standard Windows controls and system DLLs.
var (
	user               = syscall.NewLazyDLL("user32.dll")
	gdi                = syscall.NewLazyDLL("gdi32.dll")
	moduleHandle       = syscall.NewLazyDLL("kernel32.dll").NewProc("GetModuleHandleW")
	powerStatus        = syscall.NewLazyDLL("kernel32.dll").NewProc("GetSystemPowerStatus")
	executionState     = syscall.NewLazyDLL("kernel32.dll").NewProc("SetThreadExecutionState")
	registerClass      = user.NewProc("RegisterClassW")
	unregisterClass    = user.NewProc("UnregisterClassW")
	loadCursor         = user.NewProc("LoadCursorW")
	createWindow       = user.NewProc("CreateWindowExW")
	destroyWindow      = user.NewProc("DestroyWindow")
	defaultProc        = user.NewProc("DefWindowProcW")
	getMessage         = user.NewProc("GetMessageW")
	dispatchMessage    = user.NewProc("DispatchMessageW")
	translateMessage   = user.NewProc("TranslateMessage")
	isDialogMessage    = user.NewProc("IsDialogMessageW")
	send               = user.NewProc("SendMessageW")
	post               = user.NewProc("PostMessageW")
	setTimer           = user.NewProc("SetTimer")
	showWindow         = user.NewProc("ShowWindow")
	showScrollBar      = user.NewProc("ShowScrollBar")
	enableWindow       = user.NewProc("EnableWindow")
	focusWindow        = user.NewProc("SetFocus")
	getKeyState        = user.NewProc("GetKeyState")
	getText            = user.NewProc("GetWindowTextW")
	setText            = user.NewProc("SetWindowTextW")
	adjustRect         = user.NewProc("AdjustWindowRectEx")
	systemParams       = user.NewProc("SystemParametersInfoW")
	threadDPI          = user.NewProc("SetThreadDpiAwarenessContext")
	systemDPI          = user.NewProc("GetDpiForSystem")
	solidBrush         = gdi.NewProc("CreateSolidBrush")
	setTextColor       = gdi.NewProc("SetTextColor")
	setBackgroundColor = gdi.NewProc("SetBkColor")
	createFont         = gdi.NewProc("CreateFontW")
	deleteObject       = gdi.NewProc("DeleteObject")
)

const (
	wmClose       = 0x10
	wmCommand     = 0x111
	wmTimer       = 0x113
	wmStaticColor = 0x138
	wmKeyDown     = 0x100
	wmResult      = 0x8001 // WM_APP + 1, carries no pointers or data.
	wsChild       = 0x40000000
	wsTabStop     = 0x10000
	wsOverlapped  = 0x00ca0000 // caption, system menu and minimize
	clientEdge    = 0x200
	editLine      = wsTabStop | 0x80         // ES_AUTOHSCROLL
	editText      = wsTabStop | 0x804 | 0x40 // ES_READONLY | ES_MULTILINE | ES_AUTOVSCROLL
	label         = 0x80                     // SS_NOPREFIX
	button        = wsTabStop
)

type windowClass struct {
	style                            uint32
	callback                         uintptr
	classBytes, windowBytes          int32
	module, icon, cursor, background uintptr
	menu, name                       *uint16
}

type message struct {
	window  uintptr
	id      uint32
	w, l    uintptr
	time    uint32
	x, y    int32
	private uint32
}

type rect struct{ left, top, right, bottom int32 }

func wide(s string) *uint16 {
	p, _ := syscall.UTF16PtrFromString(strings.ReplaceAll(s, "\x00", ""))
	return p
}

type control uintptr

func (c control) text(s string) {
	s = strings.ReplaceAll(strings.ReplaceAll(s, "\r\n", "\n"), "\n", "\r\n")
	setText.Call(uintptr(c), uintptr(unsafe.Pointer(wide(s))))
}

func (c control) report(s string) {
	c.text(s)
	// Leave short status messages uncluttered. A long error stays selectable
	// and can be scrolled even when it wraps across multiple lines.
	lines, _, _ := send.Call(uintptr(c), 0xba, 0, 0) // EM_GETLINECOUNT
	var scroll uintptr
	if lines > 3 {
		scroll = 1
	}
	showScrollBar.Call(uintptr(c), 1, scroll) // SB_VERT
}

func (c control) value() string {
	// WM_SETTEXT and the edit limit use the same maximum as Windows paths.
	buf := make([]uint16, 32768)
	n, _, _ := getText.Call(uintptr(c), uintptr(unsafe.Pointer(&buf[0])), uintptr(len(buf)))
	return strings.TrimSpace(syscall.UTF16ToString(buf[:n]))
}

func (c control) show(visible bool) {
	var how uintptr
	if visible {
		how = 5
	} // SW_SHOW
	showWindow.Call(uintptr(c), how)
}

func (c control) enable(enabled bool) {
	var value uintptr
	if enabled {
		value = 1
	}
	enableWindow.Call(uintptr(c), value)
}

func (c control) focus() { focusWindow.Call(uintptr(c)) }

func (c control) send(msg, w, l uintptr) {
	send.Call(uintptr(c), msg, w, l)
}

// Refresh only the system idle timer. No display request, permanent
// power-plan change or background service. Respect explicit sleep.
func (c control) keepAwakeOnAC() {
	checked, _, _ := send.Call(uintptr(c), 0xf0, 0, 0) // BM_GETCHECK
	if checked != 1 {
		return
	}
	var status struct {
		AC, Battery, Percent, Flags byte
		Remaining, Full             uint32
	}
	if ok, _, _ := powerStatus.Call(uintptr(unsafe.Pointer(&status))); ok != 0 && status.AC == 1 {
		executionState.Call(1) // ES_SYSTEM_REQUIRED without ES_CONTINUOUS
	}
}

// Use a thread-local DPI context, leaving the rest of the process alone.
// Older Windows builds apply their normal DPI virtualization.
func useDPI() func() {
	if threadDPI.Find() == nil {
		if old, _, _ := threadDPI.Call(^uintptr(1)); old != 0 { // SYSTEM_AWARE
			return func() { threadDPI.Call(old) }
		}
	}
	return func() {}
}

const width, height = 660, 480

type layout struct {
	dpi        int
	x, y, w, h int
}

func (l layout) px(n int) int { return (n*l.dpi + 48) / 96 }

func screenLayout() (layout, error) {
	var screen rect
	if r, _, err := systemParams.Call(48, 0, uintptr(unsafe.Pointer(&screen)), 0); r == 0 { // SPI_GETWORKAREA
		return layout{}, fmt.Errorf("read work area: %w", err)
	}
	dpi := 96
	if systemDPI.Find() == nil {
		if d, _, _ := systemDPI.Call(); d > 0 {
			dpi = int(d)
		}
	}
	// Keep the entire panel, including its title bar, on small laptop screens.
	l := layout{dpi: dpi}
	sw, sh := int(screen.right-screen.left), int(screen.bottom-screen.top)
	for {
		bounds := rect{right: int32(l.px(width)), bottom: int32(l.px(height))}
		if ok, _, err := adjustRect.Call(uintptr(unsafe.Pointer(&bounds)), wsOverlapped, 0, 0); ok == 0 {
			return layout{}, fmt.Errorf("measure window: %w", err)
		}
		l.w, l.h = int(bounds.right-bounds.left), int(bounds.bottom-bounds.top)
		if (l.w <= sw && l.h <= sh) || l.dpi <= 72 {
			break
		}
		l.dpi -= 4
	}
	l.x, l.y = int(screen.left)+(sw-l.w)/2, int(screen.top)+(sh-l.h)/2
	return l, nil
}

// COLORREF uses little-endian BGR.
func rgb(hex uintptr) uintptr {
	return ((hex & 255) << 16) | (hex & 0xff00) | ((hex >> 16) & 255)
}

type paint struct{ text, background, brush uintptr }

type window struct {
	layout
	hwnd, module uintptr
	objects      []uintptr
	colors       map[control]paint
	err          error
}

func (w *window) keep(h uintptr, err error) uintptr {
	if h == 0 && w.err == nil {
		w.err = fmt.Errorf("create window resource: %w", err)
	}
	if h != 0 {
		w.objects = append(w.objects, h)
	}
	return h
}

func (w *window) font(size, weight int) uintptr {
	h, _, err := createFont.Call(uintptr(-w.px(size)), 0, 0, 0, uintptr(weight), 0, 0, 0, 1, 0, 0, 5, 0,
		uintptr(unsafe.Pointer(wide("Segoe UI"))))
	return w.keep(h, err)
}

func (w *window) paint(foreground, background uintptr) paint {
	h, _, err := solidBrush.Call(rgb(background))
	return paint{rgb(foreground), rgb(background), w.keep(h, err)}
}

func (w *window) add(class, title string, id, style, extra uintptr, x, y, cx, cy int, font uintptr, color paint) control {
	h, _, err := createWindow.Call(extra, uintptr(unsafe.Pointer(wide(class))), uintptr(unsafe.Pointer(wide(title))),
		wsChild|style, uintptr(w.px(x)), uintptr(w.px(y)), uintptr(w.px(x+cx)-w.px(x)), uintptr(w.px(y+cy)-w.px(y)),
		w.hwnd, id, w.module, 0)
	c := control(w.keepChild(h, err))
	if color.brush != 0 {
		w.colors[c] = color
	}
	c.send(0x30, font, 0) // WM_SETFONT
	if class == "EDIT" && style == editLine {
		c.send(0xc5, 32767, 0) // EM_SETLIMITTEXT
		margin := uintptr(w.px(7))
		c.send(0xd3, 3, margin|margin<<16) // EM_SETMARGINS
	}
	return c
}

func (w *window) keepChild(h uintptr, err error) uintptr {
	if h == 0 && w.err == nil {
		w.err = fmt.Errorf("create control: %w", err)
	}
	return h // DestroyWindow releases the children.
}
