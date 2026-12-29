//go:build windows && amd64

package labui

const (
	idSetup = 101 + iota
	idSteps
	idPause
	idResume
	idClose
	idAwake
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

type controls struct {
	body, warning                                               paint
	badge, folder, address, notice, stage                       control
	report, heading, help, steps, suspend, restart, exit, awake control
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
	for _, c := range []control{
		static("", 0, 0, 24, 62, normal, navy, 0),
		static("DAO Trail Lab", 24, 0, 366, 62, title, navy, centerLine),
		static("", 636, 0, 24, 62, normal, navy, 0),
		static("", 0, 62, width, 3, normal, accent, 0),
	} {
		c.show(true)
	}
	p.badge = static("", 390, 0, 246, 62, strong, mint, centerLine|right)
	p.badge.show(true)
	p.setupPage = []control{
		static("Pair your Vita", 24, 83, 612, 30, heading, p.body, 0),
		static("Use private Wi-Fi only. Pairing uses plain FTP once.", 24, 117, 612, 24, normal, muted, 0),
		static("1. DAO Vita Bench folder", 24, 151, 305, 23, strong, p.body, 0),
		static("Paste the path from File Explorer", 329, 152, 307, 22, small, muted, right),
	}
	p.folder = p.add("EDIT", s.Folder, 0, editLine, clientEdge, 24, 179, 612, 28, normal, paint{})
	p.setupPage = append(p.setupPage, p.folder,
		static("2. VitaShell FTP address and port", 24, 225, 338, 23, strong, p.body, 0),
		static("Example   ftp://192.168.1.23:1337", 362, 226, 274, 22, small, muted, right))
	p.address = p.add("EDIT", s.FTP, 0, editLine, clientEdge, 24, 253, 612, 28, normal, paint{})
	p.notice = p.add("EDIT", "", 0, editText|scroll, 0, 24, 334, 612, 66, normal, p.body)
	p.stage = p.add("BUTTON", "Pair and stage files", idSetup, button|1, 0, 336, 418, 188, 38, strong, paint{})
	p.setupPage = append(p.setupPage, p.address,
		static("In VitaShell, press SELECT to start FTP. Leave it open during pairing.", 24, 297, 612, 25, normal, muted, 0),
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
	} else {
		p.feedback("Pairing copies the QA app and its user module to the Vita.\nYou’ll finish installation on the Vita using Start-Here.txt.", false)
	}
	p.updateButtons()
}

func (p *panel) showHelp() {
	if p.instructions {
		p.heading.text("Finish setup on the Vita")
		p.help.text(setupSteps)
		p.steps.text("Everyday use")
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
	case p.started:
		label = "TESTS ENABLED"
	case p.paired:
		label = "STOPPED"
	}
	p.badge.text(label)
}

func (p *panel) command(id uintptr) {
	switch id {
	case idSetup:
		p.begin(setup)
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
