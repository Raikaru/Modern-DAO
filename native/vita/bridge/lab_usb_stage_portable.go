//go:build lab && !windows

package main

import (
	"os"
	"path/filepath"
	"strings"
)

func usbReparse(info os.FileInfo) bool {
	return info.Mode()&os.ModeSymlink != 0
}

// Non-Windows tests use private temporary directories as synthetic volumes.
func usbLocalDrive(root string) bool {
	if !filepath.IsAbs(root) || filepath.Clean(root) != root || root == "/" {
		return false
	}
	path := "/"
	for _, part := range strings.Split(root[1:], "/") {
		path = filepath.Join(path, part)
		info, err := os.Lstat(path)
		if err != nil || !info.IsDir() || usbReparse(info) {
			return false
		}
	}
	return true
}
