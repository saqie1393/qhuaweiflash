#ifndef __PTABLE_H
#define __PTABLE_H

// partition header description structure
struct __attribute__ ((__packed__)) pheader {
 uint32_t magic;    //   0xa55aaa55
 uint32_t hdsize;   // header size
 uint32_t hdversion; // header version
 uint8_t unlock[8]; // platform
 uint32_t code;     // partition type
 uint32_t psize;    // data field size
 uint8_t date[16];
 uint8_t time[16];  // firmware build date-time
 uint8_t version[32];   // firmware version
 uint16_t crc;   // Header CRC
 uint32_t blocksize;  // CRC block size of the firmware image
}; 

// Partition structure types
enum parttypes {
    part_bin, // unformatted binary partitions
    part_cpio,   // CPIO-format partitions
    part_nvram,  // nvdload partitions
    part_iso,    // CD images
    part_ptable, // partition tables
    part_oem,    // oeminfo
    part_squashfs // SquashFS filesystem partitions (read-only browser)
};

// Partition table description structure

struct ptb_t{
  unsigned char pname[20];    // textual partition name
  struct pheader hd;  // header image
  uint16_t* csumblock; // checksum block
  uint8_t* pimage;   // partition image
  uint32_t zflag;     // compressed partition flag  
  enum parttypes ptype;     // partition type, according to enum parttypes
};

//**********************************************************
//*  Class for working with the partition table
//**********************************************************

class ptable_list {
  // storage for the partition table
  struct ptb_t table[120];
  int npart; // number of partitions in the table
  
public:
  // constructor
  ptable_list() { npart=0; }
  // destructor
  ~ptable_list() {clear();}
  // extracting partitions from the file 
  void extract(FILE* in);  
  // clearing the whole table
  void clear();
  // getting the table size
  int index() {return npart; }
  // getting the header size
  uint32_t crcsize(int n) { return table[n].hd.hdsize-sizeof(pheader); }
  // getting the image size
  uint32_t psize(int n) { return table[n].hd.psize; }
  // getting the partition code
  uint32_t code(int n) { return table[n].hd.code; }
  // getting the partition name
  uint8_t* name(int n) { return table[n].pname; }
  // getting a reference to the header
  struct pheader* hptr(int n) { return &table[n].hd; }
  // getting a reference to the partition image
  uint8_t* iptr(int n) { return table[n].pimage; }
  // getting the partition type
  enum parttypes ptype(int n) { return table[n].ptype; }
  // getting the compressed size
  uint32_t zsize(int n) { return table[n].zflag; }
  
  // getting references to the descriptive header fields
  uint8_t* platform(int n) { return table[n].hd.unlock; }
  uint8_t* date(int n) { return table[n].hd.date; }
  uint8_t* time(int n) { return table[n].hd.time; }
  uint8_t* version(int n) { return table[n].hd.version; }

  // replace the partition image
  void replace(int n, uint8_t* data, uint32_t len);
  
  void findparts(FILE* in);
  void loadimage(int np, FILE* in);
  void save_part(int n,FILE* out, bool zflag);
  void calc_crc16(int n);
  void calc_hd_crc16(int n); 

  // deleting a partition
  void delpart(int n);
  // move up
  void moveup(int n);
  // move down
  void movedown(int n);  
};
    

extern ptable_list* ptable;  

char* fw_description(uint8_t code);

void  find_pname(unsigned int id,unsigned char* pname);

// firmware type
extern int dload_id;

#endif
