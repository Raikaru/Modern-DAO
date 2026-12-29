//go:build lab && linkcheck && linkbundle && amd64

package main

import _ "embed"

// package.py maps the reviewed local file through a temporary Go build
// overlay. No module or private publisher material belongs in the tree.
//
//go:embed checked-module.suprx
var bundledModule []byte

func init() { diagnosticModule = bundledModule }
