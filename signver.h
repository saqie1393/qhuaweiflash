int32_t send_signver();
int32_t search_sign();

// Parameters of the current digital signature

extern int32_t signlen;  // signature length
// Public key hash for ^signver
extern char signver_hash[100];


