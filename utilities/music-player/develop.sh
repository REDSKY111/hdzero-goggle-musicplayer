#!/bin/sh
# Run the app from the SD card if it is there, otherwise the built-in one.
if [ -e /mnt/extsd/HDZGOGGLE ]; then
	/mnt/extsd/HDZGOGGLE &
else
	/mnt/app/app/HDZGOGGLE &
fi
