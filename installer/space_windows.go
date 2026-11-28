package main

import "golang.org/x/sys/windows"

// freeSpace is the space free to this user in the folder, -1 if unknown.
func freeSpace(dir string) int64 {
	path, err := windows.UTF16PtrFromString(dir)
	if err != nil {
		return -1
	}
	var free, total, totalFree uint64
	if err := windows.GetDiskFreeSpaceEx(path, &free, &total, &totalFree); err != nil {
		return -1
	}
	return int64(free)
}
