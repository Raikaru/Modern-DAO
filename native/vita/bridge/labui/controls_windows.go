//go:build windows && amd64

package labui

const (
	idSetup = 101 + iota
	idSteps
	idPause
	idResume
	idClose
	idAwake
	idDrive
)

const setupSteps = "1. Stop FTP. In VitaShell, install this package\n" +
	"    ux0:data/dao-trail-qa/dao-qa.vpk\n" +
	"2. Follow Start-Here.txt to activate this user module under *main\n" +
	"    ux0:data/dao-trail-qa/trailcompanion.suprx\n" +
	"3. Close other games. Use private Wi-Fi. No USB link is needed.\n" +
	"4. Keep the Vita plugged into external power for unattended tests."

const everyday = "Leave the rclone mount active and this window open or minimized.\n" +
	"Close other games on the Vita and stay on private Wi-Fi.\n" +
	"Unattended tests require external power. No USB link is needed.\n\n" +
	"Pause stops new tests. The current test can finish on the Vita.\n" +
	"Press Circle in the test to stop it. Close this window to disconnect."

const usbSetup = "1. Files verified. Eject the Vita drive in Windows. End USB mode.\n" +
	"2. In VitaShell, open ux0:data/dao-trail-qa. Follow USB-Start.txt\n" +
	"    to install the USB provider. Keep the existing *main line.\n" +
	"3. Install dao-qa.vpk only if the DAO Trail QA bubble is missing.\n" +
	"4. Restart once. Unlock on the home screen with the cable attached.\n" +
	"5. Leave this panel open. It will check the USB serial port."

const usbEveryday = "Use a data cable. Leave VitaShell drive mode and close other apps.\n" +
	"Keep this window open or minimized and leave rclone mounted.\n" +
	"The PC may supply data without charging your Vita. New tests need\n" +
	"external power or at least 50% battery. Pause stops new requests.\n" +
	"To release USB, follow the instructions in USB-Start.txt.\n" +
	"The local startup note is ux0:data/dao-trail-qa/link-state.txt."

const noWifi = "The panel is retrying. This edition uses private Wi-Fi for tests.\n" +
	"USB file mode and Sony Content Manager cannot provide this link.\n" +
	"If setup is complete, keep the existing pairing and check the note\n" +
	"in VitaShell at ux0:data/dao-trail-qa/link-state.txt.\n\n" +
	"The first Wi-Fi module predates this startup note."

type controls struct {
	body, warning                                               paint
	badge, folder, address, notice, stage                       control
	report, heading, help, steps, suspend, restart, exit, awake control
	drive                                                       control
	setupPage, mainPage                                         []control
	lastText                                                    string
}

func (p *panel) build(s Settings) {
	title, heading, normal, strong, small := p.font(24, 600), p.font(20, 600), p.font(16, 400), p.font(16, 600), p.font(15, 400)
	navy := p.paint(0xffffff, 0x153149)
	mint := p.paint(0x9de6db, 0x153149)
	accent := p.paint(0x147c77, 0x147c77)
	muted := p.paint(0x41566b, 0xffffff)
	p.warning = p.paint(0x9a2b1a, 0xffffff)
	static := func(s string, x, y, w, h int, font uintptr, palette paint, extra uintptr) control {
		return p.add("STATIC", s, 0, label|extra, 0, x, y, w, h, font, palette)
	}
	const centerLine = 0x200 // SS_CENTERIMAGE
	const right = 2          // SS_RIGHT
	const scroll = 0x200000  // WS_VSCROLL
	name, headingText, subtext := "DAO Trail Lab", "Pair your Vita", "Use private Wi-Fi only. Pairing uses plain FTP once."
	input, hint := "2. VitaShell FTP address and port", "Example   ftp://192.168.1.23:1337"
	action, note := "Pair and stage files", "In VitaShell, press SELECT to start FTP. Leave it open during pairing."
	if s.USB {
		name, headingText, subtext = "DAO Trail USB", "Set up the cable once", "Use VitaShell USB drive mode for setup. Tests use USB serial."
		input, hint = "2. VitaShell drive letter", "Example   E:\\"
		action, note = "Prepare USB drive", "Select the Vita drive containing data and app. Keep it connected."
	}
	if s.Stock {
		name, headingText = "DAO Trail Campaign", "Use VitaCompanion 1.13 over USB"
		subtext = "Keep Vita Wi-Fi off. Online, this plugin opens FTP and command ports."
		action, note = "Stage two files", "Use the same card you verified in DAO Trail USB 2."
	}
	for _, c := range []control{
		static("", 0, 0, 24, 62, normal, navy, 0),
		static(name, 24, 0, 366, 62, title, navy, centerLine),
		static("", 636, 0, 24, 62, normal, navy, 0),
		static("", 0, 62, width, 3, normal, accent, 0),
	} {
		c.show(true)
	}
	p.badge = static("", 390, 0, 246, 62, strong, mint, centerLine|right)
	p.badge.show(true)
	p.setupPage = []control{
		static(headingText, 24, 83, 612, 30, heading, p.body, 0),
		static(subtext, 24, 117, 612, 24, normal, muted, 0),
		static("1. DAO Vita Bench folder", 24, 151, 305, 23, strong, p.body, 0),
		static("Paste the path from File Explorer", 329, 152, 307, 22, small, muted, right),
	}
	p.folder = p.add("EDIT", s.Folder, 0, editLine, clientEdge, 24, 179, 612, 28, normal, paint{})
	p.setupPage = append(p.setupPage, p.folder,
		static(input, 24, 225, 338, 23, strong, p.body, 0),
		static(hint, 362, 226, 274, 22, small, muted, right))
	p.address = p.add("EDIT", s.FTP, 0, editLine, clientEdge, 24, 253, 612, 28, normal, paint{})
	p.notice = p.add("EDIT", "", 0, editText|scroll, 0, 24, 334, 612, 66, normal, p.body)
	p.stage = p.add("BUTTON", action, idSetup, button|1, 0, 336, 418, 188, 38, strong, paint{})
	p.setupPage = append(p.setupPage, p.address,
		static(note, 24, 297, 612, 25, normal, muted, 0),
		p.notice, p.stage)

	p.report = p.add("EDIT", "", 0, editText|scroll, 0, 24, 121, 612, 78, normal, p.body)
	p.heading = static("", 24, 211, 612, 30, heading, p.body, 0)
	p.help = p.add("EDIT", "", 0, editText, 0, 24, 245, 612, 132, normal, muted)
	p.awake = p.add("BUTTON", "Keep this PC awake on AC power while testing is enabled", idAwake,
		button|3, 0, 24, 379, 612, 24, normal, p.body) // BS_AUTOCHECKBOX
	p.awake.send(0xf1, 1, 0) // BM_SETCHECK
	p.steps = p.add("BUTTON", "Setup steps", idSteps, button, 0, 24, 418, 148, 38, normal, paint{})
	p.suspend = p.add("BUTTON", "Pause", idPause, button, 0, 282, 418, 110, 38, normal, paint{})
	p.restart = p.add("BUTTON", "Resume", idResume, button, 0, 404, 418, 120, 38, normal, paint{})
	p.mainPage = []control{static("Test status", 24, 83, 612, 30, heading, p.body, 0),
		p.report, p.heading, p.help, p.awake, p.steps, p.suspend, p.restart}
	if s.USB {
		p.drive = p.add("BUTTON", "Check drive", idDrive, button, 0, 179, 418, 96, 38, normal, paint{})
		p.mainPage = append(p.mainPage, p.drive)
	}
	p.exit = p.add("BUTTON", "Close", idClose, button, 0, 536, 418, 100, 38, normal, paint{})
	p.exit.show(true)
}

func (p *panel) showPage() {
	for _, c := range p.setupPage {
		c.show(!p.paired)
	}
	for _, c := range p.mainPage {
		c.show(p.paired)
	}
	p.lastText = ""
	if p.paired {
		p.showHelp()
	} else if p.stock {
		p.feedback("Read Offline-USB.txt before proceeding. The PC stages two files in the QA folder only. You control activation on the Vita.\nUse a dedicated offline Vita and a trusted PC.", false)
	} else if p.usb {
		p.feedback("Checks all six DAO area files before preparing the drive.\nThe VitaCompanion driver needs manual activation on the Vita.\nReview USB-Start.txt before continuing.", false)
	} else {
		p.feedback("Pairing copies the QA app and its user module to the Vita.\nYou’ll finish installation on the Vita using Start-Here.txt.", false)
	}
	p.updateButtons()
}

func (p *panel) showHelp() {
	if p.stock {
		if p.link != Verified && (p.cardConfig == "present" || p.cardConfig == "unknown") {
			first := "Another tai/config.txt exists on the selected card."
			if p.cardConfig == "unknown" {
				first = "Could not check the selected card for tai/config.txt."
			}
			p.heading.text("Check which configuration loads first")
			if p.instructions {
				p.help.text(first + "\nIt may take priority over ur0 at startup. Neither was edited.\nEject the drive. Keep Wi-Fi off and leave both files alone.\nSee Offline-USB.txt before activating anything.")
				p.steps.text("Why this matters")
			} else {
				p.help.text(first + "\nThe loader can use a different card during startup.\nThe PC cannot tell which configuration took effect.\nKeep Wi-Fi off. Leave storage and plugin settings alone.")
				p.steps.text("Setup advice")
			}
		} else if p.instructions {
			p.heading.text("One-time change on the Vita")
			p.help.text("1. Eject in Windows. End USB drive mode. Keep Vita Wi-Fi off.\n2. Follow Offline-USB.txt for the two files in dao-trail-qa.\n3. Use one user module. Keep the current kernel driver.\n4. Restart once. Unlock and leave the home screen open.\n5. Leave the cable connected. The panel checks stock USB.")
			p.steps.text("Everyday use")
		} else {
			p.heading.text("VitaCompanion 1.13   /   USB serial")
			p.help.text("Keep Vita Wi-Fi off. The plugin opens FTP and command ports\nwhen online. Use a trusted cable and keep rclone running.\nSigned campaign data goes to the separate QA cache.\nKeep the Vita charged. Pause stops tests and transfers.\nSee Offline-USB.txt for the cache and restore instructions.")
			p.steps.text("Setup steps")
		}
		return
	}
	if p.usb {
		if p.instructions {
			p.heading.text("Finish USB setup once")
			p.help.text(usbSetup)
			p.steps.text("Everyday use")
		} else {
			p.heading.text("USB testing")
			p.help.text(usbEveryday)
			p.steps.text("Setup steps")
		}
		return
	}
	if p.instructions {
		p.heading.text("First installation only")
		p.help.text(setupSteps)
		p.steps.text("Everyday use")
	} else if p.link == Waiting {
		p.heading.text("Waiting for the Wi-Fi link")
		p.help.text(noWifi)
		p.steps.text("Setup steps")
	} else {
		p.heading.text("While testing")
		p.help.text(everyday)
		p.steps.text("Setup steps")
	}
}

func (p *panel) feedback(message string, failed bool) {
	if message == p.lastText && !failed {
		return
	}
	out := p.notice
	if p.paired {
		out = p.report
	}
	p.colors[out] = p.body
	if failed {
		p.colors[out] = p.warning
	}
	out.report(message)
	p.lastText = message
}

func (p *panel) updateButtons() {
	ready := p.busy == idle && !p.closing
	p.folder.enable(!p.paired && ready)
	p.address.enable(!p.paired && ready)
	p.stage.enable(!p.paired && ready)
	p.suspend.enable(p.started && !p.paused && ready)
	p.restart.enable(p.paired && (!p.started || p.paused) && ready)
	if !p.started && ready {
		p.restart.text("Retry start")
	} else {
		p.restart.text("Resume")
	}
	p.exit.enable(!p.closing)
	if p.usb {
		p.drive.enable(p.paired && ready && (p.link != Verified || p.paused))
	}
	label := "SETUP"
	switch {
	case p.closing:
		label = "CLOSING"
	case p.busy == setup:
		label = "STAGING FILES"
	case p.busy == start:
		label = "STARTING"
	case p.busy == pause:
		label = "PAUSING"
	case p.busy == resume:
		label = "RESUMING"
	case p.paused:
		label = "PAUSED"
	case p.started && p.link == Verified:
		label = "VITA LINKED"
	case p.started && p.link == Waiting:
		label = "NO VITA REPLY"
	case p.started:
		label = "CHECKING LINK"
	case p.paired:
		label = "STOPPED"
	}
	p.badge.text(label)
}

func (p *panel) command(id uintptr) {
	switch id {
	case idSetup:
		p.begin(setup)
	case idDrive:
		if p.usb && p.paired && !p.closing && p.busy == idle && (p.link != Verified || p.paused) {
			p.checkDrive = true
			if p.started && !p.paused {
				p.begin(pause)
			} else {
				p.editDrive()
			}
		}
	case idSteps:
		p.instructions = !p.instructions
		p.showHelp()
	case idPause:
		p.begin(pause)
	case idResume:
		if p.started {
			p.begin(resume)
		} else {
			p.begin(start)
		}
	case idClose, 2:
		p.close() // IDCANCEL
	}
}

func (p *panel) shortcut(c control, key uintptr) bool {
	switch key {
	case 13: // Enter
		if c == p.folder {
			p.address.focus()
			return true
		}
		if c == p.address {
			p.begin(setup)
			return true
		}
	case 'A':
		if c == p.folder || c == p.address || c == p.notice || c == p.report || c == p.help {
			if ctrl, _, _ := getKeyState.Call(0x11); ctrl&0x8000 != 0 {
				c.send(0xb1, 0, ^uintptr(0)) // EM_SETSEL
				return true
			}
		}
	}
	return false
}
