//
//  partmap.h - read and show the device partition map embedded in a Huawei
//  Balong bootloader / usbloader ("PART ... PART" format).
//
//  Newer Huawei firmwares (e.g. H155 / B315-class) do NOT carry the old
//  "pTableHead" (0x800) partition table that usbloader.cpp knows about; their
//  partition layout lives as a "PART" record block inside the fastboot /
//  bootloader partition.  This reads that block and shows the real on-NAND
//  partition map (name, start, size, filesystem/binary flag).
//
#ifndef _PARTMAP_H
#define _PARTMAP_H

#include <QtWidgets>
#include <stdint.h>

struct partmap_entry {
    QString  name;
    uint32_t start;   // offset on NAND
    uint32_t size;    // partition size
    uint32_t flag;    // 2 = filesystem (YAFFS/data), 0 = raw binary
};

// Scan buf[0..size) for a "PART" partition table.  On success fills 'out',
// stores the table offset in '*found_at' (when non-null) and returns that
// offset; returns -1 if no valid table is found.
int partmap_parse(const uint8_t* buf, uint32_t size,
                  QList<partmap_entry>& out, uint32_t* found_at = 0);

// Find the partition map in the loaded firmware (or, failing that, in a
// bootloader/usbloader file the user picks) and show it in a dialog.
void show_partition_map(QWidget* parent);

#endif
