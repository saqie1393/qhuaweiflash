//-------------- Binary NVRAM image editor ----------------------------
#ifndef _NVEXPLORER_H_
#define _NVEXPLORER_H_
#include <stdint.h>
#include <QtWidgets>




//------------------------- Data structures of the nvram file ------------------------------
// Huawei data types
#define U32 uint32_t 
#define U16 uint16_t
#define U8 uint8_t

#define FILE_MAGIC_NUM 0x224e4944 // File header signature

//  NVRAM file structure
// 
//------- control Structure -----------------
// +00 Header (nvfile_header) - 96 bytes
// +file_offset - file directory
// +item_offset - cell directory
// 4 bytes of the control structure CRC
//-------- Cell data ----------------------
// the data goes sequentially cell by cell, without gaps
//


// nv file header structure
struct nvfile_header {

    U32 magicnum;   // signature
    U32 ctrl_size;  // size of the control structures (offset to the data)
    U16 version;    // * file version * /
    U8 modem_num;   // modem number for multi-modem configurations
    U8 crcflag;     // CRC-present flag
    U32 file_offset; // offset to the file list
    U32 file_num;    // number of files in the list 
    U32 file_size;   // file list size
    U32 item_offset;  // offset to the cell list
    U32 item_count;   // number of cells in the list
    U32 item_size;    // cell list size
    U8 reserve2 [12];
    U32 timetag [4]; // timestamp
    U8 product_version [32]; // device version
};

//  File directory entry
struct nv_file {
    U32 id; // file number
    U8 name [28]; // file name
    U32 size; // file size
    U32 offset; // offset to the file
};

// Cell directory entry
struct nv_item {
    U16 id; // cell number
    U16 len; // size in bytes
    U32 off; // offset from the start of the file
    U16 file_id; // the file the cell belongs to
    U16 priority; // cell priority
    U8 modem_num; // modem number
    U8 reserved [3]; 
};


//***********************************************************
//* Editor main window class
//***********************************************************
class nvexplorer  : public QMainWindow {

Q_OBJECT

bool changed=false;

uint8_t* srcdata;
uint8_t* pdata;
uint32_t plen;

struct nvfile_header nvhd; // nvram file header
// File directory
struct nv_file flist[15];
// cell directory
struct nv_item* itemlist;
// uint32_t maxitemlen=0; // maximum cell size

// nvio library routines for accessing nvram structures
uint32_t fileoff(int fid);
int32_t fileidx(int fid);
uint32_t itemoff_idx(int idx);
int32_t itemidx(int item);
int32_t itemoff (int item);
int32_t itemlen (int item);
int load_item(int item, char* buf);
void datacell(int);
void changed_item(int);

// the CRC type used in the file
// 0 - no crc
// 1 - first CRC type, for V7R11, with a checksum array
// 2 - second CRC type, for V7R22, with an individual checksum
int crcmode;
// Offset to the CRC field in the nvram image
uint32_t crcoff;
// CRC routines
uint32_t calc_crcsize();
void recalc_crc();
void recalc_ctrl_crc();
uint32_t load_item_crc(int);
uint32_t calc_item_crc(int);
void restore_item_crc(int);
bool verify_item_crc(int idx);

// GUI
QWidget* central;
QSettings* config;
QVBoxLayout* vlm;

// nvram table
QTableWidget* nvtable;

// Main menu
QMenuBar* menubar;
QMenu* menu_file;
QMenu* menu_edit;
QMenu* menu_view;

// toolbar
QToolBar* toolbar;

void zoom(int);

public:
nvexplorer(uint8_t* data, uint32_t len);
~nvexplorer();

public slots:
void save_all();  
void zoomin();
void zoomout();
void edititem();  
void extract_item();
void replace_item();

};

char* find_desc(int item);

#endif // _NVEXPLORER_H_