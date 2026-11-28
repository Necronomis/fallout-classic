//go:build !windows

package main

const canShortcut = false

func makeShortcut(target, workdir string) error { return nil }

const pauseAtEnd = false
