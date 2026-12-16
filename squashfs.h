//
//  Read-only SquashFS v4.0 (gzip) partition browser widget for qhuaweiflash.
//  The filesystem parser itself lives in squashfs_fs.h / squashfs_fs.cpp so
//  that the console CLI build can reuse it without pulling in QtWidgets.
//
#ifndef _SQUASHFS_H
#define _SQUASHFS_H

#include <QtWidgets>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "ptable.h"
#include "viewer.h"
#include "squashfs_fs.h"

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

#endif
