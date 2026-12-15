#include <QtWidgets>

//****************************************************************
//* Dialog window class
//****************************************************************
class usbldialog: public QDialog {

Q_OBJECT
public:
  QLineEdit* fname=0;
  QLineEdit* ptfname=0;
  
  // constructor
  usbldialog(): QDialog(0){};

  // destructor
  ~usbldialog() {
    if (fname != 0) delete fname;
    if (ptfname != 0) delete ptfname;
  }
  
public slots: 
  void browse();
  void ptbrowse();
  void ptclear();
};  

//****************************************************************
// Bootloader header
//****************************************************************
struct lhead{
  uint32_t lmode;  // startup mode: 1 - direct start, 2 - via A-core restart
  uint32_t size;   // component size
  uint32_t adr;    // load address of the component in memory
  uint32_t offset; // offset to the component from the start of the file
};

void usbload();