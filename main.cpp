#include <QtWidgets>
#include <MainWindow.h>

#include <stdio.h>
#include <stdint.h>
#include <time.h>
#include <string.h>
#include <zlib.h>
#include "compat.h"
#ifdef _WIN32
#include <setupapi.h>
#endif

#include "sio.h"
#include "usbloader.h"
#include "fwsave.h"
#include "signver.h"
#include "parts.h"
#include "cpio.h"
#include "squashfs.h"
#include "kerneledit.h"
#include "nvdedit.h"
#include "partmap.h"

void flasher();

// reference to the port selector
QComboBox* pselector;

// Partition table
ptable_list* ptable;
int npart=0;

QString fwfilename;
MainWindow* mw;

//*************************************************
//  Search for ttyUSB ports and collect their names into a table
//*************************************************
void MainWindow::find_ports() {

PortSelector->clear();
#ifdef _WIN32
// Enumerate present COM ports through SetupAPI so we can show the friendly
// name (e.g. "HUAWEI Mobile Connect - 3G Application Interface (COM40)")
// and auto-select the Huawei download/flash port by its USB VID/PID.
// The item text is the friendly name; the real "COMxx" is kept in the
// item's data and used by serial_port_name().
{
  // {4D36E978-E325-11CE-BFC1-08002BE10318} = Ports (COM & LPT) class
  static const GUID guidPorts =
    {0x4D36E978,0xE325,0x11CE,{0xBF,0xC1,0x08,0x00,0x2B,0xE1,0x03,0x18}};
  int huaweiIndex=-1;
  bool found=false;
  HDEVINFO di=SetupDiGetClassDevs(&guidPorts,NULL,0,DIGCF_PRESENT);
  if (di!=INVALID_HANDLE_VALUE) {
    SP_DEVINFO_DATA dd; dd.cbSize=sizeof(dd);
    for (DWORD idx=0; SetupDiEnumDeviceInfo(di,idx,&dd); idx++) {
      char hwid[1024]={0}, fname[512]={0};
      SetupDiGetDeviceRegistryPropertyA(di,&dd,SPDRP_HARDWAREID,NULL,(PBYTE)hwid,sizeof(hwid)-1,NULL);
      if (!SetupDiGetDeviceRegistryPropertyA(di,&dd,SPDRP_FRIENDLYNAME,NULL,(PBYTE)fname,sizeof(fname)-1,NULL))
        continue;
      QString fn=QString::fromLocal8Bit(fname);
      // pull "COMxx" out of the "...(COMxx)" friendly name
      int p=fn.lastIndexOf("(COM");
      if (p<0) continue;
      int q=fn.indexOf(')',p);
      if (q<0) continue;
      QString com=fn.mid(p+1,q-p-1);
      PortSelector->addItem(fn, com);
      found=true;
      // Huawei boot/flash ports: VID_12D1 with PID 1C05, 1442 or 2020 (B818)
      QString hw=QString::fromLocal8Bit(hwid).toUpper();
      if (hw.contains("VID_12D1") &&
          (hw.contains("PID_1C05")||hw.contains("PID_1442")||hw.contains("PID_2020")))
        huaweiIndex=PortSelector->count()-1;
    }
    SetupDiDestroyDeviceInfoList(di);
  }
  // Fallback: if SetupAPI returned nothing, probe COM1..COM256 by name.
  if (!found) {
    char target[4096];
    for (int i=1;i<=256;i++) {
      QString name=QString("COM%1").arg(i);
      if (QueryDosDeviceA(name.toLocal8Bit().constData(), target, sizeof(target)) != 0)
        PortSelector->addItem(name, name);
    }
  }
  if (huaweiIndex>=0) { PortSelector->setCurrentIndex(huaweiIndex); return; }
}
#else
QDir fdir("/dev");
PortSelector->addItems(fdir.entryList((QStringList)"ttyUSB*",QDir::System,QDir::Name));
#endif
PortSelector->setCurrentIndex(0);
}

//*********************************************************
//*  If 'in' is a ZIP archive (Huawei "-sec-ZIP" firmware),
//*  extract its first member (the real .BIN) into a temp
//*  file and return that. Otherwise return 'in' unchanged.
//*********************************************************
static FILE* maybe_unzip(FILE* in) {
unsigned char lh[30];
rewind(in);
if (fread(lh,1,30,in)!=30) { rewind(in); return in; }
// ZIP local file header signature "PK\x03\x04"
if (!(lh[0]==0x50 && lh[1]==0x4b && lh[2]==0x03 && lh[3]==0x04)) { rewind(in); return in; }

unsigned flags  = lh[6] | (lh[7]<<8);
unsigned method = lh[8] | (lh[9]<<8);
unsigned long csize = (unsigned long)lh[18]|((unsigned long)lh[19]<<8)|((unsigned long)lh[20]<<16)|((unsigned long)lh[21]<<24);
unsigned fnlen = lh[26] | (lh[27]<<8);
unsigned exlen = lh[28] | (lh[29]<<8);

// Streaming archives store the sizes after the data (flag bit 3); we would
// need the central directory for those - ask the user to unzip manually.
if ((flags & 0x08) || csize==0) {
  QMessageBox::critical(0,"Error","This firmware is a ZIP archive that this tool cannot unpack on the fly.\nPlease extract the .BIN from it and open that file.");
  rewind(in); return in;
}
if (fseek(in,(long)(fnlen+exlen),SEEK_CUR)!=0) { rewind(in); return in; }

FILE* out=tmpfile();
if (!out) { rewind(in); return in; }
bool ok=false;

if (method==0) {
  // stored - plain copy
  unsigned char buf[65536];
  unsigned long rem=csize;
  ok=true;
  while (rem>0) {
    size_t want=rem<sizeof(buf)?rem:sizeof(buf);
    size_t got=fread(buf,1,want,in);
    if (got==0) { ok=false; break; }
    fwrite(buf,1,got,out);
    rem-=got;
  }
} else if (method==8) {
  // raw DEFLATE
  z_stream zs; memset(&zs,0,sizeof(zs));
  if (inflateInit2(&zs,-15)==Z_OK) {
    unsigned char inb[65536], outb[65536];
    unsigned long rem=csize; int zret=Z_OK;
    while (rem>0) {
      size_t want=rem<sizeof(inb)?rem:sizeof(inb);
      size_t got=fread(inb,1,want,in);
      if (got==0) break;
      rem-=got;
      zs.next_in=inb; zs.avail_in=(uInt)got;
      do {
        zs.next_out=outb; zs.avail_out=sizeof(outb);
        zret=inflate(&zs,Z_NO_FLUSH);
        if (zret!=Z_OK && zret!=Z_STREAM_END && zret!=Z_BUF_ERROR) break;
        size_t have=sizeof(outb)-zs.avail_out;
        if (have) fwrite(outb,1,have,out);
      } while (zs.avail_out==0);
      if (zret==Z_STREAM_END) { ok=true; break; }
      if (zret!=Z_OK && zret!=Z_BUF_ERROR) break;
    }
    inflateEnd(&zs);
  }
} else {
  QMessageBox::critical(0,"Error",QString("Unsupported ZIP compression method %1.\nPlease extract the .BIN and open it.").arg(method));
}

if (!ok) { fclose(out); rewind(in); return in; }
fflush(out); rewind(out);
fclose(in);
return out;
}

//*****************************************
//*  Open the firmware file
//*****************************************
void MainWindow::OpenFwFile(QString filename) {

FILE* in;
int idx;

QSettings rc("forth32","qhuaweiflash",this);
QStringList recent=rc.value("/recent/rfiles").toStringList();

in=fopen(filename.toLocal8Bit(),"rb");
if (in == 0) {
  QMessageBox::critical(0,"Error","File open error");
  return;
}

// Huawei ships newer firmware as a "-sec-ZIP" archive; transparently
// unpack the .BIN inside it so the user can open the .zip directly.
in=maybe_unzip(in);

// add the file to the recent list
idx=recent.indexOf(filename); // search for duplicates
if (idx == -1) { 
  // no duplicates found
  recent.prepend(filename);
  if (recent.count()>6) recent.removeLast();
}
else {
  // such a file already exists - move it to the top of the list
  recent.move(idx,0);
}  
rc.setValue("/recent/rfiles",recent);


// Search for partitions and build the partition table
ptable->findparts(in); 
regenerate_partlist();
partlist->setCurrentRow(0);
SelectPart(); 
// search for the digital signature
if (signlen == -1) {
  // search for the digital signature
  search_sign();
  printf("\n signlen = %i",signlen);
  if (signlen != -1) dload_id|=8; // insert the signature-present flag
}

EnableMenu();
if (fwfilename.isEmpty()) {
  // default file name
  fwfilename=filename;
  // file name in the window title
  settitle();
  QString title=windowTitle();
  title.append(" - ");
  title.append(filename);
  setWindowTitle(title);
}
// set the correct firmware type in the type selector
dload_id_selector->setCurrentIndex(dload_id&7);
// compression flag
if(ptable->zsize(0)) zflag_selector->setChecked(true);

}  
  
//*****************************************
//*  Add partitions from the firmware file
//*****************************************
void MainWindow::AppendFwFile() {
  
QString fwname;

QFileDialog* qf=new QFileDialog(this);
fwname=qf->getOpenFileName(0,"Select firmware file",".","firmware (*.fw *.exe *.bin *.BIN);;All files (*.*)");
delete qf;
if (fwname.isEmpty()) return;
OpenFwFile(fwname);

}

//********************************************
//*  Build the on-screen partition list
//********************************************
void MainWindow::regenerate_partlist() {

int i;
QString str;
partlist->blockSignals(true);
partlist->clear();
for (i=0;i<ptable->index();i++) {
  str.sprintf("%06x - %s",ptable->code(i),ptable->name(i));
  partlist->addItem(str);
}  
hrow=-1;
partlist->blockSignals(false);
}  

//*****************************************
//*  Select a new firmware file
//*****************************************
void MainWindow::SelectFwFile() {

ask_save();
  
menu_part->setEnabled(0);
Menu_Oper_flash->setEnabled(0);
fileappend->setEnabled(0);
filesave->setEnabled(0);
ptable->clear();
fwfilename.clear();
AppendFwFile();
EnableMenu();
}

//*****************************************
//* Select the last opened file
//*****************************************
void MainWindow::open_recent_file() {

QString fname;
QAction *action = qobject_cast<QAction *>(sender());
if (action == 0) return;

ask_save();

menu_part->setEnabled(0);
Menu_Oper_flash->setEnabled(0);
fileappend->setEnabled(0);
filesave->setEnabled(0);
ptable->clear();
fwfilename.clear();
fname=action->text();
if (fname.isEmpty()) return;
OpenFwFile(fname);

EnableMenu();

}

  
//*****************************************
//*  Enable menu items
//*****************************************
void MainWindow::EnableMenu(){ 
  
if (ptable->index() != 0) { 
  menu_part->setEnabled(1);
  Menu_Oper_flash->setEnabled(1);
  fileappend->setEnabled(1);
  filesave->setEnabled(1);
}
if ((dload_id&8) != 0) Menu_Oper_signinfo->setEnabled(1);
}

//******************************************************************
//*  Write the full firmware file to disk with a given file name
//******************************************************************
void MainWindow::save_as() {

fw_saver(true,zflag_selector->isChecked());  
// new file name in the header
settitle();
QString title=windowTitle();
title.append(" - ");
title.append(fwfilename);
setWindowTitle(title);

modified=false;
}

//*****************************************
//*  Overwrite the firmware file
//*****************************************
void MainWindow::SaveFwFile() {

  
fw_saver(false,zflag_selector->isChecked());  
// remove the asterisk from the header
QString str=windowTitle();
int pos=str.indexOf('*');
if (pos != -1) {
  str.truncate(pos-1);
  setWindowTitle(str);
}  
modified=false;
}
  

//*****************************************
//* Prompt to write the changed file
//*****************************************
void MainWindow::ask_save() {

if (modified) {
 // create the save prompt panel
 QMessageBox msgBox;  
 msgBox.setText("The firmware image has been changed");
 msgBox.setInformativeText("Save changes?");
 msgBox.setStandardButtons(QMessageBox::Save | QMessageBox::Discard);
 msgBox.setDefaultButton(QMessageBox::Save);
 int reply = msgBox.exec();  
 if (reply == QMessageBox::Save) fw_saver(false,zflag_selector->isChecked());  
}
modified=false;
}
  

//*****************************************
//* Copy headers
//*****************************************
void MainWindow::HeadCopy() {

head_copy();
SelectPart();
}


//*********************************************
//* Remove all partition view elements
//*********************************************
void MainWindow::removeEditor() {

if (hexedit != 0) {
  EditorLayout->removeWidget(hexedit);
  delete hexedit;
  hexedit=0;
}  

if (kedit != 0) {
  EditorLayout->removeWidget(kedit);
  delete kedit;
  kedit=0;
}  

if (nvedit != 0) {
  EditorLayout->removeWidget(nvedit);
  delete nvedit;
  nvedit=0;
}  

if (cpio != 0) {
  EditorLayout->removeWidget(cpio);
  delete cpio;
  cpio=0;
}

if (sqview != 0) {
  EditorLayout->removeWidget(sqview);
  delete sqview;
  sqview=0;
}

if (bkview != 0) {
  EditorLayout->removeWidget(bkview);
  delete bkview;
  bkview=0;
}

if (ptedit != 0) {
  EditorLayout->removeWidget(ptedit);
  delete ptedit;
  ptedit=0;
}  

if (oemedit != 0) {
  EditorLayout->removeWidget(oemedit);
  delete oemedit;
  oemedit=0;
}  

if (label != 0) {
  EditorLayout->removeWidget(label);
  delete label;
  label=0;
}  

if (spacer != 0) {
  EditorLayout->removeItem(spacer);
  delete spacer;
  spacer=0;
}  
}

//*****************************************
//*  Select a partition from the list
//*****************************************
void MainWindow::SelectPart() {

QString txt;  
QStringList(plst);

int idx=partlist->currentRow();
if (idx == -1) return; // empty list
// Check and, if needed, save the changed data
if ((hrow != -1)&&(hrow != idx)) {
  HeaderChanged(); // save the header
  DataChanged();  // save the data block
}  

if ((hrow == idx) && (structure_mode_save == structure_mode->isChecked()))  return; // false signal, the same list item is still selected

modebuttons->hide();

structure_mode_save=structure_mode->isChecked();
hrow=idx; // save for the future header write


// Display the header values
txt.sprintf("%-8.8s",ptable->platform(idx));
Platform_input->setText(txt);

txt.sprintf("%-16.16s",ptable->date(idx));
Date_input->setText(txt);

txt.sprintf("%-16.16s",ptable->time(idx));
Time_input->setText(txt);

txt.sprintf("%-32.32s",ptable->version(idx));
Version_input->setText(txt);

txt.sprintf("%04x",ptable->code(idx)>>16);
pcode->setText(txt);

// remove the previous editor
removeEditor();

modebuttons->show();

// Structured view modes
if (structure_mode->isChecked()) {
  
   // ptable partitions (the flash partition table)
   //###########################################
   if ((ptable->ptype(idx) == part_ptable) && (is_ptable(ptable->iptr(idx)))) {
    partmode=part_ptable; 
    // building the partition table editor
    ptedit=new QTableWidget(0,9 ,centralwidget);
//     ptedit->setGeometry(QRect(230, 100, 600, 470));
    plst << "Name" << "start" <<"len" <<"loadsize" <<"loadaddr" << "entry" << "flags" << "type" << "count";
    ptedit->setHorizontalHeaderLabels(plst);
    parts_fill(ptedit,ptable->iptr(idx));
    EditorLayout->addWidget(ptedit);
    ptedit->show();
    return;
   }
   
   // oeminfo partitions
   //###########################################

   if (ptable->ptype(idx) == part_oem) {
    label=new QLabel("WEBUI or DASHBOARD version");
    label->setAlignment(Qt::AlignHCenter|Qt::AlignTop);
    EditorLayout->addWidget(label);
    label->setTextFormat(Qt::RichText);

    QFont font;
    font.setPointSize(14);
    font.setBold(true);
    font.setWeight(75);
    label->setFont(font);
    label->show();
    
    oemedit=new QLineEdit;
    oemedit->setAlignment(Qt::AlignLeft|Qt::AlignTop);
    EditorLayout->addWidget(oemedit);
    oemedit->setText((char*)ptable->iptr(idx));
    oemedit->show();
    
    spacer=new QSpacerItem(10,500,QSizePolicy::Minimum,QSizePolicy::Maximum);
    EditorLayout->addSpacerItem(spacer);
    
    return;
   } 
 
   // SquashFS filesystem partitions (new-model firmware) - read-only browser
   //###########################################
   if (is_squashfs(ptable->iptr(idx))) {
     sqview=new squashfsview(idx,menubar,centralwidget);
     EditorLayout->addWidget(sqview);
     return;
   }

   // file partitions
   //###########################################
   if (is_cpio(ptable->iptr(idx))) {
     cpio=new cpioedit(idx,menubar,centralwidget);
     EditorLayout->addWidget(cpio);
     return;
   }

   // kernel editor
   //###########################################
   // Older models put the Android "ANDROID!" boot header 128 bytes into the
   // partition (after a "KERNEL\0..." Huawei prefix).  Some newer models
   // (H112 / H155-class) use a different prefix size, so scan the start of
   // the image for the magic instead of assuming offset 128.
   {
     // The Android "ANDROID!" boot header sits after a Huawei prefix whose
     // size varies by model: 128 (older), but 4096 on H112-class firmware
     // where the kernel is wrapped in a "Balong Images" container.  Scan a
     // generous window so every variant is found; some models (H155 / MIX
     // H122-class) have no Android header at all (their kernel is a gzip'd
     // Balong container) - those fall through to the hex view + Replace.
     uint8_t* kp = (uint8_t*)ptable->iptr(idx);
     uint32_t klen = ptable->psize(idx);
     int koff = -1;
     uint32_t lim = klen>=8 ? (klen-8) : 0;
     if (lim > 0x3000) lim = 0x3000;               // covers 128 and 4096 prefixes
     for (uint32_t k=0; k<=lim; k++) {
       if (memcmp(kp+k,"ANDROID!",8) == 0) { koff=(int)k; break; }
     }
     if (koff >= 0) {
       kedit=new kerneledit(idx,centralwidget,(uint32_t)koff);
       EditorLayout->addWidget(kedit);
       return;
     }
   }

   // Balong Images kernel container (H155 / H122 / MIX-class): no Android
   // boot header - a signed container of gzip'd kernel + ramdisk(s).
   //###########################################
   if (is_balong_kernel(idx)) {
     bkview=new balongkernview(idx,centralwidget);
     EditorLayout->addWidget(bkview);
     return;
   }

   // nvdload partition editor
   //###########################################
   if ((ptable->ptype(idx) == part_nvram) && (*((uint32_t*)(ptable->iptr(idx))) == NV_FILE_MAGIC)) {
     nvedit=new nvdedit(idx,centralwidget);
     EditorLayout->addWidget(nvedit);
     return;
   }  

}   
// unformatted type 
// creating the hex editor window
 partmode=part_bin;
 hexedit=new hexeditor((char*)ptable->iptr(idx),ptable->psize(idx),menubar,statusbar,centralwidget);
 hexedit->setObjectName(QStringLiteral("HexEditor"));

 // building the data for the hex editor window
 EditorLayout->addWidget(hexedit);
//  EditorLayout->show();
 hexedit->show();
}


//*****************************************
//*  Save the partition to disk
//*****************************************
void MainWindow::Menu_Part_Store() {
  
int np=partlist->currentRow();
QString filename;
QString str;
FILE* out;
uint8_t hdr[92];


// write the partition image
filename.sprintf("%02i-%08x-%s.fw",np,ptable->code(np),ptable->name(np));
filename=QFileDialog::getSaveFileName(this,"File name",filename,"firmware (*.fw);;All files (*.*)");
if (filename.isEmpty()) return;
out=fopen(filename.toLocal8Bit(),"wb");
if (out == 0) {
  QMessageBox::critical(0,"Error","File creation error");
  return;
}

// write the header - upgrade state
bzero(hdr,sizeof(hdr));
hdr[0]=0x0d;
fwrite(hdr,1,sizeof(hdr),out);

ptable->save_part(np,out,0);
fclose(out);
}

//*****************************************
//*  Extract the partition image to disk
//*****************************************
void MainWindow::Menu_Part_Extract() {
  
int np=partlist->currentRow();
QString filename;
QString str;
FILE* out;

filename.sprintf("%02i-%08x-%s.bin",np,ptable->code(np),ptable->name(np));
filename=QFileDialog::getSaveFileName(this,"Name of the file to extract",filename,"image (*.bin);;All files (*.*)");
if (filename.isEmpty()) return;
out=fopen(filename.toLocal8Bit().data(),"wb");
if (out == 0) {
  QMessageBox::critical(0,"Error","File open error");
  return;
}
fwrite(ptable->iptr(np),1,ptable->psize(np),out);
fclose(out);
}


//*****************************************
//*  Replace the partition image 
//*****************************************
void MainWindow::Menu_Part_Replace() {

int np=partlist->currentRow();
QString filename;
QString str;
char fileselector[100];
FILE* in;
// Select suitable file extensions
enum parttypes ptype=ptable->ptype(np);
printf("\n ptype = %i",ptype);
switch (ptype) {
  case part_cpio:
    strcpy(fileselector,"CPIO archive (*.cpio)");
    break;
      
  case part_nvram:
    strcpy(fileselector,"NVDLOAD image (*.nvd)");
    break;

  case part_iso:
    strcpy(fileselector,"ISO image (*.iso)");
    break;

  case part_ptable:
    strcpy(fileselector,"Partition table (*.ptable)");
    break;

  case part_bin:
  default:  
    strcpy(fileselector,"image (*.bin)");
    break;
   
    
}
strcat(fileselector,";;All files (*.*)");
      

filename.sprintf("%02i-%08x-%s.bin",np,ptable->code(np),ptable->name(np));
filename=QFileDialog::getOpenFileName(this,"Name of the file with the partition image",filename,fileselector);
if (filename.isEmpty()) return;
in=fopen(filename.toLocal8Bit(),"rb");
if (in == 0) {
  QMessageBox::critical(0,"Error","File open error");
  printf("\n file %s",filename.toLocal8Bit().data());
  return;
}
ptable->loadimage(np,in);
hrow=-1; // DO NOT SAVE the previous data !!!!
SelectPart();
  
}

//*****************************************
//*  Delete the partition 
//*****************************************
void MainWindow::Menu_Part_Delete() {

int32_t ci=partlist->currentRow(); 

if (ptable->index() == 1) return; // the last partition cannot be deleted
removeEditor(); // remove the current editor
ptable->delpart(ci);
regenerate_partlist();
if (ci< (ptable->index()-1)) partlist->setCurrentRow(ci);
else partlist->setCurrentRow(ptable->index()-1);
SelectPart();  
}


//*****************************************
//*  Move the partition up 
//*****************************************
void MainWindow::Menu_Part_MoveUp() {
  
int32_t ci=partlist->currentRow(); 
  
ptable->moveup(ci);
regenerate_partlist();
if (ci>0) partlist->setCurrentRow(ci-1);
else partlist->setCurrentRow(0);
}

//*****************************************
//*  Move the partition down
//*****************************************
void MainWindow::Menu_Part_MoveDown() {

int32_t ci=partlist->currentRow(); 
  
ptable->movedown(ci);
regenerate_partlist();
if (ci<(ptable->index()-1)) partlist->setCurrentRow(ci+1);
else partlist->setCurrentRow(ptable->index()-1);
}


//********************************************
// Enable editing of the header fields
//********************************************
void MainWindow::Menu_Part_EditHeader() {
  
  
Platform_input->setReadOnly(0);
Date_input->setReadOnly(0);
Time_input->setReadOnly(0);
Version_input->setReadOnly(0);
}


//********************************************
//* Set the current modification date of the partition
//********************************************
void MainWindow::set_date() {

QString str;
time_t actime=time(0);
struct tm* mtime=localtime(&actime);

str.sprintf("%4i.%02i.%02i",mtime->tm_year+1900,mtime->tm_mon+1,mtime->tm_mday);
Date_input->setText(str);
Date_input->setModified(true);

str.sprintf("%02i:%02i:%02i",mtime->tm_hour,mtime->tm_min,mtime->tm_sec);
Time_input->setText(str);
Time_input->setModified(true);
}
//******************************************************
//* Copy a string trimming trailing spaces 
//******************************************************
void fieldcopy(uint8_t* to,QByteArray from, uint32_t len) {
  
uint32_t i;

for (i=0;i<len;i++) {
  if (from.at(i) != ' ') to[i]=from.at(i);
  else break;
}  
if (i != len) {
  for(;i<len;i++) to[i]=0;
}  
}

//********************************************
//* Write the header editing fields
//********************************************
void MainWindow::HeaderChanged() {

int32_t ci=hrow; // the partition list row corresponding to the header 
uint32_t code;
QMessageBox::StandardButton reply;

// check whether anything at all has changed
if (!(
     (Platform_input->isModified()) ||
     (Date_input->isModified()) ||
     (Time_input->isModified()) ||
     (Version_input->isModified()) ||
     (pcode -> isModified())
   )) return;  

reply=QMessageBox::warning(this,"Writing header","The partition header has been changed, save?",QMessageBox::Ok | QMessageBox::Cancel);
if (reply != QMessageBox::Ok) return;
if (Platform_input->isModified())  fieldcopy((uint8_t*)ptable->hptr(ci)->unlock,Platform_input->text().toLocal8Bit(),8);
if (Date_input->isModified())  fieldcopy((uint8_t*)ptable->hptr(ci)->date,Date_input->text().toLocal8Bit(),16);
if (Time_input->isModified())  fieldcopy((uint8_t*)ptable->hptr(ci)->time,Time_input->text().toLocal8Bit(),16);
if (Version_input->isModified())  fieldcopy((uint8_t*)ptable->hptr(ci)->version,Version_input->text().toLocal8Bit(),32);
if (pcode -> isModified()) {
  sscanf(pcode->text().toLocal8Bit(),"%x",&code);
  ptable->hptr(ci)->code=code<<16;
}
ptable->calc_hd_crc16(ci);
}

//********************************************
//* Write the changed data
//********************************************
void MainWindow::DataChanged() {

char* tdata;  
QByteArray hexcup;
QMessageBox::StandardButton reply;

//  The modified oeminfo partition  
if (oemedit != 0) {
  tdata=new char[ptable->psize(hrow)];
  bzero(tdata,ptable->psize(hrow));
  fieldcopy((uint8_t*)tdata,oemedit->text().toLocal8Bit(),oemedit->text().size());
  if (memcmp(tdata,ptable->iptr(hrow),ptable->psize(hrow)) != 0) {
    reply=QMessageBox::warning(this,"Writing partition","The partition content has been changed, save?",QMessageBox::Ok | QMessageBox::Cancel);
    if (reply == QMessageBox::Ok) ptable->replace(hrow,(uint8_t*)tdata,ptable->psize(hrow));
  }
  delete [] tdata;
  return;
}
// The modified partition handled by the hex editor
if (hexedit != 0) {
  tdata=new char[ptable->psize(hrow)];
  hexcup=hexedit->dhex->data();
  memcpy(tdata,hexcup.data(),ptable->psize(hrow));
  if (memcmp(tdata,ptable->iptr(hrow),ptable->psize(hrow)) != 0) {
    reply=QMessageBox::warning(this,"Writing partition","The partition content has been changed, save?",QMessageBox::Ok | QMessageBox::Cancel);
    if (reply == QMessageBox::Ok) ptable->replace(hrow,(uint8_t*)tdata,ptable->psize(hrow));
  }
  delete [] tdata;
  return;
}  
  
}  

//********************************************
// Disable editing of the header fields
//********************************************
void MainWindow::Disable_EditHeader() {
  
  
Platform_input->setReadOnly(0);
Date_input->setReadOnly(0);
Time_input->setReadOnly(0);
Version_input->setReadOnly(0);
}

//********************************************
// Start the flasher dialog
//********************************************
void MainWindow::Start_Flasher() {

if (PortSelector->count() == 0) {
   QMessageBox::critical(0,"Error","No serial ports found");
   return;
}
  
flasher();
}

//********************************************
//  Reboot the modem
//********************************************
void MainWindow::Reboot_modem() {

if (PortSelector->count() == 0) {
   QMessageBox::critical(0,"Error","No serial ports found");
   return;
}
open_port();
modem_reboot();
close_port();
QMessageBox::information(0,"OK","The reboot command was sent to the modem");
}

//********************************************
//  Fastboot flash panel (erase/flash via bundled fastboot)
//********************************************
void MainWindow::Fastboot_flash() {

fastbootflash* fb = new fastbootflash(this);
fb->setAttribute(Qt::WA_DeleteOnClose);
fb->setModal(false);
fb->show();
fb->raise();
}

//********************************************
//  Show the device partition map (PART-format table inside the bootloader)
//********************************************
void MainWindow::Menu_Part_Map() {

show_partition_map(this);
}


//********************************************
// Start the udb loader
//********************************************
void MainWindow::usbdload() {

 
if (PortSelector->count() == 0) {
   QMessageBox::critical(0,"Error","No serial ports found");
   return;
}
usbload();
}


//********************************************
//* Set the modification flag
//********************************************
void MainWindow::setModified() {

if (modified) return;  
modified=true;
// add an asterisk to the header
QString str=windowTitle();
str.append(" *");
setWindowTitle(str);

}

//********************************************************
//* Static function to set the modification flag
//********************************************************
void set_modified() { mw->setModified(); }


//@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@222

int main(int argc, char* argv[]) {
  
QApplication app(argc, argv);
QString deffile;
QCoreApplication::setApplicationName("Qt linux huawei flasher");
QCoreApplication::setApplicationVersion("3.0");
app.setOrganizationName("forth32");
MainWindow* mwin;

QCommandLineParser parser;

parser.setApplicationDescription("Program for flashing and recovering devices based on the Hisilicon Balong v7 chipset");
parser.addHelpOption();
parser.addPositionalArgument("firmware", "Firmware file");

parser.process(app);    
QStringList args = parser.positionalArguments();

if(args.size() > 0) deffile=args[0]; 

mwin = new  MainWindow(deffile);
mw=mwin;
mwin->setAttribute(Qt::WA_DeleteOnClose);
mwin->show();
return app.exec();
}
