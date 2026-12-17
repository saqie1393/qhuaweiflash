#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QWidget>
#include <QJsonObject>

class QLineEdit;
class QPlainTextEdit;
class QPushButton;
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

private:
    QString baseUrl() const;
    void log(const QString &s);
    // Synchronous api.cgi call. If hasBody is false -> GET, else POST JSON.
    // Fills ok with success/failure of the HTTP transport.
    QJsonObject apiCall(const QString &path, const QString &method,
                        const QJsonObject &body, bool hasBody, bool *ok);
    bool doLogin();
    QString fetchMagic();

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
    QNetworkAccessManager *m_net;
};

#endif // MAINWINDOW_H
