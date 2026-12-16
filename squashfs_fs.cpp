//
//  Read-only SquashFS v4.0 (gzip) parser - core implementation (no GUI).
//
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <zlib.h>

#include "squashfs_fs.h"

static inline uint16_t rd16(const uint8_t* p){ uint16_t v; memcpy(&v,p,2); return v; }
static inline uint32_t rd32(const uint8_t* p){ uint32_t v; memcpy(&v,p,4); return v; }
static inline uint64_t rd64(const uint8_t* p){ uint64_t v; memcpy(&v,p,8); return v; }

// cpio-style mode bit (executable) used for the listing icons
#define SQ_IXUSR 000100

//*********************************************************************
//* magic test
//*********************************************************************
int is_squashfs(uint8_t* ptr) {
  return (ptr[0]=='h' && ptr[1]=='s' && ptr[2]=='q' && ptr[3]=='s');
}

//*********************************************************************
//* derive a descriptive label from the top-level directory contents
//*********************************************************************
QString squashfs_label(const uint8_t* data, uint32_t len) {
  SquashFS fs(data,len);
  if (!fs.valid()) return "";
  QStringList top;
  sqnode* r=fs.root();
  for (int i=0;i<r->kids.count();i++) top << r->kids.at(i)->name;
  // recognise well-known new-model partition filesystems by their roots
  if (top.contains("WebApp"))                                      return "WebUI";
  if (top.contains("carrier") || top.contains("hifi.bin")
      || top.contains("modem_tsp.bin"))                           return "Modem";
  if (top.contains("nv_modem.bin"))                               return "NV_modem";
  if (top.contains("nv_comm.bin") || top.contains("nv_cust.bin")) return "NV";
  if (top.contains("app") || top.contains("bin")
      || top.contains("lib") || top.contains("etc"))              return "System";
  return "SquashFS";
}

//*********************************************************************
//* Parser constructor
//*********************************************************************
SquashFS::SquashFS(const uint8_t* data, uint32_t len) {
  G=data; GLEN=len;
  if (!parse_sb()) return;
  if (!load_tables()) return;
  uint32_t rb=(uint32_t)(sb.root_ref>>16), ro=(uint32_t)(sb.root_ref&0xffff);
  if (!IMAP.contains(rb)) { err="root inode not found"; return; }
  sqnode* r=new sqnode();
  r->name="";
  if (!parse_inode(IMAP.value(rb)+ro, r) || !r->isdir()) { delete r; err="bad root inode"; return; }
  parse_dir(r);
  rootnode=r;
}

SquashFS::~SquashFS() {
  if (rootnode) delete rootnode;
}

//*********************************************************************
//* superblock
//*********************************************************************
bool SquashFS::parse_sb() {
  if (GLEN < 96) { err="image too small"; return false; }
  const uint8_t* p=G;
  sb.magic=rd32(p);
  if (sb.magic!=0x73717368) { err="not a squashfs image"; return false; }
  sb.inodes=rd32(p+4); sb.mtime=rd32(p+8); sb.block_size=rd32(p+12); sb.frags=rd32(p+16);
  sb.comp=rd16(p+20); sb.block_log=rd16(p+22); sb.flags=rd16(p+24); sb.ids=rd16(p+26);
  sb.vmaj=rd16(p+28); sb.vmin=rd16(p+30);
  sb.root_ref=rd64(p+32); sb.bytes_used=rd64(p+40);
  sb.id_table=rd64(p+48); sb.xattr_table=rd64(p+56);
  sb.inode_table=rd64(p+64); sb.dir_table=rd64(p+72);
  sb.frag_table=rd64(p+80); sb.export_table=rd64(p+88);
  if (sb.vmaj!=4) { err=QString("unsupported squashfs version %1.%2").arg(sb.vmaj).arg(sb.vmin); return false; }
  if (sb.comp!=1) { err=QString("unsupported compressor (%1) - only gzip is supported").arg(sb.comp); return false; }
  if (sb.bytes_used>GLEN) { err="truncated squashfs image"; return false; }
  return true;
}

//*********************************************************************
//* zlib inflate into a growing QByteArray
//*********************************************************************
bool SquashFS::zinfl(const uint8_t* src, uint32_t slen, QByteArray& out) {
  z_stream s; memset(&s,0,sizeof(s));
  if (inflateInit2(&s,15)!=Z_OK) return false;
  s.next_in=(Bytef*)src; s.avail_in=slen;
  unsigned char buf[8192];
  int r;
  do {
    s.next_out=buf; s.avail_out=sizeof(buf);
    r=inflate(&s,Z_NO_FLUSH);
    if (r!=Z_OK && r!=Z_STREAM_END && r!=Z_BUF_ERROR) { inflateEnd(&s); return false; }
    out.append((const char*)buf, sizeof(buf)-s.avail_out);
    if (r==Z_BUF_ERROR && s.avail_in==0) break;
  } while (r!=Z_STREAM_END);
  inflateEnd(&s);
  return true;
}

//*********************************************************************
//* decompress a whole metadata region, build compressed->uncompressed map
//*********************************************************************
bool SquashFS::decomp_region(uint64_t start, uint64_t end, QByteArray& out, QHash<uint32_t,uint32_t>& bmap) {
  uint64_t pos=start;
  while (pos+2 <= end) {
    uint16_t hdr=rd16(G+pos);
    bool uncompressed=(hdr & 0x8000)!=0;
    uint32_t sz=hdr & 0x7fff;
    if (pos+2+sz > GLEN) return false;
    bmap.insert((uint32_t)(pos-start), (uint32_t)out.size());
    if (uncompressed) out.append((const char*)(G+pos+2), sz);
    else if (!zinfl(G+pos+2, sz, out)) return false;
    pos += 2+sz;
  }
  return true;
}

//*********************************************************************
//* decompress inode / directory / id tables
//*********************************************************************
bool SquashFS::load_tables() {
  if (!decomp_region(sb.inode_table, sb.dir_table, INODES, IMAP)) { err="inode table decompression failed"; return false; }
  uint64_t dend=sb.bytes_used;
  uint64_t cand[4]={sb.frag_table, sb.export_table, sb.id_table, sb.xattr_table};
  for (int i=0;i<4;i++)
    if (cand[i]!=0xffffffffffffffffULL && cand[i]>sb.dir_table && cand[i]<dend) dend=cand[i];
  if (!decomp_region(sb.dir_table, dend, DIRS, DMAP)) { err="directory table decompression failed"; return false; }
  if (sb.ids>0 && sb.id_table!=0xffffffffffffffffULL) {
    uint32_t nptr=(sb.ids*4 + 8191)/8192;
    QByteArray idbuf;
    for (uint32_t i=0;i<nptr;i++) {
      uint64_t s=rd64(G+sb.id_table+i*8);
      if (s+2>GLEN) break;
      uint16_t hdr=rd16(G+s); bool un=(hdr&0x8000)!=0; uint32_t sz=hdr&0x7fff;
      if (un) idbuf.append((const char*)(G+s+2),sz); else zinfl(G+s+2,sz,idbuf);
    }
    IDTAB.resize(sb.ids);
    for (uint16_t i=0;i<sb.ids && (i+1)*4<=(uint32_t)idbuf.size();i++)
      IDTAB[i]=rd32((const uint8_t*)idbuf.constData()+i*4);
  }
  return true;
}

//*********************************************************************
//* parse one inode at uncompressed position pos
//*********************************************************************
bool SquashFS::parse_inode(uint32_t pos, sqnode* n) {
  if (pos+16 > (uint32_t)INODES.size()) return false;
  const uint8_t* b=(const uint8_t*)INODES.constData()+pos;
  n->type=rd16(b);
  n->mode=rd16(b+2);
  n->uid=resolve_id(rd16(b+4));
  n->gid=resolve_id(rd16(b+6));
  n->mtime=rd32(b+8);
  const uint8_t* d=b+16;
  switch(n->type) {
    case 1: // basic directory
      n->dir_block=rd32(d); n->dir_size=rd16(d+8); n->dir_off=rd16(d+10);
      n->size=n->dir_size;
      break;
    case 8: // extended directory
      n->dir_size=rd32(d+4); n->dir_block=rd32(d+8); n->dir_off=rd16(d+16);
      n->size=n->dir_size;
      break;
    case 2: { // basic file
      n->blocks_start=rd32(d);
      n->frag_idx=rd32(d+4);
      n->frag_off=rd32(d+8);
      n->size=rd32(d+12);
      uint32_t nb=(n->frag_idx==0xffffffff) ?
        (uint32_t)((n->size+sb.block_size-1)/sb.block_size) :
        (uint32_t)(n->size/sb.block_size);
      const uint8_t* bl=d+16;
      for (uint32_t i=0;i<nb;i++) n->block_sizes.append(rd32(bl+i*4));
      break; }
    case 9: { // extended file
      n->blocks_start=rd64(d);
      n->size=rd64(d+8);
      n->frag_idx=rd32(d+24);
      n->frag_off=rd32(d+28);
      uint32_t nb=(n->frag_idx==0xffffffff) ?
        (uint32_t)((n->size+sb.block_size-1)/sb.block_size) :
        (uint32_t)(n->size/sb.block_size);
      const uint8_t* bl=d+40;
      for (uint32_t i=0;i<nb;i++) n->block_sizes.append(rd32(bl+i*4));
      break; }
    case 3: case 10: { // symlink
      uint32_t tgt=rd32(d+4);
      n->symtarget=QString::fromLatin1((const char*)(d+8), tgt);
      n->size=tgt;
      break; }
    default: break;
  }
  return true;
}

//*********************************************************************
//* parse a directory listing -> children (recursive)
//*********************************************************************
void SquashFS::parse_dir(sqnode* dir) {
  if (dir->dir_size<=3) return;
  if (!DMAP.contains(dir->dir_block)) return;
  uint32_t base=DMAP.value(dir->dir_block);
  uint32_t p=base + dir->dir_off;
  uint32_t endp=p + (dir->dir_size - 3);
  const uint8_t* D=(const uint8_t*)DIRS.constData();
  uint32_t dsz=(uint32_t)DIRS.size();
  while (p+12 <= endp && p+12 <= dsz) {
    uint32_t count=rd32(D+p)+1;
    uint32_t istart=rd32(D+p+4);
    p+=12;
    for (uint32_t i=0;i<count && p+8<=dsz;i++) {
      uint16_t ioff=rd16(D+p);
      uint16_t etype=rd16(D+p+4);
      uint16_t nsz=rd16(D+p+6)+1;
      p+=8;
      if (p+nsz>dsz) return;
      QString name=QString::fromLatin1((const char*)(D+p), nsz);
      p+=nsz;
      sqnode* kid=new sqnode();
      kid->name=name;
      if (IMAP.contains(istart)) parse_inode(IMAP.value(istart)+ioff, kid);
      else kid->type=etype;
      dir->kids.append(kid);
      if (kid->isdir()) parse_dir(kid);
    }
  }
}

//*********************************************************************
//* extract file content
//*********************************************************************
QByteArray SquashFS::readFile(sqnode* n) {
  QByteArray out;
  if (!n->isfile()) return out;
  uint64_t off=n->blocks_start;
  int64_t remaining=(int64_t)n->size;
  for (int i=0;i<n->block_sizes.size();i++) {
    uint32_t e=n->block_sizes[i];
    uint32_t sz=e & 0xffffff;
    bool uncompressed=(e & 0x1000000)!=0;
    uint32_t want=(remaining<(int64_t)sb.block_size)?(uint32_t)remaining:sb.block_size;
    if (sz==0) out.append(want,'\0');
    else if (uncompressed) { if (off+sz<=GLEN) out.append((const char*)(G+off),sz); }
    else { if (off+sz<=GLEN) zinfl(G+off,sz,out); }
    off+=sz;
    remaining-=want;
  }
  if (n->frag_idx!=0xffffffff && remaining>0 && sb.frag_table!=0xffffffffffffffffULL) {
    uint32_t which=(n->frag_idx*16)/8192;
    uint32_t eoff=(n->frag_idx*16)%8192;
    uint64_t lptr=rd64(G+sb.frag_table+which*8);
    if (lptr+2<=GLEN) {
      uint16_t hdr=rd16(G+lptr); bool un=(hdr&0x8000)!=0; uint32_t hsz=hdr&0x7fff;
      QByteArray fb;
      if (un) fb.append((const char*)(G+lptr+2),hsz); else zinfl(G+lptr+2,hsz,fb);
      if ((uint32_t)fb.size()>=eoff+12) {
        uint64_t fstart=rd64((const uint8_t*)fb.constData()+eoff);
        uint32_t fsz=rd32((const uint8_t*)fb.constData()+eoff+8);
        bool func=(fsz&0x1000000)!=0; fsz&=0xffffff;
        QByteArray frag;
        if (func) frag.append((const char*)(G+fstart),fsz); else zinfl(G+fstart,fsz,frag);
        out.append(frag.mid(n->frag_off, remaining));
      }
    }
  }
  return out;
}
