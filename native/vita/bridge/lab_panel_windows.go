//go:build lab && amd64 && !linkcheck

package main

import (
	"os"

	"golang.org/x/sys/windows"
)

func main() {
	if err := runPanel(); err != nil {
		windows.MessageBox(0, windows.StringToUTF16Ptr(err.Error()), windows.StringToUTF16Ptr("DAO Trail Lab"), windows.MB_ICONERROR)
		os.Exit(1)
	}
}
