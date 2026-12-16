//
//  Read-only SquashFS v4.0 (gzip) parser for qhuaweiflash (core, no GUI).
//
//  New Huawei Balong firmware (H153/H155 and similar) stores its root,
//  webui, carrier and nv partitions as SquashFS v4.0 images compressed
//  with gzip, where older firmware used CPIO. This parses those images
//  well enough to list the directory tree and extract files. It is
//  read-only; editing/repacking is not supported.
//
//  Only QtCore types are used here so that the console CLI build can link
//  it too; the GUI browser widget lives in squashfs.h / squashfs.cpp.
//
#ifndef _SQUASHFS_FS_H
#define _SQUASHFS_FS_H

#include <QString>
#include <QByteArray>
#include <QStringList>
#include <QVector>
#include <QList>
#include <QHash>
#include <stdint.h>

//*****************************************************
//*  One filesystem node (file / dir / symlink / ...)
//*****************************************************
struct sqnode {
  QString  name;        // base name (no path)
  uint16_t type=0;      // squashfs inode type (1/8=dir, 2/9=file, 3/10=symlink)
  uint32_t mode=0;      // permission bits
  uint32_t mtime=0;
  uint32_t uid=0, gid=0;
  uint64_t size=0;
  QString  symtarget;   // for symlinks
  // directory body location
  uint32_t dir_block=0, dir_off=0, dir_size=0;
  // file data location
  uint64_t blocks_start=0;
  uint32_t frag_idx=0xffffffff, frag_off=0;
  QVector<uint32_t> block_sizes;  // raw entries (bit24 = uncompressed)
  QList<sqnode*> kids;            // directory children
  bool isdir()  const { return type==1 || type==8; }
  bool isfile() const { return type==2 || type==9; }
  bool islnk()  const { return type==3 || type==10; }
  ~sqnode() { qDeleteAll(kids); kids.clear(); }
};

//*****************************************************
//*  SquashFS image parser
//*****************************************************
class SquashFS {

  struct {
    uint32_t magic, inodes, mtime, block_size, frags;
    uint16_t comp, block_log, flags, ids, vmaj, vmin;
    uint64_t root_ref, bytes_used, id_table, xattr_table,
             inode_table, dir_table, frag_table, export_table;
  } sb;

  const uint8_t* G;
  uint32_t GLEN;

  QByteArray INODES, DIRS;
  QHash<uint32_t,uint32_t> IMAP;
  QHash<uint32_t,uint32_t> DMAP;
  QVector<uint32_t> IDTAB;

  QString err;
  sqnode* rootnode=0;

  bool parse_sb();
  bool zinfl(const uint8_t* src, uint32_t slen, QByteArray& out);
  bool decomp_region(uint64_t start, uint64_t end, QByteArray& out, QHash<uint32_t,uint32_t>& bmap);
  bool load_tables();
  uint32_t resolve_id(uint16_t idx) { return idx<(uint32_t)IDTAB.size()?IDTAB[idx]:0; }
  bool parse_inode(uint32_t pos, sqnode* n);
  void parse_dir(sqnode* n);

public:
  SquashFS(const uint8_t* data, uint32_t len);
  ~SquashFS();
  bool valid() const { return rootnode!=0; }
  QString error() const { return err; }
  sqnode* root() { return rootnode; }
  uint32_t blocksize() const { return sb.block_size; }
  QByteArray readFile(sqnode* n);
};

// true if the buffer begins with the SquashFS v4 magic "hsqs"
int is_squashfs(uint8_t* ptr);

// short descriptive label for a SquashFS image from its top-level contents
// (e.g. "WebUI", "System", "Modem", "NV"); "SquashFS" if unrecognised, "" if bad.
QString squashfs_label(const uint8_t* data, uint32_t len);

#endif
