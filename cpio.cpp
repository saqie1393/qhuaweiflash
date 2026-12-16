// 
//  cpio partition editor
// 
#include <QtCore/QVariant>
#include <QtWidgets>

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "compat.h"
#ifndef _WIN32
#include <unistd.h>
#endif
#include <time.h>

#include "MainWindow.h"
#include "cpio.h"
#include "viewer.h"
#include "hexfileviewer.h"
#include "fsbuild.h"
#include "fastbootflash.h"

//*********************************************************************
//* cpio editor class constructor
//*********************************************************************
cpioedit::cpioedit (int xpnum,QMenuBar* mbar, QWidget* parent) : QWidget(parent) {

int res;
char filename[512];

menubar=mbar;  
pnum=xpnum;
// partition image
pdata=ptable->iptr(pnum);
plen=ptable->psize(pnum);

// window layout
vlm=new QVBoxLayout(this);

// toolbar
toolbar=new QToolBar("File operations",this);
vlm->addWidget(toolbar);

// editor menu
menu_edit = new QMenu("CPIO Editor",menubar);
menubar->addAction(menu_edit->menuAction());

// Editor menu items
menu_edit->addAction(QIcon::fromTheme("go-up"),"Go up one level",this,SLOT(go_up()),QKeySequence("Backspace"));
menu_edit->addAction(QIcon::fromTheme("document-save"),"Extract file",this,SLOT(extract_file()),QKeySequence("F11"));
menu_edit->addAction(QIcon::fromTheme("object-flip-vertical"),"Replace file",this,SLOT(replace_file()),0);
menu_edit->addAction(QIcon::fromTheme("edit-delete"),"Delete file",this,SLOT(delete_file()),QKeySequence("Del"));
menu_edit->addAction(QIcon(":/icon_hex.png"),"HEX view/editor",this,SLOT(hexedit_file()),QKeySequence("F2"));
menu_edit->addAction(QIcon(":/icon_view.png"),"Text view",this,SLOT(view_file()),QKeySequence("F3"));
menu_edit->addAction(QIcon(":/icon_edit.png"),"Text editor",this,SLOT(edit_file()),QKeySequence("F4"));
menu_edit->addAction(QIcon::fromTheme("list-add"),"Add new file",this,SLOT(add_file()),QKeySequence("+"));
menu_edit->addAction(QIcon::fromTheme("folder-new"),"Create directory",this,SLOT(add_dir()),QKeySequence("F7"));

menu_edit->addSeparator();
menu_edit->addAction(QIcon::fromTheme("file-save"),"Save changes",this,SLOT(saveall()),QKeySequence("Ctrl+W"));

// Raw Partition section - save the edited tree as a raw, header-less filesystem
// image (no Huawei pheader) ready for "fastboot flash <partition> <image>"
menu_raw = new QMenu("Raw Partition",menubar);
menubar->addAction(menu_raw->menuAction());
menu_raw->addAction(QIcon::fromTheme("document-save-as"),"Save as YAFFS2 (raw)",this,SLOT(save_yaffs2()),0);
menu_raw->addAction(QIcon::fromTheme("document-save-as"),"Save as JFFS2 (raw, experimental)",this,SLOT(save_jffs2()),0);
menu_raw->setEnabled(false);

// Toolbar items
toolbar->addAction(QIcon::fromTheme("go-up"),"Go up one level",this,SLOT(go_up()));
toolbar->addAction(QIcon::fromTheme("document-save"),"Extract file",this,SLOT(extract_file()));
toolbar->addAction(QIcon::fromTheme("object-flip-vertical"),"Replace file",this,SLOT(replace_file()));
toolbar->addAction(QIcon::fromTheme("edit-delete"),"Delete file",this,SLOT(delete_file()));
toolbar->addAction(QIcon(":/icon_hex.png"),"HEX view/editor",this,SLOT(hexedit_file()));
toolbar->addAction(QIcon(":/icon_view.png"),"Text view",this,SLOT(view_file()));
toolbar->addAction(QIcon(":/icon_edit.png"),"Text editor",this,SLOT(edit_file()));
toolbar->addSeparator();
toolbar->addAction(QIcon::fromTheme("list-add"),"Add new file",this,SLOT(add_file()));
toolbar->addAction(QIcon::fromTheme("folder-new"),"Create directory",this,SLOT(add_dir()));
toolbar->addSeparator();
toolbar->addAction(QIcon::fromTheme("document-save-as"),"Save as YAFFS2 (raw)",this,SLOT(save_yaffs2()));
toolbar->addAction(QIcon::fromTheme("document-save-as"),"Save as JFFS2 (raw)",this,SLOT(save_jffs2()));
toolbar->setEnabled(false);
// disable access to the menu
menu_edit->setEnabled(false);
menu_raw->setEnabled(false);

// load the entire cpio into lists
uint8_t* iptr=pdata;  // pointer to the current position in the partition image
rootdir=new QList<cpfiledir*>;
// Loop parsing the cpio stream
while(iptr < (pdata+plen)) {
  // Find the header signature of the next file
  while(1) {
   if (iptr >= (pdata+plen)) {
     QMessageBox::critical(0,"CPIO error","Stream terminator TRAILER not found!!!");
     goto ldone;
   }  
   if (is_cpio(iptr)) break; // signature found
   iptr++; // keep searching for it
  }  
 extract_filename(iptr,filename);
 if (strncmp(filename,"TRAILER!!!",10) == 0) break;
 res=cpio_load_file(iptr,rootdir,plen,filename);
 if (res == 0) break;
 iptr+=res;
}
ldone:
// display the root directory
cpio_show_dir(rootdir,0);

}

//*********************************************************************
//* cpio class destructor
//*********************************************************************
cpioedit::~cpioedit () {

QMessageBox::StandardButton reply;

// Check whether anything inside has changed  
if (is_modified) {
  reply=QMessageBox::warning(this,"Writing partition","The partition content has been changed, save?",QMessageBox::Ok | QMessageBox::Cancel);
  if (reply == QMessageBox::Ok) repack_cpio();
}  
// remove the elements of the root directory
qDeleteAll(*rootdir);
// clear the root directory
rootdir->clear();  
// remove the root directory
delete rootdir;

// destroy the menu
delete menu_edit;
delete menu_raw;

}


//*********************************************************************
//* Open the toolbar and menu
//*********************************************************************
void cpioedit::menuenabler() {
  
toolbar->setEnabled(true);
menu_edit->setEnabled(true);
menu_raw->setEnabled(true);
// disconnect this slot - it has already fired and is no longer needed
disconnect(cpiotable,0,this,SLOT(menuenabler()));
}

//*********************************************************************
//* Save changes
//*********************************************************************
void cpioedit::saveall() {

repack_cpio();
is_modified=false;
}

//*********************************************************************
//* Raw Partition: save the current tree as a raw YAFFS2 image
//*  (no Huawei header) for: fastboot flash <partition> <image>
//*********************************************************************
void cpioedit::save_yaffs2() {

// NAND page size differs per model (some 2048, some 4096). Let the user pick.
QStringList sizes; sizes << "2048 (most Balong models)" << "4096 (e.g. B315 and similar)";
bool ok=false;
QString sel=QInputDialog::getItem(this,"YAFFS2 page size",
  "Select the NAND page size of the target device:\n"
  "(if unsure, 2048 is the common one; some newer models use 4096)",
  sizes,0,false,&ok);
if (!ok) return;
int pagesize = sel.startsWith("4096") ? 4096 : 2048;

char* pn=(char*)ptable->name(pnum);
QString def=fb_rawdir()+"/"+QString("%1_%2.yaffs2").arg((pn && *pn)?pn:"partition").arg(pagesize);
QString fn=QFileDialog::getSaveFileName(this,"Save as raw YAFFS2 image",def,"YAFFS2 image (*.yaffs2 *.img);;All files (*)");
if (fn.isEmpty()) return;

QString err;
if (build_yaffs2(rootdir,fn,pagesize,err))
  QMessageBox::information(this,"Raw Partition",
    QString("YAFFS2 image written (page size %1):\n").arg(pagesize)+fn+
    "\n\nFlash with:\n  fastboot flash <partition> \""+fn+"\"\n\n"
    "Format: mkyaffs2 layout ("+QString::number(pagesize)+"-byte page + 16-byte tag).");
else
  QMessageBox::critical(this,"Raw Partition","Could not build YAFFS2 image:\n"+err);
}

//*********************************************************************
//* Raw Partition: save the current tree as a raw JFFS2 image
//*  (no Huawei header) - EXPERIMENTAL
//*********************************************************************
void cpioedit::save_jffs2() {

QMessageBox::StandardButton r=QMessageBox::warning(this,"Raw Partition - JFFS2 (experimental)",
  "The JFFS2 builder is EXPERIMENTAL and has not been verified on hardware.\n"
  "Only flash the result to a partition you can recover (do NOT use it for a "
  "partition you cannot restore).\n\nContinue?",
  QMessageBox::Ok|QMessageBox::Cancel);
if (r!=QMessageBox::Ok) return;

char* pn=(char*)ptable->name(pnum);
QString def=fb_rawdir()+"/"+QString("%1.jffs2").arg((pn && *pn)?pn:"partition");
QString fn=QFileDialog::getSaveFileName(this,"Save as raw JFFS2 image",def,"JFFS2 image (*.jffs2 *.img);;All files (*)");
if (fn.isEmpty()) return;

QString err;
if (build_jffs2(rootdir,fn,err))
  QMessageBox::information(this,"Raw Partition",
    "JFFS2 image written (experimental):\n"+fn+
    "\n\nFlash with:\n  fastboot flash <partition> \""+fn+"\"\n\n"
    "Format: little-endian, 128K erase block, uncompressed.");
else
  QMessageBox::critical(this,"Raw Partition","Could not build JFFS2 image:\n"+err);
}

//*************************************************************
//*  Build the file list
//*
//* focusmode - allows setting focus on the view window
//*************************************************************
void cpioedit::cpio_show_dir(QList<cpfiledir*>* dir, int focusmode) {

QTableWidgetItem* item;
QString str;
QStringList(plst);
QStringList(hlist);

int i,j;
time_t ctime;
char tstr[100];
uint32_t fm;
char modestr[10];
int showsize;

cpiotable=new QTableWidget(0,7,this);

plst <<"idx" << "Name" << "size" << "Date" << "Mode" << "GID" << "UID"; 
cpiotable->setHorizontalHeaderLabels(plst);

currentdir=dir;

cpiotable->setRowCount(dir->count()); //cpiotable->rowCount()+1);
for (i=0;i<dir->count();i++) {
  hlist <<""; 
  // file index in the vector
  str.sprintf("%i",i);
  item=new QTableWidgetItem(str);
  item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsUserCheckable|Qt::ItemIsEnabled);
  item->setForeground(QBrush(Qt::black));
  cpiotable->setItem(i,0,item);
  
  // file name
  str=dir->at(i)->cfname();
  item=new QTableWidgetItem(str);
  // Select the file icon
  showsize=0;
  if (i == 0) item->setIcon(QIcon(QApplication::style()->standardIcon(QStyle::SP_ArrowBack))); 
  else if (dir->at(i)->subdir != 0) item->setIcon(QIcon(QApplication::style()->standardIcon(QStyle::SP_DirIcon))); 
  else if (((dir->at(i)->fmode())&C_ISLNK) == C_ISLNK) {
    // symlink
    item->setIcon(QIcon(QApplication::style()->standardIcon(QStyle::SP_FileLinkIcon)));
    // append the file name reference to the symlink name
    str.append(" -> ");
    str.append(dir->at(i)->fdata()); 
    item->setText(str);
  }  
  else  {
    // executable files
    if ((((dir->at(i)->fmode())&C_IXUSR) != 0)) item->setIcon(QIcon(QApplication::style()->standardIcon(QStyle::SP_ComputerIcon)));
    // non-executable files
    else item->setIcon(QIcon(QApplication::style()->standardIcon(QStyle::SP_FileIcon)));
    // allow showing the size
    showsize=1;
  }  
  item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsUserCheckable|Qt::ItemIsEnabled);
  cpiotable->setItem(i,1,item);
  if (i == 0) continue;

  // file size
  if (showsize) {
   str.sprintf("%i",dir->at(i)->fsize());
   item=new QTableWidgetItem(str);
   item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsUserCheckable|Qt::ItemIsEnabled);
   item->setForeground(QBrush(Qt::blue));
   cpiotable->setItem(i,2,item);
  } 
  
  // date-time
  ctime=dir->at(i)->ftime();
  strftime(tstr,100,"%d-%b-%y  %H:%M",localtime(&ctime));
  str=tstr;
  item=new QTableWidgetItem(str);
  item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsUserCheckable|Qt::ItemIsEnabled);
  item->setForeground(QBrush(Qt::black));
  cpiotable->setItem(i,3,item);
  
  // access attributes
  fm=dir->at(i)->fmode();
  strcpy(modestr,"rwxrwxrwx");
  for (j=0;j<9;j++) {
    if (((fm>>j)&1) == 0) modestr[8-j]='-';
  }  
  str=modestr;
  item=new QTableWidgetItem(str);
  item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsUserCheckable|Qt::ItemIsEnabled);
  item->setForeground(QBrush(Qt::red));
  cpiotable->setItem(i,4,item);
  
  // gid
  str.sprintf("%i",dir->at(i)->fgid());
  item=new QTableWidgetItem(str);
  item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsUserCheckable|Qt::ItemIsEnabled);
  item->setForeground(QBrush(Qt::black));
  cpiotable->setItem(i,5,item);
  
  // uid
  str.sprintf("%i",dir->at(i)->fuid());
  item=new QTableWidgetItem(str);
  item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsUserCheckable|Qt::ItemIsEnabled);
  item->setForeground(QBrush(Qt::black));
  cpiotable->setItem(i,6,item);

} 
  //------------------------------------
//   cpiotable->setEditTriggers(QAbstractItemView::NoEditTriggers);

  
  // hide the file indices
  cpiotable->setColumnHidden(0,true);
  
  // hide the vertical headers
  cpiotable->setVerticalHeaderLabels(hlist);

  
  cpiotable->resizeColumnsToContents();
  cpiotable->setShowGrid(false);
  cpiotable->setColumnWidth(1, 250);
  cpiotable->setColumnWidth(2, 100);

  cpiotable->sortByColumn(1,Qt::AscendingOrder);
  
  // File selection signal (enter or double click)
  connect(cpiotable,SIGNAL(cellActivated(int,int)),SLOT(cpio_process_file(int,int)));
//   connect(cpiotable,SIGNAL(cellDoubleClicked(int,int)),SLOT(cpio_process_file(int,int)));
//   connect(cpiotable,SIGNAL(cellPressed(int,int)),SLOT(cpio_process_file(int,int)));
  
  // Add the table to the on-screen form
  vlm->addWidget(cpiotable);
  cpiotable->show();
  cpiotable->setCurrentCell(0,0);
  if (focusmode) {
    // The table receives focus - the menu can be opened
    cpiotable->setFocus();
    menuenabler();
  }
  // The table does not receive focus - install a trap
  else {
    connect(cpiotable,SIGNAL(cellActivated(int,int)),this,SLOT(menuenabler()));
    connect(cpiotable,SIGNAL(cellClicked(int,int)),this,SLOT(menuenabler()));
  }  
    
}

//*********************************************************************
//* Destroy the file table
//*********************************************************************
void cpioedit::cpio_hide_dir() {

disconnect(cpiotable,0,this,0);  

vlm->removeWidget(cpiotable);
  
delete cpiotable;
cpiotable=0;
}

//*********************************************************************
//* Get the index of the current file in the directory vector
//*********************************************************************
int cpioedit::current_file_index() {

QTableWidgetItem* item;
QString qfn;
int idx;
int row=cpiotable->currentRow();
item=cpiotable->item(row,0);
qfn=item->text();
idx=qfn.toUInt();
return idx;
}

//*********************************************************************
//* Get a reference to the current file descriptor
//*********************************************************************
cpfiledir* cpioedit::selected_file() {

return currentdir->at(current_file_index());
}

//*********************************************************************
//* Delete the file
//*********************************************************************
void cpioedit::delete_file() {
  
int idx;
int row=cpiotable->currentRow();

idx=current_file_index(); // file position in the vector
delete selected_file();   // remove the file descriptor
currentdir->removeAt(idx); // remove the file from the list
// redraw the table
cpio_hide_dir();
cpio_show_dir(currentdir,true);
cpiotable->setCurrentCell(row,0);
}


//*********************************************************************
//* extract a file
//*********************************************************************
void cpioedit::extract_file() {

FILE* out;  
cpfiledir* fd;

fd=selected_file();

if (((fd->fmode()) & C_ISREG) == 0) {
  // non-regular file - it cannot be extracted
  QMessageBox::critical(0,"Error","Non-regular files cannot be extracted");  
  return;
}

QString fn=fd->cfname();

fn=QFileDialog::getSaveFileName(this,"Saving file",fn,"All files (*.*)");
if (fn.isEmpty()) return;
out=fopen(fn.toLocal8Bit().data(),"wb");
fwrite(fd->fdata(),1,fd->fsize(),out);
fclose(out);
}

//*********************************************************************
//* replace a file
//*********************************************************************
void cpioedit::replace_file() {

cpfiledir* fd;
QString fn;
uint32_t fsize;

fd=selected_file();

if (((fd->fmode()) & C_ISREG) == 0) {
  // non-regular file - it cannot be extracted
  QMessageBox::critical(0,"Error","Non-regular files cannot be replaced");  
  return;
}

fn=QFileDialog::getOpenFileName(this,"Replacing file",fn,"All files (*.*)");
if (fn.isEmpty()) return;

QFile in(fn,this);
if (!in.open(QIODevice::ReadOnly)) {
    QMessageBox::critical(0,"Error","File read error");
    return;
}
fsize=in.size();
uint8_t* fbuf=new uint8_t[fsize]; // file buffer
in.read((char*)fbuf,fsize);
in.close();
fd->replace_data(fbuf,fsize);
delete [] fbuf;
}

//*********************************************************************
//* Invoke the file editor
//*********************************************************************
void cpioedit::fileeditor(bool readonly) {

cpfiledir* fd;

fd=selected_file();

if (((fd->fmode()) & C_ISREG) == 0) {
  // non-regular file - it cannot be extracted
  QMessageBox::critical(0,"Error","Non-regular files cannot be viewed/edited");  
  return;
}

view=new viewer(0,0,readonly,fd->fname(),fd);  
// modification signal
connect(view,SIGNAL(changed()),this,SLOT(setModified()));

}  

//*********************************************************************
//* text editor
//*********************************************************************
void cpioedit::view_file() { fileeditor(true); }
void cpioedit::edit_file() { fileeditor(false); }

//*********************************************************************
//* Invoke the hex editor
//*********************************************************************
void cpioedit::hexedit_file() {

cpfiledir* fd;

fd=selected_file();

if (((fd->fmode()) & C_ISREG) == 0) {
  // non-regular file - it cannot be extracted
  QMessageBox::critical(0,"Error","Non-regular files cannot be viewed/edited");  
  return;
}

hview=new hexfileviewer(fd);  

// modification signal
connect(hview,SIGNAL(changed()),this,SLOT(setModified()));
}  

//*********************************************************************
//* Go up one level
//*********************************************************************
void cpioedit::go_up() {
  
emit cpio_process_file(0,0);
}


//*********************************************************************
//* Handler for the file/directory selection signal
//*********************************************************************
void cpioedit::cpio_process_file(int row, int col) {

QList<cpfiledir*>* subdir;
if (row<0) return;

if (row != 0) subdir=selected_file()->subdir; // one of the subdirectories
else subdir=currentdir->at(0)->subdir; // top-level directory

if (subdir == 0) return; // the selected file is not a directory
if (cpiotable != 0) { // not the root directory
  disconnect(cpiotable,0,this,0); // disconnect all slots
  cpio_hide_dir();
  cpio_show_dir(subdir,1);
}  
}

//*********************************************************************
//* Repack the cpio partition back
//*********************************************************************
void cpioedit::repack_cpio() {
  
uint8_t* ndata=new uint8_t[fullsize(rootdir)+4096];
uint32_t nlen=0;
int i;

for(i=0;i<rootdir->count(); i++) {
  nlen+=rootdir->at(i)->store_cpio(ndata+nlen);
}

// tail of the cpio file
bzero(ndata+nlen,128);
strcpy((char*)(ndata+nlen),"07070100000000000000000000000000000000000000010000000000000000000000000000000000000000000000000000000B00000000TRAILER!!!");
nlen+=128;

ptable->replace(pnum,ndata,nlen);
pdata=ndata;
plen=nlen;
}

//*********************************************************************
//* Add a new file
//*********************************************************************
void cpioedit::add_file() {

cpfiledir* fd;
QString fn;
uint32_t fsize;
uint8_t* fbuf=0;
uint8_t filename[100];
char str[10];

// emulation of the cpio header
cpio_header_t hdr;    
// fill in the header constants
memset(&hdr,'0',sizeof(hdr));
memcpy(hdr.c_magic,"070701",6);
memcpy(hdr.c_mode,"000081B4",8);

fn=QFileDialog::getOpenFileName(this,"Adding a new file",fn,"All files (*.*)");
if (fn.isEmpty()) return;

QFile in(fn,this);
if (!in.open(QIODevice::ReadOnly)) {
    QMessageBox::critical(0,"Error","File read error");
    return;
}
fsize=in.size();
if (fsize != 0) {
  fbuf=new uint8_t[fsize]; // file buffer
  // read the whole file into the buffer
  in.read((char*)fbuf,fsize);
}

// Get information about the file
QFileInfo fi=QFileInfo(in);
// date-time
sprintf(str,"%08x",fi.created().toSecsSinceEpoch()&0xffffffff);
memcpy(hdr.c_mtime,str,8);
// gid
sprintf(str,"%08x",fi.groupId());
memcpy(hdr.c_gid,str,8);
// uid
sprintf(str,"%08x",fi.ownerId());
memcpy(hdr.c_uid,str,8);
// attributes
uint32_t attr=fi.permissions()&0xfff;
attr=(attr&7) | ((attr&0xf0)>>1) | ((attr&0xf00)>>2); // convert from QT format to normal unix format
attr|=0x8000;  // raise the regular file flag  //81b4  1000 000 110 110 100   6644  110 0110 0100 0100
//printf("\n attr = %08x\n",fi.permissions());
sprintf(str,"%08x",attr);
memcpy(hdr.c_mode,str,8);
// file name
fn=fi.fileName();
sprintf(str,"%08x",fn.size()+1); // file name length
memcpy(hdr.c_namesize,str,8);
memcpy(filename,fn.toLocal8Bit().data(),fn.size()+1); // file name
// file size
sprintf(str,"%08x",fsize); 
memcpy(hdr.c_filesize,str,8);

// the file is no longer needed
in.close();

// create a new file record
fd=new cpfiledir(&hdr, filename, fbuf);
if (fbuf != 0) delete [] fbuf;

// add the file to the current directory
currentdir->append(fd);
cpio_hide_dir();
cpio_show_dir(currentdir,true);

}

//*********************************************************************
//* Create a directory
//*********************************************************************
void cpioedit::add_dir() {

cpfiledir* fd;
char dirname[100];
char str[10];

int res;

// emulation of the cpio header
cpio_header_t hdr;    
// fill in the header constants
memset(&hdr,'0',sizeof(hdr));
memcpy(hdr.c_magic,"070701",6);
memcpy(hdr.c_mode,"000041ED",8);

QInputDialog* pd=new QInputDialog(this);  
pd->setLabelText("Directory name:");
res=pd->exec();

if (res == QDialog::Accepted) {
 // response received - create the directory   
 strcpy(dirname,pd->textValue().toLocal8Bit().data());  // directory name 
 // date-time
 sprintf(str,"%08x",time(0));
 memcpy(hdr.c_mtime,str,8);
 // directory name length
 sprintf(str,"%08x",strlen(dirname)+1);
 memcpy(hdr.c_namesize,str,8);

 // create a new file record
 fd=new cpfiledir(&hdr, dirname, 0);

  // subdirectory vector
 fd->subdir=new QList<cpfiledir*>;
 // pointer to the top-level directory (that is, this one)
 cpfiledir* upfd=new cpfiledir(&hdr," ",0);
 upfd->subdir=currentdir;
 // its file name is ".."
 upfd->setfname("..");
 upfd->updirflag=true;  // flag of a reference to the top-level directory
 // add this entry first in the subdirectory vector
 fd->subdir->append(upfd);

// add the file to the current directory
 currentdir->append(fd);
 cpio_hide_dir();
 cpio_show_dir(currentdir,true);

}
delete pd;

}
