//
//  Raw filesystem image builders for qhuaweiflash.
//
//  Build a raw, fastboot-flashable filesystem image from the file tree that
//  is currently open in the CPIO browser, so an edited partition can be
//  flashed back with `fastboot flash <partition> <image>`.
//
//    * YAFFS2 : 2048-byte page + 16-byte yaffs2 tag per page (the exact
//               on-flash shape the Balong device produces / that fbrflash's
//               rebuilt .y2064 images use and that mounts cleanly).
//    * JFFS2  : little-endian, 128K erase block, uncompressed nodes.
//
//  The filesystem type for each partition can be read from the kernel
//  partition's ramdisk mount table (e.g. "mount jffs2 mtd@system /system").
//
#ifndef _FSBUILD_H
#define _FSBUILD_H

#include <QtWidgets>
#include "cpfiledir.h"

// Build a YAFFS2 image from the cpio file tree, in the exact on-flash layout a
// Balong device produces and accepts for "fastboot flash": a `pagesize`-byte
// page + 16-byte yaffs2 tag, mkyaffs2 tag convention (header chunk: chunkId 0,
// byteCount 0xFFFF, plain objectId; data chunk: chunkId 1..N, byteCount = used
// bytes), single sequence number 0x1000, little-endian. pagesize is 2048 or
// 4096 (some models use one, some the other). Returns true on success; on
// failure `err` holds a message.
bool build_yaffs2(QList<cpfiledir*>* root, const QString& outpath, int pagesize, QString& err);

// Build a JFFS2 (little-endian, 128K eraseblock, no compression) image.
bool build_jffs2(QList<cpfiledir*>* root, const QString& outpath, QString& err);

#endif
