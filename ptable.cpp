//Partition table routines

#include <QtWidgets>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <zlib.h>
#include "ptable.h"
#include "squashfs_fs.h"
#include "sio.h"
#include "signver.h"

int dload_id=-1;
void fdirlist(int np);

void set_modified();

//******************************************************
//*  find the symbolic partition name by its code
//******************************************************

void  find_pname(unsigned int id,unsigned char* pname, enum parttypes* ptype) {

unsigned int j;
struct  pcl{
  char name[20];
  uint32_t code;
  enum parttypes type;
} pcodes[]={ 
//  --- name ---      Part ID     type    
  {"M3Boot",          0x20000    ,part_bin}, 
  {"Ptable"          ,0x10000    ,part_ptable}, 
  {"M3Boot_R11"      ,0x200000   ,part_bin}, 
  {"Ptable_ext_A"    ,0x480000   ,part_ptable},
  {"Ptable_ext_B"    ,0x490000   ,part_ptable},
  {"Fastboot"        ,0x110000   ,part_bin},
  {"Logo"            ,0x130000   ,part_bin},
  {"Kernel"          ,0x30000    ,part_bin},
  {"Kernel_R11"      ,0x90000    ,part_bin},
  {"DTS_R11"         ,0x270000   ,part_bin},
  {"VxWorks"         ,0x40000    ,part_bin},
  {"VxWorks_R11"     ,0x220000   ,part_bin},
  {"M3Image"         ,0x50000    ,part_bin},
  {"M3Image_R11"     ,0x230000   ,part_bin},
  {"DSP"             ,0x60000    ,part_bin},
  {"DSP_R11"         ,0x240000   ,part_bin},
  {"Nvdload"         ,0x70000    ,part_nvram},
  {"Nvdload_R11"     ,0x250000   ,part_nvram},
  {"Nvimg"           ,0x80000    ,part_nvram},
  {"System"          ,0x590000   ,part_cpio},
  {"System"          ,0x100000   ,part_cpio},
  {"APP"             ,0x570000   ,part_cpio}, 
  {"APP"             ,0x5a0000   ,part_cpio}, 
  {"APP_EXT_A"       ,0x450000   ,part_cpio}, 
  {"APP_EXT_B"       ,0x460000   ,part_cpio},
  {"CDROMISO"        ,0xb0000    ,part_iso},
  {"Oeminfo"         ,0xa0000    ,part_oem},
  {"Oeminfo"         ,0x550000   ,part_oem},
  {"Oeminfo"         ,0x510000   ,part_oem},
  {"Oeminfo"         ,0x1a0000   ,part_oem},
  {"WEBUI"           ,0x560000   ,part_cpio},
  {"WEBUI"           ,0x5b0000   ,part_cpio},
  {"Wimaxcfg"        ,0x170000   ,part_bin},
  {"Wimaxcrf"        ,0x180000   ,part_bin},
  {"Userdata"        ,0x190000   ,part_cpio},
  {"Online"          ,0x1b0000   ,part_cpio},
  {"Online"          ,0x5d0000   ,part_cpio},
  {"Online"          ,0x5e0000   ,part_cpio},
  {"Ptable_R1"       ,0x100      ,part_ptable},
  {"Bootloader_R1"   ,0x101      ,part_bin},
  {"Bootrom_R1"      ,0x102      ,part_bin},
  {"VxWorks_R1"      ,0x550103   ,part_bin},
  {"Fastboot_R1"     ,0x104      ,part_bin},
  {"Kernel_R1"       ,0x105      ,part_bin},
  {"System_R1"       ,0x107      ,part_bin},
  {"Nvimage_R1"      ,0x66       ,part_nvram},
  {"WEBUI_R1"        ,0x113      ,part_bin},
  {"APP_R1"          ,0x109      ,part_bin},
  {"HIFI_R11"        ,0x280000   ,part_bin},
  {"Firmwares"       ,0x1e0000   ,part_bin},
  {"Teeos"	     ,0x290000   ,part_bin},
  {"Fastbootbk"      ,0x2a0000   ,part_bin},    // B818: fastboot backup / safeloader image (carries the PART table)
  {"UCE"             ,0x2b0000   ,part_bin},    // B818: uce partition (UCE_BOOT)
  {"NvDefault"       ,0x2c0000   ,part_nvram},  // B818: nvdefault (factory read-only NV: nv_rdonly.bin only)
  {0,0}
};

for(j=0;pcodes[j].code != 0;j++) {
  if(pcodes[j].code == id) {
    break;
  }  
}
if (pcodes[j].code != 0) { 
    strcpy((char*)pname,pcodes[j].name); // name found - copy it into the structure
    *ptype=pcodes[j].type;
}    
else {
    sprintf((char*)pname,"U%08x",id); // name not found - substitute a pseudo-name Uxxxxxxxx in big-endian format
    *ptype=part_bin;
}    
}



//****************************************************
//* Get the firmware type description by code
//****************************************************
char* fw_description(uint8_t code) {
  
// signature type table
char* fwtypes[]={
"00-UNKNOWN",        // 0
"01-ONLY_FW",        // 1
"02-ONLY_ISO",       // 2
"03-FW_ISO",         // 3
"04-ONLY_WEBUI",     // 4
"05-FW_WEBUI",       // 5
"06-ISO_WEBUI",      // 6
"07-FW_ISO_WEBUI"    // 7
};  

return fwtypes[code&0x7];  
}

//*******************************************************************
//* Extract a partition from a file and add it to the partition table
//*
//  in - input firmware file
//  The file position corresponds to the start of the partition header
//*******************************************************************
void ptable_list::extract(FILE* in)  {

uint16_t hcrc,crc;
QString str;
uint16_t* crcblock;
uint32_t crcblocksize;
uint8_t* zbuf;
long unsigned int zlen;
int res;

// read the header into the structure
fread(&table[npart].hd,1,sizeof(pheader),in); // header

//  Look up the symbolic partition name in the table 
find_pname(code(npart),table[npart].pname,&table[npart].ptype);

// load the checksum block
table[npart].csumblock=0;  // while the block has not been created
crcblock=(uint16_t*)malloc(crcsize(npart)); // allocate temporary memory for the block being loaded
crcblocksize=crcsize(npart);
fread(crcblock,1,crcblocksize,in);

// load the partition image
table[npart].pimage=(uint8_t*)malloc(psize(npart));
fread(table[npart].pimage,1,psize(npart),in);

// verify the header CRC
hcrc=table[npart].hd.crc;
table[npart].hd.crc=0;  // the old CRC is not taken into account in the calculation
crc=crc16((uint8_t*)&table[npart].hd,sizeof(pheader));
if (crc != hcrc) {
    str.sprintf("Partition %s (%02x) - header checksum error",table[npart].pname,code(npart)>>16);
    QMessageBox::warning(0,"CRC error",str);
}  
table[npart].hd.crc=crc;  // restore the CRC

// compute and verify the partition CRC
calc_crc16(npart);
if (crcblocksize != crcsize(npart)) {
    str.sprintf("Partition %s (%02x) - invalid checksum block size",table[npart].pname,code(npart)>>16);
    QMessageBox::warning(0,"CRC error",str);
}  
  
else if (memcmp(crcblock,table[npart].csumblock,crcblocksize) != 0) {
    str.sprintf("Partition %s (%02x) - invalid block checksum",table[npart].pname,code(npart)>>16);
    QMessageBox::warning(0,"CRC error",str);
}  
  
free(crcblock);

// Detect zlib compression

table[npart].zflag=0; 

if ((*(uint16_t*)table[npart].pimage) == 0xda78) {
  table[npart].zflag=table[npart].hd.psize;  // save the compressed size
  // Unpack the partition image with a streaming inflate into a growing
  // buffer. A fixed buffer used to overflow on big combined firmwares
  // (e.g. a ~55 MB "Firmwares" partition), which aborted the whole load.
  z_stream zs;
  memset(&zs,0,sizeof(zs));
  if (inflateInit(&zs) != Z_OK) {
    printf("\n! Error unpacking partition %s (%02x)\n",table[npart].pname,table[npart].hd.code>>16);
    exit(0);
  }
  zs.next_in=(Bytef*)table[npart].pimage;
  zs.avail_in=table[npart].hd.psize;
  size_t cap=(size_t)table[npart].hd.psize*2 + (1<<20); // initial estimate
  uint8_t* obuf=(uint8_t*)malloc(cap);
  size_t total=0;
  int zr;
  do {
    if (total==cap) { cap*=2; obuf=(uint8_t*)realloc(obuf,cap); }
    zs.next_out=obuf+total;
    zs.avail_out=cap-total;
    zr=inflate(&zs,Z_NO_FLUSH);
    total=cap-zs.avail_out;
  } while (zr==Z_OK);
  inflateEnd(&zs);
  if (zr != Z_STREAM_END) {
    printf("\n! Error unpacking partition %s (%02x)\n",table[npart].pname,table[npart].hd.code>>16);
    free(obuf);
    exit(0);
  }
  // create a new partition image buffer and copy the unpacked data into it
  free(table[npart].pimage);
  table[npart].pimage=(uint8_t*)malloc(total);
  memcpy(table[npart].pimage,obuf,total);
  table[npart].hd.psize=total;
  free(obuf);
  // recompute the checksums
  calc_crc16(npart);
//   table[npart].hd.crc=crc16((uint8_t*)&table[npart].hd,sizeof(struct pheader));
}

// Content-based naming for partition codes missing from the static table.
// find_pname() set a generic "U<code>" name for unknown codes; now that the
// image is loaded (and decompressed) we can give it a meaningful name derived
// from the actual partition content instead.
{
  char gen[20];
  sprintf(gen,"U%08x",code(npart));
  bool unknown = (strcmp((char*)table[npart].pname,gen) == 0);
  uint8_t* img=table[npart].pimage;
  uint32_t ilen=table[npart].hd.psize;
  if (ilen>=4 && is_squashfs(img)) {
    // new-model filesystem partition -> always use the read-only SquashFS
    // browser type; give it a content-derived name if the code was unknown
    table[npart].ptype=part_squashfs;
    if (unknown) {
      QString lbl=squashfs_label(img,ilen);
      if (lbl.isEmpty()) lbl="SquashFS";
      strncpy((char*)table[npart].pname,lbl.toLatin1().constData(),19);
      table[npart].pname[19]=0;
    }
  }
  else if (unknown) {
    // Huawei "Balong Images" firmware blob (encrypted/opaque): the magic
    // may sit a few bytes into the image, so scan a small window.
    uint32_t scan = ilen<64 ? ilen : 64;
    for (uint32_t k=0; k+13<=scan; k++) {
      if (memcmp(img+k,"Balong Images",13)==0) {
        strcpy((char*)table[npart].pname,"BalongImg");
        break;
      }
    }
  }
}

// advance the partition counter
npart++;
// seek forward, if needed, to the word boundary
res=ftell(in);
if ((res&3) != 0) fseek(in,(res+4)&(~3),SEEK_SET);
}

//*******************************************************
//* Clear the partition table
//*******************************************************
void ptable_list::clear() {

int i;
for (i=0;i<npart;i++) {
  free(table[i].csumblock);
  free(table[i].pimage);
}
npart=0;
}


//*******************************************************
//*  Search for partitions in the firmware file
//* 
//* returns the number of partitions found
//*******************************************************
void ptable_list::findparts(FILE* in) {


const unsigned int dpattern=0xa55aaa55; // Marker of the partition header start   
unsigned int i;
uint8_t percent,oldpercent=0;
uint32_t filesize;

// BIN file prefix buffer
uint8_t prefix[0x5c];

// Create the progress bar dialog panel
QWidget* pb=new QWidget();
QVBoxLayout* lm=new QVBoxLayout(pb);

QLabel* label = new QLabel("Searching and loading partitions",pb);
QFont font;
font.setPointSize(14);
font.setBold(true);
font.setWeight(75);
label->setFont(font);
lm->addWidget(label);

QProgressBar* fbar = new QProgressBar(pb);
fbar->setValue(0);
lm->addWidget(fbar);

pb->show();

// get the file size
fseek(in,0,SEEK_END);
filesize=ftell(in);
rewind(in);

// search for the start of the partition chain in the file
while (fread(&i,1,4,in) == 4) {
  // indicator update
  percent=ftell(in)*100/filesize;
  if (percent>oldpercent) {
   fbar->setValue(percent);
   QCoreApplication::processEvents();
   oldpercent=percent;
  } 

  if (i == dpattern) break; // marker found
}
if (feof(in)) {
  QMessageBox::critical(0,"Error"," No partitions found in the file - the file does not contain a firmware image");
    exit(0);
}  

// the current file position must be no closer than 0x60 from the start - the size of the whole file header
if (ftell(in)<0x60) {
    QMessageBox::critical(0,"Error","The file header has an invalid size");
    exit(0);
}    
fseek(in,-0x60,SEEK_CUR); // seek back to the start of the BIN file
// retrieve the prefix
fread(prefix,0x5c,1,in);
if (dload_id == -1) {
  // For the first loaded file, retrieve the firmware type
  dload_id=prefix[0];
  // if dload_id was not forced, take it from the header
  if (dload_id > 0xf) {
    QMessageBox::critical(0,"Error","Invalid firmware type code (dload_id) in the header");
    printf("\n Invalid firmware type code (dload_id) in the header - %x",dload_id);
    exit(0);
  }
  dload_id&=7; // remove the signature-present bit
  printf("\n Firmware file code: %x (%s)",dload_id,fw_description(dload_id));
}

// Search for partitions
do {
  // indicator update
  percent=ftell(in)*100/filesize;
  if (percent>oldpercent) {
   fbar->setValue(percent);
   QCoreApplication::processEvents();
   oldpercent=percent;
  } 
  if (fread(&i,1,4,in) != 4) break; // end of file
  if (i != dpattern) break;         // pattern not found - end of the partition chain
  fseek(in,-4,SEEK_CUR);            // seek back to the start of the header
  extract(in);                      // extract the partition
} while(1);

delete fbar;
delete lm;
delete label;
delete pb;  
}

//*******************************************************
//*  Replace the partition image with the file content 
//*******************************************************
void ptable_list::loadimage(int np, FILE* in) {

uint32_t fsize;

// determine the file size
fseek(in,0,SEEK_END);
fsize=ftell(in);
rewind(in);

// allocate memory for the new partition
free(table[np].pimage);
table[np].pimage=(uint8_t*)malloc(fsize);

// read the new partition image
fread(table[np].pimage,1,fsize,in);

// adjust the partition size in the header
table[np].hd.psize=fsize;
// recompute the block crc16
calc_crc16(np);
fclose(in);
// set the data modification flag
set_modified();
}

//*******************************************************
//* Write the full partition image to a file
//*******************************************************
void ptable_list::save_part(int np,FILE* out,bool zflag) {
 
uint32_t pos,i,cnt;
uint8_t pad=0;  
long unsigned int clen;


struct ptb_t origpt=table[np]; // save the old partition descriptor
if (zflag) {
  // compression of the partition image
  table[np].pimage=(uint8_t*)malloc(table[np].hd.psize+64000);
  clen=table[np].hd.psize+64000;
  compress2(table[np].pimage,&clen,origpt.pimage,origpt.hd.psize,9); 
  table[np].hd.psize=clen;
  calc_crc16(np);
}  
fwrite(hptr(np),1,sizeof(pheader),out);   // header
fwrite(table[np].csumblock,1,crcsize(np),out);  // crc
fwrite(iptr(np),1,psize(np),out);   // body
// Align the tail to a word boundary
pos=ftell(out);
if ((pos&3) != 0) {
  cnt=4-(pos%4); // get the number of extra bytes;
  for(i=0;i<cnt;i++) fwrite(&pad,1,1,out);  // write zeros up to the word boundary
}  
if (zflag) {
  // clear the buffers
  free(table[np].pimage);
  free(table[np].csumblock);
  table[np]=origpt;
  table[np].csumblock=0;
  calc_crc16(np);
}  

}

//*******************************************************
//*  Calculation of the header block checksum
//*******************************************************
void ptable_list::calc_hd_crc16(int n) { 

table[n].hd.crc=0;   
table[n].hd.crc=crc16((uint8_t*)hptr(n),sizeof(pheader));   
}


//*******************************************************
//*  Calculation of the partition block checksum 
//*******************************************************
void ptable_list::calc_crc16(int n) {
  
uint32_t csize; // size of the checksum block in 16-bit words
uint16_t* csblock;  // pointer to the block being created
uint32_t off,len;
uint32_t i;
uint32_t blocksize=table[n].hd.blocksize; // size of the block covered by a checksum

// determine the size and create the block
csize=psize(n)/blocksize;
if (psize(n)%blocksize != 0) csize++; // This is in case the image size is not a multiple of blocksize
csblock=(uint16_t*)malloc(csize*2);

// checksum computation loop
for (i=0;i<csize;i++) {
 off=i*blocksize; // offset to the current block 
 len=blocksize;
 if ((psize(n)-off)<blocksize) len=psize(n)-off; // for the last incomplete block 
 csblock[i]=crc16(iptr(n)+off,len);
} 
// write the parameters into the header
if (table[n].csumblock != 0) free(table[n].csumblock); // destroy the old block if there was one
table[n].csumblock=csblock;
table[n].hd.hdsize=csize*2+sizeof(pheader);
// recompute the header CRC
calc_hd_crc16(n);
  
}

  
//*******************************************************
//* Delete the partition
//*******************************************************
void ptable_list::delpart(int n) {

int i;
// free the allocated memory
free(table[n].csumblock);
free(table[n].pimage);
// shift the partition chain up
for (i=n;i<index()-1;i++)  table[i]=table[i+1];
// decrement the partition counter
npart--;
// set the data modification flag
set_modified();
}  
  

//*******************************************************
//* Move the partition up
//*******************************************************
void ptable_list::moveup(int n) {

struct ptb_t tmp;

if (n == 0) return;
tmp=table[n-1];
table[n-1]=table[n];
table[n]=tmp;
// set the data modification flag
set_modified();
}

//*******************************************************
//* Move the partition down
//*******************************************************
void ptable_list::movedown(int n) {

struct ptb_t tmp;

if (n == (npart-1)) return;
tmp=table[n+1];
table[n+1]=table[n];
table[n]=tmp;
// set the data modification flag
set_modified();
}

//*******************************************************
//* Replace the partition image
//*******************************************************
void ptable_list::replace(int n, uint8_t* data, uint32_t len) {

free (table[n].pimage);
table[n].pimage=(uint8_t*)malloc(len);
memcpy(table[n].pimage,data,len);
table[n].hd.psize=len;
calc_crc16(n);
// set the data modification flag
set_modified();
}



