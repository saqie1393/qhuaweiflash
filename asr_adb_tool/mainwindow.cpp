#include "mainwindow.h"
#include "wwmd5.h"

#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QComboBox>
#include <QLabel>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGroupBox>
#include <QApplication>
#include <QClipboard>
#include <QProcess>
#include <QFileInfo>
#include <QCoreApplication>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QEventLoop>
#include <QTimer>
#include <QUrl>
#include <QDateTime>
#include <QRandomGenerator>

MainWindow::MainWindow(QWidget *parent) : QWidget(parent) {
    setWindowTitle(QStringLiteral("ASR ADB Tool"));

    m_net = new QNetworkAccessManager(this);

    m_host = new QLineEdit(QStringLiteral("ufone.blaze"));
    m_user = new QLineEdit(QStringLiteral("admin"));
    m_pass = new QLineEdit(QStringLiteral("admin"));
    m_pass->setEchoMode(QLineEdit::Normal);
    m_type = new QLineEdit(QStringLiteral("admin"));
    m_type->setMaximumWidth(90);

    QGroupBox *conn = new QGroupBox(QStringLiteral("Router"));
    QFormLayout *cf = new QFormLayout(conn);
    cf->addRow(QStringLiteral("IP / Host:"), m_host);
    QHBoxLayout *credRow = new QHBoxLayout;
    credRow->addWidget(new QLabel(QStringLiteral("User:")));
    credRow->addWidget(m_user);
    credRow->addWidget(new QLabel(QStringLiteral("Pass:")));
    credRow->addWidget(m_pass);
    credRow->addWidget(new QLabel(QStringLiteral("Type:")));
    credRow->addWidget(m_type);
    cf->addRow(credRow);

    m_btnConnect = new QPushButton(QStringLiteral("1.  Connect && Get Magic"));

    m_magic = new QLineEdit;
    m_magic->setPlaceholderText(QStringLiteral("32-char magic (auto from router, or paste manually)"));
    m_code = new QLineEdit;
    m_code->setReadOnly(true);
    m_btnGen  = new QPushButton(QStringLiteral("Generate Code (offline)"));
    m_btnCopy = new QPushButton(QStringLiteral("Copy"));

    QGroupBox *codeBox = new QGroupBox(QStringLiteral("Magic -> Code"));
    QFormLayout *gf = new QFormLayout(codeBox);
    gf->addRow(QStringLiteral("Magic:"), m_magic);
    QHBoxLayout *codeRow = new QHBoxLayout;
    codeRow->addWidget(m_code, 1);
    codeRow->addWidget(m_btnCopy);
    gf->addRow(QStringLiteral("Code:"), codeRow);
    gf->addRow(QString(), m_btnGen);

    m_btnEnable = new QPushButton(QStringLiteral("2.  Enable ADB on Router"));

    // --- Command Center (AT / shell over adb) ---
    m_cmdMode = new QComboBox;
    m_cmdMode->addItem(QStringLiteral("AT (serial_atcmd)"));
    m_cmdMode->addItem(QStringLiteral("Shell"));
    m_cmdInput = new QLineEdit;
    m_cmdInput->setPlaceholderText(QStringLiteral("e.g. ATI   |   AT+CGSN   |   (Shell) cat /etc/config/ww_account"));
    m_btnSend = new QPushButton(QStringLiteral("Send"));
    m_btnModemInfo = new QPushButton(QStringLiteral("Read Modem Info"));

    QGroupBox *cc = new QGroupBox(QStringLiteral("Command Center  (runs over adb)"));
    QVBoxLayout *ccv = new QVBoxLayout(cc);
    QHBoxLayout *ccRow = new QHBoxLayout;
    ccRow->addWidget(m_cmdMode);
    ccRow->addWidget(m_cmdInput, 1);
    ccRow->addWidget(m_btnSend);
    ccv->addLayout(ccRow);
    ccv->addWidget(m_btnModemInfo);

    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMinimumHeight(200);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->addWidget(conn);
    root->addWidget(m_btnConnect);
    root->addWidget(codeBox);
    root->addWidget(m_btnEnable);
    root->addWidget(cc);
    root->addWidget(new QLabel(QStringLiteral("Log / Output:")));
    root->addWidget(m_log, 1);

    connect(m_btnConnect, &QPushButton::clicked, this, &MainWindow::onConnect);
    connect(m_btnGen,     &QPushButton::clicked, this, &MainWindow::onGenerate);
    connect(m_btnEnable,  &QPushButton::clicked, this, &MainWindow::onEnableAdb);
    connect(m_btnCopy,    &QPushButton::clicked, this, &MainWindow::onCopyCode);
    connect(m_magic,      &QLineEdit::textChanged, this, &MainWindow::onGenerate);
    connect(m_btnSend,    &QPushButton::clicked, this, &MainWindow::onSendCmd);
    connect(m_cmdInput,   &QLineEdit::returnPressed, this, &MainWindow::onSendCmd);
    connect(m_btnModemInfo,&QPushButton::clicked, this, &MainWindow::onModemInfo);

    resize(640, 620);
    log(QStringLiteral("Ready. Enter router IP/host, then click \"Connect & Get Magic\"."));
    log(QStringLiteral("Tip: paste a 32-char magic to generate the code offline (no login)."));
}

void MainWindow::log(const QString &s) {
    m_log->appendPlainText(QStringLiteral("[%1] %2")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")), s));
}

QString MainWindow::baseUrl() const {
    QString h = m_host->text().trimmed();
    if (h.endsWith('/')) h.chop(1);
    if (!h.startsWith(QStringLiteral("http://")) && !h.startsWith(QStringLiteral("https://")))
        h = QStringLiteral("http://") + h;
    return h;
}

QJsonObject MainWindow::apiCall(const QString &path, const QString &method,
                                const QJsonObject &body, bool hasBody, bool *ok) {
    if (ok) *ok = false;
    QString url = baseUrl() + QStringLiteral("/api.cgi?path=%1&method=%2&timeout=20")
                      .arg(path, method);
    QNetworkRequest req((QUrl(url)));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Referer", (baseUrl() + "/index.html").toUtf8());
    req.setRawHeader("Pragma", "no-cache");
    req.setRawHeader("Cache-Control", "no-store, no-cache, must-revalidate");

    QNetworkReply *reply;
    if (hasBody) {
        QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
        reply = m_net->post(req, payload);
    } else {
        reply = m_net->get(req);
    }

    QEventLoop loop;
    QTimer timer; timer.setSingleShot(true);
    connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timer.start(25000);
    loop.exec();

    QJsonObject out;
    if (!timer.isActive()) {
        log(QStringLiteral("  ! timeout: %1/%2").arg(path, method));
        reply->abort();
        reply->deleteLater();
        return out;
    }
    timer.stop();

    if (reply->error() != QNetworkReply::NoError) {
        log(QStringLiteral("  ! http error: %1").arg(reply->errorString()));
        reply->deleteLater();
        return out;
    }
    QByteArray data = reply->readAll();
    reply->deleteLater();

    QJsonParseError pe;
    QJsonDocument doc = QJsonDocument::fromJson(data, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        log(QStringLiteral("  ! bad JSON: %1").arg(QString::fromUtf8(data.left(120))));
        return out;
    }
    if (ok) *ok = true;
    return doc.object();
}

static int jsonResult(const QJsonObject &o) {
    QJsonValue v = o.value(QStringLiteral("result"));
    if (v.isDouble()) return (int)v.toDouble();
    if (v.isString()) return v.toString().toInt();
    return -999;
}

bool MainWindow::doLogin() {
    // random 8-char [0-9a-z] user_id
    static const char cs[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    QString userId;
    for (int i = 0; i < 8; i++)
        userId.append(QChar(cs[QRandomGenerator::global()->bounded(36)]));

    const QString type = m_type->text().trimmed();

    // 1. get_rand
    QJsonObject rp{{"type", type}, {"user_id", userId}};
    bool ok = false;
    QJsonObject rr = apiCall(QStringLiteral("account"), QStringLiteral("get_rand"), rp, true, &ok);
    if (!ok) { log(QStringLiteral("get_rand failed (connection).")); return false; }
    if (jsonResult(rr) != 0 || !rr.contains(QStringLiteral("rand"))) {
        log(QStringLiteral("get_rand rejected: %1").arg(QString::fromUtf8(QJsonDocument(rr).toJson(QJsonDocument::Compact))));
        return false;
    }
    QString rand = rr.value(QStringLiteral("rand")).toVariant().toString();
    log(QStringLiteral("got rand = %1").arg(rand));

    // 2. password = md5(rand + password)
    QByteArray seed = (rand + m_pass->text()).toUtf8();
    char hex[33];
    ww_login_md5(seed.constData(), hex);

    // 3. login
    QJsonObject lp{
        {"type", type},
        {"username", m_user->text().trimmed()},
        {"password", QString::fromLatin1(hex)},
        {"user_id", userId}
    };
    log(QStringLiteral("sent password hash md5(rand+pass) = %1").arg(QString::fromLatin1(hex)));
    QJsonObject lr = apiCall(QStringLiteral("account"), QStringLiteral("login"), lp, true, &ok);
    if (!ok) { log(QStringLiteral("login failed (connection).")); return false; }
    int res = jsonResult(lr);
    // Login result codes (reversed from router's check_authorization):
    //   3 = admin login OK (current password)   2 = OK with DEFAULT password
    //   1 = wrong admin password   0 = wrong/invalid   -1 = uci error
    if (res == 3) { log(QStringLiteral("login OK (admin).")); return true; }
    if (res == 2) { log(QStringLiteral("login OK (default password still in use).")); return true; }
    log(QStringLiteral("login rejected (result=%1). %2").arg(res)
            .arg(res == 1 ? QStringLiteral("Wrong admin password.")
                          : QStringLiteral("Wrong username/type, or error.")));
    log(QStringLiteral("  full response: %1")
            .arg(QString::fromUtf8(QJsonDocument(lr).toJson(QJsonDocument::Compact))));
    return false;
}

QString MainWindow::fetchMagic() {
    bool ok = false;
    QJsonObject r = apiCall(QStringLiteral("version"), QStringLiteral("get_magicnumber"),
                            QJsonObject(), false, &ok);
    if (!ok) { log(QStringLiteral("get_magicnumber failed (connection).")); return QString(); }
    QString magic = r.value(QStringLiteral("magic")).toVariant().toString();
    if (magic.isEmpty())
        log(QStringLiteral("no magic in response: %1").arg(QString::fromUtf8(QJsonDocument(r).toJson(QJsonDocument::Compact))));
    return magic;
}

void MainWindow::onConnect() {
    m_btnConnect->setEnabled(false);
    log(QStringLiteral("--- connecting to %1 ---").arg(baseUrl()));
    if (doLogin()) {
        QString magic = fetchMagic();
        if (!magic.isEmpty()) {
            log(QStringLiteral("magic = %1").arg(magic));
            m_magic->setText(magic);   // triggers onGenerate()
            if (m_code->text().isEmpty())
                onGenerate();
            log(QStringLiteral("code  = %1").arg(m_code->text()));
            log(QStringLiteral("Now click 'Enable ADB on Router'."));
        }
    }
    m_btnConnect->setEnabled(true);
}

void MainWindow::onGenerate() {
    QString magic = m_magic->text().trimmed().toLower();
    char out[33];
    if (ww_adb_code(magic.toLatin1().constData(), out) != 0) {
        m_code->clear();
        return;
    }
    m_code->setText(QString::fromLatin1(out));
}

void MainWindow::onCopyCode() {
    if (m_code->text().isEmpty()) return;
    QApplication::clipboard()->setText(m_code->text());
    log(QStringLiteral("code copied to clipboard."));
}

void MainWindow::onEnableAdb() {
    QString code = m_code->text().trimmed();
    if (code.length() != 32) {
        log(QStringLiteral("No valid code yet. Enter a magic or click Connect first."));
        return;
    }
    m_btnEnable->setEnabled(false);
    log(QStringLiteral("--- enabling ADB (router_restart_adb) ---"));
    QJsonObject body{{"adbkey", code}};
    bool ok = false;
    QJsonObject r = apiCall(QStringLiteral("router"), QStringLiteral("router_restart_adb"),
                            body, true, &ok);
    if (!ok) {
        log(QStringLiteral("enable failed (connection). Session expired? Click Connect again."));
    } else {
        int res = jsonResult(r);
        // router_restart_adb: wwcode verifies the code; result=1 means the
        // code matched and ADB was enabled (touch /tmp/adb/allow; adbd &).
        // result=201 means the code was wrong.
        if (res == 1)
            log(QStringLiteral("ADB ENABLED \u2713  (now: adb devices / adb shell)"));
        else if (res == 201)
            log(QStringLiteral("Wrong code (result=201). Re-Connect to refresh magic, then retry."));
        else
            log(QStringLiteral("router result=%1: %2")
                    .arg(res).arg(QString::fromUtf8(QJsonDocument(r).toJson(QJsonDocument::Compact))));
    }
    m_btnEnable->setEnabled(true);
}

QString MainWindow::adbPath() const {
    // Prefer an adb.exe shipped next to this tool, else rely on PATH.
    QString local = QCoreApplication::applicationDirPath() + QStringLiteral("/adb.exe");
    if (QFileInfo::exists(local)) return local;
    QString local2 = QCoreApplication::applicationDirPath() + QStringLiteral("/adb");
    if (QFileInfo::exists(local2)) return local2;
    return QStringLiteral("adb");
}

QString MainWindow::adbRun(const QStringList &args) {
    QProcess p;
    p.start(adbPath(), args);
    if (!p.waitForStarted(5000))
        return QStringLiteral("ERROR: adb not found. Put adb.exe next to this tool, or install platform-tools in PATH.");
    if (!p.waitForFinished(20000)) { p.kill(); return QStringLiteral("ERROR: adb timed out."); }
    QString out = QString::fromUtf8(p.readAllStandardOutput());
    QString err = QString::fromUtf8(p.readAllStandardError());
    QString all = out;
    if (!err.trimmed().isEmpty()) all += (all.isEmpty() ? QString() : QStringLiteral("\n")) + err;
    return all.trimmed();
}

// host:5555 target (device is on RNDIS, adbd listens on TCP 5555)
QString MainWindow::adbTarget() const {
    QString h = m_host->text().trimmed();
    if (h.startsWith(QStringLiteral("http://")))  h = h.mid(7);
    if (h.startsWith(QStringLiteral("https://"))) h = h.mid(8);
    if (h.endsWith('/')) h.chop(1);
    if (!h.contains(':')) h += QStringLiteral(":5555");
    return h;
}

bool MainWindow::adbConnect() {
    QString t = adbTarget();
    QString r = adbRun(QStringList() << QStringLiteral("connect") << t);
    if (r.startsWith(QStringLiteral("ERROR: adb"))) { m_log->appendPlainText(r); return false; }
    bool okc = r.contains(QStringLiteral("connected")) || r.contains(QStringLiteral("already"));
    if (!okc) m_log->appendPlainText(QStringLiteral("adb connect %1: %2").arg(t, r));
    return okc;
}

void MainWindow::onSendCmd() {
    QString c = m_cmdInput->text().trimmed();
    if (c.isEmpty()) return;
    bool at = (m_cmdMode->currentIndex() == 0);
    m_btnSend->setEnabled(false);
    adbConnect();
    QStringList args;
    args << QStringLiteral("-s") << adbTarget() << QStringLiteral("shell");
    if (at) args << QStringLiteral("serial_atcmd") << c;
    else    args << c;
    log(QStringLiteral("> %1%2").arg(at ? QStringLiteral("[AT] ") : QStringLiteral("[sh] "), c));
    QString out = adbRun(args);
    m_btnSend->setEnabled(true);
    if (!out.isEmpty()) m_log->appendPlainText(out);
}

void MainWindow::onModemInfo() {
    log(QStringLiteral("--- reading modem info (read-only AT) ---"));
    struct { const char *at; const char *label; } q[] = {
        {"ATI",        "Manufacturer"},
        {"AT+CGMM",    "Model"},
        {"AT+CGMR",    "Firmware"},
        {"AT+CGSN",    "IMEI"},
        {"AT+CIMI",    "IMSI"},
        {"AT+CSQ",     "Signal"},
        {"AT*PROD?",   "Prod mode"},
        {"AT+COPS?",   "Operator"},
        {"AT+CREG?",   "Registration"},
    };
    m_btnModemInfo->setEnabled(false);
    adbConnect();
    for (const auto &item : q) {
        QStringList args;
        args << QStringLiteral("-s") << adbTarget() << QStringLiteral("shell")
             << QStringLiteral("serial_atcmd") << QString::fromLatin1(item.at);
        QString out = adbRun(args).trimmed();
        out.replace(QStringLiteral("\n"), QStringLiteral(" | "));
        m_log->appendPlainText(QStringLiteral("%1 (%2): %3")
                                   .arg(QString::fromLatin1(item.label), QString::fromLatin1(item.at), out));
        if (out.startsWith(QStringLiteral("ERROR: adb"))) break;  // adb missing, stop early
    }
    m_btnModemInfo->setEnabled(true);
    log(QStringLiteral("--- modem info done ---"));
}
