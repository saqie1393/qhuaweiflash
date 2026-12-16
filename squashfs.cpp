//
//  Read-only SquashFS v4.0 (gzip) partition browser widget - implementation.
//  (The filesystem parser lives in squashfs_fs.cpp.)
//
#include <QtCore/QVariant>
#include <QtWidgets>

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include "compat.h"
#include "MainWindow.h"
#include "squashfs.h"

// executable-bit used for the listing icon
#ifndef C_IXUSR
#define C_IXUSR  000100
#endif

//=====================================================================
//  squashfsview widget
//=====================================================================
squashfsview::squashfsview(int xpnum, QMenuBar* mbar, QWidget* parent) : QWidget(parent) {

menubar=mbar;
pnum=xpnum;
pdata=ptable->iptr(pnum);
plen=ptable->psize(pnum);

vlm=new QVBoxLayout(this);

toolbar=new QToolBar("SquashFS operations",this);
vlm->addWidget(toolbar);

menu_sq=new QMenu("SquashFS",menubar);
menubar->addAction(menu_sq->menuAction());

menu_sq->addAction(QIcon::fromTheme("go-up"),"Go up one level",this,SLOT(go_up()),QKeySequence("Backspace"));
menu_sq->addAction(QIcon::fromTheme("document-save"),"Extract file",this,SLOT(extract_file()),QKeySequence("F11"));
menu_sq->addAction(QIcon::fromTheme("folder-download"),"Extract all...",this,SLOT(extract_all()),0);
menu_sq->addAction(QIcon(":/icon_view.png"),"Text view",this,SLOT(view_file()),QKeySequence("F3"));

toolbar->addAction(QIcon::fromTheme("go-up"),"Go up one level",this,SLOT(go_up()));
toolbar->addAction(QIcon::fromTheme("document-save"),"Extract file",this,SLOT(extract_file()));
toolbar->addAction(QIcon::fromTheme("folder-download"),"Extract all...",this,SLOT(extract_all()));
toolbar->addAction(QIcon(":/icon_view.png"),"Text view",this,SLOT(view_file()));
toolbar->setEnabled(false);
menu_sq->setEnabled(false);

fs=new SquashFS(pdata,plen);
if (!fs->valid()) {
  QMessageBox::critical(0,"SquashFS error",QString("Cannot read SquashFS image:\n%1").arg(fs->error()));
  return;
}
navstack.append(fs->root());
show_dir(fs->root());
}

squashfsview::~squashfsview() {
  if (fs) delete fs;      // frees whole node tree
  delete menu_sq;         // remove our menu from the menu bar (else it piles up)
}

//*********************************************************************
void squashfsview::menuenabler() {
  toolbar->setEnabled(true);
  menu_sq->setEnabled(true);
  disconnect(table,0,this,SLOT(menuenabler()));
}

//*********************************************************************
//* Build the file table for a directory
//*********************************************************************
void squashfsview::show_dir(sqnode* dir) {

QTableWidgetItem* item;
QString str;
QStringList plst;
QStringList hlist;
int i,j;
time_t ctime;
char tstr[100];
char modestr[12];
uint32_t fm;

table=new QTableWidget(0,7,this);
plst << "idx" << "Name" << "Size" << "Date" << "Mode" << "UID" << "GID";
table->setHorizontalHeaderLabels(plst);

bool hasparent = navstack.size()>1;
int base = hasparent ? 1 : 0;
table->setRowCount(dir->kids.count()+base);

if (hasparent) {
  hlist << "";
  item=new QTableWidgetItem("-1");
  item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsEnabled);
  table->setItem(0,0,item);
  item=new QTableWidgetItem("..");
  item->setIcon(QIcon(QApplication::style()->standardIcon(QStyle::SP_ArrowBack)));
  item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsEnabled);
  table->setItem(0,1,item);
}

for (i=0;i<dir->kids.count();i++) {
  sqnode* nd=dir->kids.at(i);
  int row=i+base;
  hlist << "";

  // hidden index column
  str.sprintf("%i",i);
  item=new QTableWidgetItem(str);
  item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsEnabled);
  table->setItem(row,0,item);

  // name + icon
  str=nd->name;
  item=new QTableWidgetItem(str);
  int showsize=0;
  if (nd->isdir()) item->setIcon(QIcon(QApplication::style()->standardIcon(QStyle::SP_DirIcon)));
  else if (nd->islnk()) {
    item->setIcon(QIcon(QApplication::style()->standardIcon(QStyle::SP_FileLinkIcon)));
    str.append(" -> "); str.append(nd->symtarget); item->setText(str);
  } else {
    if (nd->mode & C_IXUSR) item->setIcon(QIcon(QApplication::style()->standardIcon(QStyle::SP_ComputerIcon)));
    else item->setIcon(QIcon(QApplication::style()->standardIcon(QStyle::SP_FileIcon)));
    showsize=1;
  }
  item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsEnabled);
  table->setItem(row,1,item);

  // size
  if (showsize || nd->isfile()) {
    str.sprintf("%llu",(unsigned long long)nd->size);
    item=new QTableWidgetItem(str);
    item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsEnabled);
    item->setForeground(QBrush(Qt::blue));
    table->setItem(row,2,item);
  }

  // date
  ctime=nd->mtime;
  strftime(tstr,100,"%d-%b-%y  %H:%M",localtime(&ctime));
  item=new QTableWidgetItem(QString(tstr));
  item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsEnabled);
  table->setItem(row,3,item);

  // mode
  fm=nd->mode;
  strcpy(modestr,"rwxrwxrwx");
  for (j=0;j<9;j++) if (((fm>>j)&1)==0) modestr[8-j]='-';
  item=new QTableWidgetItem(QString(modestr));
  item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsEnabled);
  item->setForeground(QBrush(Qt::red));
  table->setItem(row,4,item);

  // uid / gid
  str.sprintf("%u",nd->uid);
  item=new QTableWidgetItem(str);
  item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsEnabled);
  table->setItem(row,5,item);
  str.sprintf("%u",nd->gid);
  item=new QTableWidgetItem(str);
  item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsEnabled);
  table->setItem(row,6,item);
}

table->setColumnHidden(0,true);
table->setVerticalHeaderLabels(hlist);
table->resizeColumnsToContents();
table->setShowGrid(false);
table->setColumnWidth(1,300);
table->setColumnWidth(2,100);
table->setSelectionBehavior(QAbstractItemView::SelectRows);
table->setEditTriggers(QAbstractItemView::NoEditTriggers);

connect(table,SIGNAL(cellActivated(int,int)),SLOT(process_item(int,int)));
vlm->addWidget(table);
table->show();
table->setCurrentCell(0,0);
connect(table,SIGNAL(cellActivated(int,int)),this,SLOT(menuenabler()));
connect(table,SIGNAL(cellClicked(int,int)),this,SLOT(menuenabler()));
}

//*********************************************************************
void squashfsview::hide_dir() {
  disconnect(table,0,this,0);
  vlm->removeWidget(table);
  delete table;
  table=0;
}

//*********************************************************************
//* node under the cursor (0 if ".." or none)
//*********************************************************************
sqnode* squashfsview::selected_node() {
  if (!table) return 0;
  int row=table->currentRow();
  if (row<0) return 0;
  QTableWidgetItem* it=table->item(row,0);
  if (!it) return 0;
  int idx=it->text().toInt();
  if (idx<0) return 0;            // ".." row
  sqnode* dir=navstack.back();
  if (idx>=dir->kids.count()) return 0;
  return dir->kids.at(idx);
}

//*********************************************************************
//* open dir / go up
//*********************************************************************
void squashfsview::process_item(int row, int col) {
  if (row<0 || !table) return;
  QTableWidgetItem* it=table->item(row,0);
  if (!it) return;
  int idx=it->text().toInt();
  if (idx<0) { go_up(); return; }   // ".."
  sqnode* nd=navstack.back()->kids.at(idx);
  if (!nd->isdir()) return;
  navstack.append(nd);
  hide_dir();
  show_dir(nd);
}

//*********************************************************************
void squashfsview::go_up() {
  if (navstack.size()<=1) return;
  navstack.removeLast();
  hide_dir();
  show_dir(navstack.back());
}

//*********************************************************************
//* extract the selected file
//*********************************************************************
void squashfsview::extract_file() {
  sqnode* nd=selected_node();
  if (!nd) return;
  if (!nd->isfile()) {
    QMessageBox::critical(0,"Error","Only regular files can be extracted");
    return;
  }
  QString fn=QFileDialog::getSaveFileName(this,"Saving file",nd->name,"All files (*.*)");
  if (fn.isEmpty()) return;
  QByteArray data=fs->readFile(nd);
  FILE* out=fopen(fn.toLocal8Bit().data(),"wb");
  if (!out) { QMessageBox::critical(0,"Error","File creation error"); return; }
  fwrite(data.constData(),1,data.size(),out);
  fclose(out);
}

//*********************************************************************
//* recursively extract a subtree to disk
//*********************************************************************
void squashfsview::extract_tree(sqnode* n, const QString& base) {
  QString full = n->name.isEmpty() ? base : base+"/"+n->name;
  if (n->isdir()) {
    QDir().mkpath(full);
    for (int i=0;i<n->kids.count();i++) extract_tree(n->kids.at(i), full);
  } else if (n->isfile()) {
    QByteArray data=fs->readFile(n);
    FILE* out=fopen(full.toLocal8Bit().data(),"wb");
    if (out) { fwrite(data.constData(),1,data.size(),out); fclose(out); }
  }
  // symlinks / specials are skipped on extract-all (listing still shows them)
}

//*********************************************************************
//* extract everything from the current directory
//*********************************************************************
void squashfsview::extract_all() {
  QString dir=QFileDialog::getExistingDirectory(this,"Select a folder to extract into");
  if (dir.isEmpty()) return;
  sqnode* cur=navstack.back();
  QApplication::setOverrideCursor(Qt::WaitCursor);
  for (int i=0;i<cur->kids.count();i++) extract_tree(cur->kids.at(i), dir);
  QApplication::restoreOverrideCursor();
  QMessageBox::information(0,"Extract","Extraction finished.");
}

//*********************************************************************
//* text view of the selected file
//*********************************************************************
void squashfsview::view_file() {
  sqnode* nd=selected_node();
  if (!nd) return;
  if (!nd->isfile()) {
    QMessageBox::critical(0,"Error","Only regular files can be viewed");
    return;
  }
  QByteArray data=fs->readFile(nd);
  uint32_t len=data.size();
  // viewer copies the buffer immediately, so a local QByteArray is fine
  view=new viewer((uint8_t*)data.data(), &len, 1, (char*)nd->name.toLocal8Bit().data(), 0);
}
