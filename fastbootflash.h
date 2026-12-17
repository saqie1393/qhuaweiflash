//
//  fastbootflash.h - in-app fastboot flashing panel.
//
//  Drives a bundled fastboot.exe (QProcess) to erase/flash device partitions,
//  mirroring the manual "fastboot erase <p> / fastboot flash <p> <file>" flow.
//  A table lists partitions with Erase/Flash tick boxes and the file to flash;
//  rows are auto-filled from a scanned firmware folder and from the raw images
//  the Raw Partition feature writes next to the program.
//
#ifndef _FASTBOOTFLASH_H
#define _FASTBOOTFLASH_H

#include <QtWidgets>
#include "partmap.h"       // struct partmap_entry (device "PART" map rows)

// Directory (next to the executable) where the Raw Partition feature drops the
// YAFFS2/JFFS2 images it builds, and where this panel looks for them.
QString fb_rawdir();

class fastbootflash : public QDialog {

Q_OBJECT

QString        fbexe;        // resolved path to fastboot(.exe)
QLineEdit*     fbpath;       // shows/edits that path
QTableWidget*  tbl;          // Erase | Flash | Partition | File
QPlainTextEdit* logv;        // command output
QCheckBox*     rebootchk;    // reboot when the whole run finishes
QPushButton*   flashbtn;
QPushButton*   detectbtn;

QProcess*      proc = 0;
QStringList    qargs;        // flattened queue: one entry = args joined by '\n'
QStringList    qdesc;        // human description per step
int            qidx = 0;
int            nfail = 0;     // steps that failed during the current run
bool           running = false;

// Real partition names read live from the connected device's "PART" map
// (via Detect device).  When non-empty the Partition combos offer these
// instead of the built-in kParts list, so flashing targets the partitions
// that actually exist on THIS device, not the ones from the loaded firmware.
QStringList    devparts;

QString find_fastboot();
QString guess_part(const QString& filename);
QString run_fb(const QStringList& args, int ms = 60000);   // run fastboot, return merged output
bool    have_row(const QString& part);
void    add_row(bool erase, bool flash, const QString& part, const QString& file);
void    populate();
void    run_next();
void    set_busy(bool b);
void    apply_device_map(const QList<partmap_entry>& m); // adopt device names into the panel

public:
fastbootflash(QWidget* parent=0);
~fastbootflash();

public slots:
void browse_fastboot();
void load_from_firmware();
void fmcdump_backup();
void scan_folder();
void add_file();
void remove_rows();
void detect_device();
void start_flash();
void proc_ready();
void proc_done(int code, QProcess::ExitStatus st);
};

#endif
