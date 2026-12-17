//
//  balongkern.h - viewer/extractor for the "Balong Images" kernel container
//  used by newer Huawei models (H155 / H122 / MIX-class).
//
//  Unlike older models (and H112) whose kernel partition is a standard
//  Android boot image ("ANDROID!" header), these carry a signed "Balong
//  Images" container that concatenates several gzip streams:
//     - the ARM64 Linux kernel  (gzip of an "ARMd"-magic Image)
//     - ramdisk 1               (gzip of a newc cpio archive)
//     - ramdisk 2               (gzip of a newc cpio archive, optional)
//
//  The container index is signed/opaque, so this is a READ + EXTRACT view
//  only: it locates each gzip stream, inflates it, shows what it is and its
//  size, and lets the user save the decompressed kernel / ramdisk out.  The
//  whole partition is replaced through the normal "Replace partition image"
//  menu (keeping the signed container intact), not by rebuilding it here.
//
#ifndef _BALONGKERN_H
#define _BALONGKERN_H

#include <QtWidgets>
#include <stdint.h>

// Is partition 'idx' a "Balong Images" kernel container (and NOT a plain
// Android boot image)?  Used by the editor to pick this view.
bool is_balong_kernel(int idx);

class balongkernview : public QWidget {
Q_OBJECT

struct piece {
    QString  kind;     // "Kernel (ARM64 Image)", "Ramdisk (cpio)", "Data"
    uint32_t coff;     // offset of the gzip stream in the partition
    uint32_t clen;     // compressed length
    uint32_t ulen;     // uncompressed length
    QString  suggest;  // suggested extract filename
};
QList<piece> pieces;
int          pnum;
QTableWidget* tbl;

public:
    balongkernview(int xpnum, QWidget* parent = 0);

private slots:
    void extract_row();
};

#endif
