#!/system/bin/sh
#
# SPDX-FileCopyrightText: 2026 The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

# TODO: bring-up only: kernel log and logcat on /metadata, synced so a forced reset keeps them

D=/metadata/bootlog
mkdir -p $D
for f in dmesg logcat; do
    [ -f $D/$f.txt ] && mv -f $D/$f.txt $D/$f.prev.txt
done

# /metadata is small (5.8 MB usable) and holds system state: keep all of this under 3 MB
/system/bin/dmesg -w 2>&1 | head -c 786432 > $D/dmesg.txt &

while :; do sleep 5; sync; done &

while [ ! -S /dev/socket/logdr ]; do sleep 0.2; done
exec /system/bin/logcat -b all -v threadtime -r 512 -n 1 -f $D/logcat.txt
