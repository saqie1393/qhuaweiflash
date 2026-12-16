//
//  Read-only SquashFS v4.0 (gzip) browser for qhuaweiflash.
//
//  New Huawei Balong firmware (H153/H155 and similar) stores its root,
//  webui, carrier and nv partitions as SquashFS v4.0 images compressed
//  with gzip, where older firmware used CPIO. This module parses those
//  images well enough to list the directory tree and extract files.
//  It is read-only: editing/repacking is not supported (use external
//  squashfs-tools for that).
//
#ifndef _SQUASHFS_H
#define _SQUASHFS_H

#include <QtWidgets>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "ptable.h"
#include "viewer.h"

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

  // superblock
  struct {
    uint32_t magic, inodes, mtime, block_size, frags;
    uint16_t comp, block_log, flags, ids, vmaj, vmin;
    uint64_t root_ref, bytes_used, id_table, xattr_table,
             inode_table, dir_table, frag_table, export_table;
  } sb;

  const uint8_t* G;     // image base pointer (borrowed, not owned)
  uint32_t GLEN;        // image length

  QByteArray INODES, DIRS;        // decompressed metadata tables
  QHash<uint32_t,uint32_t> IMAP;  // inode-table compressed off -> decompressed off
  QHash<uint32_t,uint32_t> DMAP;  // dir-table   compressed off -> decompressed off
  QVector<uint32_t> IDTAB;        // uid/gid table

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
  // decompress a file's full content
  QByteArray readFile(sqnode* n);
};

//*****************************************************
//*  Read-only SquashFS partition browser widget
//*****************************************************
class squashfsview : public QWidget {

Q_OBJECT

int pnum;
uint8_t* pdata;
uint32_t plen;

SquashFS* fs=0;
QList<sqnode*> navstack;   // directory navigation stack (back() = current)

QToolBar* toolbar;
QTableWidget* table=0;
QVBoxLayout* vlm;
QMenuBar* menubar;
QMenu* menu_sq;
viewer* view=0;

void show_dir(sqnode* dir);
void hide_dir();
sqnode* selected_node();
void extract_tree(sqnode* n, const QString& base);

public:
  squashfsview(int xpnum, QMenuBar* mbar, QWidget* parent);
  ~squashfsview();

public slots:
  void process_item(int, int);  // open dir / activate
  void go_up();
  void extract_file();
  void extract_all();
  void view_file();
  void menuenabler();
};

// true if the buffer begins with the SquashFS v4 magic "hsqs"
int is_squashfs(uint8_t* ptr);

#endif
