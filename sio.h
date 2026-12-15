extern int siofd; // serial port state flag (0 = closed)

int sio_read(void* buf, int len);
int sio_write(const void* buf, int len);
void sio_flush();
void sio_drain();

void dump(void* mem,int len,long base);
int send_cmd(unsigned char* incmdbuf, int blen, unsigned char* iobuf);
int open_port();
void port_timeout();
int atcmd(char* cmd, uint8_t* rbuf);
unsigned short crc16(uint8_t* buf, int len);
void close_port();

char* serial_port_name();
void modem_reboot();
void end_hdlc();



