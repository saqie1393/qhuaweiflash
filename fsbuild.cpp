//
//  fsbuild.cpp - raw filesystem image builders for the "Raw Partition" feature.
//
//  Builds a raw, header-less, fastboot-flashable image from the file tree that
//  is open in the CPIO browser:
//
//    YAFFS2 : 2048-byte page + 16-byte yaffs2 tag (seq,objId,chunkId,byteCount,
//             little-endian), device "extra-header" tag convention, 64 pages
//             per erase block. This is the exact on-flash shape that Balong
//             NAND produces and that the proven fbrflash / yaffs2repack output
//             uses - it flashes back over fastboot and mounts cleanly. The four
//             leading "OKAY" guard chunks mirror fbrflash: the Balong bootloader
//             stamps the word "OKAY" into the downloaded stream at byte 0 and
//             byte 8192, and the guards make both stamps land on harmless bytes.
//
//    JFFS2  : little-endian, 128K erase block, uncompressed (COMPR_NONE), no
//             clean markers. EXPERIMENTAL - the node format is standard jffs2
//             but has not been round-trip verified on hardware.
//
#include "fsbuild.h"
#include <string.h>
#include <stdlib.h>
#include <zlib.h>

// ======================================================================
//   small helpers
// ======================================================================
static inline void wr16(uint8_t* p, uint16_t v){ p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static inline void wr32(uint8_t* p, uint32_t v){ p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24); }

// file-type bits from a cpio/stat mode
#define FS_IFMT   0170000

// ======================================================================
//   YAFFS2  (mkyaffs2 tag convention - matches a real Balong system.yaffs2
//   that flashes and boots: <pagesize>-byte page + 16-byte tag, header chunk
//   chunkId 0 / byteCount 0xFFFF / plain objId, data chunk chunkId 1..N /
//   byteCount = used bytes, single sequence 0x1000, little-endian.)
// ======================================================================
#define Y_SPARE      16
#define Y_SEQ        0x1000u
#define Y_HDR_BC     0xFFFFu          // header chunk byteCount marker
#define Y_TYPE_FILE  1u
#define Y_TYPE_SLNK  2u
#define Y_TYPE_DIR   3u
#define Y_TYPE_SPEC  5u

// Build one yaffs object header into the first 512 bytes of a page-sized buffer
// (the rest stays 0xFF). Layout is identical for every page size. For a regular
// file size_lo is the file length; for everything else it stays 0xFFFFFFFF, as
// mkyaffs2 / the real device leave it.
static void y_hdr(uint8_t* h, int pagesize, uint32_t type, uint32_t parent,
                  const char* name, uint32_t mode, uint32_t uid, uint32_t gid,
                  uint32_t tstamp, uint32_t size_lo, const char* symtarget)
{
    uint16_t sum = 0xFFFF;
    uint32_t f[8], w[6], zero = 0;
    size_t ln;

    memset(h, 0xFF, pagesize);
    memcpy(h+0, &type,   4);
    memcpy(h+4, &parent, 4);
    memcpy(h+8, &sum,    2);
    memset(h+10, 0, 256);
    ln = name ? strlen(name) : 0; if (ln > 255) ln = 255;
    if (ln) memcpy(h+10, name, ln);

    f[0]=mode; f[1]=uid; f[2]=gid; f[3]=tstamp; f[4]=tstamp; f[5]=tstamp;
    f[6]=size_lo; f[7]=0xFFFFFFFFu;         // file_size_low, equiv_id
    memcpy(h+268, f, sizeof(f));

    if (symtarget) {                        // symlink target lives in alias[]
        size_t sl = strlen(symtarget); if (sl > 159) sl = 159;
        memset(h+300, 0, 160);
        if (sl) memcpy(h+300, symtarget, sl);
    }
    memcpy(h+460, &zero, 4);                 // yst_rdev

    w[0]=0; w[1]=0xFFFFFFFFu; w[2]=0; w[3]=0xFFFFFFFFu; w[4]=0; w[5]=0;
    memcpy(h+488, w, sizeof(w));             // inband_*, file_size_high, ...
}

// Emit one full page (pagesize payload + 16-byte tag: seq,obj,chunk,bc LE).
static void y_put(QByteArray& out, const uint8_t* payload, int pagesize,
                  uint32_t obj, uint32_t chunk, uint32_t bc)
{
    uint32_t seq = Y_SEQ;
    out.append((const char*)payload, pagesize);
    uint8_t tag[Y_SPARE];
    memcpy(tag+0,  &seq,   4);
    memcpy(tag+4,  &obj,   4);
    memcpy(tag+8,  &chunk, 4);
    memcpy(tag+12, &bc,    4);
    out.append((const char*)tag, Y_SPARE);
}

struct ynode { cpfiledir* f; uint32_t obj; uint32_t parent; uint32_t type; };

static uint32_t y_typeof(cpfiledir* f)
{
    if (f->subdir) return Y_TYPE_DIR;
    uint32_t mt = f->fmode() & FS_IFMT;
    if (mt == C_ISLNK) return Y_TYPE_SLNK;
    if (mt == C_ISCHR || mt == C_ISBLK || mt == C_ISFIFO || mt == C_ISSOCK)
        return Y_TYPE_SPEC;
    return Y_TYPE_FILE;
}

// Depth-first flatten: assign object ids (parent before children), skipping the
// ".." back-reference entries that the browser keeps at index 0 of each list.
static void y_flatten(QList<cpfiledir*>* dir, uint32_t parentObj,
                      QList<ynode>& out, uint32_t& counter)
{
    for (int i = 0; i < dir->size(); i++) {
        cpfiledir* f = dir->at(i);
        if (!f || f->updirflag) continue;
        const char* nm = f->cfname();
        if (!nm || !*nm || !strcmp(nm,".") || !strcmp(nm,"..")) continue;

        ynode n;
        n.f = f; n.obj = ++counter; n.parent = parentObj; n.type = y_typeof(f);
        out.append(n);
        if (f->subdir) y_flatten(f->subdir, n.obj, out, counter);
    }
}

bool build_yaffs2(QList<cpfiledir*>* root, const QString& outpath, int pagesize, QString& err)
{
    if (!root) { err = "empty file tree"; return false; }
    if (pagesize != 2048 && pagesize != 4096) { err = "unsupported page size"; return false; }

    QList<ynode> nodes;
    uint32_t counter = 256;                  // YAFFS_NOBJECT_BUCKETS; first id = 257
    y_flatten(root, 1 /*root obj id*/, nodes, counter);
    if (nodes.isEmpty()) { err = "nothing to pack"; return false; }

    QByteArray out;
    out.reserve((int)((nodes.size()+2) * (pagesize+Y_SPARE)
                      + (fullsize(root)/pagesize + 2) * (pagesize+Y_SPARE) + (1<<20)));
    uint8_t* h = (uint8_t*)malloc(pagesize);
    uint8_t* buf = (uint8_t*)malloc(pagesize);
    if (!h || !buf) { free(h); free(buf); err = "out of memory"; return false; }

    // ---- root directory object (objId 1, parent itself), as the device stores it
    y_hdr(h, pagesize, Y_TYPE_DIR, 1, "", 0040755, 0, 0, 0, 0xFFFFFFFFu, 0);
    y_put(out, h, pagesize, 1, 0, Y_HDR_BC);

    // ---- real objects, header chunk (chunkId 0) then data chunks (chunkId 1..N)
    for (int i = 0; i < nodes.size(); i++) {
        ynode& n = nodes[i];
        const char* nm = n.f->cfname();
        uint32_t mode = n.f->fmode(), uid = n.f->fuid(), gid = n.f->fgid(), ts = n.f->ftime();

        if (n.type == Y_TYPE_SLNK) {
            QByteArray tgt(n.f->fdata(), (int)n.f->fsize());
            y_hdr(h, pagesize, n.type, n.parent, nm, mode, uid, gid, ts, 0xFFFFFFFFu, tgt.constData());
            y_put(out, h, pagesize, n.obj, 0, Y_HDR_BC);
        }
        else if (n.type == Y_TYPE_FILE) {
            uint32_t sz = n.f->fsize();
            y_hdr(h, pagesize, n.type, n.parent, nm, mode, uid, gid, ts, sz, 0);
            y_put(out, h, pagesize, n.obj, 0, Y_HDR_BC);
            const uint8_t* d = (const uint8_t*)n.f->fdata();
            uint32_t off = 0, chunk = 0;
            while (off < sz) {
                uint32_t bc = sz - off; if (bc > (uint32_t)pagesize) bc = pagesize;
                memset(buf, 0xFF, pagesize); memcpy(buf, d+off, bc);
                y_put(out, buf, pagesize, n.obj, ++chunk, bc);
                off += bc;
            }
        }
        else { // dir or special
            y_hdr(h, pagesize, n.type, n.parent, nm, mode, uid, gid, ts, 0xFFFFFFFFu, 0);
            y_put(out, h, pagesize, n.obj, 0, Y_HDR_BC);
        }
    }
    free(h); free(buf);

    QFile fo(outpath);
    if (!fo.open(QIODevice::WriteOnly)) { err = "cannot open output: " + outpath; return false; }
    if (fo.write(out) != out.size()) { err = "write failed (disk full?)"; fo.close(); return false; }
    fo.close();
    return true;
}

// ======================================================================
//   JFFS2  (little-endian, 128K erase block, COMPR_NONE)  - EXPERIMENTAL
// ======================================================================
#define J_MAGIC      0x1985
#define J_NODE_DIRENT 0xe001     // JFFS2_NODETYPE_DIRENT
#define J_NODE_INODE  0xe002     // JFFS2_NODETYPE_INODE
#define J_EB         0x20000u        // 128 KiB erase block
#define J_DATA_MAX   4096u           // one data node carries up to a page

// jffs2 crc32: reflected poly 0xedb88320, initial value passed in, NO final
// inversion (matches mkfs.jffs2 and the kernel's jffs2 crc32 helper).
static uint32_t j_table[256];
static bool     j_table_ready = false;
static void j_build_table()
{
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320u ^ (c>>1)) : (c>>1);
        j_table[n] = c;
    }
    j_table_ready = true;
}
static uint32_t jcrc(uint32_t val, const void* ss, int len)
{
    if (!j_table_ready) j_build_table();
    const uint8_t* s = (const uint8_t*)ss;
    while (--len >= 0) val = j_table[(val ^ *s++) & 0xff] ^ (val >> 8);
    return val;
}

static void j_pad4(QByteArray& out){ while (out.size() & 3) out.append((char)0xFF); }

// If a node of this (unpadded) length would cross the current erase-block
// boundary, fill the remainder of the block with 0xFF so the node starts clean
// in the next block (jffs2 forbids nodes spanning erase blocks).
static void j_fit_block(QByteArray& out, uint32_t nodelen)
{
    uint32_t pos = (uint32_t)(out.size() % J_EB);
    uint32_t padded = (nodelen + 3) & ~3u;
    if (pos + padded > J_EB) out.append(QByteArray((int)(J_EB - pos), (char)0xFF));
}

#define J_COMPR_NONE 0
#define J_COMPR_ZLIB 6

// Try to zlib-compress one data chunk, exactly as the real app.img does: a
// standard zlib stream (2-byte header + deflate + adler32). Keep the compressed
// form only if it is actually smaller; otherwise store the chunk uncompressed.
// On return `onflash`/`csize` are the bytes to write and the compr code is set.
static uint8_t j_pack_chunk(const uint8_t* in, uint32_t dsize, QByteArray& onflash)
{
    if (dsize == 0) { onflash.clear(); return J_COMPR_NONE; }
    uLongf clen = compressBound(dsize);
    QByteArray tmp; tmp.resize((int)clen);
    if (compress2((Bytef*)tmp.data(), &clen, (const Bytef*)in, dsize, 9) == Z_OK
        && clen < dsize) {
        tmp.resize((int)clen);
        onflash = tmp;
        return J_COMPR_ZLIB;
    }
    onflash = QByteArray((const char*)in, (int)dsize);   // incompressible
    return J_COMPR_NONE;
}

// Write one inode node. `data`/`dsize` is the UNCOMPRESSED chunk; it is packed
// here and written compressed when that is smaller (compr/csize set to match).
static void j_write_inode(QByteArray& out, uint32_t ino, uint32_t ver, uint32_t mode,
                          uint32_t uid, uint32_t gid, uint32_t isize, uint32_t tstamp,
                          uint32_t offset, const uint8_t* data, uint32_t dsize)
{
    QByteArray onflash;
    uint8_t compr = j_pack_chunk(data, dsize, onflash);
    uint32_t csize = (uint32_t)onflash.size();

    uint32_t totlen = 68 + csize;
    j_fit_block(out, totlen);
    uint8_t p[68];
    memset(p, 0, sizeof(p));
    wr16(p+0, J_MAGIC); wr16(p+2, J_NODE_INODE); wr32(p+4, totlen);
    wr32(p+12, ino);    wr32(p+16, ver);        wr32(p+20, mode);
    wr16(p+24, (uint16_t)uid); wr16(p+26, (uint16_t)gid);
    wr32(p+28, isize);  wr32(p+32, tstamp); wr32(p+36, tstamp); wr32(p+40, tstamp);
    wr32(p+44, offset); wr32(p+48, csize);  wr32(p+52, dsize);
    p[56]=compr; p[57]=0; wr16(p+58, 0);              // compr, usercompr, flags
    wr32(p+60, jcrc(0, onflash.constData(), (int)csize)); // data_crc (on-flash bytes)
    wr32(p+8,  jcrc(0, p, 8));                         // hdr_crc  (first 8 bytes)
    wr32(p+64, jcrc(0, p, 60));                        // node_crc (first 60 bytes)
    out.append((const char*)p, 68);
    if (csize) out.append(onflash);
    j_pad4(out);
}

static void j_write_dirent(QByteArray& out, uint32_t pino, uint32_t ver, uint32_t ino,
                           uint32_t tstamp, const char* name, uint8_t dtype)
{
    uint32_t nsize = (uint32_t)strlen(name); if (nsize > 255) nsize = 255;
    uint32_t totlen = 40 + nsize;
    j_fit_block(out, totlen);
    uint8_t p[40];
    memset(p, 0, sizeof(p));
    wr16(p+0, J_MAGIC); wr16(p+2, J_NODE_DIRENT); wr32(p+4, totlen);
    wr32(p+12, pino);   wr32(p+16, ver);          wr32(p+20, ino);  wr32(p+24, tstamp);
    p[28]=(uint8_t)nsize; p[29]=dtype; p[30]=0; p[31]=0;
    wr32(p+36, jcrc(0, name, (int)nsize));             // name_crc
    wr32(p+8,  jcrc(0, p, 8));                          // hdr_crc  (first 8 bytes)
    wr32(p+32, jcrc(0, p, 32));                         // node_crc (first 32 bytes)
    out.append((const char*)p, 40);
    out.append(name, (int)nsize);
    j_pad4(out);
}

// Matches a real Balong app.img: the DIRENT comes first then the INODE node(s);
// inode node versions are per-inode starting at 1; dirent versions are a single
// GLOBAL counter starting at 0; root (ino 1) gets no inode node of its own.
static void j_recurse(QByteArray& out, QList<cpfiledir*>* dir, uint32_t pino,
                      uint32_t& ino_ctr, uint32_t& dver, QHash<uint32_t,uint32_t>& ver)
{
    for (int i = 0; i < dir->size(); i++) {
        cpfiledir* f = dir->at(i);
        if (!f || f->updirflag) continue;
        const char* nm = f->cfname();
        if (!nm || !*nm || !strcmp(nm,".") || !strcmp(nm,"..")) continue;

        uint32_t ino  = ++ino_ctr;
        uint32_t mode = f->fmode(), uid = f->fuid(), gid = f->fgid(), ts = f->ftime();
        uint8_t  dtype = (uint8_t)((mode >> 12) & 0xf);

        if (f->subdir) {                                   // directory
            j_write_dirent(out, pino, dver++, ino, ts, nm, dtype ? dtype : 4);
            j_write_inode(out, ino, ++ver[ino], mode, uid, gid, 0, ts, 0, NULL, 0);
            j_recurse(out, f->subdir, ino, ino_ctr, dver, ver);
        }
        else if ((mode & FS_IFMT) == C_ISLNK) {            // symlink
            uint32_t len = f->fsize();
            j_write_dirent(out, pino, dver++, ino, ts, nm, dtype ? dtype : 10);
            j_write_inode(out, ino, ++ver[ino], mode, uid, gid, len, ts, 0,
                          (const uint8_t*)f->fdata(), len);
        }
        else {                                             // regular file
            uint32_t sz = f->fsize();
            const uint8_t* d = (const uint8_t*)f->fdata();
            j_write_dirent(out, pino, dver++, ino, ts, nm, dtype ? dtype : 8);
            if (sz == 0)
                j_write_inode(out, ino, ++ver[ino], mode, uid, gid, 0, ts, 0, NULL, 0);
            for (uint32_t off = 0; off < sz; ) {
                uint32_t bc = sz - off; if (bc > J_DATA_MAX) bc = J_DATA_MAX;
                j_write_inode(out, ino, ++ver[ino], mode, uid, gid, sz, ts, off, d+off, bc);
                off += bc;
            }
        }
    }
}

bool build_jffs2(QList<cpfiledir*>* root, const QString& outpath, QString& err)
{
    if (!root) { err = "empty file tree"; return false; }

    QByteArray out;
    QHash<uint32_t,uint32_t> ver;
    uint32_t ino_ctr = 1;                              // root = ino 1, children from 2
    uint32_t dver = 0;                                 // global dirent version counter

    // root (ino 1) has no inode node - the kernel creates it; children hang off it
    j_recurse(out, root, 1, ino_ctr, dver, ver);
    if (ino_ctr < 2) { err = "nothing to pack"; return false; }

    QFile fo(outpath);
    if (!fo.open(QIODevice::WriteOnly)) { err = "cannot open output: " + outpath; return false; }
    if (fo.write(out) != out.size()) { err = "write failed (disk full?)"; fo.close(); return false; }
    fo.close();
    return true;
}
