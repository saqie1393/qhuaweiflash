// 
//  cpio file editor
// 
#ifndef _CPIO_H
#define _CPIO_H

#include <QtWidgets>

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include "ptable.h"
#include "viewer.h"
#include "hexfileviewer.h"
#include "cpfiledir.h"

//*****************************************************
//* cpio partition editor class
//*****************************************************
class cpioedit: public QWidget {
  
Q_OBJECT

int pnum;
// pointers to the partition image
uint8_t* pdata;
uint32_t plen;

QToolBar* toolbar;
QTableWidget* cpiotable=0;
QVBoxLayout* vlm;

viewer* view; // file view window
hexfileviewer* hview; // hex editor window

QList<cpfiledir*>* rootdir=0;   // pointer to the root directory vector
QList<cpfiledir*>* currentdir;  // current directory vector
void cpio_hide_dir();
int current_file_index();
cpfiledir* selected_file();
void cpio_show_dir(QList<cpfiledir*>* dir, int focusmode);
void fileeditor(bool readonly);
void repack_cpio();

// partition modification flag
bool is_modified=false;

QMenuBar* menubar;
QMenu* menu_edit;
QMenu* menu_raw;   // "Raw Partition" section: save tree as a raw FS image

public:
cpioedit(int xpnum,QMenuBar* mbar, QWidget* parent); 
~cpioedit();


public slots:
void cpio_process_file(int, int); // handling the file selection
void extract_file();  // file extractor
void replace_file();  // replace files
void delete_file();  // deleting files
void view_file();   // view
void edit_file();   // view
void add_file();    // add a new file
void add_dir();    // create a directory
void hexedit_file();   // hex view/editor
void setModified() {is_modified=true;}  // setting the modification flag for the archive content
void saveall();
void menuenabler();
void go_up();
void save_yaffs2();  // Raw Partition: repack current tree as a raw YAFFS2 image
void save_jffs2();   // Raw Partition: repack current tree as a raw JFFS2 image
};


#endif
