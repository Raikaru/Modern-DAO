//go:build lab && windows

package main

import (
	"os"
	"path/filepath"
	"strings"
	"syscall"

	"golang.org/x/sys/windows"
)

func usbReparse(info os.FileInfo) bool {
	attrs, ok := info.Sys().(*syscall.Win32FileAttributeData)
	return !ok || attrs.FileAttributes&windows.FILE_ATTRIBUTE_REPARSE_POINT != 0
}

// The panel must pass the exact drive root the owner chose. Reject UNC
// paths, mapped shares, SUBST directories and the Windows system drive.
func usbLocalDrive(root string) bool {
	if len(root) != 3 || root[1:] != ":\\" ||
		!(root[0] >= 'A' && root[0] <= 'Z' || root[0] >= 'a' && root[0] <= 'z') {
		return false
	}
	system, err := windows.GetSystemWindowsDirectory()
	if err != nil || strings.EqualFold(filepath.VolumeName(system), root[:2]) {
		return false
	}
	var device [512]uint16
	if _, err = windows.QueryDosDevice(windows.StringToUTF16Ptr(root[:2]), &device[0], uint32(len(device))); err != nil ||
		!strings.HasPrefix(strings.ToLower(windows.UTF16ToString(device[:])), "\\device\\harddisk") {
		return false
	}
	kind := windows.GetDriveType(windows.StringToUTF16Ptr(root))
	if kind != windows.DRIVE_REMOVABLE && kind != windows.DRIVE_FIXED {
		return false
	}
	info, err := os.Lstat(root)
	return err == nil && info.IsDir() && !usbReparse(info)
}
