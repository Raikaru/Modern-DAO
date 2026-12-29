//go:build lab && linkcheck && linkbundle && amd64

package main

import (
	"bytes"
	"os"
	"strings"
	"testing"
)

// Optional interactive rehearsal of the actual Windows confirmation.
// The empty pairing makes testPaired reject before dialing. The only sockets
// here are the mock VitaShell's ephemeral loopback sockets.
func TestLabLinkConfirmation(t *testing.T) {
	choice := os.Getenv("TRAIL_LAB_TEST_DIALOG")
	if choice != "yes" && choice != "no" {
		t.Skip("set TRAIL_LAB_TEST_DIALOG and use an isolated test desktop")
	}
	original, err := readSmall(os.Getenv("TRAIL_LAB_PREVIOUS_MODULE"), maxModule)
	if err != nil || moduleVersion(original) != "first" || moduleVersion(diagnosticModule) != "diagnostic" {
		t.Fatal("use the checked release pins and the matching original file")
	}
	v := labShellMock{t: t, files: map[string][]byte{moduleName: original},
		config: map[string]string{"SIZE /ux0:/tai/config.txt": "550 unavailable", "SIZE /ur0:/tai/config.txt": "213 960"}}
	r := linkReport{Issue: linkRefused}
	message := inspectForOwner(&r, labPair{}, v.session)
	if r.Visible != "ur0" || r.Issue != linkRefused {
		t.Fatal("unexpected configuration check")
	}
	if choice == "no" {
		if r.Module != "first" || r.Action != "check-only" || v.stores != 0 ||
			!bytes.Equal(v.files[moduleName], original) || !strings.Contains(message, "Nothing changed") {
			t.Fatal("unexpected result after declining", r)
		}
		return
	}
	if r.Module != "updated" || r.Action != "verified" || v.stores != 1 ||
		!bytes.Equal(v.files[moduleName], diagnosticModule) || !bytes.Equal(v.files[oldModuleName], original) ||
		!strings.Contains(message, "Restart the Vita once") {
		t.Fatal("unexpected result after accepting", r)
	}
	v.files["link-state.txt"] = []byte("DAO-LINK-02 WIFI 00000002\n")
	check := linkReport{Issue: linkRefused}
	inspectForOwner(&check, labPair{}, v.session)
	if check.Module != "diagnostic" || check.Action != "read-note" || check.Step != "WIFI" || check.Result != "00000002" ||
		v.stores != 1 {
		t.Fatal("second check must read, never reinstall", check)
	}
}
