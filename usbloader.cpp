#include <QtWidgets>

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "compat.h"
#ifdef _WIN32
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <termios.h>
#include <unistd.h>
#endif

#include "sio.h"
#include "usbloader.h"
#include "ulpatcher.h"

// pointer to the opened serial port
extern int siofd; // fd for working with the serial port


//*************************************************
//* Calculate the checksum of the command packet
//*************************************************
void csum(unsigned char* buf, uint32_t len) {

unsigned  int i,c,csum=0;

unsigned int cconst[]={0,0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7, 0x8108, 0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF};

for (i=0;i<len;i++) {
  c=(buf[i]&0xff);
  csum=((csum<<4)&0xffff)^cconst[(c>>4)^(csum>>12)];
  csum=((csum<<4)&0xffff)^cconst[(c&0xf)^(csum>>12)];
}  
buf[len]=(csum>>8)&0xff;
buf[len+1]=csum&0xff;
  
}

//*************************************************
//*   Send a command packet to the modem
//*************************************************
int sendcmd(void* srcbuf, int len) {

unsigned char replybuf[1024];
unsigned char cmdbuf[2048];
unsigned int replylen;

// local copy of the command buffer
memcpy(cmdbuf,srcbuf,len);

// add the checksum to it
csum(cmdbuf,len);

// sending the command
sio_write(cmdbuf,len+2);
sio_drain();

// read the response
replylen=sio_read(replybuf,1024);

if (replylen == 0) return 0;     // empty response
if (replybuf[0] == 0xaa) return 1; // correct response
return 0;
}

//*************************************************
//*  Secuboot bypass exploits (ported from
//*  balong-usbdload, (c) forth32 / contributors).
//*
//*  These send a short sequence of raw command
//*  packets that disable signature/secuboot
//*  checking in the chipset BootROM, so an
//*  unsigned usbloader can be uploaded.
//*
//*  Each command below is given with the SAME
//*  byte length as in balong-usbdload, which
//*  INCLUDES the 2 trailing checksum bytes. Our
//*  sendcmd()/csum() append the checksum from the
//*  data length, so we pass (size - 2).
//*************************************************
struct exploit_cmd { const unsigned char* cmd; int size; };

static int secuboot_run(struct exploit_cmd* list, int count) {
  for (int i=0;i<count;i++) {
    if (!sendcmd((void*)list[i].cmd, list[i].size - 2)) {
      QMessageBox::critical(0,"Error",QString("Secuboot exploit: the modem rejected packet %1").arg(i+1));
      return 0;
    }
  }
  return 1;
}

// V7R1 (Hi6920): E3272, E3276, E5372
static int secuboot_v7r1() {
  static const unsigned char c1[]="\xFE\x00\xFF\x01\x00\x00\x00\x08\x2F\xFF\xFF\xEC\x00\x00";
  static const unsigned char c2[]="\xDA\x01\xFE\x00\x00\x00\x00\x00\x00\x00\x00\x92\x24";
  struct exploit_cmd c[]={{c1,14},{c2,13}};
  return secuboot_run(c,2);
}

// V7R2/V7R11 (Hi6930/Hi6921): E3372h, E8372h, E5573, E5576, B310, B315
static int secuboot_v7r11() {
  static const unsigned char c1[]="\xFE\x00\xFF\x01\x00\x00\x00\x08\x4F\xE1\xFF\xEC\xA8\xA3";
  static const unsigned char c2[]="\xDA\x01\xFE\x00\x00\x00\x00\x00\x00\x00\x00\x92\x24";
  struct exploit_cmd c[]={{c1,14},{c2,13}};
  return secuboot_run(c,2);
}

// V7R22 (Hi6932): E5785, E5885, B316, B525, B528, B535
static int secuboot_v7r22() {
  static const unsigned char c1[]="\xFE\x00\xFF\x01\x00\x00\x00\x04\x90\x00\x4A\xD8\x00\x00";
  static const unsigned char c2[]="\xDA\x01\xFE\x01\x00\x00\x00\x00\x00";
  struct exploit_cmd c[]={{c1,14},{c2,9}};
  return secuboot_run(c,2);
}

// V7R5 (Hi6950): B612s, B618s, B715s
static int secuboot_v7r5() {
  static const unsigned char c1[]="\xFE\x00\xFF\x01\x00\x00\x00\x08\x10\x01\xFF\xEC\x00\x00";
  static const unsigned char c2[]="\xDA\x01\xFE\x00\x00\x00\x00\x00\x00\x00\x00\x92\x24";
  struct exploit_cmd c[]={{c1,14},{c2,13}};
  return secuboot_run(c,2);
}

// V7R65 (Hi6965): B625, B818 - shellcode jump, called mid-upload
static int secuboot_v7r65(uint32_t jumpaddr) {
  unsigned char shellcode[]="\xDA\x01\xFE\x01\x48\x02\x4b\x18\x47\x00\xbf\x00\x00\x10\x1c\x85\x04\x08\x00\x00\x00";
  *(uint32_t*)(shellcode+11)=jumpaddr; // patch jump address into shellcode
  static const unsigned char a1[]="\xFE\x00\xFF\x01\x00\x00\x00\x10\x00\x00\x00\x00\x00\x00";
  static const unsigned char a2[]="\xFE\x00\xFF\x01\x00\x00\x00\x04\x00\x05\xCB\x14\x00\x00";
  static const unsigned char rr[]="\xDA\x01\xFE\x01\x00\x00\x00\x00\x00";
  struct exploit_cmd c[]={{a1,14},{shellcode,21},{a2,14},{rr,9}};
  return secuboot_run(c,4);
}

// Balong 5000 (Hi9500): H112, H122, E6878
static int secuboot_5000() {
  static const unsigned char c1[]="\xFE\x00\xFF\x01\x00\x00\x00\x04\xC4\x00\x6F\xD8\x00\x00";
  static const unsigned char c2[]="\xDA\x01\xFE\x01\x00\x00\x00\x00\x00";
  struct exploit_cmd c[]={{c1,14},{c2,9}};
  return secuboot_run(c,2);
}

//*************************************
//* Search for the linux kernel in the partition image
//*************************************
int locate_kernel(uint8_t* pbuf, uint32_t size) {
  
int off;

for(off=(size-8);off>0;off--) {
  if (strncmp((char*)(pbuf+off),"ANDROID!",8) == 0) return off;
}
return 0;
}

//*********************************************
//* Search for the partition table in the bootloader 
//*********************************************
uint32_t find_ptable(uint8_t* buf, uint32_t size) {

// table header signature  
const uint8_t headmagic[16]={0x70, 0x54, 0x61, 0x62, 0x6c, 0x65, 0x48, 0x65, 0x61, 0x64, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80};  
uint32_t off;

for(off=0;off<(size-16);off+=4) {
  if (memcmp(buf+off,headmagic,16) == 0)   return off;
}
return 0;
}


//***************************************
//* Patch the partition table
//***************************************
int ptable_patch(char* filename, uint8_t* pbuf[], struct lhead* part) {

FILE* in;
uint32_t fsize,ptoff;
char ptbuf[0x800];

in=fopen(filename,"rb");
if (in == 0) {
  QMessageBox::critical(0,"Error","File open error");
  return 0;
}

// load the file into the buffer
fsize=fread(ptbuf,1,0x800,in);
fclose(in);
if (fsize != 0x800) {
  QMessageBox::critical(0,"Error","File is too short");
  return 0;
}  
if (strncmp((char*)ptbuf,"pTableHead",10) != 0) {
  QMessageBox::critical(0,"Error","The file is not a partition table");
  return 0;
}  

// search for the partition table inside the bootloader
ptoff=find_ptable(pbuf[1], part[1].size);
if (ptoff == 0) {
  QMessageBox::critical(0,"Error","No built-in partition table found in the bootloader");
  return 0;
}  
// replace the partition table
memcpy(pbuf[1]+ptoff,ptbuf,0x800);
return 1;
}



//***************************************
//* Select the bootloader file
//***************************************
void usbldialog::browse() {

QString name;  
name=QFileDialog::getOpenFileName(this,"Select bootloader file",".","usbloader (*.bin);;All files (*.*)");
fname->setText(name);
}

//***************************************
//* Select the partition table file
//***************************************
void usbldialog::ptbrowse() {

QString name;  
name=QFileDialog::getOpenFileName(this,"Select partition table file",".","usbloader (*.bin);;All files (*.*)");
ptfname->setText(name);
}

//***************************************
//* Clear the partition table file name
//***************************************
void usbldialog::ptclear() {

ptfname->setText("");
}

//***************************************
// fastboot patch
//***************************************
int fastboot_only(uint8_t* pbuf[], struct lhead* part) {

int koff;  // offset to the ANDROID header

koff=locate_kernel(pbuf[1],part[1].size);
if (koff != 0) {
      *(pbuf[1]+koff)=0x55; // signature patch
      part[1].size=koff+8; // trim the partition to the start of the kernel
      return 1;
}

QMessageBox::critical(0,"Error"," No ANDROID component in the bootloader - fastboot loading is impossible");
return 0;
  
}


//***************************************
//* Send the component header
//***************************************
int start_part(uint32_t size,uint32_t adr,uint8_t lmode) {
  
struct __attribute__ ((__packed__)) {
  uint8_t cmd[3]={0xfe,0, 0xff};
  uint8_t lmode;
  uint32_t size;
  uint32_t adr;
}  cmdhead;

cmdhead.size=htonl(size);
cmdhead.adr=htonl(adr);
cmdhead.lmode=lmode;
  
return sendcmd(&cmdhead,sizeof(cmdhead));
}  
  
    
//***************************************
//* Send a data packet
//***************************************
int send_data_packet(uint32_t pktcount, uint8_t* databuf, uint32_t datasize) {

// packet image
struct __attribute__ ((__packed__)) {
 uint8_t cmd=0xda; 
 uint8_t count;
 uint8_t rcount;
 uint8_t data[2048];
} cmddata;
  
cmddata.count=pktcount&0xff;
cmddata.rcount=(~pktcount)&0xff;
memcpy(cmddata.data,databuf,datasize);

return sendcmd(&cmddata,datasize+3);
}  


//***************************************
//* Close the component data stream
//***************************************
int close_part(uint32_t pktcount) {

struct __attribute__ ((__packed__)) {
 uint8_t cmd=0xed;
 uint8_t count;
 uint8_t rcount;
} cmdeod; 
  
// Build the end-of-data packet
cmdeod.count=pktcount&0xff;;
cmdeod.rcount=(~pktcount)&0xff;

return sendcmd(&cmdeod,sizeof(cmdeod));
}

//***************************************
//* Start loading
//***************************************
void usbload() {

// storage for the bootloader component directory
struct lhead part[5];

// array of buffers for loading components
uint8_t* pbuf[5]={0,0,0,0,0};

uint16_t numparts; // number of components to load
  
uint32_t bl,datasize,pktcount;
uint32_t adr,i,fsize,totalsize=0,loadedsize=0;
uint8_t c;
int32_t res;
int32_t pflag,fflag,bflag;
// file names - declared static and preserved across dialog reloads
static char filename[200]={0};
static char ptfilename[200]={0};

FILE* in;

usbldialog* qd=new usbldialog;
qd->setWindowTitle("Loading usbloader");
QVBoxLayout* vl=new QVBoxLayout(qd);

QFont font;
font.setPointSize(17);
font.setBold(true);
font.setWeight(75);

QLabel* lbl1=new QLabel("USB BOOT");
lbl1->setFont(font);
lbl1->setScaledContents(true);
lbl1->setStyleSheet("QLabel { color : blue; }");

vl->addWidget(lbl1,4,Qt::AlignHCenter);

// nested lm for the file selectors
QGridLayout* gvl=new QGridLayout(0);
vl->addLayout(gvl);

QLabel* lbl2=new QLabel("usbloader:");
gvl->addWidget(lbl2,0,0);

qd->fname=new QLineEdit(qd);
if (strlen(filename) != 0) qd->fname->setText(filename);
gvl->addWidget(qd->fname,0,1);

QToolButton* fselector = new QToolButton(qd);
// fselector->setText("...");
fselector->setIcon(QIcon(QApplication::style()->standardIcon(QStyle::SP_DirIcon))); 
gvl->addWidget(fselector,0,2);

QLabel* lbl3=new QLabel("Partition table:");
gvl->addWidget(lbl3,1,0);

qd->ptfname=new QLineEdit(qd);
if (strlen(ptfilename) != 0) qd->ptfname->setText(ptfilename);
gvl->addWidget(qd->ptfname,1,1);

QToolButton* ptselector = new QToolButton(qd);
// ptselector->setText("...");
ptselector->setIcon(QIcon(QApplication::style()->standardIcon(QStyle::SP_DirIcon))); 
gvl->addWidget(ptselector,1,2);

QToolButton* ptclear = new QToolButton(qd);
// ptclear->setText("X");
ptclear->setIcon(QIcon(QApplication::style()->standardIcon(QStyle::SP_TrashIcon))); 
gvl->addWidget(ptclear,1,3);

// loading mode selection buttons
QCheckBox* fbflag = new QCheckBox("Loading in FASTBOOT mode",qd);
vl->addWidget(fbflag);

QCheckBox* isbadflag= new QCheckBox("Disable bad block checking",qd);
vl->addWidget(isbadflag);

QCheckBox* patchflag= new QCheckBox("Disable the eraseall patch (DANGEROUS!!!)",qd);
vl->addWidget(patchflag);

// Secuboot bypass selector - lets an unsigned usbloader load on a
// device with secure boot enabled. The index matches balong-usbdload's
// -x option (0 = none).
QHBoxLayout* xhl = new QHBoxLayout(0);
xhl->addWidget(new QLabel("Secuboot bypass:"));
QComboBox* xsel = new QComboBox(qd);
xsel->addItem("None (signed usbloader)");            // 0
xsel->addItem("V7R1  - E3272, E3276, E5372");        // 1
xsel->addItem("V7R11 - E3372h, E8372h, E5573, B310, B315"); // 2
xsel->addItem("V7R22 - E5785, E5885, B525, B528, B535");    // 3
xsel->addItem("V7R5  - B612, B618, B715");           // 4
xsel->addItem("V7R65 - B625, B818");                 // 5
xsel->addItem("Balong 5000 - H112, H122, E6878");    // 6
xhl->addWidget(xsel,1);
vl->addLayout(xhl);

QDialogButtonBox* buttonBox = new QDialogButtonBox(qd);
buttonBox->setOrientation(Qt::Horizontal);
buttonBox->addButton("Cancel",QDialogButtonBox::RejectRole);
buttonBox->addButton("Loading",QDialogButtonBox::AcceptRole);
vl->addWidget(buttonBox,10,Qt::AlignHCenter);

QObject::connect(buttonBox, SIGNAL(accepted()), qd, SLOT(accept()));
QObject::connect(buttonBox, SIGNAL(rejected()), qd, SLOT(reject()));
QObject::connect(fselector, SIGNAL(clicked()), qd, SLOT(browse()));
QObject::connect(ptselector, SIGNAL(clicked()), qd, SLOT(ptbrowse()));
QObject::connect(ptclear, SIGNAL(clicked()), qd, SLOT(ptclear()));

// Start the dialog
res=qd->exec();

// retrieve the data from the dialog
fflag=fbflag->isChecked();
pflag=patchflag->isChecked();
bflag=isbadflag->isChecked();
int xflag=xsel->currentIndex();  // 0 = no secuboot bypass
strcpy(filename,qd->fname->displayText().toLocal8Bit());
strcpy(ptfilename,qd->ptfname->displayText().toLocal8Bit());

// remove the dialog panel
delete qd;

if (res != QDialog::Accepted) return;

//--------- Read the bootloader into memory ---------------

// make sure a usbloader file was actually selected
if (strlen(filename) == 0) {
  QMessageBox::critical(0,"Error","No usbloader file selected.\nClick the folder button next to \"usbloader:\" and choose the bootloader .bin for your device (e.g. usbloader-e5785.bin).");
  return;
}

// open the bootloader file
in=fopen(filename,"rb");
if (in == 0) {
  QMessageBox::critical(0,"Error",QString("Cannot open usbloader file:\n%1").arg(filename));
  return;
}
  

// Check the usloader signature
fread(&i,1,4,in);
if (i != 0x20000) {
  QMessageBox::critical(0,"Error","The file is not a usbloader bootloader");
  fclose(in);
  return;
}  

// read the bootloader header
fseek(in,36,SEEK_SET); // start of the component directory in the file

fread(&part,sizeof(part),1,in);

// Find the end of the component directory
for (i=0;i<5;i++) {
  if (part[i].lmode == 0) break;
}
numparts=i;

// Load the components into memory
for(i=0;i<numparts;i++) {
 // move to the start of the component image
 fseek(in,part[i].offset,SEEK_SET);
 // free the previously allocated buffer
 if (pbuf[i] != 0) {
   free(pbuf[i]);
   pbuf[i]=0;
 }  
 // read the whole component into the buffer
 pbuf[i]=(uint8_t*)malloc(part[i].size);
 fsize=fread(pbuf[i],1,part[i].size,in);
 if (part[i].size != fsize) {
      QMessageBox::critical(0,"Error","Unexpected end of file");
      fclose(in);
      return;
 }
 // total bootloader size
 totalsize+=part[i].size;
}

fclose(in);

// apply the fastboot patch
if (fflag) {
  if (!fastboot_only(pbuf,part)) return;
}  

// ERASE patch
if (!pflag) {
  res=pv7r2(pbuf[1], part[1].size)+ pv7r11(pbuf[1], part[1].size) + pv7r1(pbuf[1], part[1].size) + pv7r22(pbuf[1], part[1].size) + pv7r22_2(pbuf[1], part[1].size);
  if (res == 0)  {
   QMessageBox::critical(0,"Error","Patch signature not found, loading is not performed");
   return;
  }  
}  

// isbad patch
if (bflag) {
  res=perasebad(pbuf[1], part[1].size);
  if (res == 0)  {
   QMessageBox::critical(0,"Error","BAD ERASE signature not found, loading is not performed");
   return;
  }  
}  


// Replace the partition table
if (strlen(ptfilename) != 0) {
 if (!ptable_patch(ptfilename, pbuf, part)) return;
} 

//-------------------------------------------------------------------  
// SIO configuration
if (!open_port())  {
  QMessageBox::critical(0,"Error","The serial port cannot be opened");
  return;
}  


// Check the boot port
c=0;
sio_write("A",1);   // send an arbitrary byte to the port
bl=sio_read(&c,1);
// the response must be U (0x55)
if (c != 0x55) {
  QMessageBox::critical(0,"Error","The serial port is not in USB Boot mode");
  close_port();
  return;
}  


// Build the indicator panel
QDialog* ind=new QDialog;
ind->setWindowTitle("Uploading usbloader to device");
ind->setMinimumWidth(460);
QFormLayout* lmf=new QFormLayout(ind);

// status line telling the user what is happening right now
QLabel* statuslbl = new QLabel("Preparing...",ind);
QFont sf; sf.setBold(true);
statuslbl->setFont(sf);
lmf->addRow(statuslbl);

QProgressBar* partbar = new QProgressBar(ind);
partbar->setValue(0);
lmf->addRow("Component:",partbar);

QProgressBar* totalbar = new QProgressBar(ind);
totalbar->setValue(0);
lmf->addRow("Total:",totalbar);

ind->show();
static const char* xnames[]={"None","V7R1","V7R11","V7R22","V7R5","V7R65","Balong 5000"};
if (xflag>0 && xflag<=6) {
  statuslbl->setText(QString("Applying secuboot bypass: %1 ...").arg(xnames[xflag]));
  QCoreApplication::processEvents();
}

// Apply the secuboot bypass exploit (if one was selected) before the
// upload begins. V7R65 (xflag==5) is special: it is injected mid-upload
// after the second block, so it is handled inside the loop below.
switch (xflag) {
  case 1: if (!secuboot_v7r1())  goto leave; break;
  case 2: if (!secuboot_v7r11()) goto leave; break;
  case 3: if (!secuboot_v7r22()) goto leave; break;
  case 4: if (!secuboot_v7r5())  goto leave; break;
  case 6: if (!secuboot_5000())  goto leave; break;
}

// main loading loop - load all blocks found in the header

for(bl=0;bl<numparts;bl++) {

 // tell the user which component is being uploaded
 statuslbl->setText(QString("Uploading %1  (0x%2, %3 KB)")
                    .arg(bl==0?"raminit":"usbboot")
                    .arg(part[bl].adr,0,16)
                    .arg(part[bl].size/1024));
 QCoreApplication::processEvents();

 // start packet
 if (!start_part(part[bl].size,part[bl].adr,part[bl].lmode)) {
   QMessageBox::critical(0,"Error","The modem rejected the component header");
   goto leave;
 }

  // Block-by-block data loading loop
  datasize=1024;
  pktcount=1;
  for(adr=0;adr<part[bl].size;adr+=1024) {
    // check for the last block of the component
    if ((adr+1024)>=part[bl].size) datasize=part[bl].size-adr;

    // Refresh the UI only every 32 packets (~32 KB). Updating a progress
    // bar and pumping the event loop on every 1 KB packet is slow in Qt
    // and noticeably held back the upload.
    if ((pktcount & 31)==0 || (adr+1024)>=part[bl].size) {
      partbar->setValue(adr*100/part[bl].size);            // for the partition
      totalbar->setValue((loadedsize+adr)*100/totalsize);  // common
      QCoreApplication::processEvents();
    }

    if (!send_data_packet(pktcount++,(uint8_t*)(pbuf[bl]+adr),datasize)) {
      QMessageBox::critical(0,"Error","The modem rejected the data packet");
      goto leave;
    }
  }
  // update the size of the already loaded data
  loadedsize+=part[bl].size;

  // V7R65 bypass: inject the shellcode jump after the second block
  // instead of the normal end-of-data command, then stop.
  if (xflag==5 && bl==1) {
    secuboot_v7r65(part[bl].adr + 0x1000);
    break;
  }

  if (!close_part(pktcount)) {
      QMessageBox::critical(0,"Error","The modem rejected the component end command");
      goto leave;
    }
}

totalbar->setValue(100);
partbar->setValue(100);
QCoreApplication::processEvents();
      
QMessageBox::information(0,"OK","Loading finished");

leave:
close_port();
delete ind;

}

  