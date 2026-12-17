//
//  partmap.cpp - read/show the "PART" device partition map (see partmap.h).
//
#include <QtWidgets>
#include "partmap.h"
#include "ptable.h"      // extern ptable_list* ptable; (loaded firmware)
#include <string.h>

// Record layout inside the "PART" block:
//   header: "PART"(4) + u32 + u32(count) + u32 + pad  = 40 bytes
//   record: name[16] + u32 start + u32 size + u32 flag = 28 (0x1c) bytes
//   then a trailing "PART" marker.
// All little-endian (Balong), which is also the host byte order on the
// Windows/x86 build, so a plain memcpy of each u32 is correct.

static uint32_t rd32(const uint8_t* p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

int partmap_parse(const uint8_t* buf, uint32_t size,
                  QList<partmap_entry>& out, uint32_t* found_at)
{
    out.clear();
    if (!buf || size < 44) return -1;

    for (uint32_t o = 0; o + 40 <= size; o++) {
        if (memcmp(buf + o, "PART", 4) != 0) continue;

        uint32_t count = rd32(buf + o + 8);          // partition count
        if (count < 1 || count > 120) continue;

        uint32_t base = o + 40;
        if ((uint64_t)base + (uint64_t)count * 0x1c > size) continue;

        QList<partmap_entry> tmp;
        bool ok = true;
        for (uint32_t i = 0; i < count && ok; i++) {
            const uint8_t* rec = buf + base + i * 0x1c;
            char nm[17];
            memcpy(nm, rec, 16);
            nm[16] = 0;
            int L = 0;
            for (; L < 16 && nm[L]; L++)
                if ((unsigned char)nm[L] < 0x20 || (unsigned char)nm[L] > 0x7e) { ok = false; break; }
            if (!ok || L == 0) { ok = false; break; }

            partmap_entry e;
            e.name  = QString::fromLatin1(nm);
            e.start = rd32(rec + 16);
            e.size  = rd32(rec + 20);
            e.flag  = rd32(rec + 24);
            tmp.append(e);
        }

        if (ok && (uint32_t)tmp.size() == count) {
            out = tmp;
            if (found_at) *found_at = o;
            return (int)o;
        }
    }
    return -1;
}

// ------------------------------------------------------------------
static QString sz_mb(uint32_t s)
{
    return QString::number(s / 1048576.0, 'f', (s % 1048576) ? 2 : 0) + " MB";
}

static QString map_as_text(const QList<partmap_entry>& e, const QString& src)
{
    QString t = "Device partition map\nSource: " + src + "\n\n";
    t += QString("%1  %2  %3  %4  %5\n")
            .arg("#",2).arg("partition",-14).arg("start",10)
            .arg("size",10).arg("type");
    for (int i = 0; i < e.size(); i++)
        t += QString("%1  %2  0x%3  0x%4  %5\n")
                .arg(i + 1, 2)
                .arg(e[i].name, -14)
                .arg(e[i].start, 8, 16, QChar('0'))
                .arg(e[i].size,  8, 16, QChar('0'))
                .arg(e[i].flag == 2 ? "filesystem" : "binary");
    return t;
}

// ------------------------------------------------------------------
void show_partition_map(QWidget* parent)
{
    QList<partmap_entry> ents;
    QString src;
    uint32_t at = 0;

    // 1) look inside the loaded firmware's partitions (the table lives in the
    //    fastboot / bootloader partition).
    if (ptable) {
        for (int n = 0; n < ptable->index(); n++) {
            if (partmap_parse(ptable->iptr(n), ptable->psize(n), ents, &at) >= 0) {
                src = QString("firmware partition \"%1\"  (table @ 0x%2)")
                        .arg(QString::fromLatin1((const char*)ptable->name(n)))
                        .arg(at, 0, 16);
                break;
            }
        }
    }

    // 2) fall back to a bootloader / usbloader file the user picks.
    if (ents.isEmpty()) {
        if (QMessageBox::question(parent, "Partition map",
                "No PART-format partition table was found in the loaded firmware.\n"
                "Open a bootloader / usbloader (.bin) to scan it?",
                QMessageBox::Open | QMessageBox::Cancel) != QMessageBox::Open)
            return;
        QString fn = QFileDialog::getOpenFileName(parent,
                        "Open bootloader / usbloader", QString(),
                        "bin (*.bin);;All files (*)");
        if (fn.isEmpty()) return;
        QFile f(fn);
        if (!f.open(QIODevice::ReadOnly)) {
            QMessageBox::critical(parent, "Error", "Cannot open file.");
            return;
        }
        QByteArray data = f.readAll();
        f.close();
        if (partmap_parse((const uint8_t*)data.constData(), (uint32_t)data.size(), ents, &at) < 0) {
            QMessageBox::information(parent, "Partition map",
                "No PART-format partition table found in that file.");
            return;
        }
        src = QString("%1  (table @ 0x%2)").arg(QFileInfo(fn).fileName()).arg(at, 0, 16);
    }

    // total NAND span
    uint64_t total = 0;
    for (const partmap_entry& e : ents)
        if ((uint64_t)e.start + e.size > total) total = (uint64_t)e.start + e.size;

    // ---- dialog ----
    QDialog dlg(parent);
    dlg.setWindowTitle("Device partition map");
    dlg.resize(600, 860);
    QVBoxLayout* v = new QVBoxLayout(&dlg);

    QLabel* head = new QLabel(QString("%1 partitions   -   total 0x%2 (%3)\nSource: %4")
                    .arg(ents.size())
                    .arg(total, 0, 16)
                    .arg(sz_mb((uint32_t)total))
                    .arg(src), &dlg);
    head->setWordWrap(true);
    v->addWidget(head);

    QTableWidget* tbl = new QTableWidget(ents.size(), 5, &dlg);
    QStringList hdr; hdr << "Partition" << "Start" << "Size" << "End" << "Type";
    tbl->setHorizontalHeaderLabels(hdr);
    tbl->verticalHeader()->setVisible(true);
    tbl->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tbl->setSelectionBehavior(QAbstractItemView::SelectRows);
    for (int i = 0; i < ents.size(); i++) {
        const partmap_entry& e = ents[i];
        tbl->setItem(i, 0, new QTableWidgetItem(e.name));
        tbl->setItem(i, 1, new QTableWidgetItem(QString("0x%1").arg(e.start, 8, 16, QChar('0'))));
        tbl->setItem(i, 2, new QTableWidgetItem(QString("0x%1  (%2)").arg(e.size, 8, 16, QChar('0')).arg(sz_mb(e.size))));
        tbl->setItem(i, 3, new QTableWidgetItem(QString("0x%1").arg(e.start + e.size, 8, 16, QChar('0'))));
        QTableWidgetItem* ty = new QTableWidgetItem(e.flag == 2 ? "filesystem" : "binary");
        tbl->setItem(i, 4, ty);
    }
    tbl->resizeColumnsToContents();
    tbl->horizontalHeader()->setStretchLastSection(true);
    v->addWidget(tbl, 1);

    // ---- cross-reference: name the loaded firmware's partitions ----
    // The firmware package lists partitions by numeric code; the map lists the
    // real names.  Match them: first by (normalised) name, then the leftovers
    // uniquely by size.  This turns "U0002b0000 / BalongImg" into a real name.
    if (ptable && ptable->index() > 0) {
        int nfw = ptable->index();
        QVector<bool> used(ents.size(), false);
        QVector<QString> real(nfw);
        auto norm = [](QString s){ s = s.toLower(); s.remove(QRegExp("_r?\\d+$")); return s; };

        // pass 1: exact (normalised) name match
        QVector<int> midx(nfw, -1);
        for (int n = 0; n < nfw; n++) {
            QString cn = norm(QString::fromLatin1((const char*)ptable->name(n)));
            for (int i = 0; i < ents.size(); i++)
                if (!used[i] && ents[i].name.toLower() == cn) { used[i] = true; midx[n] = i; break; }
        }
        // pass 2: unmatched -> unique size match among the still-unused entries
        for (int n = 0; n < nfw; n++) {
            if (midx[n] >= 0) { real[n] = ents[midx[n]].name; continue; }
            QStringList cand; int one = -1;
            for (int i = 0; i < ents.size(); i++)
                if (!used[i] && ents[i].size == ptable->psize(n)) { cand << ents[i].name; one = i; }
            if (cand.size() == 1) { used[one] = true; real[n] = cand[0]; }
            else if (cand.size() > 1) real[n] = "? (" + cand.join(" / ") + ")";
            else real[n] = "?";
        }

        v->addWidget(new QLabel("Loaded firmware partitions, named from the map "
                                "(by name, else uniquely by size):", &dlg));
        QTableWidget* t2 = new QTableWidget(nfw, 4, &dlg);
        QStringList h2; h2 << "Code" << "Current name" << "Size" << "Real name";
        t2->setHorizontalHeaderLabels(h2);
        t2->setEditTriggers(QAbstractItemView::NoEditTriggers);
        for (int n = 0; n < nfw; n++) {
            t2->setItem(n, 0, new QTableWidgetItem(QString("0x%1").arg(ptable->code(n), 0, 16)));
            t2->setItem(n, 1, new QTableWidgetItem(QString::fromLatin1((const char*)ptable->name(n))));
            t2->setItem(n, 2, new QTableWidgetItem(QString("0x%1").arg(ptable->psize(n), 0, 16)));
            t2->setItem(n, 3, new QTableWidgetItem(real[n]));
        }
        t2->resizeColumnsToContents();
        t2->horizontalHeader()->setStretchLastSection(true);
        v->addWidget(t2, 1);
    }

    QHBoxLayout* hb = new QHBoxLayout();
    QPushButton* save = new QPushButton("Save as text...", &dlg);
    hb->addWidget(save);
    hb->addStretch(1);
    QPushButton* close = new QPushButton("Close", &dlg);
    hb->addWidget(close);
    v->addLayout(hb);
    QObject::connect(close, &QPushButton::clicked, &dlg, &QDialog::accept);
    QObject::connect(save, &QPushButton::clicked, [&]() {
        QString fn = QFileDialog::getSaveFileName(&dlg, "Save partition map",
                        "partition_map.txt", "Text (*.txt);;All files (*)");
        if (fn.isEmpty()) return;
        QFile f(fn);
        if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
            f.write(map_as_text(ents, src).toLatin1());
            f.close();
        }
    });

    dlg.exec();
}
