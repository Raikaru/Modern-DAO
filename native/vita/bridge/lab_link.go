//go:build lab

package main

import (
	"context"
	"errors"
	"io"
	"net"
	"syscall"
)

// Use categories instead of error strings, which can include an address.
type linkIssue string

const (
	linkOK       linkIssue = "linked"
	linkRefused  linkIssue = "refused"
	linkSlow     linkIssue = "timeout"
	linkOffline  linkIssue = "unreachable"
	linkRejected linkIssue = "unverified"
	linkStopped  linkIssue = "closed"
	linkUnknown  linkIssue = "no-response"
)

func classifyLink(err error) linkIssue {
	var timed net.Error
	switch {
	case err == nil:
		return linkOK
	case errors.Is(err, badPacket), errors.Is(err, badPair):
		return linkRejected
	case errors.Is(err, syscall.ECONNREFUSED), errors.Is(err, syscall.Errno(10061)):
		return linkRefused
	case errors.Is(err, context.DeadlineExceeded), errors.As(err, &timed) && timed.Timeout():
		return linkSlow
	case errors.Is(err, syscall.ENETUNREACH), errors.Is(err, syscall.EHOSTUNREACH),
		errors.Is(err, syscall.Errno(10051)), errors.Is(err, syscall.Errno(10065)):
		return linkOffline
	case errors.Is(err, io.EOF), errors.Is(err, io.ErrUnexpectedEOF),
		errors.Is(err, syscall.ECONNRESET), errors.Is(err, syscall.Errno(10054)):
		return linkStopped
	}
	return linkUnknown
}

func (i linkIssue) message() string {
	switch i {
	case linkOK:
		return "The paired Vita answered."
	case linkRefused:
		return "The saved address refused the connection. Check whether the DAO module started."
	case linkSlow:
		return "The connection timed out. Check the Vita's current Wi-Fi address and wake the console."
	case linkOffline:
		return "Windows cannot reach the saved address. Check both devices are on the same private Wi-Fi."
	case linkStopped:
		return "The connection closed before the paired check finished. Check the module's startup status."
	case linkRejected:
		return "The reply did not match this pairing or protocol. Keep the existing files for diagnosis."
	default:
		return "Waiting for VitaCompanion. Check the Vita address and the setup line under *main."
	}
}
