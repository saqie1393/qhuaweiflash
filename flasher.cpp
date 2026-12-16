#include <QtWidgets>

#include <stdio.h>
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
#include "ptable.h"
#include "signver.h"

void flasher();

// pointer to the partition table class
extern ptable_list* ptable;
int32_t signsize;
// pointer to the opened serial port
extern int siofd; // fd for working with the serial port

// size of the data block sent to the modem.
// Match balongflash (forth32), which uses 4096: a larger block halves the
// number of round-trips and roughly doubles flashing speed.
#define fblock 4096
// #define fblock 2048

//****************************************************
//* Determine the flasher version
//*
//*   0 - no response to the command
//*   1 - version 2.0
//*  -1 - version is not 2.0 
//****************************************************
int dloadversion() {

int res;  
int i;  
QString str;
uint8_t replybuf[1024];

res=atcmd("^DLOADVER?",replybuf);
if (res == 0) return 0; // no response - already in HDLC
if (strncmp((char*)replybuf+2,"2.0",3) == 0) return 1;
for (i=2;i<res;i++) {
  if (replybuf[i] == 0x0d) replybuf[i]=0;
}  
str.sprintf("Invalid firmware monitor version - %s",replybuf+2);
QMessageBox::critical(0,"Error",str);
return -1;
}


//***************************************************
// Send the partition start command
// 
//  code - 32-bit partition code
//  size - full size of the partition being written
// 
//*  result:
//  false - error
//  true - command accepted by the modem
//***************************************************
bool dload_start(uint32_t code,uint32_t size) {

uint32_t iolen;  
uint8_t replybuf[4096];
  
static struct __attribute__ ((__packed__)) {
  uint8_t cmd=0x41;
  uint32_t code;
  uint32_t size;
  uint8_t pool[3]={0,0,0};
} cmd_dload_init;

cmd_dload_init.code=htonl(code);
cmd_dload_init.size=htonl(size);
iolen=send_cmd((uint8_t*)&cmd_dload_init,sizeof(cmd_dload_init),replybuf);
if ((iolen == 0) || (replybuf[1] != 2)) return false;
else return true;
}  

//***************************************************
// Send a partition block
// 
//  blk - # of the block
//  pimage - start address of the partition image in memory
// 
//*  result:
//  false - error
//  true - command accepted by the modem
//***************************************************
bool dload_block(uint32_t part, uint32_t blk, uint8_t* pimage) {

uint32_t res,blksize,iolen;
uint8_t replybuf[4096];

static struct __attribute__ ((__packed__)) {
  uint8_t cmd=0x42;
  uint32_t blk;
  uint16_t bsize;
  uint8_t data[fblock];
} cmd_dload_block;  
  
blksize=fblock; // initial value of the block size
res=ptable->psize(part)-blk*fblock;  // size of the remaining chunk until the end of the file
if (res<fblock) blksize=res;  // adjust the size of the last block

// block number
cmd_dload_block.blk=htonl(blk+1);
// block size
cmd_dload_block.bsize=htons(blksize);
// a chunk of data from the partition image
memcpy(cmd_dload_block.data,pimage+blk*fblock,blksize);
// send the block to the modem
iolen=send_cmd((uint8_t*)&cmd_dload_block,sizeof(cmd_dload_block)-fblock+blksize,replybuf); // send the command

if ((iolen == 0) || (replybuf[1] != 2)) {
  printf("\n sent block:\n");
  dump(&cmd_dload_block,sizeof(cmd_dload_block),0);
  printf("\n\n reply\n");
  dump(replybuf,iolen,0);
  fflush(stdout);
  return false;
}  
else return true;
}

  
//***************************************************
// Finishing partition writing
// 
//  code - partition code
//  size - partition size
// 
//*  result:
//  false - error
//  true - command accepted by the modem
//***************************************************
bool dload_end(uint32_t code, uint32_t size) {

uint32_t iolen;
uint8_t replybuf[4096];

static struct __attribute__ ((__packed__)) {
  uint8_t cmd=0x43;
  uint32_t size;
  uint8_t garbage[3];
  uint32_t code;
  uint8_t garbage1[11];
} cmd_dload_end;

cmd_dload_end.code=htonl(code);
cmd_dload_end.size=htonl(size);
iolen=send_cmd((uint8_t*)&cmd_dload_end,sizeof(cmd_dload_end),replybuf);
if ((iolen == 0) || (replybuf[1] != 2)) {
//   printf("\n sent block:\n");
//   dump(&cmd_dload_end,sizeof(cmd_dload_end),0);
//   printf("\n\n reply\n");
//   dump(replybuf,iolen,0);
//   fflush(stdout);
  return false;
}  
else return true;
}  


//******************************************************************************* 
//* Start the flashing process
//******************************************************************************* 
void flasher() {

int32_t res,part;
uint32_t iolen,blk,maxblock;
uint8_t replybuf[4096];
QString txt;
unsigned char cmdver=0x0c;
uint8_t signflag=0,rebootflag=0;


// Modem response variants to HDLC commands
unsigned char OKrsp[]={0x0d, 0x0a, 0x4f, 0x4b, 0x0d, 0x0a};
  
QDialog* Flasher=new QDialog;
Flasher->setWindowTitle("Modem flashing");
QVBoxLayout* vl=new QVBoxLayout(Flasher);  

QFont font;
font.setPointSize(17);
font.setBold(true);
font.setWeight(75);

QLabel* lbl1=new QLabel("Modem flashing");
lbl1->setFont(font);
lbl1->setScaledContents(true);
lbl1->setStyleSheet("QLabel { color : blue; }");


vl->addWidget(lbl1,4,Qt::AlignHCenter);

QCheckBox* dsign = new QCheckBox("Use digital signature",Flasher);
vl->addWidget(dsign);

// check for a signature and disable the control buttons if there is none

if (signlen == -1) {
//   printf("\n no sign! \n");
  dsign->setChecked(0);
  dsign->setEnabled(0);
}
else {
  dsign->setChecked(1);
  dsign->setEnabled(1);  
}


QCheckBox* creboot = new QCheckBox("Reboot after flashing is finished",Flasher);
creboot->setChecked(true);
vl->addWidget(creboot);

QDialogButtonBox* buttonBox = new QDialogButtonBox(Flasher);
buttonBox->setOrientation(Qt::Horizontal);
buttonBox->setStandardButtons(QDialogButtonBox::Cancel);
buttonBox->addButton("Start",QDialogButtonBox::AcceptRole);
vl->addWidget(buttonBox,10,Qt::AlignHCenter);

QObject::connect(buttonBox, SIGNAL(accepted()), Flasher, SLOT(accept()));
QObject::connect(buttonBox, SIGNAL(rejected()), Flasher, SLOT(reject()));

// Start the dialog
res=Flasher->exec();

// Retrieve the dialog parameters
signflag=dsign->isChecked();
rebootflag=creboot->isChecked();

// Remove the current dialog
delete Flasher;
if (res != QDialog::Accepted) return;

Flasher=new QDialog; 

QFormLayout* glm=new QFormLayout(Flasher);

QLabel* pversion = new QLabel(Flasher);
glm->addRow("Protocol version:",pversion);

QLabel* cpart = new QLabel(Flasher);
glm->addRow("Current partition:",cpart);

QProgressBar* partbar = new QProgressBar(Flasher);
partbar->setValue(0);
glm->addRow("Partition:",partbar);

QProgressBar* totalbar = new QProgressBar(Flasher);
totalbar->setValue(0);
glm->addRow("Total:",totalbar);

Flasher->show();
  
// SIO configuration
if (!open_port())  {
  QMessageBox::critical(0,"Error","The serial port cannot be opened");
  goto leave;
}  
  
sio_flush();  // clearing the output buffer

res=dloadversion();
if (res == -1) {
  QMessageBox::critical(0,"Error","Unsupported firmware protocol version");
  goto leave;
}

if (res == 0) {
  QMessageBox::critical(0,"Error","The port is not in flashing mode");
  goto leave;
}  

// digital signature
if (signflag) { 
  res=send_signver();
  if (!res) {
    QMessageBox::critical(0,"Error","Digital signature verification error");
    goto leave;
  }  
}  

// Enter HDLC mode
COMPAT_USLEEP(100000);
res=atcmd("^DATAMODE",replybuf);
if (res != 6) {
  QMessageBox::critical(0,"Error entering HDLC","Invalid response to the ^datamode command");
  goto leave;
}  
if (memcmp(replybuf,OKrsp,6) != 0) {
  QMessageBox::critical(0,"Error entering HDLC","The ^datamode command was rejected by the modem");
  goto leave;
}  

iolen=send_cmd(&cmdver,1,(unsigned char*)replybuf);
if (iolen == 0) {
  QMessageBox::critical(0,"HDLC protocol error","Unable to get the firmware protocol version");
  goto leave;
}  
// discard the leading 7E if it is present in the response
if (replybuf[0] == 0x7e) memcpy(replybuf,replybuf+1,iolen-1);

if (replybuf[0] != 0x0d) {
  QMessageBox::critical(0,"HDLC protocol error","The modem rejected the protocol version request command");
  goto leave;
}  

// display the protocol version in the form
res=replybuf[1];
replybuf[res+2]=0;
txt.sprintf("%s",replybuf+2);
pversion->setText(txt);
QCoreApplication::processEvents();

// Main partition-writing loop
for(part=0;part<ptable->index();part++) {
 // progress bar over partitions 
 totalbar->setValue(part*100/ptable->index());
 // display the partition name in the form
 txt.sprintf("%s",ptable->name(part));
 cpart->setText(txt);

 // partition start command
 if (!dload_start(ptable->code(part),ptable->psize(part))) {
  txt.sprintf("Partition %s was rejected",ptable->name(part)); 
  QMessageBox::critical(0,"Error",txt);
  goto leave;
}  
    
maxblock=(ptable->psize(part)+(fblock-1))/fblock; // number of blocks in the partition
// Block-by-block loop transmitting the partition image
for(blk=0;blk<maxblock;blk++) {
 // Block progress bar
 partbar->setValue(blk*100/maxblock);
 QCoreApplication::processEvents();

 // Send the next block
  if (!dload_block(part,blk,ptable->iptr(part))) {
   txt.sprintf("Block %i of partition %s was rejected",blk,ptable->name(part)); 
   QMessageBox::critical(0,"error",txt);
   goto leave;
 }  
}    

// close the partition
 if (!dload_end(ptable->code(part),ptable->psize(part))) {
//   txt.sprintf("Error closing partition %s",ptable->name(part)); 
//   QMessageBox::critical(0,"error",txt);
//   leave();
//   return 0;
 }  
} // end of the loop over partitions

// Bring the modem out of HDLC or, if needed, reboot the modem.
if (rebootflag)   modem_reboot();
else end_hdlc();

totalbar->setValue(100);
partbar->setValue(100);
QCoreApplication::processEvents();
QMessageBox::information(0,"OK","Writing completed without errors");

// Finish the process
leave:

close_port();

delete Flasher;
 
}
