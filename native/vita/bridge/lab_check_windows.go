//go:build lab && linkcheck && amd64

package main

import (
	"context"
	"errors"
	"net/netip"
	"os"
	"path/filepath"
	"time"

	"golang.org/x/sys/windows"
)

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
	c := companion{netip.AddrPortFrom(cfg.Address, labPort), cfg.Key}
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
	if !approve(r.Issue.message() + "\n\nOn your trusted private Wi-Fi, start FTP in VitaShell with SELECT. Check that it shows " + cfg.Address.String() + ":1337. If it differs, choose No.\n\nCheck the DAO module and its startup note over FTP? This check only reads those files. It will ask again before changing anything.") {
		return
	}
	open := pairedShell(cfg.Address)
	result := inspectForOwner(&r, cfg, open)
	if r.Step != "" {
		result += "\n\nLast startup status: " + r.Step + " " + r.Result
	}
	if approve(result + "\n\nShare this status in your private DAO Vita Bench folder? Only the connection result, module version and startup codes are included.") {
		if err := r.save(cfg.Folder); err != nil {
			show("I couldn't confirm the report on the rclone mount. Keep this message for reference.\n\n" + result)
		}
	}
}

func inspectForOwner(r *linkReport, cfg labPair, open shellSession) string {
	const stop = "\n\nStop FTP in VitaShell."
	err := r.inspect(open)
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
	exe, err := os.Executable()
	if err != nil {
		return "Windows could not find this program. Nothing changed." + stop
	}
	next, err := readSmall(filepath.Join(filepath.Dir(exe), moduleName), maxModule)
	if err != nil || moduleVersion(next) != "diagnostic" {
		return "Extract the entire Link Check ZIP to a local folder. Keep the matching trailcompanion.suprx beside this program. Nothing changed." + stop
	}
	if _, err = testPaired(cfg); err == nil {
		r.Issue = linkOK
		return "The link is working now. No update is needed." + stop + " Close VitaShell and leave the panel open."
	}
	if !approve("VitaShell answered and the first DAO module matches. The link is still down.\n\nReplace only trailcompanion.suprx with the checked diagnostic build? It keeps a backup and records startup status in link-state.txt. It leaves your game, pairing and configuration untouched.\n\nChoose Yes only if this is your Vita and setup is still waiting. Keep FTP open until verification finishes.") {
		return "The first module matched. Nothing changed." + stop
	}
	switch replaceModule(open, next) {
	case nil:
		r.Module = "updated"
		return "Verified the updated module and kept the first copy as trail-link-v1.bak." + stop + " Restart the Vita once to load it, unlock and leave it on the home screen with power. Keep the original Lab panel open. If it still waits after a minute, run Link Check again."
	case restoredModule:
		r.Module = "original-confirmed"
		return "The change did not finish. The original module is in place. No restart needed." + stop
	case uncertainSwap:
		r.Module = "unconfirmed"
		return "The final filename could not be verified. Do not restart. In ux0:data/dao-trail-qa, check for trailcompanion.suprx and trail-link-v1.bak. Preserve both files." + stop
	default:
		return "The checks stopped before changing the installed module. No restart needed." + stop
	}
}
