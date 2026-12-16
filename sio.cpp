//  Low-level routines for working with the serial port and HDLC

#include <QtWidgets>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <stdint.h>
#include "compat.h"
#include "sio.h"
#ifndef _WIN32
#include <fcntl.h>
#include <strings.h>
#include <termios.h>
#include <unistd.h>
#include <dirent.h>
#endif

unsigned int nand_cmd=0x1b400000;
unsigned int spp=0;
unsigned int pagesize=0;
unsigned int sectorsize=512;
unsigned int maxblock=0;     // Total number of flash blocks
char flash_mfr[30]={0};
char flash_descr[30]={0};
unsigned int oobsize=0;

#ifndef _WIN32
struct termios sioparm;
#else
static HANDLE hCom = INVALID_HANDLE_VALUE;
#endif
int siofd=0; // serial port state flag (0 = closed, non-zero = open)

// reference to the port selector
extern QComboBox* pselector;

//*************************************************
//* Low-level serial I/O - POSIX fd or Win32 COM handle
//*************************************************
int sio_write(const void* buf, int len) {
#ifdef _WIN32
  DWORD n=0;
  if (!WriteFile(hCom, buf, (DWORD)len, &n, NULL)) return 0;
  return (int)n;
#else
  return write(siofd, buf, len);
#endif
}

#ifdef _WIN32
// first-byte wait for the Win32 read poll (ms). The COM port is kept in
// non-blocking mode (see open_port), so we poll here instead of letting
// ReadFile block - a blocking per-byte timeout made every 1-byte reply
// cost its full interval and crippled the usbloader upload speed.
static DWORD sio_read_timeout_ms=3000;
#endif

int sio_read(void* buf, int len) {
#ifdef _WIN32
  // POSIX read() semantics: return as soon as at least one byte is
  // available (up to len), or 0 after sio_read_timeout_ms with nothing.
  // Busy-poll first: Windows Sleep(1) actually idles ~15 ms (default
  // timer granularity), which, multiplied by the thousands of one-byte
  // replies in an upload, dominated the transfer time. The modem reply
  // normally arrives within a couple of ms, so we spin for the first
  // 20 ms and only yield the CPU once a reply is clearly late.
  DWORD t0=GetTickCount();
  for (;;) {
    DWORD n=0;
    ReadFile(hCom, buf, (DWORD)len, &n, NULL);  // non-blocking
    if (n>0) return (int)n;
    DWORD el=GetTickCount()-t0;
    if (el >= sio_read_timeout_ms) return 0;
    if (el > 20) Sleep(1);
  }
#else
  return read(siofd, buf, len);
#endif
}

// flush the input and output queues of the serial port
void sio_flush() {
#ifdef _WIN32
  PurgeComm(hCom, PURGE_RXCLEAR|PURGE_TXCLEAR);
#else
  tcflush(siofd,TCIOFLUSH);
#endif
}

// block until the output queue has been fully transmitted
void sio_drain() {
#ifdef _WIN32
  FlushFileBuffers(hCom);
#else
  tcdrain(siofd);
#endif
}

//***********************
//* Dump a memory area *
//***********************

void dump(void* xbuf,int len,long base) {
int i,j;
unsigned char ch;
unsigned char* buffer=(unsigned char*)xbuf;


for (i=0;i<len;i+=16) {
  printf("%08lx: ",(unsigned long)(base+i));
  for (j=0;j<16;j++){
   if ((i+j) < len) printf("%02x ",buffer[i+j]&0xff);
   else printf("   ");
  }
  printf(" *");
  for (j=0;j<16;j++) {
   if ((i+j) < len) {
    ch=buffer[i+j];
    if ((ch < 0x20)|(ch > 0x80)) ch='.';
    putchar(ch);
   }
   else putchar(' ');
  }
  printf("*\n");
}
}


//*************************************************
//*  CRC-16 calculation 
//*************************************************
unsigned short crc16(uint8_t* buf, int len) {

unsigned short crctab[] = {
    0x0000, 0x1189, 0x2312, 0x329b, 0x4624, 0x57ad, 0x6536, 0x74bf,   // 0
    0x8c48, 0x9dc1, 0xaf5a, 0xbed3, 0xca6c, 0xdbe5, 0xe97e, 0xf8f7,   // 8
    0x1081, 0x0108, 0x3393, 0x221a, 0x56a5, 0x472c, 0x75b7, 0x643e,   //16
    0x9cc9, 0x8d40, 0xbfdb, 0xae52, 0xdaed, 0xcb64, 0xf9ff, 0xe876,   //24
    0x2102, 0x308b, 0x0210, 0x1399, 0x6726, 0x76af, 0x4434, 0x55bd,   //32
    0xad4a, 0xbcc3, 0x8e58, 0x9fd1, 0xeb6e, 0xfae7, 0xc87c, 0xd9f5,   //40
    0x3183, 0x200a, 0x1291, 0x0318, 0x77a7, 0x662e, 0x54b5, 0x453c,   //48
    0xbdcb, 0xac42, 0x9ed9, 0x8f50, 0xfbef, 0xea66, 0xd8fd, 0xc974,   //56
    0x4204, 0x538d, 0x6116, 0x709f, 0x0420, 0x15a9, 0x2732, 0x36bb,   //64
    0xce4c, 0xdfc5, 0xed5e, 0xfcd7, 0x8868, 0x99e1, 0xab7a, 0xbaf3,
    0x5285, 0x430c, 0x7197, 0x601e, 0x14a1, 0x0528, 0x37b3, 0x263a,
    0xdecd, 0xcf44, 0xfddf, 0xec56, 0x98e9, 0x8960, 0xbbfb, 0xaa72,
    0x6306, 0x728f, 0x4014, 0x519d, 0x2522, 0x34ab, 0x0630, 0x17b9,
    0xef4e, 0xfec7, 0xcc5c, 0xddd5, 0xa96a, 0xb8e3, 0x8a78, 0x9bf1,
    0x7387, 0x620e, 0x5095, 0x411c, 0x35a3, 0x242a, 0x16b1, 0x0738,
    0xffcf, 0xee46, 0xdcdd, 0xcd54, 0xb9eb, 0xa862, 0x9af9, 0x8b70,
    0x8408, 0x9581, 0xa71a, 0xb693, 0xc22c, 0xd3a5, 0xe13e, 0xf0b7,
    0x0840, 0x19c9, 0x2b52, 0x3adb, 0x4e64, 0x5fed, 0x6d76, 0x7cff,
    0x9489, 0x8500, 0xb79b, 0xa612, 0xd2ad, 0xc324, 0xf1bf, 0xe036,
    0x18c1, 0x0948, 0x3bd3, 0x2a5a, 0x5ee5, 0x4f6c, 0x7df7, 0x6c7e,
    0xa50a, 0xb483, 0x8618, 0x9791, 0xe32e, 0xf2a7, 0xc03c, 0xd1b5,
    0x2942, 0x38cb, 0x0a50, 0x1bd9, 0x6f66, 0x7eef, 0x4c74, 0x5dfd,
    0xb58b, 0xa402, 0x9699, 0x8710, 0xf3af, 0xe226, 0xd0bd, 0xc134,
    0x39c3, 0x284a, 0x1ad1, 0x0b58, 0x7fe7, 0x6e6e, 0x5cf5, 0x4d7c,
    0xc60c, 0xd785, 0xe51e, 0xf497, 0x8028, 0x91a1, 0xa33a, 0xb2b3,
    0x4a44, 0x5bcd, 0x6956, 0x78df, 0x0c60, 0x1de9, 0x2f72, 0x3efb,
    0xd68d, 0xc704, 0xf59f, 0xe416, 0x90a9, 0x8120, 0xb3bb, 0xa232,
    0x5ac5, 0x4b4c, 0x79d7, 0x685e, 0x1ce1, 0x0d68, 0x3ff3, 0x2e7a,
    0xe70e, 0xf687, 0xc41c, 0xd595, 0xa12a, 0xb0a3, 0x8238, 0x93b1,
    0x6b46, 0x7acf, 0x4854, 0x59dd, 0x2d62, 0x3ceb, 0x0e70, 0x1ff9,
    0xf78f, 0xe606, 0xd49d, 0xc514, 0xb1ab, 0xa022, 0x92b9, 0x8330,
    0x7bc7, 0x6a4e, 0x58d5, 0x495c, 0x3de3, 0x2c6a, 0x1ef1, 0x0f78
};
int i;
unsigned short crc=0xffff;  

for(i=0;i<len;i++)  crc=crctab[(buf[i]^crc)&0xff]^((crc>>8)&0xff);  
return (~crc)&0xffff;
}


//*************************************************
//*    send the buffer to the modem
//*************************************************
unsigned int send_unframed_buf(uint8_t* outcmdbuf, unsigned int outlen) {


#ifdef _WIN32
PurgeComm(hCom, PURGE_RXCLEAR|PURGE_TXCLEAR);  // flush the unread input buffer
#else
tcflush(siofd,TCIOFLUSH);  // flush the unread input buffer
#endif
if (sio_write("\x7e",1)  == 0) { printf("\n Command prefix write error");return 0; } // send the prefix

if (sio_write(outcmdbuf,outlen) == 0) {   printf("\n Command write error");return 0;  }
#ifdef _WIN32
FlushFileBuffers(hCom);  // wait for the block output to finish
#else
tcdrain(siofd);  // wait for the block output to finish
#endif
return 1;
}

//******************************************************************************************
//* Receive the response buffer from the modem
//*
//*  masslen - number of bytes received as a single block without checking for the 7F end marker
//******************************************************************************************

unsigned int receive_reply(uint8_t* iobuf, int masslen) {
  
int i,iolen,escflag,incount;
unsigned char c;
int res;
unsigned char replybuf[14000];

incount=0;
if (sio_read(&c,1) != 1) {
//  printf("\n No response from the modem");
  return 0; // the modem did not respond or responded incorrectly
}
//if (c != 0x7e) {
//  printf("\n First byte of the response is not 7e: %02x",c);
//  return 0; // the modem did not respond or responded incorrectly
//}
replybuf[incount++]=c;

// read a data array as a single block when handling command 03
if (masslen != 0) {
 // sio_read may return fewer bytes than requested (it returns as soon as
 // data is available), so loop until the whole block has been collected.
 res=0;
 while (res < masslen-1) {
   int r=sio_read(replybuf+1+res, masslen-1-res);
   if (r <= 0) break;   // timed out - nothing more coming
   res+=r;
 }
 if (res != (masslen-1)) {
   printf("\nResponse from the modem is too short: %i bytes, expected %i bytes\n",res+1,masslen);
   dump(replybuf,res+1,0);
   return 0;
 }
 incount+=masslen-1; // we already have masslen bytes in the buffer
// printf("\n ------ it mass --------");
// dump(replybuf,incount,0);
}

// receive the remaining tail of the buffer
while (sio_read(&c,1) == 1)  {
 replybuf[incount++]=c;
// printf("\n-- %02x",c);
 if (c == 0x7e) break;
}

// Transform the received buffer to remove ESC characters
escflag=0;
iolen=0;
for (i=0;i<incount;i++) { 
  c=replybuf[i];
  if ((c == 0x7e)&&(iolen != 0)) {
    iobuf[iolen++]=0x7e;
    break;
  }  
  if (c == 0x7d) {
    escflag=1;
    continue;
  }
  if (escflag == 1) { 
    c|=0x20;
    escflag=0;
  }  
  iobuf[iolen++]=c;
}  
return iolen;

}

//***********************************************************
//* Transform the command buffer with Escape substitution
//***********************************************************
unsigned int convert_cmdbuf(uint8_t* incmdbuf, int blen, uint8_t* outcmdbuf) {

int i,iolen,bcnt;
unsigned char cmdbuf[14096];

bcnt=blen;
memcpy(cmdbuf,incmdbuf,blen);
// Write the CRC at the end of the buffer
*((unsigned short*)(cmdbuf+bcnt))=crc16(cmdbuf,bcnt);
bcnt+=2;

// Transform the data escaping ESC sequences
iolen=0;
outcmdbuf[iolen++]=cmdbuf[0];  // copy the first byte without modification
for(i=1;i<bcnt;i++) {
   switch (cmdbuf[i]) {
     case 0x7e:
       outcmdbuf[iolen++]=0x7d;
       outcmdbuf[iolen++]=0x5e;
       break;
      
     case 0x7d:
       outcmdbuf[iolen++]=0x7d;
       outcmdbuf[iolen++]=0x5d;
       break;
      
     default:
       outcmdbuf[iolen++]=cmdbuf[i];
   }
 }
outcmdbuf[iolen++]=0x7e; // terminating byte
outcmdbuf[iolen]=0;
return iolen;
}



//***************************************************
//*  Send a command to the port and get the result  *
//***************************************************
int send_cmd(unsigned char* incmdbuf, int blen, unsigned char* iobuf) {
  
unsigned char outcmdbuf[14096];
unsigned int  iolen;

iolen=convert_cmdbuf(incmdbuf,blen,outcmdbuf);  
if (!send_unframed_buf(outcmdbuf,iolen)) return 0; // command transmission error
return receive_reply(iobuf,0);
}

//*************************************************
//  getting the name of the current tty port
//**************************************************
char* serial_port_name() {

static char portname[200];

// The item data holds the bare "COMxx" / device name when the selector
// shows a friendly description; fall back to the visible text otherwise.
QString sel = pselector->currentData().isValid()
              ? pselector->currentData().toString()
              : pselector->currentText();

#ifdef _WIN32
strcpy(portname,"\\\\.\\");  // \\.\COMx form (required for COM10 and above)
strcat(portname,sel.toLocal8Bit());
#else
strcpy(portname,"/dev/");
strcat(portname,sel.toLocal8Bit());
#endif
return portname;

}

//***************************************************
// Open and configure the serial port
//***************************************************
int open_port() {

printf("\n open: %s",serial_port_name()); fflush(stdout);
#ifdef _WIN32
hCom = CreateFileA(serial_port_name(), GENERIC_READ|GENERIC_WRITE,
                   0, NULL, OPEN_EXISTING, 0, NULL);
if (hCom == INVALID_HANDLE_VALUE) { siofd=0; return 0; }

DCB dcb;
memset(&dcb,0,sizeof(dcb));
dcb.DCBlength=sizeof(dcb);
GetCommState(hCom,&dcb);
dcb.BaudRate=CBR_115200;      // 115200 8N1, no flow control
dcb.ByteSize=8;
dcb.Parity=NOPARITY;
dcb.StopBits=ONESTOPBIT;
dcb.fBinary=TRUE;
dcb.fParity=FALSE;
dcb.fOutxCtsFlow=FALSE;
dcb.fOutxDsrFlow=FALSE;
dcb.fDtrControl=DTR_CONTROL_DISABLE;
dcb.fRtsControl=RTS_CONTROL_DISABLE;
dcb.fInX=FALSE;
dcb.fOutX=FALSE;
SetCommState(hCom,&dcb);

// Non-blocking reads: ReadFile returns immediately with whatever bytes
// are already buffered. sio_read() polls on top of this. This matches
// balong-usbdload and keeps the usbloader upload fast.
COMMTIMEOUTS to;
memset(&to,0,sizeof(to));
to.ReadIntervalTimeout=MAXDWORD;
to.ReadTotalTimeoutConstant=0;
to.ReadTotalTimeoutMultiplier=0;
to.WriteTotalTimeoutConstant=0;
to.WriteTotalTimeoutMultiplier=0;
SetCommTimeouts(hCom,&to);
sio_read_timeout_ms=3000;
siofd=1;
return 1;
#else
siofd = open(serial_port_name(), O_RDWR | O_NOCTTY |O_SYNC);
if (siofd == -1) { siofd=0; return 0; }

bzero(&sioparm, sizeof(sioparm)); // prepare the termios attributes block
sioparm.c_cflag = B115200 | CS8 | CLOCAL | CREAD ;
sioparm.c_iflag = 0;  // INPCK;
sioparm.c_oflag = 0;
sioparm.c_lflag = 0;
sioparm.c_cc[VTIME]=30; // timeout
sioparm.c_cc[VMIN]=0;
tcsetattr(siofd, TCSANOW, &sioparm);
return 1;
#endif
}

//***************************************************
//* Close the serial port
//***************************************************
void close_port() {
  
#ifdef _WIN32
if (hCom != INVALID_HANDLE_VALUE) CloseHandle(hCom);
hCom = INVALID_HANDLE_VALUE;
#else
if (siofd != 0) close(siofd);
#endif
siofd=0;
}

//*************************************
// Port timeout configuration
//*************************************

void port_timeout(int timeout) {

#ifdef _WIN32
// Keep the port non-blocking; only adjust the first-byte wait used by
// sio_read's poll loop. termios VTIME is in 0.1 s units, so timeout*100 ms.
sio_read_timeout_ms=(DWORD)timeout*100;
COMMTIMEOUTS to;
memset(&to,0,sizeof(to));
to.ReadIntervalTimeout=MAXDWORD;
to.ReadTotalTimeoutConstant=0;
to.ReadTotalTimeoutMultiplier=0;
to.WriteTotalTimeoutConstant=0;
to.WriteTotalTimeoutMultiplier=0;
if (hCom != INVALID_HANDLE_VALUE) SetCommTimeouts(hCom,&to);
#else
bzero(&sioparm, sizeof(sioparm)); // prepare the termios attributes block
sioparm.c_cflag = B115200 | CS8 | CLOCAL | CREAD ;
sioparm.c_iflag = 0;  // INPCK;
sioparm.c_oflag = 0;
sioparm.c_lflag = 0;
sioparm.c_cc[VTIME]=timeout; // timeout
sioparm.c_cc[VMIN]=0;
tcsetattr(siofd, TCSANOW, &sioparm);
#endif
}

//****************************************************
//*  Send an AT command to the modem
//*  
//* cmd - buffer with the command
//* rbuf - buffer to store the response
//*
//* Returns the response length
//****************************************************
int atcmd(char* cmd, uint8_t* rbuf) {

int res;
char cbuf[128];

strcpy(cbuf,"AT");
strcat(cbuf,cmd);
strcat(cbuf,"\r");

port_timeout(100);
// Clear the receive and transmit buffers
#ifdef _WIN32
PurgeComm(hCom, PURGE_RXCLEAR|PURGE_TXCLEAR);
#else
tcflush(siofd,TCIOFLUSH);
#endif

// sending the command
sio_write(cbuf,strlen(cbuf));
COMPAT_USLEEP(100000);

// reading the result
res=sio_read(rbuf,200);
return res;
}
  

//*************************************************
//* Reboot the modem
//*************************************************
void modem_reboot() {

uint8_t replybuf[1024];
uint8_t cmd=0x0a;

send_cmd(&cmd,1,replybuf); // HDLC reboot command 
atcmd("^RESET",replybuf);    // AT reboot command
}

//*************************************************
//* Exit HDLC mode
//*************************************************
void end_hdlc() {

uint8_t replybuf[1024];
uint8_t cmd=0x01;
  
send_cmd(&cmd,1,replybuf); // HDLC reboot command 
}	  
