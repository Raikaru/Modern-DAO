//go:build lab && linkcheck && amd64

package main

import (
	"context"
	"errors"
	"net/netip"
	"path/filepath"
	"time"

	"golang.org/x/sys/windows"
)

// Only the release packager supplies this file. A development build can
// still inspect a link but cannot offer a change to the handheld.
var diagnosticModule []byte

func dialog(text string, options uint32) bool {
	id, err := windows.MessageBox(0, windows.StringToUTF16Ptr(text), windows.StringToUTF16Ptr("DAO Trail Link Check"), options|windows.MB_SETFOREGROUND)
	const idYes = 6 // Win32 IDYES
	return err == nil && id == idYes
}
func approve(text string) bool {
	return dialog(text, windows.MB_YESNO|windows.MB_ICONQUESTION|windows.MB_DEFBUTTON2)
}
func show(text string) { dialog(text, windows.MB_OK|windows.MB_ICONINFORMATION) }

func testPaired(cfg labPair) (deviceFlags, error) {
	ctx, cancel := context.WithTimeout(context.Background(), 9*time.Second)
	defer cancel()
	c := companion{endpoint: netip.AddrPortFrom(cfg.Address, labPort), key: cfg.Key}
	return c.check(ctx)
}

func main() {
	lock, err := windows.CreateMutex(nil, false, windows.StringToUTF16Ptr("Local\\DAO-Trail-Link-Check"))
	if lock != 0 {
		defer windows.CloseHandle(lock)
	}
	if err != nil {
		show("The link checker is already running or could not start.")
		return
	}
	local, err := windows.KnownFolderPath(windows.FOLDERID_LocalAppData, 0)
	if err != nil || !filepath.IsAbs(local) {
		show(localDisk.Error())
		return
	}
	cfg, err := loadPair(filepath.Join(local, "DAO Trail Lab", "pair.dpapi"))
	if err != nil || !cfg.valid() {
		show("No matching DAO Trail Lab pairing was found. Use the Windows account that paired this Vita.")
		return
	}
	defer clear(cfg.Key[:])
	flags, err := testPaired(cfg)
	if err == nil {
		msg := "The encrypted link works. No changes needed."
		if why := flags.ready(); why != nil {
			msg += "\n\n" + why.Error()
		}
		show(msg + "\n\nStop VitaShell FTP if it is on. Leave the panel running.")
		return
	}
	r := linkReport{Issue: classifyLink(err)}
	if !approve(r.Issue.message() + "\n\nOn your trusted private Wi-Fi, start FTP in VitaShell with SELECT. Check that it shows " + cfg.Address.String() + ":1337. If it differs, choose No.\n\nRead the DAO module and startup note and check whether ux0:tai/config.txt and ur0:tai/config.txt are visible? No configuration contents will be read. Changes require a separate confirmation.") {
		return
	}
	open := pairedShell(cfg.Address)
	result := inspectForOwner(&r, cfg, open)
	if r.Step != "" {
		result += "\n\nLast startup status: " + r.Step + " " + r.Result
	}
	if r.Visible != "" {
		result += "\n\n" + r.visibilityMessage()
	}
	if approve(result + "\n\nShare this status in DAO Vita Bench? It includes the connection, module, update outcome, visible configuration locations and startup codes. No address or file contents.") {
		if err := r.save(cfg.Folder); err != nil {
			show("I couldn't confirm the report on the rclone mount. Keep this message for reference.\n\n" + result)
		}
	}
}

func inspectForOwner(r *linkReport, cfg labPair, open shellSession) string {
	const stop = "\n\nStop FTP in VitaShell."
	err := r.inspect(open, true)
	switch {
	case errors.Is(err, unknownModule):
		r.Module = "unrecognized"
		return "This is a different DAO module. Nothing changed." + stop
	case r.Module == "diagnostic" && err != nil:
		return "The diagnostic module is present. No readable startup note yet. If you already restarted, check which tai configuration is active. Nothing changed." + stop
	case err != nil:
		r.Module = "unreadable"
		return "VitaShell could not return the expected DAO file. Check its address and FTP mode. Nothing changed." + stop
	case r.Module == "diagnostic":
		return "The diagnostic module is present. The last recorded startup status is below. Nothing changed." + stop
	}
	if moduleVersion(diagnosticModule) != "diagnostic" {
		r.Action = "missing-candidate"
		return "This checker does not contain the expected module. Nothing changed." + stop
	}
	if _, err = testPaired(cfg); err == nil {
		r.Issue = linkOK
		r.Action = "already-linked"
		return "The link is working now. No update is needed." + stop + " Close VitaShell and leave the panel open."
	}
	if !approve("VitaShell answered and the first DAO module matches. The link is still down.\n\n" + r.visibilityMessage() + "\n\nReplace only trailcompanion.suprx with the checked diagnostic build? It keeps a backup and records startup status in link-state.txt. It leaves your game, pairing and configuration untouched.\n\nChoose Yes only if this is your Vita and setup is still waiting. Keep FTP open until verification finishes.") {
		r.Action = "check-only"
		return "The first module matched. Nothing changed." + stop
	}
	err = replaceModule(open, diagnosticModule)
	result := r.recordUpdate(err)
	switch err {
	case nil:
		return result + " The first copy is saved as trail-link-v1.bak." + stop + " Restart the Vita once to load it, unlock and leave it on the home screen with power. Keep the original Lab panel open. If it still waits after a minute, run Link Check again."
	case restoredModule:
		return result + " No restart needed." + stop
	case uncertainSwap:
		return result + " Do not restart. In ux0:data/dao-trail-qa, check for trailcompanion.suprx and trail-link-v1.bak. Preserve both files." + stop
	default:
		return result + " The installed file is unchanged. No restart needed." + stop
	}
}
