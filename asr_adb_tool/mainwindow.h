#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QWidget>
#include <QJsonObject>

class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QComboBox;
class QNetworkAccessManager;

class MainWindow : public QWidget {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

private slots:
    void onConnect();      // login + fetch magic + generate code
    void onGenerate();     // offline: code from the magic field
    void onEnableAdb();    // POST router_restart_adb with the code
    void onCopyCode();
    void onSendCmd();      // Command Center: run AT / shell over adb
    void onModemInfo();    // quick batch of read-only AT info commands

private:
    QString baseUrl() const;
    void log(const QString &s);
    // Synchronous api.cgi call. If hasBody is false -> GET, else POST JSON.
    // Fills ok with success/failure of the HTTP transport.
    QJsonObject apiCall(const QString &path, const QString &method,
                        const QJsonObject &body, bool hasBody, bool *ok);
    bool doLogin();
    QString fetchMagic();
    QString adbPath() const;
    QString adbTarget() const;                 // host:5555 for TCP adb
    bool adbConnect();                         // adb connect host:5555
    QString adbRun(const QStringList &args);   // run adb, return combined output

    QLineEdit *m_host;
    QLineEdit *m_user;
    QLineEdit *m_pass;
    QLineEdit *m_type;
    QLineEdit *m_magic;
    QLineEdit *m_code;
    QPlainTextEdit *m_log;
    QPushButton *m_btnConnect;
    QPushButton *m_btnGen;
    QPushButton *m_btnEnable;
    QPushButton *m_btnCopy;
    QLineEdit *m_cmdInput;
    QComboBox *m_cmdMode;
    QPushButton *m_btnSend;
    QPushButton *m_btnModemInfo;
    QNetworkAccessManager *m_net;
};

#endif // MAINWINDOW_H
