#!/bin/sh
# Debian Live looks for its own files by mounting every disk. Even a read-only
# mount writes to a disk that was not shut down cleanly (journal replay), so
# mount only ISO 9660, which is what this image is.
is_supported_fs ()
{
	[ "${1}" = "iso9660" ] || return 1
	grep -q iso9660 /proc/filesystems || modprobe -q -b isofs
	grep -q iso9660 /proc/filesystems
}
