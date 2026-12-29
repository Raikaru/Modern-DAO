//go:build !lab || (!linux && (!windows || !amd64))

package main

func main() { consoleMain() }
