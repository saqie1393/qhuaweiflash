//
//  fastbootflash.cpp - in-app fastboot flashing panel (drives bundled fastboot).
//
#include <QtWidgets>
#include "fastbootflash.h"

// columns
enum { C_ERASE=0, C_FLASH=1, C_PART=2, C_FILE=3, C_NCOL=4 };

// Known Balong fastboot partition names, offered in the Partition combo and used
// to guess a partition from a file name.
static const char* kParts[] = {
  "m3boot","fastboot","fastbootbk","nvdload","nvsys","nvimg","nvbacklte",
  "nvdefault","oeminfo","kernel","kernelbk","dts","dtsbk","m3image","m3imagebk",
  "teeos","teeosbk","modem_fw","logo","app","system","webui","online",
  "userdata","wbdata","reserve3","om","databak","mobilelog",0
};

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
    QPushButton* scan = new QPushButton("Scan firmware folder...", this);
    connect(scan, SIGNAL(clicked()), this, SLOT(scan_folder()));
    hb->addWidget(scan);
    QPushButton* addf = new QPushButton("Add file...", this);
    connect(addf, SIGNAL(clicked()), this, SLOT(add_file()));
    hb->addWidget(addf);
    QPushButton* rem = new QPushButton("Remove selected", this);
    connect(rem, SIGNAL(clicked()), this, SLOT(remove_rows()));
    hb->addWidget(rem);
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
        add_row(true, true, part, full);
    }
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
        add_row(true, true, part, d.absoluteFilePath(fn));
        added++;
    }
    logv->appendPlainText(QString("Scanned %1 - added %2 matched file(s). "
                                  "Check the partition names and tick boxes before flashing.")
                          .arg(dir).arg(added));
}

void fastbootflash::add_file()
{
    QStringList fns = QFileDialog::getOpenFileNames(this, "Add image file(s)");
    for (const QString& fn : fns)
        add_row(true, true, guess_part(fn), fn);
}

void fastbootflash::remove_rows()
{
    QList<int> rows;
    for (QModelIndex ix : tbl->selectionModel()->selectedRows()) rows << ix.row();
    std::sort(rows.begin(), rows.end(), std::greater<int>());
    for (int r : rows) tbl->removeRow(r);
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
    logv->appendPlainText("\n$ fastboot devices");
    QProcess p;
    p.start(fbexe, QStringList() << "devices");
    if (!p.waitForStarted(3000)) { logv->appendPlainText("(could not start fastboot)"); return; }
    p.waitForFinished(8000);
    QString out = QString::fromLocal8Bit(p.readAllStandardOutput())
                + QString::fromLocal8Bit(p.readAllStandardError());
    out = out.trimmed();
    logv->appendPlainText(out.isEmpty() ? "(no device in fastboot mode)" : out);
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
    set_busy(true);
    logv->appendPlainText("\n===== flashing started =====");
    run_next();
}

void fastbootflash::run_next()
{
    if (qidx >= qargs.size()) {
        logv->appendPlainText("===== all steps finished =====");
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
        logv->appendPlainText(QString("** step failed (exit %1) - stopping. **").arg(code));
        set_busy(false);
        return;
    }
    qidx++;
    run_next();
}
