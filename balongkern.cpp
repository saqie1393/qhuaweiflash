//
//  balongkern.cpp - viewer/extractor for the "Balong Images" kernel container.
//
#include "balongkern.h"
#include "ptable.h"
#include <zlib.h>
#include <string.h>

// ----------------------------------------------------------------------
// Inflate a gzip stream starting at buf[0..max).  Returns the decompressed
// data (caller frees) and sets *ulen / *clen; returns 0 on failure.
static uint8_t* gunzip_stream(const uint8_t* buf, uint32_t max,
                              uint32_t* ulen, uint32_t* clen)
{
    z_stream zs; memset(&zs,0,sizeof(zs));
    if (inflateInit2(&zs, 16+MAX_WBITS) != Z_OK) return 0;   // 16 => gzip

    size_t cap = (size_t)max*4 + (1<<20);
    uint8_t* out = (uint8_t*)malloc(cap);
    if (!out) { inflateEnd(&zs); return 0; }

    zs.next_in  = (Bytef*)buf;
    zs.avail_in = max;
    size_t total = 0;
    int zr;
    do {
        if (total == cap) { cap *= 2; uint8_t* n=(uint8_t*)realloc(out,cap); if(!n){free(out);inflateEnd(&zs);return 0;} out=n; }
        zs.next_out  = out + total;
        zs.avail_out = cap - total;
        zr = inflate(&zs, Z_NO_FLUSH);
        total = cap - zs.avail_out;
    } while (zr == Z_OK);

    if (zr != Z_STREAM_END) { free(out); inflateEnd(&zs); return 0; }
    if (ulen) *ulen = (uint32_t)total;
    if (clen) *clen = (uint32_t)zs.total_in;    // compressed bytes consumed
    inflateEnd(&zs);
    return out;
}

// Classify a decompressed blob into a human kind + a suggested filename.
static void classify(const uint8_t* d, uint32_t n, QString& kind, QString& sug, int ridx)
{
    if (n>=60 && memcmp(d+56,"ARMd",4)==0) { kind="Kernel (ARM64 Image)"; sug="kernel.Image"; return; }
    if (n>=6  && memcmp(d,"070701",6)==0)  { kind="Ramdisk (cpio)"; sug=QString("ramdisk%1.cpio").arg(ridx); return; }
    if (n>=4  && memcmp(d,"\x1f\x8b\x08",3)==0) { kind="gzip"; sug=QString("part%1.gz").arg(ridx); return; }
    kind="Data"; sug=QString("part%1.bin").arg(ridx);
}

// ----------------------------------------------------------------------
bool is_balong_kernel(int idx)
{
    if (!ptable || idx < 0 || idx >= ptable->index()) return false;
    const uint8_t* d = (const uint8_t*)ptable->iptr(idx);
    uint32_t len = ptable->psize(idx);
    if (!d || len < 32) return false;

    // only consider the kernel partition - other partitions (nvdload, etc.)
    // are "Balong Images" containers too but are not kernels.
    QString pn = QString::fromLatin1((const char*)ptable->name(idx));
    if (!pn.contains("kernel", Qt::CaseInsensitive)) return false;

    // must look like a "Balong Images" container ...
    if (memcmp(d,"Balong Images",13) != 0) return false;
    // ... and NOT be a plain Android boot image (those are handled elsewhere)
    uint32_t lim = len>0x3000 ? 0x3000 : (len>=8?len-8:0);
    for (uint32_t k=0;k<=lim;k++) if (memcmp(d+k,"ANDROID!",8)==0) return false;

    // ... and actually contain a gzip'd ARM64 kernel Image
    for (uint32_t k=0; k+3<len; k++) {
        if (d[k]==0x1f && d[k+1]==0x8b && d[k+2]==0x08) {
            uint32_t ul=0, cl=0;
            uint8_t* o = gunzip_stream(d+k, len-k, &ul, &cl);
            if (o) {
                bool isk = (ul>=60 && memcmp(o+56,"ARMd",4)==0);
                free(o);
                if (isk) return true;
            }
            // skip past a stream we could not use to avoid O(n^2) on big blobs
            if (cl>0) k += cl-1;
        }
    }
    return false;
}

// ----------------------------------------------------------------------
balongkernview::balongkernview(int xpnum, QWidget* parent) : QWidget(parent)
{
    pnum = xpnum;
    const uint8_t* d = (const uint8_t*)ptable->iptr(pnum);
    uint32_t len = ptable->psize(pnum);

    // locate and inflate every gzip stream in the container
    int ridx = 1;
    for (uint32_t k=0; d && k+3<len; k++) {
        if (!(d[k]==0x1f && d[k+1]==0x8b && d[k+2]==0x08)) continue;
        uint32_t ul=0, cl=0;
        uint8_t* o = gunzip_stream(d+k, len-k, &ul, &cl);
        if (!o || cl==0) { continue; }
        piece pc;
        pc.coff=k; pc.clen=cl; pc.ulen=ul;
        int thisr = ridx;
        classify(o, ul, pc.kind, pc.suggest, thisr);
        if (pc.kind.startsWith("Ramdisk")) ridx++;
        free(o);
        pieces << pc;
        k += cl-1;    // jump to the end of this stream
    }

    QVBoxLayout* v = new QVBoxLayout(this);

    QLabel* title = new QLabel("KERNEL partition - Balong Images container", this);
    QFont f = title->font(); f.setPointSize(f.pointSize()+6); f.setBold(true);
    title->setFont(f); title->setStyleSheet("QLabel{color:green;}");
    v->addWidget(title, 0, Qt::AlignHCenter);

    v->addWidget(new QLabel(
        "This newer-model kernel is a signed \"Balong Images\" container (not an\n"
        "Android boot image), holding the kernel and ramdisk(s) as gzip streams.\n"
        "Select a part and Extract to save the decompressed kernel / ramdisk.\n"
        "To put a modified kernel back, replace the WHOLE partition with a rebuilt\n"
        "image via the \"Replace partition image\" menu (keeps the signed wrapper).",
        this));

    tbl = new QTableWidget(pieces.size(), 5, this);
    tbl->setHorizontalHeaderLabels(QStringList()
        << "Part" << "Format" << "Offset" << "Compressed" << "Uncompressed");
    tbl->horizontalHeader()->setStretchLastSection(true);
    tbl->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tbl->setSelectionBehavior(QAbstractItemView::SelectRows);
    for (int r=0; r<pieces.size(); r++) {
        const piece& p = pieces[r];
        tbl->setItem(r,0,new QTableWidgetItem(QString::number(r+1)));
        tbl->setItem(r,1,new QTableWidgetItem(p.kind));
        tbl->setItem(r,2,new QTableWidgetItem(QString("0x%1").arg(p.coff,0,16)));
        tbl->setItem(r,3,new QTableWidgetItem(QString("%1 KB").arg(p.clen/1024)));
        tbl->setItem(r,4,new QTableWidgetItem(QString("%1 KB").arg(p.ulen/1024)));
    }
    v->addWidget(tbl, 1);

    QPushButton* ex = new QPushButton("Extract selected part...", this);
    connect(ex, SIGNAL(clicked()), this, SLOT(extract_row()));
    v->addWidget(ex, 0, Qt::AlignLeft);
}

// ----------------------------------------------------------------------
void balongkernview::extract_row()
{
    int r = tbl->currentRow();
    if (r < 0 || r >= pieces.size()) {
        QMessageBox::information(this,"Extract","Select a part first."); return;
    }
    const piece& p = pieces[r];
    const uint8_t* d = (const uint8_t*)ptable->iptr(pnum);
    uint32_t len = ptable->psize(pnum);
    if (!d || p.coff >= len) return;

    uint32_t ul=0, cl=0;
    uint8_t* o = gunzip_stream(d+p.coff, len-p.coff, &ul, &cl);
    if (!o) { QMessageBox::critical(this,"Extract","Could not decompress this part."); return; }

    QString fn = QFileDialog::getSaveFileName(this,"Save extracted part",p.suggest);
    if (!fn.isEmpty()) {
        QFile out(fn);
        if (out.open(QIODevice::WriteOnly)) { out.write((const char*)o,ul); out.close(); }
        else QMessageBox::critical(this,"Extract","File write error.");
    }
    free(o);
}
