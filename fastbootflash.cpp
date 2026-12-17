//
//  fastbootflash.cpp - in-app fastboot flashing panel (drives bundled fastboot).
//
#include <QtWidgets>
#include "fastbootflash.h"
#include "ptable.h"        // extern ptable_list* ptable; (currently loaded firmware)
#include "partmap.h"       // partmap_entry / partmap_parse - read the device "PART" map

// columns
enum { C_ERASE=0, C_FLASH=1, C_PART=2, C_FILE=3, C_NCOL=4 };

// Known Balong fastboot partition names, offered in the Partition combo and used
// to guess a partition from a file name.  The authoritative names come from the
// on-NAND "PART" partition map read out of a real new-model bootloader
// (H155 / B315-class); a few extra names from older models are kept too so the
// combo still covers them.
static const char* kParts[] = {
  // boot loaders / binary code (each with its *bk backup)
  "m3boot","fastboot","fastbootbk","kernel","kernelbk","dts","dtsbk",
  "m3image","m3imagebk","teeos","teeosbk","trusted_fw","trusted_fwbk",
  "logo","oeminfo",
  // NV / calibration
  "nvbacklte","nvdefault","nvimg","nvdload","nvcust","nvsys","modemnvm",
  // filesystem / data
  "modem_fw","firmwares","app","webui","system","online","openee",
  "secdata","secbkdata","userdata","userbkdata","openeedata",
  "om","mlog","mobilelog","wbdata","reserve3","databak",
  // tables / misc
  "ptable","cdromiso",0
};

static bool fb_in(const QString& part, const char** L)
{
    QString q = part.toLower();
    for (int i=0; L[i]; i++) if (q == L[i]) return true;
    return false;
}

// Default tick for the Flash box, matching the proven Huawei flash recipe.
// Not flashed by default: nvdload (only holds the firmware download-id; it is
// erased to drop that id, never flashed), the other NV / oeminfo / calibration
// parts, every *bk backup, the partition table, the CD image and user data.
// Everything else (m3boot, fastboot, kernel, dts, m3image, teeos, logo,
// modem_fw, app, system, webui) is flashed.  Every box stays user-editable.
static bool fb_def_flash(const QString& part)
{
    QString p = part.toLower();
    static const char* noflash[] = {
        "nvdload","nvimg","nvsys","nvbacklte","nvdefault","nvcust","oeminfo",
        "modemnvm","ptable","cdromiso","online","openee","om","mlog",
        "mobilelog","wbdata","reserve3",0 };
    if (p.endsWith("bk")) return false;          // backup partitions
    if (p.contains("data")) return false;        // user/secure/ee data partitions
    return !fb_in(p, noflash);
}

// Default tick for the Erase box.  Erased by default: everything that gets
// flashed, plus its *bk backup and the volatile NV parts (nvimg/nvdload/nvsys)
// that must be cleared first.  Left alone: oeminfo and the per-unit NV
// (nvbacklte/nvdefault), the partition table, the CD image, user data, and
// webui (the recipe flashes webui without erasing it).
static bool fb_def_erase(const QString& part)
{
    QString p = part.toLower();
    static const char* noerase[] = {
        "nvbacklte","nvdefault","nvcust","oeminfo","modemnvm","online","openee",
        "om","mlog","mobilelog","wbdata","reserve3","webui","ptable","cdromiso",0 };
    if (p.contains("data")) return false;        // never wipe data partitions
    return !fb_in(p, noerase);
}

// ------------------------------------------------------------------
QString fb_rawdir()
{
    QString d = QCoreApplication::applicationDirPath() + "/raw_parts";
    QDir().mkpath(d);
    return d;
}

// ------------------------------------------------------------------
QString fastbootflash::find_fastboot()
{
    QSettings cfg;
    QString saved = cfg.value("/fastboot/exe").toString();
    if (!saved.isEmpty() && QFile::exists(saved)) return saved;

    QString app = QCoreApplication::applicationDirPath();
#ifdef _WIN32
    const char* cand[] = { "/fastboot.exe", "/bin/fastboot.exe",
                           "/platform-tools/fastboot.exe", 0 };
#else
    const char* cand[] = { "/fastboot", "/bin/fastboot", 0 };
#endif
    for (int i=0; cand[i]; i++)
        if (QFile::exists(app+cand[i])) return app+cand[i];

    // fall back to PATH
    QString p = QStandardPaths::findExecutable("fastboot");
    if (!p.isEmpty()) return p;
    return QString();
}

QString fastbootflash::guess_part(const QString& filename)
{
    QString n = QFileInfo(filename).fileName().toLower();
    // longest known token that appears in the name wins (so "fastbootbk"
    // beats "fastboot", "modem_fw" is matched, etc.)
    QString best;
    for (int i=0; kParts[i]; i++) {
        QString k = kParts[i];
        if (n.contains(k) && k.length() > best.length()) best = k;
    }
    return best;
}

// ------------------------------------------------------------------
fastbootflash::fastbootflash(QWidget* parent) : QDialog(parent)
{
    setWindowTitle("Fastboot flash");
    resize(760, 560);
    QVBoxLayout* v = new QVBoxLayout(this);

    // fastboot.exe path row
    QHBoxLayout* hp = new QHBoxLayout();
    hp->addWidget(new QLabel("fastboot:"));
    fbpath = new QLineEdit(this);
    fbexe = find_fastboot();
    fbpath->setText(fbexe);
    hp->addWidget(fbpath, 1);
    QPushButton* bro = new QPushButton("Browse...", this);
    connect(bro, SIGNAL(clicked()), this, SLOT(browse_fastboot()));
    hp->addWidget(bro);
    detectbtn = new QPushButton("Detect device", this);
    connect(detectbtn, SIGNAL(clicked()), this, SLOT(detect_device()));
    hp->addWidget(detectbtn);
    v->addLayout(hp);

    // table
    tbl = new QTableWidget(0, C_NCOL, this);
    QStringList hdr; hdr << "Erase" << "Flash" << "Partition" << "File";
    tbl->setHorizontalHeaderLabels(hdr);
    tbl->horizontalHeader()->setSectionResizeMode(C_FILE, QHeaderView::Stretch);
    tbl->setColumnWidth(C_ERASE, 50);
    tbl->setColumnWidth(C_FLASH, 50);
    tbl->setColumnWidth(C_PART, 130);
    tbl->setSelectionBehavior(QAbstractItemView::SelectRows);
    v->addWidget(tbl, 1);

    // row-management buttons
    QHBoxLayout* hb = new QHBoxLayout();
    QPushButton* fromfw = new QPushButton("Load from firmware", this);
    fromfw->setToolTip("Pull the binary partitions (kernel, dts, m3boot, ...) "
                       "straight from the firmware loaded in the editor.\n"
                       "Filesystem partitions (app/system/webui/modem) are left "
                       "to the YAFFS2/JFFS2 images you build.");
    connect(fromfw, SIGNAL(clicked()), this, SLOT(load_from_firmware()));
    hb->addWidget(fromfw);
    QPushButton* scan = new QPushButton("Scan firmware folder...", this);
    connect(scan, SIGNAL(clicked()), this, SLOT(scan_folder()));
    hb->addWidget(scan);
    QPushButton* addf = new QPushButton("Add file...", this);
    connect(addf, SIGNAL(clicked()), this, SLOT(add_file()));
    hb->addWidget(addf);
    QPushButton* rem = new QPushButton("Remove selected", this);
    connect(rem, SIGNAL(clicked()), this, SLOT(remove_rows()));
    hb->addWidget(rem);
    QPushButton* dump = new QPushButton("Backup (fmcdump)...", this);
    dump->setToolTip("Read NAND straight from the flash controller, including the\n"
                     "OOB/spare area (YAFFS tags) - a full raw backup. Needs a loader\n"
                     "that supports 'oem fmcdump'.");
    connect(dump, SIGNAL(clicked()), this, SLOT(fmcdump_backup()));
    hb->addWidget(dump);
    hb->addStretch(1);
    rebootchk = new QCheckBox("Reboot when finished", this);
    hb->addWidget(rebootchk);
    v->addLayout(hb);

    // log
    logv = new QPlainTextEdit(this);
    logv->setReadOnly(true);
    logv->setMaximumBlockCount(5000);
    QFont mono("monospace"); mono.setStyleHint(QFont::TypeWriter);
    logv->setFont(mono);
    v->addWidget(logv, 1);

    // action row
    QHBoxLayout* ha = new QHBoxLayout();
    ha->addStretch(1);
    flashbtn = new QPushButton("Flash selected", this);
    connect(flashbtn, SIGNAL(clicked()), this, SLOT(start_flash()));
    ha->addWidget(flashbtn);
    QPushButton* close = new QPushButton("Close", this);
    connect(close, SIGNAL(clicked()), this, SLOT(reject()));
    ha->addWidget(close);
    v->addLayout(ha);

    populate();
    // auto-pull the binary partitions from the firmware currently open in the
    // editor (skips anything already listed from raw_parts).
    if (ptable && ptable->index() > 0) load_from_firmware();

    if (fbexe.isEmpty())
        logv->appendPlainText("fastboot not found next to the program or on PATH - "
                              "click Browse and point to fastboot(.exe).");
    else
        logv->appendPlainText("Using fastboot: " + fbexe);
    logv->appendPlainText("Raw images folder: " + fb_rawdir());
}

fastbootflash::~fastbootflash()
{
    if (proc) { proc->kill(); proc->waitForFinished(500); delete proc; }
}

// ------------------------------------------------------------------
void fastbootflash::add_row(bool erase, bool flash, const QString& part, const QString& file)
{
    int r = tbl->rowCount();
    tbl->insertRow(r);

    QTableWidgetItem* e = new QTableWidgetItem();
    e->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled);
    e->setCheckState(erase ? Qt::Checked : Qt::Unchecked);
    tbl->setItem(r, C_ERASE, e);

    QTableWidgetItem* f = new QTableWidgetItem();
    f->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled);
    f->setCheckState(flash ? Qt::Checked : Qt::Unchecked);
    tbl->setItem(r, C_FLASH, f);

    QComboBox* cb = new QComboBox(tbl);
    cb->setEditable(true);
    if (!devparts.isEmpty())
        cb->addItems(devparts);                 // real on-device names (Detect)
    else
        for (int i=0; kParts[i]; i++) cb->addItem(kParts[i]);
    cb->setCurrentText(part);
    tbl->setCellWidget(r, C_PART, cb);

    QTableWidgetItem* fi = new QTableWidgetItem(file);
    tbl->setItem(r, C_FILE, fi);
}

// Fill from the raw_parts folder (images the Raw Partition feature wrote).
void fastbootflash::populate()
{
    QDir d(fb_rawdir());
    QStringList files = d.entryList(QStringList() << "*.yaffs2" << "*.jffs2" << "*.img" << "*.bin",
                                    QDir::Files, QDir::Name);
    for (const QString& fn : files) {
        QString full = d.absoluteFilePath(fn);
        QString part = guess_part(fn);
        add_row(fb_def_erase(part), fb_def_flash(part), part, full);
    }
}

// Is there already a row for this fastboot partition name?
bool fastbootflash::have_row(const QString& part)
{
    QString p = part.trimmed().toLower();
    if (p.isEmpty()) return false;
    for (int r=0; r<tbl->rowCount(); r++) {
        QComboBox* cb = qobject_cast<QComboBox*>(tbl->cellWidget(r, C_PART));
        if (cb && cb->currentText().trimmed().toLower() == p) return true;
    }
    return false;
}

// Pull partitions straight out of the firmware loaded in the editor.
// Binary partitions (kernel, dts, m3boot, m3image, fastboot, teeos, logo, ...)
// are written raw (header-less, already-decompressed) to raw_parts and added
// as flash rows.  The editable filesystem partitions (CPIO) are skipped - the
// user rebuilds those with the Raw Partition (YAFFS2/JFFS2) feature.  Default
// Erase/Flash ticks follow the proven Huawei recipe (fb_def_erase/flash), but
// every box stays editable so the user picks exactly what to erase and flash.
// The common erase-only backups (fastbootbk/kernelbk/dtsbk/m3imagebk/teeosbk)
// and volatile NV (nvimg/nvsys) are appended so they can be selected too.
void fastbootflash::load_from_firmware()
{
    if (!ptable || ptable->index() == 0) {
        logv->appendPlainText("No firmware is loaded in the editor - open a "
                              "firmware file first, or use Add file / Scan.");
        return;
    }

    QString dir = fb_rawdir();
    int added = 0, skipped_fs = 0;

    for (int n=0; n<ptable->index(); n++) {
        QString pname = QString::fromLatin1((const char*)ptable->name(n)).trimmed();
        QString part  = guess_part(pname);
        if (part.isEmpty()) {
            // no known token - offer the firmware's own name (cleaned up),
            // user can edit it in the combo before flashing.
            part = pname.toLower();
            part.remove(QRegExp("_r?\\d+$"));   // drop a trailing _R11 / _11 tag
        }

        // editable filesystem partitions are rebuilt by the user as YAFFS2/JFFS2
        if (ptable->ptype(n) == part_cpio) {
            skipped_fs++;
            if (!have_row(part))
                logv->appendPlainText(QString("  %1: filesystem partition - build "
                      "it with Raw Partition (YAFFS2/JFFS2), not flashed raw.")
                      .arg(pname));
            continue;
        }

        if (have_row(part)) continue;    // already listed (e.g. a built image)

        // dump the raw, header-less, decompressed partition image
        QString out = QString("%1/%2.img").arg(dir, part);
        QFile f(out);
        if (!f.open(QIODevice::WriteOnly)) {
            logv->appendPlainText("  cannot write " + out);
            continue;
        }
        const char* p = (const char*)ptable->iptr(n);
        uint32_t    sz = ptable->psize(n);
        if (p && sz) f.write(p, sz);
        f.close();

        add_row(fb_def_erase(part), fb_def_flash(part), part, out);
        added++;
    }

    // append the common erase-only partitions the recipe wipes but never
    // flashes: each flashed partition's *bk backup, plus the volatile NV.
    // They have no file (erase needs none); a failed erase is non-fatal so a
    // model that lacks one simply skips it.
    const char* eonly[] = { "fastbootbk","kernelbk","dtsbk","m3imagebk",
                            "teeosbk","trusted_fwbk","nvimg","nvsys", 0 };
    int added_e = 0;
    for (int i=0; eonly[i]; i++) {
        if (have_row(eonly[i])) continue;
        add_row(true, false, eonly[i], QString());   // erase ticked, no flash
        added_e++;
    }

    logv->appendPlainText(QString("Loaded %1 binary partition(s) from firmware, "
          "%2 filesystem partition(s) skipped (build those as YAFFS2/JFFS2), "
          "%3 erase-only backup/NV row(s) added.\nDefault ticks match the proven "
          "flash recipe - adjust the Erase/Flash boxes as you like, then Flash "
          "selected.")
          .arg(added).arg(skipped_fs).arg(added_e));
}

// ------------------------------------------------------------------
void fastbootflash::browse_fastboot()
{
#ifdef _WIN32
    QString filt = "fastboot (fastboot.exe);;All files (*)";
#else
    QString filt = "fastboot (fastboot);;All files (*)";
#endif
    QString fn = QFileDialog::getOpenFileName(this, "Locate fastboot", QString(), filt);
    if (fn.isEmpty()) return;
    fbexe = fn; fbpath->setText(fn);
    QSettings cfg; cfg.setValue("/fastboot/exe", fn);
    logv->appendPlainText("Using fastboot: " + fbexe);
}

void fastbootflash::scan_folder()
{
    QString dir = QFileDialog::getExistingDirectory(this, "Select firmware folder");
    if (dir.isEmpty()) return;
    QDir d(dir);
    QStringList files = d.entryList(QStringList() << "*.bin" << "*.img" << "*.yaffs2"
                                    << "*.jffs2" << "*.y2064" << "*.mbn",
                                    QDir::Files, QDir::Name);
    int added = 0;
    for (const QString& fn : files) {
        QString part = guess_part(fn);
        if (part.isEmpty()) continue;          // skip files we cannot map
        add_row(fb_def_erase(part), fb_def_flash(part), part, d.absoluteFilePath(fn));
        added++;
    }
    logv->appendPlainText(QString("Scanned %1 - added %2 matched file(s). "
                                  "Check the partition names and tick boxes before flashing.")
                          .arg(dir).arg(added));
}

void fastbootflash::add_file()
{
    QStringList fns = QFileDialog::getOpenFileNames(this, "Add image file(s)");
    for (const QString& fn : fns) {
        QString part = guess_part(fn);
        add_row(fb_def_erase(part), fb_def_flash(part), part, fn);
    }
}

void fastbootflash::remove_rows()
{
    QList<int> rows;
    for (QModelIndex ix : tbl->selectionModel()->selectedRows()) rows << ix.row();
    std::sort(rows.begin(), rows.end(), std::greater<int>());
    for (int r : rows) tbl->removeRow(r);
}

// ------------------------------------------------------------------
// Adopt a device partition map (read live from the connected device) into the
// panel: the Partition combos start offering the device's real names, and any
// existing row whose partition is NOT on the device is flagged (red file cell
// + tooltip) so it is not flashed to a partition that does not exist here.
void fastbootflash::apply_device_map(const QList<partmap_entry>& m)
{
    if (m.isEmpty()) return;

    devparts.clear();
    QSet<QString> ondev;
    for (const partmap_entry& e : m) {
        QString n = e.name.trimmed();
        if (n.isEmpty()) continue;
        devparts << n;
        ondev.insert(n.toLower());
    }

    // remember the file already set for each partition, so a rebuild keeps it
    QMap<QString,QString> oldfile;
    for (int r=0; r<tbl->rowCount(); r++) {
        QComboBox* cb = qobject_cast<QComboBox*>(tbl->cellWidget(r, C_PART));
        QTableWidgetItem* fi = tbl->item(r, C_FILE);
        if (cb && fi && !cb->currentText().trimmed().isEmpty() && !fi->text().isEmpty())
            oldfile.insert(cb->currentText().trimmed().toLower(), fi->text());
    }

    // Offer to rebuild the whole list from the device: one row per device
    // partition, so Erase/Flash is chosen exactly against what is on THIS unit.
    QMessageBox::StandardButton a = QMessageBox::question(this, "Apply device map",
        QString("Rebuild the partition list from the device (%1 partitions)?\n\n"
                "Yes  - replace the rows with the device's partitions (files you\n"
                "       already picked are kept for matching names), then tick\n"
                "       Erase / Flash on the ones you want.\n"
                "No   - keep the current rows, just load the device names into the\n"
                "       dropdowns and flag rows that are not on this device.")
            .arg(devparts.size()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);

    if (a == QMessageBox::Yes) {
        tbl->setRowCount(0);
        for (const partmap_entry& e : m) {
            QString n = e.name.trimmed();
            if (n.isEmpty()) continue;
            add_row(fb_def_erase(n), fb_def_flash(n), n, oldfile.value(n.toLower()));
        }
        logv->appendPlainText(QString("Partition list rebuilt from the device: "
            "%1 partition(s). Tick Erase / Flash as needed, add files to flash.")
            .arg(devparts.size()));
        return;
    }

    // "No" path: refresh every existing combo, flag rows not on the device.
    int flagged = 0;
    for (int r=0; r<tbl->rowCount(); r++) {
        QComboBox* cb = qobject_cast<QComboBox*>(tbl->cellWidget(r, C_PART));
        if (!cb) continue;
        QString cur = cb->currentText().trimmed();
        cb->blockSignals(true);
        cb->clear();
        cb->addItems(devparts);
        cb->setCurrentText(cur);
        cb->blockSignals(false);

        QTableWidgetItem* fi = tbl->item(r, C_FILE);
        bool known = cur.isEmpty() || ondev.contains(cur.toLower());
        if (fi) {
            if (!known) {
                fi->setForeground(Qt::red);
                fi->setToolTip("'" + cur + "' is NOT in the device partition map - "
                               "it will not flash. Pick a real partition.");
                flagged++;
            } else {
                fi->setForeground(QBrush());
                fi->setToolTip(QString());
            }
        }
    }

    logv->appendPlainText(QString("Device partition map adopted: %1 partition(s). "
        "The Partition dropdowns now list the device's real names.")
        .arg(devparts.size()));
    if (flagged)
        logv->appendPlainText(QString("  %1 row(s) use a name that is NOT on this "
            "device (shown in red) - they will not flash until corrected.").arg(flagged));

    // cross-check against the firmware loaded in the editor, if any
    if (ptable && ptable->index() > 0) {
        int miss = 0;
        for (int n=0; n<ptable->index(); n++) {
            QString pn = QString::fromLatin1((const char*)ptable->name(n)).trimmed().toLower();
            pn.remove(QRegExp("_r?\\d+$"));
            if (!pn.isEmpty() && !ondev.contains(pn)) miss++;
        }
        if (miss)
            logv->appendPlainText(QString("  note: %1 partition(s) in the loaded "
                "firmware are not on this device - the firmware may be a different "
                "model.").arg(miss));
    }
}

// Parse a raw dump (fmcdump output or a loader dump file) for the "PART" map.
static int fb_parse_partfile(const QString& path, QList<partmap_entry>& out)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return -1;
    QByteArray b = f.read(64u*1024*1024);        // cap at 64 MB, PART sits early
    f.close();
    if (b.isEmpty()) return -1;
    return partmap_parse((const uint8_t*)b.constData(), (uint32_t)b.size(), out);
}

// Parse the TEXT partition table printed by tools like "fbrflash -m":
//
//   ## ----- NAME ----- start  len  loadsize loadaddr  entry   flags    type    count
//   00 m3boot              0     4  00000000 00000000 00000000 00004000 00000101 00000000
//   01 fastboot            4     8  00000000 afcff000 afcff000 00004000 00000102 00000000
//   ...
//
// start/len are in flash-block units (0x20000 = 128 KB); the low bit of the
// flags field marks a filesystem partition.  Returns the number of rows parsed.
static int fb_parse_parttext(const QString& text, QList<partmap_entry>& out)
{
    out.clear();
    // index  name  start  len  loadsize loadaddr entry flags type count   (all hex except index)
    QRegExp rx("^\\s*\\d+\\s+(\\S+)\\s+([0-9a-fA-F]+)\\s+([0-9a-fA-F]+)\\s+"
               "[0-9a-fA-F]+\\s+[0-9a-fA-F]+\\s+[0-9a-fA-F]+\\s+([0-9a-fA-F]+)\\s+"
               "[0-9a-fA-F]+\\s+[0-9a-fA-F]+\\s*$");
    const quint64 BLK = 0x20000;                 // 128 KB flash block
    for (const QString& lnRaw : text.split('\n')) {
        QString ln = lnRaw;
        ln.remove('\r');
        if (rx.indexIn(ln) < 0) continue;
        QString name = rx.cap(1);
        if (name.compare("NAME", Qt::CaseInsensitive) == 0) continue;  // header row
        bool ok1, ok2, ok3;
        quint64 st  = rx.cap(2).toULongLong(&ok1, 16);
        quint64 len = rx.cap(3).toULongLong(&ok2, 16);
        quint64 fl  = rx.cap(4).toULongLong(&ok3, 16);
        if (!ok1 || !ok2) continue;
        partmap_entry e;
        e.name  = name;
        e.start = (uint32_t)(st  * BLK);
        e.size  = (uint32_t)(len * BLK);
        e.flag  = (ok3 && (fl & 1)) ? 2 : 0;     // low flags bit => filesystem
        out << e;
    }
    return out.size();
}

// ------------------------------------------------------------------
void fastbootflash::detect_device()
{
    if (running) return;
    fbexe = fbpath->text().trimmed();
    if (fbexe.isEmpty() || !QFile::exists(fbexe)) {
        QMessageBox::warning(this, "Fastboot", "fastboot not set. Click Browse.");
        return;
    }

    // first, who is connected
    logv->appendPlainText("\n$ fastboot devices");
    {
        QProcess p;
        p.start(fbexe, QStringList() << "devices");
        if (p.waitForStarted(3000)) {
            p.waitForFinished(8000);
            QString out = QString::fromLocal8Bit(p.readAllStandardOutput())
                        + QString::fromLocal8Bit(p.readAllStandardError());
            out = out.trimmed();
            logv->appendPlainText(out.isEmpty() ? "(no device in fastboot mode)" : out);
        } else {
            logv->appendPlainText("(could not start fastboot)");
        }
    }

    // Dialog: read the device's real partition map, two ways.
    QDialog dlg(this);
    dlg.setWindowTitle("Detect device partition map");
    QVBoxLayout* v = new QVBoxLayout(&dlg);
    v->addWidget(new QLabel(
        "Read the partition map straight off the connected device, so the panel\n"
        "uses the partitions that really exist on THIS unit (not the loaded firmware).\n"
        "Try both methods - whichever returns a valid \"PART\" map is the right one.", &dlg));

    // --- Method A: oem fmcdump ---
    QGroupBox* ga = new QGroupBox("Method A - read via loader 'oem fmcdump'", &dlg);
    QGridLayout* la = new QGridLayout(ga);
    la->addWidget(new QLabel("dump range  start:length", ga), 0, 0);
    QLineEdit* rng = new QLineEdit("0:400000", ga);   // from offset 0, ~4 MB window
    rng->setToolTip("Passed to 'oem fmcdump d:<start>:<length>'. The PART table sits\n"
                    "inside the fastboot partition near the start of NAND; a few MB\n"
                    "from 0 normally covers it. Units are the loader's (try as shown,\n"
                    "then larger if nothing is found).");
    la->addWidget(rng, 0, 1);
    QPushButton* runA = new QPushButton("Dump && parse (A)", ga);
    la->addWidget(runA, 0, 2);
    v->addWidget(ga);

    // --- Method B: external balong usb loader (e.g. fbrflash -m) ---
    QGroupBox* gb = new QGroupBox("Method B - external loader (e.g. fbrflash -m)", &dlg);
    QGridLayout* lb = new QGridLayout(gb);
    lb->addWidget(new QLabel("loader command", gb), 0, 0);
    QLineEdit* cmd = new QLineEdit(gb);
    // Prefer a bundled fbrflash shipped next to the program; fall back to a
    // common location so the field is still useful if it is not bundled yet.
    QString appdir = QCoreApplication::applicationDirPath();
    QStringList cand;
    cand << appdir + "/fbrflash.exe"
         << appdir + "/FBRFLASH/fbrflash.exe"
         << appdir + "/fbrflash/fbrflash.exe"
         << appdir + "/fbrflash";                 // Linux build name
    QString fbr;
    for (const QString& c : cand) if (QFile::exists(c)) { fbr = c; break; }
    if (fbr.isEmpty()) fbr = "C:/3.web ui/FBRFLASH/fbrflash.exe";
    cmd->setText("\"" + fbr + "\" -m");
    cmd->setPlaceholderText("e.g.  C:/tools/FBRFLASH/fbrflash.exe -m");
    cmd->setToolTip("Your proven loader tool and its 'read map' switch (the \"-m\" method).\n"
                    "fbrflash -m prints the partition table as text - it is parsed directly.\n"
                    "For a tool that writes a raw dump file instead, put %OUT% where the file\n"
                    "path should go and that file is scanned for a 'PART' block.\n"
                    "The device must already be in fastboot/loader mode (boot-pin + loader).");
    lb->addWidget(cmd, 0, 1, 1, 2);
    QPushButton* runB = new QPushButton("Run && parse (B)", gb);
    lb->addWidget(runB, 1, 2);
    v->addWidget(gb);

    // --- results ---
    QTableWidget* res = new QTableWidget(0, 4, &dlg);
    res->setHorizontalHeaderLabels(QStringList() << "Partition" << "Start" << "Size" << "Type");
    res->horizontalHeader()->setStretchLastSection(true);
    res->setEditTriggers(QAbstractItemView::NoEditTriggers);
    v->addWidget(res, 1);

    QList<partmap_entry> found;
    auto show_res = [&](const QList<partmap_entry>& m){
        res->setRowCount(0);
        for (const partmap_entry& e : m) {
            int r = res->rowCount(); res->insertRow(r);
            res->setItem(r,0,new QTableWidgetItem(e.name));
            res->setItem(r,1,new QTableWidgetItem(QString("0x%1").arg(e.start,0,16)));
            res->setItem(r,2,new QTableWidgetItem(QString("0x%1 (%2 MB)")
                             .arg(e.size,0,16).arg(e.size/1048576.0,0,'f',2)));
            res->setItem(r,3,new QTableWidgetItem(e.flag==2 ? "filesystem" : "binary"));
        }
    };

    QPushButton* apply = new QPushButton("Apply to panel", &dlg);
    apply->setEnabled(false);
    QPushButton* close = new QPushButton("Close", &dlg);
    QHBoxLayout* hb = new QHBoxLayout; hb->addWidget(apply); hb->addStretch(); hb->addWidget(close);
    v->addLayout(hb);

    connect(runA, &QPushButton::clicked, [&](){
        found.clear();
        QString a = rng->text().trimmed();
        if (a.isEmpty()) a = "0:400000";
        QString tmp = QDir::temp().absoluteFilePath("qhf_devmap.bin");
        QFile::remove(tmp);
        run_fb(QStringList() << "oem" << "fmcdump" << ("d:" + a), 600000);
        run_fb(QStringList() << "get_staged" << tmp, 120000);
        if (!QFile::exists(tmp) || QFileInfo(tmp).size()==0) {
            logv->appendPlainText("  (no data staged - the loader may not support "
                                  "'oem fmcdump', or the range is wrong)");
            return;
        }
        if (fb_parse_partfile(tmp, found) < 0 || found.isEmpty()) {
            logv->appendPlainText("  no 'PART' table in the dump - try a larger range "
                                  "(e.g. 0:800000).");
            return;
        }
        logv->appendPlainText(QString("  PART map found: %1 partition(s).").arg(found.size()));
        show_res(found); apply->setEnabled(true);
    });

    connect(runB, &QPushButton::clicked, [&](){
        found.clear();
        QString c = cmd->text().trimmed();
        if (c.isEmpty()) { logv->appendPlainText("  enter the loader command first."); return; }
        QString tmp = QDir::temp().absoluteFilePath("qhf_devmap_b.bin");
        QFile::remove(tmp);
        bool usesOut = c.contains("%OUT%");
        c.replace("%OUT%", "\"" + tmp + "\"");
        logv->appendPlainText("$ " + c);

        // split the command, honouring quotes, and run from the tool's own
        // folder so it can find its loader files next to the exe.
        QStringList parts = QProcess::splitCommand(c);
        QProcess p; p.setProcessChannelMode(QProcess::MergedChannels);
        if (!parts.isEmpty()) {
            QString prog = parts.takeFirst();
            QFileInfo fi(prog);
            if (fi.exists()) p.setWorkingDirectory(fi.absolutePath());
            p.start(prog, parts);
        } else {
            p.start(c);
        }
        if (!p.waitForStarted(5000)) { logv->appendPlainText("  (could not start loader)"); return; }
        p.waitForFinished(600000);
        QString sout = QString::fromLocal8Bit(p.readAll());
        if (!sout.trimmed().isEmpty()) logv->appendPlainText(sout.trimmed());

        // 1) a text table (fbrflash -m and similar) printed to stdout
        if (fb_parse_parttext(sout, found) > 0) {
            logv->appendPlainText(QString("  partition table parsed from loader output: "
                                          "%1 partition(s).").arg(found.size()));
            show_res(found); apply->setEnabled(true);
            return;
        }
        // 2) a raw dump file the tool wrote, or its stdout as raw bytes
        QString scanfile;
        if (usesOut && QFile::exists(tmp) && QFileInfo(tmp).size()>0) scanfile = tmp;
        else {
            QString so = QDir::temp().absoluteFilePath("qhf_devmap_b_out.bin");
            QFile of(so); if (of.open(QIODevice::WriteOnly)) { of.write(sout.toLatin1()); of.close(); scanfile = so; }
        }
        if (scanfile.isEmpty() || fb_parse_partfile(scanfile, found) < 0 || found.isEmpty()) {
            logv->appendPlainText("  no partition table in the loader output/file. Make sure the\n"
                                  "  device is in loader/fastboot mode and the command prints or\n"
                                  "  dumps the map (e.g. fbrflash -m).");
            return;
        }
        logv->appendPlainText(QString("  PART map found: %1 partition(s).").arg(found.size()));
        show_res(found); apply->setEnabled(true);
    });

    connect(apply, &QPushButton::clicked, [&](){ apply_device_map(found); dlg.accept(); });
    connect(close, &QPushButton::clicked, [&](){ dlg.reject(); });

    dlg.resize(620, 560);
    dlg.exec();
}

// ------------------------------------------------------------------
// Run one fastboot command synchronously, echo its output to the log.
QString fastbootflash::run_fb(const QStringList& args, int ms)
{
    logv->appendPlainText("$ fastboot " + args.join(' '));
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(fbexe, args);
    if (!p.waitForStarted(5000)) { logv->appendPlainText("(could not start fastboot)"); return QString(); }
    p.waitForFinished(ms);
    QString out = QString::fromLocal8Bit(p.readAll());
    if (!out.trimmed().isEmpty()) logv->appendPlainText(out.trimmed());
    QCoreApplication::processEvents();
    return out;
}

// fmcdump backup: read NAND (optionally with the OOB/spare area that holds the
// YAFFS tags) straight from the flash controller, via a loader that supports
// "oem fmcdump", and pull the staged data to a file.
void fastbootflash::fmcdump_backup()
{
    if (running) return;
    fbexe = fbpath->text().trimmed();
    if (fbexe.isEmpty() || !QFile::exists(fbexe)) {
        QMessageBox::warning(this, "Fastboot", "fastboot not set. Click Browse and select fastboot(.exe).");
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle("Backup via fmcdump (raw + spare)");
    QVBoxLayout* v = new QVBoxLayout(&dlg);
    v->addWidget(new QLabel(
        "Reads NAND straight from the flash controller, including the OOB/spare\n"
        "area (where YAFFS2 tags live) - a full raw backup normal fastboot\n"
        "cannot make. The device must be in fastboot on a loader that supports\n"
        "'oem fmcdump'. Experimental: the exact command is shown in the log.", &dlg));

    QHBoxLayout* hm = new QHBoxLayout();
    QRadioButton* ro = new QRadioButton("data + spare  (o)", &dlg); ro->setChecked(true);
    QRadioButton* rd = new QRadioButton("data only  (d)", &dlg);
    hm->addWidget(ro); hm->addWidget(rd); hm->addStretch(1);
    v->addLayout(hm);

    QHBoxLayout* ha = new QHBoxLayout();
    ha->addWidget(new QLabel("offset:length", &dlg));
    QLineEdit* arg = new QLineEdit("0:1000", &dlg);
    arg->setToolTip("As in the loader docs, e.g. 0:1000  (start:count). Use the sizes "
                    "from Detect to work out a full-partition range.");
    ha->addWidget(arg, 1);
    v->addLayout(ha);

    QLabel* sizes = new QLabel("page / spare size: (click Detect)", &dlg);
    v->addWidget(sizes);
    QPushButton* det = new QPushButton("Detect page / spare size", &dlg);
    v->addWidget(det);

    QHBoxLayout* ho = new QHBoxLayout();
    ho->addWidget(new QLabel("Save to", &dlg));
    QLineEdit* outf = new QLineEdit(fb_rawdir() + "/fmcdump.bin", &dlg);
    ho->addWidget(outf, 1);
    QPushButton* bro = new QPushButton("...", &dlg);
    ho->addWidget(bro);
    v->addLayout(ho);

    QHBoxLayout* hb = new QHBoxLayout();
    hb->addStretch(1);
    QPushButton* run = new QPushButton("Dump", &dlg);
    QPushButton* cls = new QPushButton("Close", &dlg);
    hb->addWidget(run); hb->addWidget(cls);
    v->addLayout(hb);

    connect(bro, &QPushButton::clicked, [&]() {
        QString f = QFileDialog::getSaveFileName(&dlg, "Save dump", outf->text(), "bin (*.bin);;All files (*)");
        if (!f.isEmpty()) outf->setText(f);
    });
    connect(det, &QPushButton::clicked, [&]() {
        QString ps = run_fb(QStringList() << "getvar" << "pagesize");
        QString sp = run_fb(QStringList() << "getvar" << "sparesize");
        auto first = [](const QString& s){ return s.section('\n', 0, 0).trimmed(); };
        sizes->setText("page: " + first(ps) + "    spare: " + first(sp));
    });
    connect(cls, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(run, &QPushButton::clicked, [&]() {
        QString mode = ro->isChecked() ? "o" : "d";
        QString a = arg->text().trimmed();
        if (a.isEmpty()) { QMessageBox::warning(&dlg, "fmcdump", "Enter offset:length."); return; }
        QString out = outf->text().trimmed();
        logv->appendPlainText("\n===== fmcdump backup =====");
        run_fb(QStringList() << "oem" << "fmcdump" << (mode + ":" + a), 600000);
        // pull whatever the loader staged
        run_fb(QStringList() << "get_staged" << out, 600000);
        if (QFile::exists(out) && QFileInfo(out).size() > 0)
            logv->appendPlainText(QString("Saved %1 (%2 bytes).").arg(out).arg(QFileInfo(out).size()));
        else
            logv->appendPlainText("No staged data pulled. This loader may return fmcdump "
                                  "data another way - check the output above and adjust.");
    });

    dlg.exec();
}

// ------------------------------------------------------------------
void fastbootflash::set_busy(bool b)
{
    running = b;
    flashbtn->setEnabled(!b);
    detectbtn->setEnabled(!b);
    tbl->setEnabled(!b);
}

void fastbootflash::start_flash()
{
    if (running) return;
    fbexe = fbpath->text().trimmed();
    if (fbexe.isEmpty() || !QFile::exists(fbexe)) {
        QMessageBox::warning(this, "Fastboot", "fastboot not set. Click Browse and select fastboot(.exe).");
        return;
    }

    qargs.clear(); qdesc.clear();

    // pass 1: all ticked erases
    for (int r=0; r<tbl->rowCount(); r++) {
        if (tbl->item(r,C_ERASE)->checkState()!=Qt::Checked) continue;
        QComboBox* cb = qobject_cast<QComboBox*>(tbl->cellWidget(r,C_PART));
        QString part = cb ? cb->currentText().trimmed() : QString();
        if (part.isEmpty()) continue;
        qargs << ("erase\n"+part);
        qdesc << ("erase "+part);
    }
    // pass 2: all ticked flashes (that have a file)
    for (int r=0; r<tbl->rowCount(); r++) {
        if (tbl->item(r,C_FLASH)->checkState()!=Qt::Checked) continue;
        QComboBox* cb = qobject_cast<QComboBox*>(tbl->cellWidget(r,C_PART));
        QString part = cb ? cb->currentText().trimmed() : QString();
        QString file = tbl->item(r,C_FILE) ? tbl->item(r,C_FILE)->text().trimmed() : QString();
        if (part.isEmpty() || file.isEmpty()) continue;
        if (!QFile::exists(file)) { logv->appendPlainText("SKIP flash "+part+": file not found "+file); continue; }
        qargs << ("flash\n"+part+"\n"+file);
        qdesc << ("flash "+part+"  <-  "+QFileInfo(file).fileName());
    }
    if (rebootchk->isChecked()) { qargs << "reboot"; qdesc << "reboot"; }

    if (qargs.isEmpty()) {
        QMessageBox::information(this, "Fastboot", "Nothing selected to erase or flash.");
        return;
    }

    QString plan = "About to run:\n\n";
    for (const QString& d : qdesc) plan += "  fastboot " + d + "\n";
    plan += "\nMake sure the device is in fastboot mode. Continue?";
    if (QMessageBox::question(this, "Fastboot flash", plan,
        QMessageBox::Ok|QMessageBox::Cancel) != QMessageBox::Ok) return;

    qidx = 0;
    nfail = 0;
    set_busy(true);
    logv->appendPlainText("\n===== flashing started =====");
    run_next();
}

void fastbootflash::run_next()
{
    if (qidx >= qargs.size()) {
        if (nfail)
            logv->appendPlainText(QString("===== finished: %1 step(s) failed "
                  "(see above) =====").arg(nfail));
        else
            logv->appendPlainText("===== all steps finished OK =====");
        set_busy(false);
        return;
    }
    QStringList args = qargs.at(qidx).split('\n');
    logv->appendPlainText("\n$ fastboot " + qdesc.at(qidx));

    if (proc) { delete proc; proc=0; }
    proc = new QProcess(this);
    proc->setProcessChannelMode(QProcess::MergedChannels);
    connect(proc, SIGNAL(readyRead()), this, SLOT(proc_ready()));
    connect(proc, SIGNAL(finished(int,QProcess::ExitStatus)),
            this, SLOT(proc_done(int,QProcess::ExitStatus)));
    proc->start(fbexe, args);
    if (!proc->waitForStarted(5000)) {
        logv->appendPlainText("ERROR: could not start fastboot");
        set_busy(false);
    }
}

void fastbootflash::proc_ready()
{
    if (!proc) return;
    QString out = QString::fromLocal8Bit(proc->readAll());
    if (!out.isEmpty()) logv->moveCursor(QTextCursor::End),
                        logv->insertPlainText(out),
                        logv->moveCursor(QTextCursor::End);
}

void fastbootflash::proc_done(int code, QProcess::ExitStatus st)
{
    proc_ready();
    if (st != QProcess::NormalExit || code != 0) {
        nfail++;
        bool isErase = qidx < qdesc.size() && qdesc.at(qidx).startsWith("erase ");
        if (isErase) {
            // a missing backup/NV partition just fails its erase - keep going,
            // exactly like running the commands one by one from a .bat file.
            logv->appendPlainText(QString("** %1 failed (exit %2) - skipping, "
                  "continuing. **").arg(qdesc.at(qidx)).arg(code));
        } else {
            // a flash (or reboot) failure is serious - stop so the user can look.
            logv->appendPlainText(QString("** %1 failed (exit %2) - stopping. **")
                  .arg(qidx < qdesc.size() ? qdesc.at(qidx) : QString("step")).arg(code));
            set_busy(false);
            return;
        }
    }
    qidx++;
    run_next();
}
